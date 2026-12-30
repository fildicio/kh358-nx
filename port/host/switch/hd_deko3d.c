/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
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
#include "hd_image_plan.h"
#include "hd_pool.h"
#include "wait_watch.h"
#include "hd_deko3d.h"
#include "hd_empty.h"
#include "hd_half.h"
#include "hd_pack.h"
#include "reload_ahead.h"
#include "overlap_switch.h"

#include <switch.h>

#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "../../gfx/elements.h"
#include "../../gfx/mips.h"
#include "switch_sys.h"
#include "../../runtime/mods/textures.h"
#include "../../runtime/mods/kept_bytes.h"

DkDevice khdays_present_device(void);                                            /* present_deko3d.cpp's */
DkMemBlock khdays_nx_make_block(DkDevice device, uint32_t size, uint32_t flags); /* raster3d_deko3d.c's */
void khdays_nx_free_block(DkMemBlock block);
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
    uint64_t filled;  /* bytes written into the block, all told */
    int full_said, table_said;
} hd;

static uint32_t *places, *versions, *drawn, *fills, room;
/* hd_pool_lru: per placed picture its words (texels + summary; 0: not placed), the holes evicted pictures left,
 * and which pictures were evicted (not refilled until drawn again) */
static uint32_t *spans;
static uint8_t *evicted;
/* hd_pool_lru: a picture some frame's 3D polygons used (the only stamps every frame refreshes reliably): the
 * only ones eviction may take. The 2D reads pictures through paths that do not stamp `drawn` (20 Dec: the
 * command menu's frame was evicted and never came back), so 2D pictures are never evicted. */
static uint8_t *is3d;
static uint32_t *idle_since; /* release_idle: the frame the UI had no more use for it (0: it has) */
static KhdaysHdHoles holes;
static int lru_on(void)
{
    /* hd_pool_ahead too: were the room it makes not enough, only as many go as the frame's pictures need */
    return khdays_switch_settings()->hd_pool_lru != 0 || khdays_switch_settings()->hd_pool_ahead != 0;
}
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
static int opaque(uint32_t id, const KhdaysTextureReplacement *r)
{
    int all = 1;
    khdays_textures_read_begin((int)id); /* hd_tex_ram_mb: the texels read again if freed, and kept while scanned */
    if (r->rgba == NULL) {
        all = 0; /* lost: fill writes it clear */
    } else {
        const uint8_t *rgba = (const uint8_t *)r->rgba;
        for (uint32_t k = (uint32_t)(r->width * r->height); k > 0; --k) {
            if (rgba[k * 4u - 1u] != 255u) {
                all = 0;
                break;
            }
        }
    }
    khdays_textures_read_end((int)id);
    return all;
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

/* hd_half.h: per picture, chosen at its placement: only its smaller copies are on the card */
static uint8_t *halved;
static int half_wanted(uint32_t id, const KhdaysTextureReplacement *r)
{
    const KhdaysSwitchSettings *s = khdays_switch_settings();
    int most = s->hd_scale > s->hd_scale_docked ? s->hd_scale : s->hd_scale_docked;
    most = s->hd_2d_scale > most ? s->hd_2d_scale : most;
    return khdays_hd_half_can(r->info, KHDAYS_REPLACEMENT_TILES, KHDAYS_REPLACEMENT_INDEXED | KHDAYS_REPLACEMENT_BITMAP,
                              has_smaller(id, r), (uint32_t)r->width, (uint32_t)r->height, most);
}

static uint32_t slots_of(uint32_t id, const KhdaysTextureReplacement *r)
{
    if (halved[id]) {
        return khdays_mips_words((uint32_t)r->width, (uint32_t)r->height);
    }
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
    entry[1] = out ? 1u : (uint32_t)r->width >> halved[id];
    entry[2] = out ? 1u : (uint32_t)r->height >> halved[id];
    /* the BC bits name the CPU's blocks (textures.h); the GPU learns the format from entry[0] */
    entry[3] = out ? 0u
                   : (r->info & ~(KHDAYS_REPLACEMENT_ON_DEMAND | KHDAYS_REPLACEMENT_BC1 | KHDAYS_REPLACEMENT_BC3)) |
                         (has_smaller(id, r) ? SMALLER : 0u) | (p ? NX565 : 0u); /* the format bit's mirror */
    if (!out && halved[id]) {
        entry[3] = khdays_hd_half_info(entry[3]);
    }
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
    return khdays_empty_words((uint32_t)r->width >> halved[id], (uint32_t)r->height >> halved[id],
                              halved[id] ? khdays_hd_half_info(info) : info);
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
            if (halved[id] && mips != NULL) { /* its first smaller copy is its full size on the card */
                const uint32_t w = (uint32_t)r->width / 2u, h = (uint32_t)r->height / 2u;
                khdays_empty_build(built, (const uint32_t *)mips, (const uint32_t *)mips + (size_t)w * h, w, h,
                                   khdays_hd_half_info(info));
            } else if (halved[id]) {
                memset(built, 0, (size_t)n * 4u); /* no memory for its copies: filled clear */
            } else {
                khdays_empty_build(built, (const uint32_t *)r->rgba, (const uint32_t *)mips, (uint32_t)r->width,
                                   (uint32_t)r->height, info);
            }
            memcpy(table() + at, built, (size_t)n * 4u);
            free(built);
        }
    }
    table()[EMPTY_SUMS + id] = at;
}

/* REFILLS (13 Dec, the architect's): which pictures are refilled how often -- each refill of a picture the 2D
 * shows makes that engine's next compose a whole one when partial cannot bound it (the INFORMATION banner and the
 * mission panel the suspects). Counted per picture; every 300 syncs the `picture refills` line names the six
 * refilled most, with their sizes. Counted only. */
static uint32_t rf_count[TABLE];
static uint32_t rf_same[TABLE];  /* REFILLS2: of those, the refills whose texels equal the refill before's */
static uint64_t rf_hash[TABLE];  /* the texels' hash at the last refill (0: none yet) */
static uint32_t rf_syncs, rf_total, rf_total_same;
/* a 64-bit hash of the texels (64 bits a step): equal texels, equal hash */
static uint64_t rf_hash_of(const uint32_t *texels, size_t bytes)
{
    uint64_t h = 0x9e3779b97f4a7c15ull ^ (uint64_t)bytes;
    const size_t n = bytes / 8u;
    for (size_t i = 0; i < n; ++i) {
        uint64_t v;
        memcpy(&v, (const uint8_t *)texels + i * 8u, 8);
        h = (h ^ v) * 0x100000001b3ull;
        h ^= h >> 29;
    }
    for (size_t i = n * 8u; i < bytes; ++i) {
        h = (h ^ ((const uint8_t *)texels)[i]) * 0x100000001b3ull;
    }
    return h | 1ull;
}
static void refills_log(void)
{
    char line[600];
    int at = 0;
    uint32_t used[6] = {0};
    int n_used = 0;
    at += snprintf(line + at, sizeof line - (size_t)at, "picture refills: %u in 300 frames, %u identical to the one before (needless); most:", rf_total, rf_total_same);
    for (int k = 0; k < 6; ++k) {
        uint32_t best = 0, best_n = 0;
        for (uint32_t id = 0; id < TABLE; ++id) {
            int taken = 0;
            for (int j = 0; j < n_used; ++j) {
                taken |= used[j] == id;
            }
            if (!taken && rf_count[id] > best_n) {
                best_n = rf_count[id];
                best = id;
            }
        }
        if (best_n == 0) {
            break;
        }
        used[n_used++] = best;
        const char *name = khdays_textures_name((int)best);
        const KhdaysTextureReplacement *r = khdays_textures_replacement((int)best);
        at += snprintf(line + at, sizeof line - (size_t)at, " %u x%u (same %u) %dx%d %.60s;", best, best_n, rf_same[best],
                       r != NULL ? r->width : 0, r != NULL ? r->height : 0, name != NULL ? name : "?");
        if (at >= (int)sizeof line - 100) {
            break;
        }
    }
    for (int from = 0; from < at; from += 200) {
        log_present("%s%.200s", from == 0 ? "" : "picture refills+: ", line + from);
    }
    memset(rf_count, 0, sizeof(rf_count));
    memset(rf_same, 0, sizeof(rf_same));
    rf_total = rf_total_same = 0;
}

/* hd_hw_tex: each picture's rows written since its image was copied (hd_image_plan.h) */
static HdImageRows image_rows[TABLE];

/* Picture `id`'s texels and smaller copies at its place (gpu_hd.c's fill). hd_rgb16: a packed picture's
 * stream is halfwords (two RGB565 per word), its smaller copies packed level by level after the base. */
static void fill(uint32_t id, const KhdaysTextureReplacement *r);

/* A changing picture written again at the place it holds: only the rows the game's thread wrote since its last
 * upload (a blink moves some of a 1024x1024 face's: whole, it was 4 MB hashed and copied, twice a blink), and
 * nothing at all, nor a wait for the picture still drawing, when its texels are the ones on the card. */
static void refill(uint32_t id, const KhdaysTextureReplacement *r)
{
    const uint32_t w = (uint32_t)r->width, h = (uint32_t)r->height;
    int from = 0, to = 0, same = 0;
    if (fmts[id] == 2 || fmts[id] >= 8 || halved[id] || slots_of(id, r) != w * h || summary_words(id, r) != 0u) {
        fill(id, r); /* packed, blocks, or with copies or a summary made from the whole: whole */
        return;
    }
    khdays_textures_read_begin((int)id);
    if (r->rgba == NULL) {
        khdays_textures_read_end((int)id);
        fill(id, r);
        return;
    }
    versions[id] = khdays_textures_version((int)id);
    khdays_textures_take_rows((int)id, &from, &to);
    from = from < 0 ? 0 : from;
    to = to > (int)h ? (int)h : to;
    if (from >= to) {
        same = 1;
    } else if (from == 0 && to == (int)h) {
        const uint64_t sum = rf_hash_of(r->rgba, (size_t)w * h * 4u);
        same = rf_hash[id] == sum;
        rf_hash[id] = sum;
    } else {
        rf_hash[id] = 0u; /* the card's texels no longer the hashed ones */
    }
    ++rf_total;
    ++rf_count[id];
    if (same) {
        ++rf_same[id];
        ++rf_total_same;
    } else {
        const size_t at = (size_t)from * w, n = (size_t)(to - from) * w;
        khdays_overlap_guard(id); /* gpu_overlap: the picture still drawing may read these texels */
        memcpy(table() + TABLE * 4u + places[id] + at, r->rgba + at, n * 4u);
        hd.filled += (uint64_t)n * 4u;
        ++hd.changes;
        ++fills[id];
        hd_image_rows_add(&image_rows[id], (uint32_t)from, (uint32_t)to);
    }
    khdays_textures_read_end((int)id);
}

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
    hd_image_rows_add(&image_rows[id], 0u, UINT32_MAX); /* past any height: whole */
    ++rf_count[id]; /* REFILLS: counted only */
    ++rf_total;
    khdays_textures_read_begin((int)id);
    versions[id] = khdays_textures_version((int)id);
    if (versions[id] != 0u) {
        int from, to;
        khdays_textures_take_rows((int)id, &from, &to); /* written whole here */
    }
    if (r->rgba == NULL) { /* hd_tex_ram_mb: freed and its file gone since (lost): drawn clear, never garbage */
        memset(out, 0, (size_t)words_of(id, r) * 4u);
        if (empty_on()) {
            table()[EMPTY_SUMS + id] = 0u;
        }
        khdays_textures_read_end((int)id);
        return;
    }
    {
        /* only a changing picture's (refill compares it): a still one, a room's, was hashed whole for a count */
        const uint64_t h = versions[id] == 0u ? 0u : rf_hash_of(r->rgba, fmts[id] >= 8 ? (size_t)words_of(id, r) * 4u : (size_t)bytes);
        if (h != 0u && rf_hash[id] == h) {
            ++rf_same[id];
            ++rf_total_same;
        }
        rf_hash[id] = h;
    }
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
    if (halved[id]) {
        uint8_t *copies = (uint8_t *)malloc((size_t)khdays_mips_words(w, h) * 4u);
        if (copies == NULL) {
            memset(out, 0, (size_t)words_of(id, r) * 4u);
        } else {
            khdays_mips_make((const uint8_t *)r->rgba, w, h, copies);
            if (p) {
                pack_mips((uint16_t *)out, copies, w, h);
            } else {
                memcpy(out, copies, (size_t)khdays_mips_words(w, h) * 4u);
            }
        }
        hd.filled += (uint64_t)words_of(id, r) * 4u;
        summarize(id, r, copies);
        free(copies);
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
    return r != NULL && (r->rgba != NULL || khdays_textures_evicted((int)id)) && r->width > 0 && r->height > 0 &&
           (!on_demand(r) || drawn[id] == hd.now) &&
           (!evicted[id] || drawn[id] == hd.now) && /* hd_pool_lru: an evicted one only when drawn again */
           (drawn[id] == hd.now || !khdays_textures_idle((int)id)); /* the UI has no use for it (release_idle) */
}

/* Places and fills the pictures wanted and missing. Returns the words that had no room (0: all placed). */
static int place_only_drawn; /* hd_pool_smart: the pass that places what this frame draws, before the rest */

/* How many pictures this frame draws are wanted and have no room (hd_pool_smart's measure). */
static unsigned drawn_unplaced(uint32_t entries)
{
    unsigned n = 0;
    for (uint32_t id = 0; id < entries; ++id) {
        n += drawn[id] == hd.now && missing(id, entries);
    }
    return n;
}

/* A small compressed picture (an effect's) looked at again on the card a second after it was placed, one a frame: its
 * blocks there against the file's (the Twilight Town portal's smog_d drew another thing's first 224 bytes, 22 Dec), and
 * its image copied once more. Reading the uncached block costs, so only up to RECHECK_WORDS. */
enum { RECHECK_WORDS = 6144, RECHECK_AFTER = 30 };
static uint32_t recheck_at[TABLE];
static unsigned mended, card_mended;
static void recheck(uint32_t entries)
{
    static uint32_t copy[RECHECK_WORDS];
    for (uint32_t id = 0; id < entries; ++id) {
        if (recheck_at[id] == 0u || hd.now < recheck_at[id]) {
            continue;
        }
        recheck_at[id] = 0u;
        const KhdaysTextureReplacement *r = khdays_textures_replacement((int)id);
        if (places[id] == NOWHERE || fmts[id] < 8 || r == NULL || khdays_textures_evicted((int)id)) {
            continue;
        }
        const uint32_t n = words_of(id, r);
        const int late = khdays_textures_mend((int)id); /* written over after its upload: the card's may be whole */
        uint32_t bad = n;
        memcpy(copy, table() + TABLE * 4u + places[id], (size_t)n * 4u);
        khdays_textures_read_begin((int)id);
        for (uint32_t k = 0; r->rgba != NULL && k < n; ++k) {
            if (copy[k] != r->rgba[k]) {
                bad = k;
                break;
            }
        }
        khdays_textures_read_end((int)id);
        mended += late != 0;
        if (bad < n) {
            ++card_mended;
            log_present("hd: MENDED on the card: %s, word %u of %u at %u: %08x %08x %08x %08x", khdays_textures_name((int)id),
                        bad, n, places[id], copy[bad], bad + 1u < n ? copy[bad + 1u] : 0u,
                        bad + 2u < n ? copy[bad + 2u] : 0u, bad + 3u < n ? copy[bad + 3u] : 0u);
            fill(id, r);
        } else {
            ++fills[id]; /* the same texels: its image is copied from them once more */
            hd_image_rows_add(&image_rows[id], 0u, UINT32_MAX);
            ++hd.changes;
        }
        return;
    }
}

/* hd_reload_ahead (reload_ahead.h) */
static struct {
    uint64_t ticks, frame_ticks, most_ticks; /* the render thread's in khdays_textures_reload: all, this frame, the longest */
    uint64_t frame;
    unsigned reads, asked;
} ahead;
static uint64_t ahead_wanted(void *ctx, uint32_t id, int *freed)
{
    const uint32_t entries = *(const uint32_t *)ctx;
    const KhdaysTextureReplacement *r;
    if (!is3d[id] || drawn[id] != hd.now || !missing(id, entries)) {
        return 0u;
    }
    r = khdays_textures_replacement((int)id);
    *freed = khdays_textures_evicted((int)id);
    return khdays_replacement_bytes(r->width, r->height, r->info);
}
static int ahead_ask(void *ctx, uint32_t id)
{
    (void)ctx;
    return khdays_textures_reload_ask((int)id);
}
static void reload_now(uint32_t id, uint32_t entries, unsigned nth)
{
    const uint64_t from = armGetSystemTick();
    if (nth % 4u == 0u && khdays_switch_settings()->hd_reload_ahead) {
        ahead.asked += khdays_reload_ahead(id, entries, ahead_wanted, ahead_ask, &entries);
    }
    khdays_textures_reload((int)id);
    if (ahead.frame != hd.now) {
        ahead.frame = hd.now;
        ahead.frame_ticks = 0u;
    }
    ahead.frame_ticks += armGetSystemTick() - from;
    ahead.ticks += armGetSystemTick() - from;
    ahead.most_ticks = ahead.frame_ticks > ahead.most_ticks ? ahead.frame_ticks : ahead.most_ticks;
    ++ahead.reads;
}

/* A frame's first copies, said when they held the window (30 Dec: 20-30 ms of its own in a few frames, whose not known) */
static struct {
    uint64_t ticks, worst, words;
    unsigned pictures;
    uint32_t id;
} first_copies;
static void first_copies_said(void)
{
    static unsigned lines;
    const double ms = (double)armTicksToNs(first_copies.ticks) / 1e6;
    if (ms >= 10.0 && lines < 40u) {
        ++lines;
        log_present("hd: first copies %.1f ms: %u pictures, %.1f MB; the longest %.1f ms: %s", ms, first_copies.pictures,
                    (double)first_copies.words * 4.0 / 1048576.0, (double)armTicksToNs(first_copies.worst) / 1e6,
                    khdays_textures_name((int)first_copies.id));
    }
    memset(&first_copies, 0, sizeof(first_copies));
}
static uint64_t place_wanted(uint32_t entries)
{
    uint64_t left = 0;
    unsigned nth = 0u;
    for (uint32_t id = 0; id < entries; ++id) {
        if (place_only_drawn && drawn[id] != hd.now) {
            continue;
        }
        if (missing(id, entries)) {
            const KhdaysTextureReplacement *r = khdays_textures_replacement((int)id);
            if (is3d[id] && drawn[id] == hd.now && khdays_textures_evicted((int)id)) {
                /* a model or room on screen: read again now (a few ms each). Left to the worker it was drawn plain
                 * white meanwhile, up to 57 frames (25 Dec: Roxas and a Heartless), a model having no other texture */
                reload_now(id, entries, nth++);
            }
            if (khdays_textures_try_resident((int)id) != 1) {
                continue; /* hd_tex_ram_mb: freed and asked of the reload worker (core 2), or lost: not placed, asked
                           * again next frame, placed once it is read */
            }
            /* hd_bc: a .kbc's blocks (KHDAYS_REPLACEMENT_BC1/BC3) are kept as they are, the shaders
             * decoding them (bc_decode.hlsli). hd_rgb16: a picture with no palette and no bitmap that never
             * changes (a movie's frame or a face's texture is written again) is packed when every texel is
             * opaque and all its words stay below bit 28 (NX565_SLOT's format bits); else the RGBA8 stream it
             * has always had. An on-demand one (a 3D texture, uploaded when its polygons draw it) is never
             * packed (hd_pack.h). A tile sheet packs too: every shader reads it as
             * the entry's first slot plus an offset through nx_texel, as a plain picture. An indexed one's
             * texels are palette numbers and a bitmap is a movie's frame: RGBA8. fmts 3-7 keep why a picture
             * stays RGBA8 for the log's line. */
            fmts[id] = 1;
            halved[id] = (uint8_t)half_wanted(id, r);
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
            } else if (!khdays_hd_may_pack(r->info)) {
                /* a 3D model's: RGBA8 (hd_pack.h: packed, it was invisible), and so an image of its own */
            } else if (!opaque(id, r)) {
                fmts[id] = 3;
            } else if ((uint64_t)TABLE * 4u + hd.end + ((slots_of(id, r) + 1u) >> 1) <= (1u << 27)) {
                fmts[id] = 2;
            } else {
                fmts[id] = 7;
            }
            const uint32_t n = words_of(id, r) + summary_words(id, r); /* gpu2d_empty: its summary after it */
            unsigned hole_at = 0u;
            if (holes.n != 0u && khdays_hd_holes_take(&holes, n, &hole_at)) {
                places[id] = hole_at; /* the room an evicted or idle picture left */
            } else if ((uint64_t)hd.end + n > hd.words) {
                left += n;
                continue;
            } else {
                places[id] = hd.end;
                hd.end += n;
            }
            spans[id] = n;
            evicted[id] = 0;
            ++hd.layout;
            if (fmts[id] >= 8 && khdays_textures_mend((int)id)) {
                ++mended; /* something wrote over its blocks since they were read: the file's again (textures.c says whose) */
            }
            recheck_at[id] = fmts[id] >= 8 && n <= RECHECK_WORDS ? hd.now + RECHECK_AFTER : 0u;
            {
                const uint64_t from = armGetSystemTick();
                fill(id, r);
                const uint64_t took = armGetSystemTick() - from;
                first_copies.ticks += took;
                first_copies.words += n;
                ++first_copies.pictures;
                if (took >= first_copies.worst) {
                    first_copies.worst = took;
                    first_copies.id = id;
                }
            }
            write_entry(id);
            if (is3d[id]) {
                khdays_textures_gpu_has((int)id); /* hd_tex_ram_mb: the card has it; the CPU copy may be freed */
            }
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
        if (places[id] != NOWHERE) {
            khdays_textures_gpu_lost((int)id);
        }
        places[id] = NOWHERE;
        spans[id] = 0u;
        evicted[id] = 0;
        write_entry(id);
    }
    khdays_hd_holes_reset(&holes);
    hd.end = first_end();
    table()[TABLE * 4u] = WHITE;
    if (empty_on()) {
        memset(table() + EMPTY_SUMS, 0, TABLE * 4u); /* every id's, past the replacements known too */
    }
}

/* Picture `id` of the 3D off the card, placed anew when it is drawn again. */
static void off_card(uint32_t id)
{
    const uint32_t at = places[id], len = spans[id];
    places[id] = NOWHERE;
    write_entry(id); /* the entry first (the overlap guard waits for a draw still reading it) */
    spans[id] = 0u;
    evicted[id] = 1;
    khdays_hd_holes_release(&holes, at, len, &hd.end);
    khdays_textures_gpu_lost((int)id);
}

/* hd_pool_ahead (hd_pool.h) */
static int texels_freed(unsigned id)
{
    return khdays_textures_evicted((int)id);
}
static void make_room_ahead(uint32_t entries, uint32_t most)
{
    static uint64_t words;
    static uint32_t n_all, n_freed, since;
    unsigned out[KHDAYS_HD_AHEAD_MOST];
    if (hd.now % KHDAYS_HD_AHEAD_EVERY == 0u && hd.words >= most && khdays_hd_ahead_wanted(&holes, hd.end, hd.words)) {
        /* only the 3D's: a 2D tile sheet is read through the game's tile words, so nobody knows when it was last drawn */
        const unsigned most_n = khdays_hd_ahead_pick(drawn, spans, is3d, texels_freed, entries, hd.now, out);
        unsigned n = 0;
        for (; n < most_n && khdays_hd_ahead_wanted(&holes, hd.end, hd.words); ++n) {
            const unsigned i = n;
            words += spans[out[i]];
            n_freed += texels_freed(out[i]) != 0;
            off_card(out[i]);
        }
        if (n != 0u) {
            n_all += n;
            ++hd.changes;
            ++hd.layout;
        }
    }
    if (++since >= 300u) {
        since = 0u;
        if (n_all != 0u) {
            log_present("hd: hd_pool_ahead: %u pictures not drawn for 20 s off the card (%.1f MB; %u would be read again); "
                        "%.1f MB used, %u holes",
                        n_all, (double)words * 4.0 / 1048576.0, n_freed, (double)hd.end * 4.0 / 1048576.0, holes.n);
        }
        words = 0u;
        n_all = n_freed = 0u;
    }
}

/* hd_pool_lru: evicts the least recently drawn pictures (never one drawn this or the last frame) until `need`
 * words are free in total. Returns how many; adds to the sync's totals. */
static unsigned evict_lru(uint32_t entries, uint64_t need, uint64_t *words_out, unsigned *oldest_out)
{
    unsigned long long freed = 0u;
    unsigned oldest = 0u, n;
    unsigned *ids = (unsigned *)malloc((entries ? entries : 1u) * sizeof(unsigned));
    if (ids == NULL) {
        return 0u;
    }
    {
        /* only the 3D's pictures are candidates: a span of 0 is skipped by the pick */
        uint32_t *cand = (uint32_t *)malloc((entries ? entries : 1u) * sizeof(uint32_t));
        if (cand == NULL) {
            free(ids);
            return 0u;
        }
        for (uint32_t id = 0; id < entries; ++id) {
            cand[id] = is3d[id] ? spans[id] : 0u;
        }
        n = khdays_hd_lru_pick(drawn, cand, entries, hd.now, need, ids, entries, &freed, &oldest);
        free(cand);
    }
    for (unsigned i = 0; i < n; ++i) {
        off_card(ids[i]);
    }
    if (n != 0u) {
        ++hd.changes;
        ++hd.layout;
        *words_out += freed;
        if (oldest > *oldest_out) {
            *oldest_out = oldest;
        }
    }
    free(ids);
    return n;
}

/* The room of the UI's pictures no part has a use for (elements.c: an image given back, an older copy of one that
 * changed) is free again after IDLE_SYNCS frames; written again, such a picture is placed anew. 1221zc: they only
 * ever grew, 71 MB after 7 minutes. */
static void release_idle(uint32_t entries)
{
    enum { IDLE_SYNCS = 300, EVERY = 120, LET_GO_SYNCS = 1200 };
    static uint32_t lines, count;
    uint64_t words = 0u;
    uint32_t n = 0u;
    for (uint32_t id = 0; id < entries; ++id) {
        if (!khdays_textures_idle((int)id)) {
            idle_since[id] = 0u;
        } else if (idle_since[id] == 0u) {
            idle_since[id] = hd.now;
        } else if (hd.now % EVERY == 0u && places[id] != NOWHERE && hd.now - idle_since[id] > IDLE_SYNCS &&
                   hd.now - drawn[id] > IDLE_SYNCS && !is3d[id]) {
            const uint32_t at = places[id], len = spans[id];
            places[id] = NOWHERE;
            write_entry(id); /* the entry first (the overlap guard waits for a draw still reading it) */
            spans[id] = 0u;
            khdays_hd_holes_release(&holes, at, len, &hd.end);
            words += len;
            ++n;
        } else if (hd.now % EVERY == 60u && places[id] == NOWHERE && hd.now - idle_since[id] > LET_GO_SYNCS &&
                   hd.now - drawn[id] > LET_GO_SYNCS && !is3d[id]) {
            khdays_textures_let_go((int)id); /* 40 s: no frame made or being drawn names it, its texels may go too */
        }
    }
    if (n != 0u) {
        ++hd.changes;
        ++hd.layout;
        ++count;
        if (lines < 40u) {
            ++lines;
            log_present("hd: %u pictures the UI is done with off the card (%.1f MB, #%u); %.1f MB used, %u holes", n,
                        (double)words * 4.0 / 1048576.0, count, (double)hd.end * 4.0 / 1048576.0, holes.n);
        }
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
        khdays_nx_free_block(hd.block);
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
            if (id >= entries || places[id] == NOWHERE || fmts[id] >= 8 || halved[id]) {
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
            if (r->rgba == NULL) {
                khdays_textures_read_end((int)id);
                continue;
            }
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
    if (++rf_syncs >= 300u) { /* REFILLS: the line each 300 syncs */
        rf_syncs = 0u;
        refills_log();
    }
    static uint32_t said;
    const int count = khdays_textures_replacements();
    const uint32_t entries = count < 0 ? 0u : (uint32_t)count < TABLE ? (uint32_t)count : TABLE;
    uint64_t left;
    if (hd.state < 0) {
        return 0;
    }
    khdays_textures_set_load_late(khdays_switch_settings()->hd_load_late);
    khdays_textures_set_cpu_cap_mb((unsigned)khdays_switch_settings()->hd_tex_ram_mb); /* only moves when changed */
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
        spans = (uint32_t *)realloc(spans, n * sizeof(uint32_t));
        evicted = (uint8_t *)realloc(evicted, n * sizeof(uint8_t));
        is3d = (uint8_t *)realloc(is3d, n * sizeof(uint8_t));
        halved = (uint8_t *)realloc(halved, n * sizeof(uint8_t));
        idle_since = (uint32_t *)realloc(idle_since, n * sizeof(uint32_t));
        if (places == NULL || versions == NULL || drawn == NULL || fills == NULL || fmts == NULL || spans == NULL ||
            evicted == NULL || is3d == NULL || halved == NULL || idle_since == NULL) {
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
        spans[id] = 0u;
        evicted[id] = 0;
        is3d[id] = 0;
        halved[id] = 0;
        idle_since[id] = 0u;
        write_entry(id);
    }
    hd.known = entries;

    /* what this frame draws: its polygons' 3D pictures, its elements' images */
    ++hd.now;
    khdays_textures_set_frame(hd.now); /* hd_tex_ram_mb: the reload worker's waits are counted in these */
    for (int32_t i = 0; i < p->list3d.npolys; ++i) {
        const int32_t r = p->list3d.polys[i].replacement;
        if (r >= 0 && (uint32_t)r < entries) {
            drawn[r] = hd.now;
            is3d[r] = 1;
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

    release_idle(entries);
    /* HDPOOL: hd_pool_mb holds the block's growth (run66: 512 MB, then the process out of memory) */
    uint32_t most = MOST_WORDS;
    if (khdays_switch_settings()->hd_pool_mb > 0) {
        const uint64_t cap = (uint64_t)khdays_switch_settings()->hd_pool_mb << 18; /* MB -> 4-byte words */
        most = cap < most ? (uint32_t)cap : most;
    }
    if (khdays_switch_settings()->hd_pool_ahead) {
        make_room_ahead(entries, most);
    }
    left = place_wanted(entries);
    while (left > 0 && hd.words < most) {
        /* a larger block, everything placed anew */
        uint64_t want = (uint64_t)hd.end + left;
        uint32_t words = hd.words;
        while (words < most && words < want + want / 4u) {
            words = words * 2u > most ? most : words * 2u;
        }
        if (words <= hd.words) {
            break; /* held at hd_pool_mb: emptied and refilled below */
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
    int lru_done = 0;
    if (left > 0 && lru_on()) {
        /* hd_pool_lru: the drawn pictures first; for those with no room the least recently drawn are evicted, a
         * few at a time, not the whole block. Fragmentation can leave a picture without a hole big enough: after
         * LRU_ROUNDS the old emptying is the last resort. */
        enum { LRU_ROUNDS = 8 };
        static unsigned lru_events, lru_lines, lru_fallbacks;
        uint64_t freed = 0, need;
        unsigned oldest = 0, evictions = 0;
        place_only_drawn = 1;
        need = place_wanted(entries);
        place_only_drawn = 0;
        for (int round = 0; need > 0 && round < LRU_ROUNDS; ++round) {
            const unsigned n = evict_lru(entries, need, &freed, &oldest);
            if (n == 0u) {
                break;
            }
            evictions += n;
            place_only_drawn = 1;
            need = place_wanted(entries);
            place_only_drawn = 0;
        }
        if (evictions != 0u) {
            ++lru_events;
            if (lru_lines < 24u && (lru_events <= 8u || lru_events % 50u == 0u)) {
                ++lru_lines;
                log_present("hd: evicted %u pictures (%.1f MB), oldest drawn %u frames ago", evictions,
                            (double)freed * 4.0 / 1048576.0, oldest);
            }
        }
        if (need == 0) {
            place_wanted(entries); /* what is kept: only into the room that is left, nothing evicted for it */
            left = 0;
            lru_done = 1;
        } else {
            ++lru_fallbacks;
            if (lru_fallbacks <= 8u || lru_fallbacks % 50u == 0u) {
                log_present("hd: eviction could not make room (%u drawn pictures short, #%u): emptying the pool",
                            drawn_unplaced(entries), lru_fallbacks);
            }
        }
    }
    if (left > 0 && !lru_done) {
        static KhdaysHdPool smart_state;
        static unsigned pool_syncs, pool_empties, pool_skips, pool_lines;
        const int smart = khdays_switch_settings()->hd_pool_smart != 0;
        const unsigned left_drawn = drawn_unplaced(entries);
        ++pool_syncs;
        if (smart && !khdays_hd_pool_empty_now(&smart_state, pool_syncs, 1u, left_drawn)) {
            ++pool_skips; /* nothing this frame draws lacks room: no refill of the whole block */
            left = 0;
        } else {
        /* emptied: only what is kept and what this frame draws */
        forget_all(entries);
        if (smart) {
            place_only_drawn = 1; /* what this frame draws first: it always has room unless it alone is too big */
            place_wanted(entries);
            place_only_drawn = 0;
            khdays_hd_pool_emptied(&smart_state, pool_syncs, drawn_unplaced(entries));
        }
        left = place_wanted(entries);
        ++pool_empties;
        if (pool_lines < 24u && (pool_empties <= 8u || pool_empties % 100u == 0u)) {
            ++pool_lines; /* POOLDIAG: said for the first 8 emptyings, then each 100th, 24 lines at most */
            log_present("hd: pool emptied (#%u, %u skipped so far, hd_pool_smart %s): %u drawn pictures had no room "
                        "before, %u after; %.1f of %.1f MB used after the refill",
                        pool_empties, pool_skips, smart ? "on" : "off", left_drawn, drawn_unplaced(entries),
                        (double)hd.end * 4.0 / 1048576.0, (double)hd.words * 4.0 / 1048576.0);
        }
        if (!hd.full_said) {
            hd.full_said = 1;
            log_present("hd: the GPU's replacement graphics are full (%u MB): emptied, refilled as drawn%s",
                        (unsigned)((uint64_t)hd.words * 4u >> 20),
                        left > 0 ? "; a picture with no room drawn untextured" : "");
        }
        }
    }

    khdays_ww_step("HD places and first copies");
    first_copies_said();
    /* the pictures the game's thread changed (a movie's frame), again in place */
    for (uint32_t id = 0; id < entries; ++id) {
        if (places[id] != NOWHERE) {
            const uint32_t version = khdays_textures_version((int)id);
            if (version != 0 && version != versions[id]) {
                refill(id, khdays_textures_replacement((int)id));
            }
        }
    }
    recheck(entries);
    check_elements(p, entries);
    if (said % 300u == 299u && mended + card_mended != 0u) {
        log_present("hd: pictures mended so far: %u in memory, %u on the card", mended, card_mended);
    }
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
    return hd.filled; /* a running total: each log line keeps its own last one (two readers took it from each other) */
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

int khdays_hd_nx_texel(uint32_t id, uint32_t x, uint32_t y, uint32_t *rgba)
{
    const uint32_t *words, *entry;
    uint32_t slot, half;
    if (hd.state <= 0 || id >= hd.known || places[id] == NOWHERE || fmts[id] >= 8) {
        return 0;
    }
    words = table();
    entry = words + id * 4u;
    if (x >= entry[1] || y >= entry[2]) {
        return 0;
    }
    slot = entry[0] + y * entry[1] + x;
    if (slot >> 28 == 0u) {
        *rgba = words[slot];
        return 1;
    }
    half = words[(slot & 0xfffffffu) >> 1] >> ((slot & 1u) << 4) & 0xffffu;
    *rgba = ((half >> 11 & 31u) << 3 | (half >> 11 & 31u) >> 2) |
            ((half >> 5 & 63u) << 2 | (half >> 5 & 63u) >> 4) << 8 |
            ((half & 31u) << 3 | (half & 31u) >> 2) << 16 | 0xff000000u;
    return 1;
}

int khdays_hd_nx_footprint(uint32_t id, uint32_t *bytes, uint32_t *width, uint32_t *height)
{
    const KhdaysTextureReplacement *r;
    if (hd.state <= 0 || id >= hd.known || places[id] == NOWHERE ||
        (r = khdays_textures_replacement((int)id)) == NULL) {
        return 0;
    }
    *bytes = words_of(id, r) * 4u;
    *width = (uint32_t)r->width >> halved[id];
    *height = (uint32_t)r->height >> halved[id];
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

uint32_t khdays_hd_nx_empty_sums(void)
{
    return hd.state > 0 && empty_on() ? EMPTY_SUMS : 0u;
}

uint32_t khdays_hd_nx_fills(uint32_t id)
{
    return hd.state > 0 && id < hd.known ? fills[id] : 0u;
}

uint32_t khdays_hd_nx_sig(uint32_t id)
{
    if (hd.state <= 0 || id >= hd.known) {
        return 0u;
    }
    const uint32_t *entry = table() + id * 4u;
    uint32_t h = 2166136261u;
    for (int k = 0; k < 4; ++k) {
        h = (h ^ entry[k]) * 16777619u;
        h ^= h >> 15;
    }
    h = (h ^ fills[id]) * 16777619u;
    return h != 0u ? h : 1u;
}

/* ---- hd_hw_tex: the 3D's replacements as images the texture unit reads (hd_image_plan.h) ----
 *
 * Each picture a native 3D polygon draws gets a deko3d image (RGBA8, BC1 or BC3, every level the buffer
 * holds) in one image block, its texels copied by the GPU from the buffer above (the same words
 * native3d_hd.frag reads, tiled by the copy), its descriptor in a set of our own: raster3d's descriptors at
 * 0-15, the pictures' from HW_FIRST_SLOT. The buffer stays as it is: the 2D, the software shaders and the
 * pictures without an image read it. An image is kept while its picture's entry and fills are unchanged;
 * when the block or the set is full the pictures left over draw by the software shader, and the next frame
 * starts both again empty. Window thread only, with the 3D's GPU idle (raster3d_deko3d.c's submit). */
#include "hd_image_heat.h"

#define HW_FIRST_SLOT 16u
#define HW_IMAGES 4096u
#define HW_SAMPLERS_AT ((HW_FIRST_SLOT + HW_IMAGES) * DK_IMAGE_DESCRIPTOR_ALIGNMENT)
#define HW_HANDLES_AT (HW_SAMPLERS_AT + 0x100u)
#define HW_SET_BYTES (HW_HANDLES_AT + TABLE * 4u)
#define HW_RESET_FRAMES 60u /* a full block starts again empty at most this often */

typedef struct HwImage {
    DkImage image;
    uint32_t id, offset, bytes;
    uint32_t entry[4], fills; /* what it was copied from: changed, copied again */
    uint32_t frame;           /* the frame its copy was asked in (pending until recorded) */
    uint8_t pending;
    uint8_t whole;            /* every row to copy: new, or its texels moved */
} HwImage;

static struct {
    int state; /* 0 not made, 1 ready, -1 given up */
    DkMemBlock memory, set;
    uint32_t memory_size, used, count;
    uint32_t frame, reset_at;
    int full;            /* a picture found no room this frame: the next starts empty */
    HwImage *images;     /* HW_IMAGES */
    uint32_t *image_of;  /* per replacement: its image + 1, 0 none */
    uint32_t *seen;      /* per replacement: the frame it was last asked for */
    uint8_t *answer;     /* and the answer then */
    HdImageHeat *heat;   /* per replacement: how often it changes (hd_image_heat.h) */
    uint32_t *fills_seen; /* per replacement: its fills when last asked for */
    uint32_t pending[HW_IMAGES], npending;
    uint64_t copied_bytes, copies, parts; /* parts: of the copies, those of the changed rows alone */
    uint32_t drawn_hw, drawn_soft, resets;
    uint32_t why_none, why_white, why_soft, why_full, why_recopy, why_back; /* cutblack2: the pictures asked for and refused, a frame each */
} hw;

static int hw_open(void)
{
    static const uint32_t sizes_mb[] = {256u, 192u, 128u, 64u};
    DkDevice device = khdays_present_device();
    if (device == NULL) {
        return 0;
    }
    if (hd_image_handle(5u, 3u) != dkMakeTextureHandle(5u, 3u)) {
        log_present("hd_hw_tex: hd_image_plan.h's handle is not deko3d's: off");
        return 0;
    }
    hw.images = (HwImage *)calloc(HW_IMAGES, sizeof(HwImage));
    hw.image_of = (uint32_t *)calloc(TABLE, sizeof(uint32_t));
    hw.seen = (uint32_t *)calloc(TABLE, sizeof(uint32_t));
    hw.answer = (uint8_t *)calloc(TABLE, 1);
    hw.heat = (HdImageHeat *)calloc(TABLE, sizeof(HdImageHeat));
    hw.fills_seen = (uint32_t *)calloc(TABLE, sizeof(uint32_t));
    hw.set = khdays_nx_make_block(device, HW_SET_BYTES, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    if (hw.images == NULL || hw.image_of == NULL || hw.seen == NULL || hw.answer == NULL || hw.heat == NULL ||
        hw.fills_seen == NULL || hw.set == NULL) {
        log_present("hd_hw_tex: no memory for the image table: off");
        return 0;
    }
    for (size_t i = 0; i < sizeof(sizes_mb) / sizeof(sizes_mb[0]) && hw.memory == NULL; ++i) {
        hw.memory_size = sizes_mb[i] << 20;
        hw.memory = khdays_nx_make_block(device, hw.memory_size, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
    }
    if (hw.memory == NULL) {
        log_present("hd_hw_tex: no block for the images: off");
        return 0;
    }
    {
        DkSampler sampler; /* texelFetch ignores it: the shader keeps the DS's wrap and the nearest texel */
        dkSamplerDefaults(&sampler);
        dkSamplerDescriptorInitialize(
            (DkSamplerDescriptor *)((uint8_t *)dkMemBlockGetCpuAddr(hw.set) + HW_SAMPLERS_AT), &sampler);
    }
    memset((uint8_t *)dkMemBlockGetCpuAddr(hw.set) + HW_HANDLES_AT, 0, TABLE * 4u);
    log_present("hd_hw_tex: the 3D's replacements as images: %u MB for them, up to %u", hw.memory_size >> 20,
                HW_IMAGES);
    return 1;
}

static void hw_empty(void)
{
    for (uint32_t i = 0; i < hw.count; ++i) {
        hw.image_of[hw.images[i].id] = 0u;
    }
    hw.count = 0u;
    hw.used = 0u;
    hw.npending = 0u;
    hw.full = 0;
    hw.reset_at = hw.frame;
    ++hw.resets;
}

int khdays_hd_nx_images_frame(void)
{
    if (hw.state == 0) {
        hw.state = hw_open() ? 1 : -1;
    }
    if (hw.state < 0) {
        return 0;
    }
    ++hw.frame;
    /* asked but never recorded (the native 3D gave the frame up after its build): copied when next asked */
    for (uint32_t k = 0; k < hw.npending; ++k) {
        HwImage *im = &hw.images[hw.pending[k]];
        im->pending = 0;
        im->fills = ~im->fills; /* never equal: copied again */
    }
    hw.npending = 0u;
    if (hw.full && hw.frame - hw.reset_at >= HW_RESET_FRAMES) {
        hw_empty();
    }
    return 1;
}

static int hw_same(const HwImage *im, const uint32_t entry[4], uint32_t fills_now)
{
    return im->fills == fills_now && memcmp(im->entry, entry, sizeof(im->entry)) == 0;
}

static void hw_layout(const HdImagePlan *plan, DkImageLayout *layout)
{
    DkImageLayoutMaker maker;
    dkImageLayoutMakerDefaults(&maker, khdays_present_device());
    maker.type = DkImageType_2D;
    maker.format = plan->kind == HD_IMAGE_BC1   ? DkImageFormat_RGBA_BC1
                   : plan->kind == HD_IMAGE_BC3 ? DkImageFormat_RGBA_BC3
                                                : DkImageFormat_RGBA8_Unorm;
    maker.dimensions[0] = plan->width;
    maker.dimensions[1] = plan->height;
    maker.mipLevels = plan->levels;
    maker.flags = DkImageFlags_CustomTileSize; /* not deko3d's pick: hd_image_tile says why */
    maker.tileSize = (DkTileSize)hd_image_tile(plan->kind, plan->height);
    dkImageLayoutInitialize(layout, &maker);
}

/* `id`'s image for this frame: 1 and its handle (0: the WHITE texel), or 0 when the software shader must
 * draw it (no image: hd_rgb16's packed pictures, no room, not on the GPU's table) */
int khdays_hd_nx_image(uint32_t id, DkResHandle *handle)
{
    uint32_t *handles;
    const uint32_t *entry;
    HdImagePlan plan;
    HwImage *im;
    if (hw.state <= 0 || hd.state <= 0 || id >= hd.known || id >= TABLE) {
        return 0;
    }
    handles = (uint32_t *)((uint8_t *)dkMemBlockGetCpuAddr(hw.set) + HW_HANDLES_AT);
    if (hw.seen[id] == hw.frame) {
        *handle = handles[id];
        return hw.answer[id];
    }
    const int was_soft = hw.heat[id].soft;
    const int by_image = hd_image_heat(&hw.heat[id], hw.frame - hw.seen[id], hw.fills_seen[id] != 0u && hw.fills_seen[id] != fills[id]);
    hw.fills_seen[id] = fills[id];
    hw.why_recopy += !by_image && !was_soft;
    hw.why_back += by_image && was_soft;
    hw.seen[id] = hw.frame;
    hw.answer[id] = 0;
    entry = table() + id * 4u;
    {
        uint32_t copy[4];
        memcpy(copy, entry, sizeof(copy)); /* one read of the uncached words */
        hd_image_plan(copy, TABLE * 4u, TABLE * 4u + hd.words, &plan);
        if (plan.kind == HD_IMAGE_NONE) {
            ++hw.why_none;
            return 0;
        }
        if (plan.kind == HD_IMAGE_WHITE) {
            handles[id] = 0u;
            *handle = 0u;
            hw.answer[id] = 1;
            ++hw.why_white;
            return 1;
        }
        if (!by_image) {
            ++hw.why_soft;
            return 0;
        }
        im = hw.image_of[id] != 0u ? &hw.images[hw.image_of[id] - 1u] : NULL;
        if (im != NULL && !hw_same(im, copy, fills[id])) {
            /* the same size and format: copied again in place; else a new image (this one's room lost until
             * the block starts again) */
            const uint32_t *was = im->entry;
            if ((was[0] >> HD_IMAGE_FORMAT_SHIFT) != (copy[0] >> HD_IMAGE_FORMAT_SHIFT) || was[1] != copy[1] ||
                was[2] != copy[2] || (was[3] & HD_IMAGE_SMALLER) != (copy[3] & HD_IMAGE_SMALLER)) {
                hw.image_of[id] = 0u;
                im = NULL;
            } else if (!im->pending) {
                im->whole |= was[0] != copy[0];
                memcpy(im->entry, copy, sizeof(copy));
                im->fills = fills[id];
                im->pending = 1;
                hw.pending[hw.npending++] = (uint32_t)(im - hw.images);
            } else {
                im->whole |= was[0] != copy[0];
                memcpy(im->entry, copy, sizeof(copy));
                im->fills = fills[id];
            }
        }
        if (im == NULL) {
            DkImageLayout layout;
            uint32_t align, at;
            uint64_t bytes;
            if (hw.count >= HW_IMAGES) {
                hw.full = 1;
                ++hw.why_full;
                return 0;
            }
            hw_layout(&plan, &layout);
            bytes = dkImageLayoutGetSize(&layout);
            align = dkImageLayoutGetAlignment(&layout);
            at = (hw.used + align - 1u) & ~(align - 1u);
            if ((uint64_t)at + bytes > hw.memory_size) {
                hw.full = 1;
                ++hw.why_full;
                return 0;
            }
            im = &hw.images[hw.count];
            memset(im, 0, sizeof(*im));
            dkImageInitialize(&im->image, &layout, hw.memory, at);
            {
                DkImageView view;
                dkImageViewDefaults(&view, &im->image);
                dkImageDescriptorInitialize((DkImageDescriptor *)((uint8_t *)dkMemBlockGetCpuAddr(hw.set) +
                                                                  (HW_FIRST_SLOT + hw.count) *
                                                                      DK_IMAGE_DESCRIPTOR_ALIGNMENT),
                                            &view, false, false);
            }
            im->id = id;
            im->offset = at;
            im->bytes = (uint32_t)bytes;
            memcpy(im->entry, copy, sizeof(copy));
            im->fills = fills[id];
            im->pending = 1;
            im->whole = 1;
            hw.pending[hw.npending++] = hw.count;
            hw.used = at + (uint32_t)bytes;
            hw.image_of[id] = ++hw.count;
        }
    }
    handles[id] = hd_image_handle(HW_FIRST_SLOT + hw.image_of[id] - 1u, 0u);
    *handle = handles[id];
    hw.answer[id] = 1;
    return 1;
}

DkBufExtents khdays_hd_nx_image_handles(void)
{
    const DkBufExtents none = {0, 0};
    return hw.state > 0 ? (DkBufExtents){dkMemBlockGetGpuAddr(hw.set) + HW_HANDLES_AT, TABLE * 4u} : none;
}

void khdays_hd_nx_images_record(DkCmdBuf cmd, const void *descriptors, uint32_t count)
{
    uint8_t *set;
    DkGpuAddr from;
    if (hw.state <= 0 || hd.state <= 0 || count > HW_FIRST_SLOT) {
        return;
    }
    set = (uint8_t *)dkMemBlockGetCpuAddr(hw.set);
    memcpy(set, descriptors, (size_t)count * DK_IMAGE_DESCRIPTOR_ALIGNMENT);
    from = dkMemBlockGetGpuAddr(hd.block);
    const int copying = hw.npending > 0u;
    for (uint32_t k = 0; k < hw.npending; ++k) {
        HwImage *im = &hw.images[hw.pending[k]];
        HdImagePlan plan;
        hd_image_plan(im->entry, TABLE * 4u, TABLE * 4u + hd.words, &plan);
        uint32_t row = 0u, end = 0u;
        const int part = hd_image_rows_part(&plan, &image_rows[im->id], im->whole, &row, &end);
        for (uint32_t l = 0; l < plan.levels; ++l) {
            DkImageView view;
            const DkCopyBuf src = {from + ((DkGpuAddr)plan.level_word[l] + (part ? (DkGpuAddr)row * plan.width : 0u)) * 4u, 0u, 0u};
            const DkImageRect rect = {0u, part ? row : 0u, 0u, plan.level_width[l], part ? end - row : plan.level_height[l], 1u};
            dkImageViewDefaults(&view, &im->image);
            view.mipLevelOffset = l;
            view.mipLevelCount = 1u;
            dkCmdBufCopyBufferToImage(cmd, &src, &view, &rect, 0);
        }
        im->pending = 0;
        im->whole = 0;
        image_rows[im->id] = (HdImageRows){0u, 0u};
        hw.parts += part != 0;
        hw.copied_bytes += (part ? (uint64_t)(end - row) * plan.width : (uint64_t)plan.words) * 4u;
        ++hw.copies;
    }
    hw.npending = 0u;
    /* the copies done (the copy engine's too), the texture cache's and the descriptors' old copies dropped;
     * no copy: only the set's and the handles' new words seen (no wait for the work before) */
    dkCmdBufBarrier(cmd, copying ? DkBarrier_Full : DkBarrier_None,
                    copying ? DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache | DkInvalidateFlags_Descriptors
                            : DkInvalidateFlags_L2Cache | DkInvalidateFlags_Descriptors);
    dkCmdBufBindImageDescriptorSet(cmd, dkMemBlockGetGpuAddr(hw.set), HW_FIRST_SLOT + hw.count);
    dkCmdBufBindSamplerDescriptorSet(cmd, dkMemBlockGetGpuAddr(hw.set) + HW_SAMPLERS_AT, 1);
}

void khdays_hd_nx_images_drawn(uint32_t hw_polys, uint32_t soft_polys)
{
    hw.drawn_hw += hw_polys;
    hw.drawn_soft += soft_polys;
}

void khdays_hd_nx_images_log(void)
{
    if (hw.state <= 0) {
        return;
    }
    log_present("hd_hw_tex: %u images, %.1f of %u MB, %llu copies (%.1f MB; %llu of the changed rows alone) in 300 frames; HD polys %u by the "
                "texture unit, %u by the software shader (no image); %u restarts so far",
                hw.count, (double)hw.used / 1048576.0, hw.memory_size >> 20, (unsigned long long)hw.copies,
                (double)hw.copied_bytes / 1048576.0, (unsigned long long)hw.parts, hw.drawn_hw / 300u, hw.drawn_soft / 300u, hw.resets);
    log_present("hd_hw_tex: pictures a frame asked for and not given an image (cutblack2), in 300 frames: no plan %u, not on the card (white) %u, "
                "left to the software shader %u (pictures newly sent there for changing too often %u, given an image again %u), no room %u",
                hw.why_none, hw.why_white, hw.why_soft, hw.why_recopy, hw.why_back, hw.why_full);
    {
        unsigned long long ev_n, ev_bytes, re_n, resident, on3, sync, wn, wsum, wmax;
        khdays_textures_lru_stats(&ev_n, &ev_bytes, &re_n, &resident);
        khdays_textures_reload_stats(&on3, &sync, &wn, &wsum, &wmax);
        log_present("hd_tex_ram: cap %d MB, CPU texels kept from files %.1f MB; evicted %llu (%.1f MB), reloaded %llu; "
                    "reloads by the reader %llu, sync %llu; frames a picture waited for its texels: max %llu, mean %.2f (%llu)",
                    khdays_switch_settings()->hd_tex_ram_mb, (double)resident / 1048576.0, ev_n,
                    (double)ev_bytes / 1048576.0, re_n, on3, sync, wmax, wn ? (double)wsum / (double)wn : 0.0, wn);
        if (ahead.reads != 0u) {
            log_present("hd_reload_ahead %s, since the last line: the window's thread read %u freed 3D pictures again in %.1f ms "
                        "(most in one frame %.1f), %u more asked of the reader",
                        khdays_switch_settings()->hd_reload_ahead ? "on" : "off", ahead.reads,
                        (double)armTicksToNs(ahead.ticks) / 1e6, (double)armTicksToNs(ahead.most_ticks) / 1e6, ahead.asked);
            memset(&ahead, 0, sizeof(ahead));
        }
    }
    hw.why_none = hw.why_white = hw.why_soft = hw.why_recopy = hw.why_back = hw.why_full = 0u;
    hw.copies = 0u;
    hw.parts = 0u;
    hw.copied_bytes = 0u;
    hw.drawn_hw = 0u;
    hw.drawn_soft = 0u;
}
