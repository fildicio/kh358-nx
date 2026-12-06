/* The replacement graphics on the Switch's GPU (see hd_deko3d.h): host/render/gpu_hd.c's layout -- a table
 * of four words per replacement (its first texel's word in the buffer, its width, height and info), then the
 * texels, the first of them white (a picture not on the GPU reads as it: the game's colours untextured), a
 * still picture's followed by its smaller copies (gpu_hd.c's SMALLER) -- in one memory block the CPU writes
 * uncached; the passes invalidate the GPU's caches before they read it.
 *
 * Simpler than gpu_hd.c: the texels are placed one after the other. When the block has no room it is made
 * again twice as large (up to MOST_WORDS), every picture placed anew in it; at the most it is emptied and
 * only what this frame draws, and the pictures kept on the GPU, placed again. The window thread only, with
 * the GPU idle (onescreen_switch.c waits for both passes before the next frame). */
#include "hd_deko3d.h"

#include <switch.h>

#include <stdlib.h>
#include <string.h>

#include "../../gfx/elements.h"
#include "../../gfx/mips.h"
#include "switch_sys.h"
#include "../../runtime/mods/textures.h"

DkDevice khdays_present_device(void);                                            /* present_deko3d.cpp's */
DkMemBlock khdays_nx_make_block(DkDevice device, uint32_t size, uint32_t flags); /* raster3d_deko3d.c's */
void log_present(const char *format, ...);

#define TABLE 32768u            /* the table's entries: the replacements a run may have */
/* The texels' first room: 256 MB. Each growth placed every picture anew, a ~230 ms freeze on the frame an
 * event's new graphics came in (5 Dec: 64 -> 128 -> 256 MB, twice a run); the application's ~1 GB free holds it.
 * 64 MB when that much cannot be had. */
#define FIRST_WORDS (64u << 20)
#define FALLBACK_WORDS (16u << 20)
#define MOST_WORDS (256u << 20) /* and the most: 1 GB */
#define NOWHERE 0xffffffffu
#define WHITE 0xffffffffu
#define SMALLER 0x8u

static struct {
    int state; /* 0 not made, 1 ready, -1 given up */
    DkMemBlock block;
    uint32_t words; /* the texels' room */
    uint32_t end;   /* the texels used, from 1 (WHITE at 0) */
    uint32_t known; /* the replacements with an entry written */
    uint32_t now;   /* the frame, for the on-demand pictures drawn in it */
    uint32_t changes; /* anything placed, refilled or moved: a reused 2D's images may differ */
    uint32_t layout;  /* only placed or moved (no refill): with each image's fills, a 2D's precise test */
    uint64_t filled;  /* bytes written into the block since the last khdays_hd_nx_filled_bytes */
    int full_said, table_said;
} hd;

static uint32_t *places, *versions, *drawn, *fills, room;

static uint32_t *table(void)
{
    return (uint32_t *)dkMemBlockGetCpuAddr(hd.block);
}

static int on_demand(const KhdaysTextureReplacement *r)
{
    return (r->info & KHDAYS_REPLACEMENT_ON_DEMAND) != 0;
}

/* gpu_hd.c's has_smaller and words_of */
static int has_smaller(uint32_t id, const KhdaysTextureReplacement *r)
{
    const uint32_t kind = r->info & (KHDAYS_REPLACEMENT_INDEXED | KHDAYS_REPLACEMENT_TILES | KHDAYS_REPLACEMENT_BITMAP);
    if (r->info & KHDAYS_REPLACEMENT_NO_MIPS) {
        return 0;
    }
    return (kind == 0 || kind == KHDAYS_REPLACEMENT_TILES) && khdays_textures_version((int)id) == 0 &&
           (r->width > 1 || r->height > 1);
}

static uint32_t words_of(uint32_t id, const KhdaysTextureReplacement *r)
{
    const uint32_t w = (uint32_t)r->width, h = (uint32_t)r->height;
    return w * h + (has_smaller(id, r) ? khdays_mips_words(w, h) : 0u);
}

static void write_entry(uint32_t id)
{
    const KhdaysTextureReplacement *r = khdays_textures_replacement((int)id);
    const int out = places[id] == NOWHERE || r == NULL;
    uint32_t *entry = table() + id * 4u;
    entry[0] = TABLE * 4u + (out ? 0u : places[id]);
    entry[1] = out ? 1u : (uint32_t)r->width;
    entry[2] = out ? 1u : (uint32_t)r->height;
    entry[3] = out ? 0u : (r->info & ~KHDAYS_REPLACEMENT_ON_DEMAND) | (has_smaller(id, r) ? SMALLER : 0u);
}

/* hd_3d_cutout: whether a picture's texels are each clear or solid (alpha 0 or 31 in the shader's 5 bits, as
 * native3d_deko3d.c's opaque_replacement counts them), a cut-out like leaves or a fence */
static int cut_out(const uint32_t *rgba, uint32_t n)
{
    for (uint32_t k = 0; k < n; ++k) {
        const uint32_t a = rgba[k] >> 24;
        if (a >= 8u && a < 248u) {
            return 0;
        }
    }
    return 1;
}

/* hd_3d_cutout: a cut-out's smaller copies clear or solid too (alpha-tested mipmaps): averaging its edges made
 * them half clear, which only a second, translucent draw shows; rounded, one draw does */
static void round_alpha(uint8_t *rgba, uint32_t n)
{
    for (uint32_t k = 0; k < n; ++k) {
        rgba[k * 4u + 3u] = rgba[k * 4u + 3u] >= 128u ? 255u : 0u;
    }
}

/* Picture `id`'s texels and smaller copies at its place (gpu_hd.c's fill). */
static void fill(uint32_t id, const KhdaysTextureReplacement *r)
{
    uint8_t *out = (uint8_t *)(table() + TABLE * 4u + places[id]);
    const uint32_t bytes = (uint32_t)(r->width * r->height) * 4u;
    const uint32_t smaller = words_of(id, r) * 4u - bytes;
    ++hd.changes;
    ++fills[id];
    khdays_textures_read_begin((int)id);
    versions[id] = khdays_textures_version((int)id);
    memcpy(out, r->rgba, bytes);
    hd.filled += bytes + smaller;
    const int cut = smaller > 0 && khdays_switch_settings()->hd_3d_cutout && cut_out(r->rgba, bytes / 4u);
    if (smaller > 0 && (r->info & KHDAYS_REPLACEMENT_SMALLER) && !cut) {
        memcpy(out + bytes, (const uint8_t *)r->rgba + bytes, smaller); /* made ahead, as it was read */
    } else if (smaller > 0) {
        /* made in cached memory: the block is uncached, slow to read back */
        uint8_t *copies = (uint8_t *)malloc(smaller);
        if (copies != NULL) {
            if (r->info & KHDAYS_REPLACEMENT_SMALLER) {
                memcpy(copies, (const uint8_t *)r->rgba + bytes, smaller);
            } else {
                khdays_mips_make((const uint8_t *)r->rgba, (uint32_t)r->width, (uint32_t)r->height, copies);
            }
            if (cut) {
                round_alpha(copies, smaller / 4u);
            }
            memcpy(out + bytes, copies, smaller);
            free(copies);
        } else {
            memset(out + bytes, 0, smaller);
        }
    }
    khdays_textures_read_end((int)id);
}

/* Whether picture `id` is wanted on the GPU this frame and is not there. */
static int missing(uint32_t id, uint32_t entries)
{
    const KhdaysTextureReplacement *r;
    if (id >= entries || places[id] != NOWHERE) {
        return 0;
    }
    r = khdays_textures_replacement((int)id);
    return r != NULL && r->rgba != NULL && r->width > 0 && r->height > 0 && (!on_demand(r) || drawn[id] == hd.now);
}

/* Places and fills the pictures wanted and missing. Returns the words that had no room (0: all placed). */
static uint64_t place_wanted(uint32_t entries)
{
    uint64_t left = 0;
    for (uint32_t id = 0; id < entries; ++id) {
        if (missing(id, entries)) {
            const KhdaysTextureReplacement *r = khdays_textures_replacement((int)id);
            const uint32_t n = words_of(id, r);
            if ((uint64_t)hd.end + n > hd.words) {
                left += n;
                continue;
            }
            places[id] = hd.end;
            hd.end += n;
            ++hd.layout;
            fill(id, r);
            write_entry(id);
        }
    }
    return left;
}

/* Every picture off the GPU (a block made again, or emptied). */
static void forget_all(uint32_t entries)
{
    ++hd.changes;
    ++hd.layout;
    for (uint32_t id = 0; id < entries; ++id) {
        places[id] = NOWHERE;
        write_entry(id);
    }
    hd.end = 1;
    table()[TABLE * 4u] = WHITE;
}

static int make_block(uint32_t words)
{
    const DkMemBlock block =
        khdays_nx_make_block(khdays_present_device(), (TABLE * 4u + words) * 4u,
                             DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    if (block == NULL) {
        return 0;
    }
    if (hd.block != NULL) {
        dkMemBlockDestroy(hd.block);
    }
    hd.block = block;
    hd.words = words;
    ++hd.changes;
    ++hd.layout;
    return 1;
}

/* KHDAYS_PROFILE diagnostic (4 Dec, the stale menu panels): every 150th sync, each large element image's GPU copy
 * against its CPU texels. "differ" > 0 = the GPU copy is stale (an upload bug); differ 0 with much ink = the
 * texels themselves hold what is drawn (the part that wrote them). */
static void check_elements(const KhdaysFramePackage *p, uint32_t entries)
{
    static int calls, reports;
    if (reports >= 24 || ++calls % 150 != 0 || getenv("KHDAYS_PROFILE") == NULL) {
        return;
    }
    ++reports;
    for (int e = 0; e < 2; ++e) {
        const uint32_t *records = p->elements[e].records;
        for (uint32_t k = 0; records != NULL && k < p->elements[e].count; ++k) {
            const uint32_t *rec = records + k * KE_WORDS;
            const uint32_t id = rec[KE_IMAGE];
            if (id >= entries || places[id] == NOWHERE) {
                continue;
            }
            const KhdaysTextureReplacement *r = khdays_textures_replacement((int)id);
            if (r == NULL || r->rgba == NULL || r->width * r->height < 64 * 64) {
                continue;
            }
            const uint32_t n = (uint32_t)(r->width * r->height);
            const uint32_t *gpu = table() + TABLE * 4u + places[id];
            uint32_t cpu_ink = 0, gpu_ink = 0, differ = 0;
            khdays_textures_read_begin((int)id);
            for (uint32_t i = 0; i < n; ++i) {
                const uint32_t c = r->rgba[i], g = gpu[i];
                cpu_ink += (c >> 24) != 0u;
                gpu_ink += (g >> 24) != 0u;
                differ += c != g;
            }
            const uint32_t version = khdays_textures_version((int)id);
            khdays_textures_read_end((int)id);
            log_present("hdcheck %d: e%d el%u slot %04x image %u %dx%d version %u/%u: cpu ink %u, gpu ink %u, "
                        "differ %u",
                        reports, e, k, rec[KE_SLOT], id, r->width, r->height, version, versions[id], cpu_ink,
                        gpu_ink, differ);
        }
    }
}

int khdays_hd_nx_sync(const KhdaysFramePackage *p)
{
    static uint32_t said;
    const int count = khdays_textures_replacements();
    const uint32_t entries = count < 0 ? 0u : (uint32_t)count < TABLE ? (uint32_t)count : TABLE;
    uint64_t left;
    if (hd.state < 0) {
        return 0;
    }
    if (hd.state == 0) {
        if (khdays_present_device() == NULL || (!make_block(FIRST_WORDS) && !make_block(FALLBACK_WORDS))) {
            hd.state = -1;
            log_present("hd: no GPU memory for the replacement graphics");
            return 0;
        }
        hd.state = 1;
        table()[TABLE * 4u] = WHITE;
        hd.end = 1;
    }
    if ((uint32_t)count > TABLE && !hd.table_said) {
        hd.table_said = 1;
        log_present("hd: %d replacement graphics, the GPU's table holds %u: those past it drawn without", count,
                    TABLE);
    }
    if (entries > room) {
        uint32_t n = room ? room : 256u;
        while (n < entries) {
            n *= 2u;
        }
        places = (uint32_t *)realloc(places, n * sizeof(uint32_t));
        versions = (uint32_t *)realloc(versions, n * sizeof(uint32_t));
        drawn = (uint32_t *)realloc(drawn, n * sizeof(uint32_t));
        fills = (uint32_t *)realloc(fills, n * sizeof(uint32_t));
        if (places == NULL || versions == NULL || drawn == NULL || fills == NULL) {
            hd.state = -1;
            log_present("hd: no memory for the replacement graphics' places");
            return 0;
        }
        room = n;
    }
    for (uint32_t id = hd.known; id < entries; ++id) {
        places[id] = NOWHERE;
        versions[id] = 0;
        drawn[id] = 0;
        fills[id] = 0;
        write_entry(id);
    }
    hd.known = entries;

    /* what this frame draws: its polygons' 3D pictures, its elements' images */
    ++hd.now;
    for (int32_t i = 0; i < p->list3d.npolys; ++i) {
        const int32_t r = p->list3d.polys[i].replacement;
        if (r >= 0 && (uint32_t)r < entries) {
            drawn[r] = hd.now;
        }
    }
    for (int e = 0; e < 2; ++e) {
        const uint32_t *records = p->elements[e].records;
        for (uint32_t k = 0; records != NULL && k < p->elements[e].count; ++k) {
            const uint32_t image = records[k * KE_WORDS + KE_IMAGE];
            if (image < entries) {
                drawn[image] = hd.now;
            }
        }
    }

    left = place_wanted(entries);
    while (left > 0 && hd.words < MOST_WORDS) {
        /* a larger block, everything placed anew */
        uint64_t want = (uint64_t)hd.end + left;
        uint32_t words = hd.words;
        while (words < MOST_WORDS && words < want + want / 4u) {
            words = words * 2u > MOST_WORDS ? MOST_WORDS : words * 2u;
        }
        if (!make_block(words)) {
            break;
        }
        log_present("hd: the GPU's replacement graphics now %u MB", (unsigned)((uint64_t)words * 4u >> 20));
        forget_all(entries);
        left = place_wanted(entries);
    }
    if (left > 0) {
        /* emptied: only what is kept and what this frame draws */
        forget_all(entries);
        left = place_wanted(entries);
        if (!hd.full_said) {
            hd.full_said = 1;
            log_present("hd: the GPU's replacement graphics are full (%u MB): emptied, refilled as drawn%s",
                        (unsigned)((uint64_t)hd.words * 4u >> 20),
                        left > 0 ? "; a picture with no room drawn untextured" : "");
        }
    }

    /* the pictures the game's thread changed (a movie's frame), again in place */
    for (uint32_t id = 0; id < entries; ++id) {
        if (places[id] != NOWHERE) {
            const uint32_t version = khdays_textures_version((int)id);
            if (version != 0 && version != versions[id]) {
                fill(id, khdays_textures_replacement((int)id));
            }
        }
    }
    check_elements(p, entries);
    if (++said % 300u == 0u) { /* every ~10 s: how much of the block the pictures hold (the HD work's measure) */
        uint32_t on_card = 0;
        for (uint32_t id = 0; id < entries; ++id) {
            on_card += places[id] != NOWHERE;
        }
        log_present("hd: the GPU's replacement graphics %.1f MB used of %.1f MB, %u pictures on the card",
                    (double)hd.end * 4.0 / 1048576.0, (double)hd.words * 4.0 / 1048576.0, on_card);
    }
    return 1;
}

DkBufExtents khdays_hd_nx_buffer(void)
{
    DkBufExtents extents = {0, 0};
    if (hd.state > 0) {
        extents.addr = dkMemBlockGetGpuAddr(hd.block);
        extents.size = (TABLE * 4u + hd.end) * 4u;
    }
    return extents;
}

DkMemBlock khdays_hd_nx_block(void)
{
    return hd.state > 0 ? hd.block : NULL;
}

uint64_t khdays_hd_nx_filled_bytes(void)
{
    const uint64_t n = hd.filled;
    hd.filled = 0;
    return n;
}

uint32_t khdays_hd_nx_changes(void)
{
    return hd.changes;
}

uint32_t khdays_hd_nx_entries(void)
{
    return hd.state > 0 ? hd.known : 0u;
}

int khdays_hd_nx_holds(uint32_t id, uint32_t width, uint32_t height)
{
    const uint32_t *entry;
    if (hd.state <= 0 || id >= hd.known || places[id] == NOWHERE) {
        return 0;
    }
    entry = table() + id * 4u;
    return (uint64_t)width * height <= (uint64_t)entry[1] * entry[2]; /* its texels all inside the picture */
}

/* Replacement `id`'s first texel's word in the buffer (the table's own entry word, 0 when it is not on the
 * GPU): an element's quads read their texels from it (compose2d_deko3d.c's write_desc). */
uint32_t khdays_hd_nx_first(uint32_t id)
{
    if (hd.state <= 0 || id >= hd.known || places[id] == NOWHERE) {
        return 0u;
    }
    return table()[id * 4u];
}

uint32_t khdays_hd_nx_layout(void)
{
    return hd.layout;
}

uint32_t khdays_hd_nx_fills(uint32_t id)
{
    return hd.state > 0 && id < hd.known ? fills[id] : 0u;
}
