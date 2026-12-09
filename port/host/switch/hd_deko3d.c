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
#include "hd_empty.h"
#include "overlap_switch.h"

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
#define MOST_WORDS ((1u << 28) - TABLE * 4u) /* and the most: 1 GB; word indices stay below 2^28,
                                               NX565's format bits are 28-29 */
/* The largest block a buffer texture can hold (2^27 texels, the table included): hd_texcache's texture cache. A plain
 * doubling from 256 MB made 512 MB + the table, just past it
 * (8 Dec: from TT's mission on, the 3D read the HD textures without the cache). */
#define TEXEL_WORDS ((1u << 27) - TABLE * 4u)
#define NOWHERE 0xffffffffu
#define WHITE 0xffffffffu
#define SMALLER 0x8u
#define NX565 0x80u        /* hd_rgb16: the format's mirror in the info word (bit 7, free on the GPU) */
#define NX565_SLOT (1u << 28) /* hd_rgb16: the entry's first-texel SLOTS (word * 2) carry the format in
                                 bits 28-29 (0: the word itself), nx_texel in the shaders */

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
static uint8_t *fmts; /* per picture, at placement: 1 RGBA8 as-is, 2 packed RGB565 (hd_rgb16), 8 BC1 and
                         9 BC3 blocks (hd_bc), 3-7 why it stays RGBA8 (the log's line), 0 not placed yet */

static uint32_t *table(void)
{
    return (uint32_t *)dkMemBlockGetCpuAddr(hd.block);
}

/* gpu2d_empty: each picture's summary (hd_empty.h) after its texels, and a word per replacement right after the
 * white one -- word TABLE * 4 + 1 + id, compose2d_split_empty.hlsl's KD_EMPTY_SUM -- naming the summary's first
 * word (0: none, every texel read as if it could show). Off: the layout as before. */
#define EMPTY_SUMS (TABLE * 4u + 1u)
static int empty_on(void)
{
    return khdays_switch_settings()->gpu2d_empty != 0;
}
static uint32_t first_end(void)
{
    return empty_on() ? 1u + TABLE : 1u; /* the texels' first free word: past WHITE (and the summaries' words) */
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

/* hd_rgb16: one texel packed to RGB565. Bayer's 4x4 ordered dither -- the pattern from the texel's own
 * (x, y), so the same texel always packs to the same halfword (a refill never flickers) -- round to
 * nearest with the threshold moved up to one quantization step: a gradient's bands become fine noise.
 * Exported: the diagnostics compare a packed picture's copy in 565 space. */
uint32_t khdays_hd_nx_565(uint32_t rgba, uint32_t x, uint32_t y)
{
    static const int8_t pattern[16] = {-8, 0, -6, 2, 4, -4, 6, -2, -7, 1, -5, 3, 5, -3, 7, -1};
    const int d = pattern[(y & 3u) * 4u + (x & 3u)] * 16;
    uint32_t h = 0;
    for (int c = 0; c < 3; ++c) {
        const int v = (int)((rgba >> (c * 8)) & 255u);
        const int m = c == 1 ? 63 : 31;
        /* the ends exact (white stays white, as the WHITE word must): no dither past the clamp */
        const int q = v == 255 ? m : (v * m + 127 + d) / 255;
        h = (h << (c == 1 ? 6 : 5)) | (uint32_t)(q < 0 ? 0 : q > m ? m : q);
    }
    return h;
}

/* hd_rgb16: is every texel of the picture opaque (RGB565 has no alpha)? The scan runs at placement
 * only (the picture's bytes are copied once then anyway); a picture that never changes keeps its
 * texels, so no lock is needed here (khdays_textures_read_* for the changing ones). */
static int opaque(const KhdaysTextureReplacement *r)
{
    const uint8_t *rgba = (const uint8_t *)r->rgba;
    for (uint32_t k = (uint32_t)(r->width * r->height); k > 0; --k) {
        if (rgba[k * 4u - 1u] != 255u) {
            return 0;
        }
    }
    return 1;
}

/* One level's texels packed two per word (hd_rgb16), each halfword dithered by its own (x, y). */
static void pack_level(uint16_t *out, const uint32_t *rgba, uint32_t w, uint32_t h)
{
    for (uint32_t y = 0; y < h; ++y) {
        for (uint32_t x = 0; x < w; ++x) {
            out[y * w + x] = (uint16_t)khdays_hd_nx_565(rgba[y * w + x], x, y);
        }
    }
}

/* The picture's smaller copies packed level by level (khdays_mips_words' walk). */
static void pack_mips(uint16_t *out, const uint8_t *rgba, uint32_t w, uint32_t h)
{
    const uint32_t *from = (const uint32_t *)rgba;
    while (w > 1 || h > 1) {
        const uint32_t nw = w > 1 ? w / 2 : 1, nh = h > 1 ? h / 2 : 1;
        pack_level(out, from, nw, nh);
        out += (size_t)nw * nh;
        from += (size_t)nw * nh;
        w = nw;
        h = nh;
    }
}

static uint32_t slots_of(uint32_t id, const KhdaysTextureReplacement *r)
{
    const uint32_t w = (uint32_t)r->width, h = (uint32_t)r->height;
    return w * h + (has_smaller(id, r) ? khdays_mips_words(w, h) : 0u);
}

static uint32_t words_of(uint32_t id, const KhdaysTextureReplacement *r)
{
    const uint32_t w = (uint32_t)r->width, h = (uint32_t)r->height;
    if (fmts[id] >= 8) { /* hd_bc: the blocks' words, every level's level by level (the .kbc's own) */
        return khdays_bc_words(w, h, fmts[id] == 8 ? 2u : 4u);
    }
    const uint32_t slots = slots_of(id, r);
    return fmts[id] == 2 ? (slots + 1u) >> 1 : slots; /* hd_rgb16: two texels per word */
}

static void write_entry(uint32_t id)
{
    const KhdaysTextureReplacement *r = khdays_textures_replacement((int)id);
    const int out = places[id] == NOWHERE || r == NULL;
    const int p = !out && fmts[id] == 2;
    const uint32_t bc = !out && fmts[id] >= 8 ? (fmts[id] == 8 ? 2u : 3u) : 0u;
    uint32_t *entry = table() + id * 4u;
    khdays_overlap_guard(id); /* gpu_overlap: the picture still drawing may read this entry */
    /* hd_rgb16: a packed picture's entry holds the first texel's SLOTS (its word * 2), the format
     * in bits 28-29 (nx_texel in the shaders); a plain one's keeps the word itself (format 0), and
     * a BC one's (hd_bc) its first block's word with the format 2 (BC1) or 3 (BC3) there
     * (bc_decode.hlsli) */
    entry[0] = out ? TABLE * 4u
                   : p ? ((TABLE * 4u + places[id]) << 1) | NX565_SLOT
                       : bc != 0u ? (TABLE * 4u + places[id]) | (bc << 28) : TABLE * 4u + places[id];
    if (out && empty_on()) {
        table()[EMPTY_SUMS + id] = 0u;
    }
    entry[1] = out ? 1u : (uint32_t)r->width;
    entry[2] = out ? 1u : (uint32_t)r->height;
    /* the BC bits name the CPU's blocks (textures.h); the GPU learns the format from entry[0] */
    entry[3] = out ? 0u
                   : (r->info & ~(KHDAYS_REPLACEMENT_ON_DEMAND | KHDAYS_REPLACEMENT_BC1 | KHDAYS_REPLACEMENT_BC3)) |
                         (has_smaller(id, r) ? SMALLER : 0u) | (p ? NX565 : 0u); /* the format bit's mirror */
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

/* gpu2d_empty: the words of picture `id`'s summary after its texels -- only for a still RGBA8 picture the 2D
 * can read (hd_empty.h), placed with `fmts[id]` already chosen; 0 for any other (and with gpu2d_empty off). */
static uint32_t summary_words(uint32_t id, const KhdaysTextureReplacement *r)
{
    const uint32_t info = (r->info & ~(KHDAYS_REPLACEMENT_ON_DEMAND | KHDAYS_REPLACEMENT_BC1 | KHDAYS_REPLACEMENT_BC3)) |
                          (has_smaller(id, r) ? SMALLER : 0u); /* write_entry's info word for an RGBA8 one */
    if (!empty_on() || on_demand(r) || khdays_textures_version((int)id) != 0 || fmts[id] == 2 || fmts[id] >= 8) {
        return 0u;
    }
    return khdays_empty_words((uint32_t)r->width, (uint32_t)r->height, info);
}

/* gpu2d_empty: picture `id`'s summary from its texels just filled (`mips` its smaller copies as written, NULL:
 * none) and its word in the summaries' table; 0 there when it has none. */
static void summarize(uint32_t id, const KhdaysTextureReplacement *r, const uint8_t *mips)
{
    const uint32_t n = summary_words(id, r);
    uint32_t at = 0u;
    if (!empty_on()) {
        return;
    }
    if (n != 0u) {
        uint32_t *built = (uint32_t *)malloc((size_t)n * 4u); /* made in cached memory: the block is uncached */
        if (built != NULL) {
            const uint32_t info = (r->info & ~(KHDAYS_REPLACEMENT_ON_DEMAND | KHDAYS_REPLACEMENT_BC1 |
                                               KHDAYS_REPLACEMENT_BC3)) |
                                  (has_smaller(id, r) ? SMALLER : 0u);
            at = TABLE * 4u + places[id] + words_of(id, r);
            khdays_empty_build(built, (const uint32_t *)r->rgba, (const uint32_t *)mips, (uint32_t)r->width,
                               (uint32_t)r->height, info);
            memcpy(table() + at, built, (size_t)n * 4u);
            free(built);
        }
    }
    table()[EMPTY_SUMS + id] = at;
}

/* Picture `id`'s texels and smaller copies at its place (gpu_hd.c's fill). hd_rgb16: a packed picture's
 * stream is halfwords (two RGB565 per word), its smaller copies packed level by level after the base. */
static void fill(uint32_t id, const KhdaysTextureReplacement *r)
{
    uint8_t *out = (uint8_t *)(table() + TABLE * 4u + places[id]);
    const uint32_t w = (uint32_t)r->width, h = (uint32_t)r->height;
    const uint32_t bytes = w * h * 4u;
    const uint32_t smaller = slots_of(id, r) * 4u - bytes; /* the smaller copies' RGBA8 bytes */
    const int p = fmts[id] == 2;
    khdays_overlap_guard(id); /* gpu_overlap: the picture still drawing may read these texels */
    ++hd.changes;
    ++fills[id];
    khdays_textures_read_begin((int)id);
    versions[id] = khdays_textures_version((int)id);
    if (fmts[id] >= 8) {
        /* hd_bc: the .kbc's blocks copied whole (every level's, level by level: words_of's walk).
         * hd_3d_cutout's rounding of a cut-out's smaller copies is RGBA8's (round_alpha below): the
         * blocks' alpha stays as bc_encode encoded it (its mip chain's average) */
        memcpy(out, r->rgba, (size_t)words_of(id, r) * 4u);
        hd.filled += (uint64_t)words_of(id, r) * 4u;
        summarize(id, r, NULL); /* gpu2d_empty: none for BC blocks */
        khdays_textures_read_end((int)id);
        return;
    }
    if (p) {
        pack_level((uint16_t *)out, (const uint32_t *)r->rgba, w, h);
    } else {
        memcpy(out, r->rgba, bytes);
    }
    hd.filled += (uint64_t)words_of(id, r) * 4u;
    const int cut = !p && smaller > 0 && khdays_switch_settings()->hd_3d_cutout &&
                    cut_out(r->rgba, bytes / 4u); /* packed: no alpha to round */
    if (smaller > 0 && (r->info & KHDAYS_REPLACEMENT_SMALLER) && !cut) {
        if (p) {
            pack_mips((uint16_t *)(out + bytes / 2u), (const uint8_t *)r->rgba + bytes, w, h);
        } else {
            memcpy(out + bytes, (const uint8_t *)r->rgba + bytes, smaller); /* made ahead, as it was read */
        }
        summarize(id, r, (const uint8_t *)r->rgba + bytes);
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
            if (p) {
                pack_mips((uint16_t *)(out + bytes / 2u), copies, w, h);
            } else {
                memcpy(out + bytes, copies, smaller);
            }
            summarize(id, r, copies);
            free(copies);
        } else {
            memset(p ? out + bytes / 2u : out + bytes, 0, p ? smaller / 2u : smaller);
            summarize(id, r, NULL); /* the copies all clear: the base's bits cover them */
        }
    } else {
        summarize(id, r, NULL);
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
            /* hd_bc: a .kbc's blocks (KHDAYS_REPLACEMENT_BC1/BC3) are kept as they are, the shaders
             * decoding them (bc_decode.hlsli). hd_rgb16: a picture with no palette and no bitmap that never
             * changes (a movie's frame or a face's texture is written again) is packed when every texel is
             * opaque and all its words stay below bit 28 (NX565_SLOT's format bits); else the RGBA8 stream it
             * has always had. An on-demand one (a 3D texture, uploaded when its polygons draw it) is packed
             * too: only WHEN it is filled changes, not how. A tile sheet packs too: every shader reads it as
             * the entry's first slot plus an offset through nx_texel, as a plain picture. An indexed one's
             * texels are palette numbers and a bitmap is a movie's frame: RGBA8. fmts 3-7 keep why a picture
             * stays RGBA8 for the log's line. */
            fmts[id] = 1;
            if ((r->info & (KHDAYS_REPLACEMENT_BC1 | KHDAYS_REPLACEMENT_BC3)) != 0) {
                fmts[id] = (r->info & KHDAYS_REPLACEMENT_BC1) != 0 ? 8 : 9;
            } else if (!khdays_switch_settings()->hd_rgb16) {
                /* off: no scan of its texels */
            } else if (r->info & KHDAYS_REPLACEMENT_INDEXED) {
                fmts[id] = 4;
            } else if (r->info & KHDAYS_REPLACEMENT_BITMAP) {
                fmts[id] = 5;
            } else if (khdays_textures_version((int)id) != 0) {
                fmts[id] = 6;
            } else if (!opaque(r)) {
                fmts[id] = 3;
            } else if ((uint64_t)TABLE * 4u + hd.end + ((slots_of(id, r) + 1u) >> 1) <= (1u << 27)) {
                fmts[id] = 2;
            } else {
                fmts[id] = 7;
            }
            const uint32_t n = words_of(id, r) + summary_words(id, r); /* gpu2d_empty: its summary after it */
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
    khdays_overlap_guard_all(); /* gpu_overlap: every entry and the white word rewritten */
    ++hd.changes;
    ++hd.layout;
    for (uint32_t id = 0; id < entries; ++id) {
        places[id] = NOWHERE;
        write_entry(id);
    }
    hd.end = first_end();
    table()[TABLE * 4u] = WHITE;
    if (empty_on()) {
        memset(table() + EMPTY_SUMS, 0, TABLE * 4u); /* every id's, past the replacements known too */
    }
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
        khdays_overlap_guard_all(); /* gpu_overlap: the picture still drawing reads the old block */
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
            if (id >= entries || places[id] == NOWHERE || fmts[id] >= 8) {
                continue; /* a BC picture's words are blocks, not the texels to compare */
            }
            const KhdaysTextureReplacement *r = khdays_textures_replacement((int)id);
            if (r == NULL || r->rgba == NULL || r->width * r->height < 64 * 64) {
                continue;
            }
            const uint32_t n = (uint32_t)(r->width * r->height);
            const int fp = fmts[id] == 2;
            const uint32_t *gpu = table() + TABLE * 4u + places[id];
            uint32_t cpu_ink = 0, gpu_ink = 0, differ = 0;
            khdays_textures_read_begin((int)id);
            for (uint32_t i = 0; i < n; ++i) {
                const uint32_t c = r->rgba[i];
                if (fp) { /* hd_rgb16: the copy is packed -- compared in 565 space (the dither included) */
                    const uint32_t g = (gpu[i >> 1] >> ((i & 1u) * 16u)) & 65535u;
                    cpu_ink += (c >> 24) != 0u;
                    gpu_ink += 1u;
                    differ += khdays_hd_nx_565(c, i % (uint32_t)r->width, i / (uint32_t)r->width) != g;
                } else {
                    const uint32_t g = gpu[i];
                    cpu_ink += (c >> 24) != 0u;
                    gpu_ink += (g >> 24) != 0u;
                    differ += c != g;
                }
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
        hd.end = first_end();
        if (empty_on()) {
            memset(table() + EMPTY_SUMS, 0, TABLE * 4u);
        }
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
        fmts = (uint8_t *)realloc(fmts, n * sizeof(uint8_t));
        if (places == NULL || versions == NULL || drawn == NULL || fills == NULL || fmts == NULL) {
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
        fmts[id] = 1;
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
        if (hd.words < TEXEL_WORDS && words > TEXEL_WORDS && want <= TEXEL_WORDS) {
            words = TEXEL_WORDS; /* what is wanted fits: the texture cache kept */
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
        /* by fmts: 1 RGBA8 (hd_rgb16 off), 2 packed, 8 BC1 and 9 BC3 blocks (hd_bc), 3-7 why RGBA8 */
        uint32_t on_card = 0, n[10] = {0}, od = 0, od_packed = 0, od_alpha = 0, od_bc = 0;
        uint32_t od_registered = 0, od_drew = 0, od_held = 0;
        uint64_t w[10] = {0};
        for (uint32_t id = 0; id < entries; ++id) {
            const KhdaysTextureReplacement *r = khdays_textures_replacement((int)id);
            const int wanted = r != NULL && (r->info & KHDAYS_REPLACEMENT_ON_DEMAND) != 0;
            if (wanted) { /* what drew this frame, and what of it is still not on the card (place_wanted) */
                ++od_registered;
                if (drawn[id] == hd.now) {
                    ++od_drew;
                    od_held += places[id] == NOWHERE;
                }
            }
            if (places[id] != NOWHERE) {
                const uint32_t f = fmts[id] != 0u && fmts[id] < 10u ? fmts[id] : 1u;
                ++on_card;
                ++n[f];
                w[f] += r != NULL ? words_of(id, r) : 0u;
                if (wanted) {
                    ++od;
                    od_packed += f == 2u;
                    od_alpha += f == 3u;
                    od_bc += f >= 8u;
                }
            }
        }
        double mb[10];
        for (int f = 0; f < 10; ++f) {
            mb[f] = (double)w[f] * 4.0 / 1048576.0;
        }
        log_present("hd: the GPU's replacement graphics %.1f MB used of %.1f MB, %u pictures on the card "
                    "(hd_rgb16 %s: %u packed RGB565 %.1f MB; hd_bc %s: %u BC1 %.1f MB, %u BC3 %.1f MB; "
                    "kept RGBA8: %u alpha %.1f MB, %u indexed %.1f MB, %u bitmap %.1f MB, %u changing %.1f MB, "
                    "%u past bit 28 %.1f MB, %u unchecked %.1f MB; 3D on-demand %u: %u packed, %u with alpha, "
                    "%u BC of %u registered: %u drew this frame, %u of those not on the card)",
                    (double)hd.end * 4.0 / 1048576.0, (double)hd.words * 4.0 / 1048576.0, on_card,
                    khdays_switch_settings()->hd_rgb16 ? "on" : "off", n[2], mb[2],
                    khdays_switch_settings()->hd_bc ? "on" : "off", n[8], mb[8], n[9], mb[9], n[3], mb[3], n[4],
                    mb[4], n[5], mb[5], n[6], mb[6], n[7], mb[7], n[1], mb[1], od, od_packed, od_alpha, od_bc,
                    od_registered, od_drew, od_held);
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

int khdays_hd_nx_footprint(uint32_t id, uint32_t *bytes, uint32_t *width, uint32_t *height)
{
    const KhdaysTextureReplacement *r;
    if (hd.state <= 0 || id >= hd.known || places[id] == NOWHERE ||
        (r = khdays_textures_replacement((int)id)) == NULL) {
        return 0;
    }
    *bytes = words_of(id, r) * 4u;
    *width = (uint32_t)r->width;
    *height = (uint32_t)r->height;
    return fmts[id];
}

DkBufExtents khdays_hd_nx_flat(void)
{
    static DkMemBlock flat;
    static int tried;
    const DkBufExtents none = {0, 0};
    if (!tried) {
        tried = 1;
        flat = khdays_present_device() != NULL
                   ? khdays_nx_make_block(khdays_present_device(), (TABLE * 4u + 1u) * 4u,
                                          DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached)
                   : NULL;
        if (flat != NULL) {
            uint32_t *words = (uint32_t *)dkMemBlockGetCpuAddr(flat);
            for (uint32_t id = 0; id < TABLE; ++id) { /* a picture not on the GPU's entry (write_entry's) */
                words[id * 4u] = TABLE * 4u;
                words[id * 4u + 1u] = 1u;
                words[id * 4u + 2u] = 1u;
                words[id * 4u + 3u] = 0u;
            }
            words[TABLE * 4u] = WHITE;
        }
    }
    if (flat == NULL) {
        return none;
    }
    return (DkBufExtents){dkMemBlockGetGpuAddr(flat), (TABLE * 4u + 1u) * 4u};
}

uint32_t khdays_hd_nx_layout(void)
{
    return hd.layout;
}

uint32_t khdays_hd_nx_fills(uint32_t id)
{
    return hd.state > 0 && id < hd.known ? fills[id] : 0u;
}
