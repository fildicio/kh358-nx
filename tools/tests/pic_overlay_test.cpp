/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* pic_overlay (settings.ini; REPORT.md has the audit): the overlay of a picture's tile is recorded from everything
 * but the 3D, and replayed over a later 3D. This test runs the WHOLE protocol on the host, with the shaders' own text:
 *
 *   - the record pass's walk (port/switch/shaders/onescreen_ovrec.comp.glsl, its `pic_ov_walk` and `pic_ov_common`
 *     regions, compiled here as C++) turns a tile's shapes and 2D into each texel's overlay and packs it to 64 bits;
 *   - the replay pass's step (the same `pic_ov_common` region: unpack, then top + kx X + ku U) draws a texel from
 *     the stored overlay and a ground;
 *   - the host's decision (port/host/switch/pic_overlay.h: which tile is recorded, which replayed) is run frame
 *     after frame over random mutations -- the 3D alone; the 2D under one screen; a shape's word; a colour key; a
 *     picture-wide input -- and EVERY texel of every frame is compared with port/gfx/onescreen.h's ko_pixel (the
 *     reference, given the same shapes in the same order and the frame's real ground).
 *
 * What "the same" means (stated, because the overlay is stored in 64 bits a texel):
 *   - a texel whose overlay needs no ground (an opaque shape, any shown 2D without partial alpha, key or
 *     see-through) is BIT FOR BIT the reference's, replayed or not;
 *   - a texel that does read the ground differs from the reference by at most ONE 8-bit level in a channel: the
 *     overlay holds top in eighths and the weights in 13 bits, and the chained roundings of the reference (taps,
 *     dim, weight) are done once at the end. The test counts both and fails on any second level.
 *
 * Sabotage (each must make this test FAIL, tools/tests/pic_overlay_test.sh checks it):
 *   -DPIC_OVERLAY_SABOTAGE         the 2D under a tile ignored by the dirty test (a changed 2D replays stale);
 *   -DPIC_OVERLAY_SABOTAGE_SHAPES  the tile's shapes ignored (a changed shape word replays stale);
 *   -DPIC_OVERLAY_SABOTAGE_RECT    the rectangle test of the 2D's write ring dropped (a compose that wrote under a tile
 *                                  goes unseen; the whole-screen composes still dirty);
 *   -DPIC_OVERLAY_SABOTAGE_GLOBAL  the picture-wide inputs ignored (a changed rule/masters replays stale). */
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "host/switch/pic_overlay.h"

typedef unsigned uint;
using std::floor;

enum { SHAPES = 10, KEYS = 8, DOTS_W = 64, DOTS_H = 32, SCALE = 2, TILE_DOTS = 8 };
enum { TEXELS_W = DOTS_W * SCALE, TEXELS_H = DOTS_H * SCALE };
enum { TILES_X = DOTS_W / TILE_DOTS, TILES_Y = DOTS_H / TILE_DOTS, TILES = TILES_X * TILES_Y };

static uint shape_words[SHAPES * 20];
static uint key_words[KEYS];
static uint upper_src[192][256], lower_src[192][256];
static uint32_t shape_count;

static float as_float(uint u)
{
    float f;
    memcpy(&f, &u, 4);
    return f;
}
static uint as_uint(float f)
{
    uint u;
    memcpy(&u, &f, 4);
    return u;
}

static uint32_t fuzz_state = 0x1234567u;
static uint fuzz_word(void)
{
    fuzz_state ^= fuzz_state << 13;
    fuzz_state ^= fuzz_state >> 17;
    fuzz_state ^= fuzz_state << 5;
    return fuzz_state;
}
static float fuzz_float(float lo, float hi)
{
    return lo + (hi - lo) * (float)(fuzz_word() & 0xffffffu) / 16777216.0f;
}
static void put_float(uint i, uint w, float f)
{
    shape_words[i * 20u + w] = as_uint(f);
}

/* the one source read: a texel of the 2D at scale 1 (both walks) */
static uint host_source(uint lower, float x, float y)
{
    int tx = (int)floorf(x), ty = (int)floorf(y);
    tx = tx < 0 ? 0 : tx > 255 ? 255 : tx;
    ty = ty < 0 ? 0 : ty > 191 ? 191 : ty;
    return lower != 0u ? lower_src[ty][tx] : upper_src[ty][tx];
}

/* the HD images (KOF_IMAGE): a few pictures, their pixels changed under the same id with a fill counted */
enum { IMAGES = 3, IMAGE_W = 120, IMAGE_H = 90 };
static uint image_texels[IMAGES][IMAGE_H][IMAGE_W], image_fills[IMAGES];
static uint host_image(uint id, float x, float y)
{
    if (x < 0.0f || y < 0.0f || x >= (float)IMAGE_W || y >= (float)IMAGE_H)
        return 0u;
    return image_texels[id][(uint)y][(uint)x];
}
static void fill_image(uint id)
{
    for (uint y = 0; y < IMAGE_H; ++y)
        for (uint x = 0; x < IMAGE_W; ++x) {
            const uint kind = fuzz_word() % 4u, a = kind == 0u ? 0u : kind == 1u ? fuzz_word() % 256u : 255u;
            image_texels[id][y][x] = (fuzz_word() & 0xffffffu) | a << 24;
        }
    ++image_fills[id];
}

/* the tile being walked: its list of shape indices (the shader's `ko_list(first + n)`) */
static const uint32_t *cur_list;

/* --- the shaders' regions, with what they read outside them ------------------------------------------------ */
namespace ov {
static struct {
    uint a_upper, rule, masters;
} Params;
static uint shape_word(uint i, uint w)
{
    return shape_words[i * 20u + w];
}
static float shape_float(uint i, uint w)
{
    return as_float(shape_word(i, w));
}
static uint source_at(uint lower, float x, float y)
{
    return host_source(lower, x, y);
}
static uint image_at(uint image, float x, float y)
{
    return host_image(image, x, y);
}
static uint ko_key(uint at)
{
    return key_words[at];
}
static uint ko_list(uint at)
{
    return cur_list[at];
}
#include "pic_ov_common.inc"
#include "pic_ov_walk.inc"
} // namespace ov

/* --- the reference: gfx/onescreen.h's ko_pixel, the shapes through the tile's list ------------------------- */
namespace ref {
#define KO_STEPS
#define KO_FN static
#define KO_SHAPE(i, w) shape_words[cur_list[(i)] * 20u + (w)]
#define KO_KEY(i) key_words[(i)]
#define KO_ASFLOAT(u) as_float(u)
#define KO_FLOOR(f) floorf(f)
#define KO_ABS(i) abs(i)
#define KO_SOURCE(lower, x, y) host_source((lower), (x), (y))
#define KO_IMAGE(image, x, y) host_image((image), (x), (y))
#define KO_X3D(at_x, at_y) 0u
#define KO_BACKDROP(at_x, at_y) 0u
#include "gfx/onescreen.h"
} // namespace ref

/* --- the frame's inputs ------------------------------------------------------------------------------------ */
static uint32_t ground_seed = 1u;
/* the 3D's word at a texel: shown (bit 24) three times in four, a random colour; never bit 25 (no 3D over the 2D) */
static uint x3d_at(int x, int y)
{
    uint32_t h = (uint32_t)x * 73856093u ^ (uint32_t)y * 19349663u ^ ground_seed * 83492791u;
    h ^= h >> 13;
    h *= 0x5bd1e995u;
    h ^= h >> 15;
    return (h & 3u) != 0u ? ((h >> 3) & 0xffffffu) | 0x1000000u : 0u;
}
static uint backdrop_at(int x, int y)
{
    uint32_t h = (uint32_t)x * 2654435761u ^ (uint32_t)y * 40503u ^ ground_seed * 97u;
    h ^= h >> 15;
    h *= 0x2c1b3c6du;
    h ^= h >> 12;
    return h & 0xffffffu;
}

/* a source colour as kd_split makes it (compose.h): K in bits 0-23, 1 + F x 254 in 24-31, K + F x 255 <= 255 in every
 * channel (K is the 2D premultiplied by what it hides of the 3D). A few base colours (so keys and see-through match),
 * holes (alpha 0), opaque texels (F 0) and partly clear ones (F up to 1). A texel breaking K + F x 255 <= 255 would be
 * clamped by the reference before the shape's own averaging and weighing, which the overlay does once at the end. */
static uint fuzz_colour(void)
{
    const uint c = (fuzz_word() % 6u) * 0x2a1b0cu & 0xf8f8f8u;
    const uint kind = fuzz_word() % 8u;
    if (kind < 2u)
        return c; /* alpha 0: not shown over the 3D */
    if (kind < 5u)
        return c | 1u << 24; /* opaque */
    {
        const uint a = 2u + fuzz_word() % 254u; /* F = (a - 1) / 254 */
        uint k = 0;
        for (uint n = 0; n < 3u; ++n) {
            const uint v = ((c >> (8u * n)) & 255u) * (255u - a) / 254u;
            k |= v << (8u * n);
        }
        return k | a << 24;
    }
}

static uint32_t tile_list[TILES][SHAPES];
static uint32_t tile_count[TILES];

static void make_shape(uint i)
{
    static const uint effect[] = {0x1u, 0x4u, 0x8u, 0x40u, 0x80u, 0x100u, 0x400u, 0x800u, 0x2000u, 0x4000u, 0x20000u};
    const float x1 = fuzz_float(-10, DOTS_W), y1 = fuzz_float(-10, DOTS_H);
    const float scale_x = fuzz_word() % 4u == 0u ? fuzz_float(1, 2) : fuzz_float(.3f, 1);
    const float scale_y = fuzz_word() % 3u == 0u ? scale_x : fuzz_float(.3f, 1.5f);
    uint flags = 0;
    memset(shape_words + i * 20u, 0, 20u * sizeof(uint));
    for (uint f = 0; f < sizeof(effect) / sizeof(effect[0]); ++f)
        if (fuzz_word() % 4u == 0u)
            flags |= effect[f];
    shape_words[i * 20u] = flags;
    put_float(i, 1, fuzz_float(-8, 200));
    put_float(i, 2, fuzz_float(-8, 150));
    put_float(i, 3, fuzz_float(1, 100));
    put_float(i, 4, fuzz_float(1, 100));
    put_float(i, 5, x1);
    put_float(i, 6, y1);
    put_float(i, 7, x1 + fuzz_float(8, 90));
    put_float(i, 8, y1 + fuzz_float(8, 60));
    put_float(i, 16, scale_x);
    put_float(i, 17, scale_y);
    put_float(i, 13, fuzz_float(0, 1));
    for (uint f = 0; f < 4; ++f)
        put_float(i, 9 + f, fuzz_word() % 3u == 0u ? 0.0f : fuzz_float(0, 24));
    shape_words[i * 20u + 14] = fuzz_word() % 4u;
    shape_words[i * 20u + 15] = fuzz_word() % 3u;
    put_float(i, 19, fuzz_float(0, 40));
    if (fuzz_word() % 3u == 0u) { /* an image, its fade group now and then */
        shape_words[i * 20u] = (flags & ~0x20000u) | 0x10000u | (fuzz_word() % 2u ? 0x20000u : 0u);
        shape_words[i * 20u + 14] = fuzz_word() % (uint)IMAGES;
        shape_words[i * 20u + 15] = fuzz_word() % 3u;
        put_float(i, 1, fuzz_float(-4, 30));
        put_float(i, 2, fuzz_float(-4, 30));
        put_float(i, 19, fuzz_word() % 3u == 0u ? 1.0f : fuzz_float(0, 1));
    }
    shape_words[i * 20u + 18] =
        ref::ko_bgr555(upper_src[fuzz_word() % 192u][fuzz_word() % 256u]) | (fuzz_word() % 256u) << 16;
}

/* the tile lists as hd_cull cpu makes them: the shapes (in order) whose box, with a margin, reaches the tile */
static void make_lists(void)
{
    for (uint t = 0; t < TILES; ++t) {
        const float tx0 = (float)(t % TILES_X * TILE_DOTS) - 1.0f, ty0 = (float)(t / TILES_X * TILE_DOTS) - 1.0f;
        tile_count[t] = 0;
        for (uint i = 0; i < shape_count; ++i) {
            const uint flags = shape_words[i * 20u];
            const float x1 = as_float(shape_words[i * 20u + 5]), x2 = as_float(shape_words[i * 20u + 7]);
            const float y1 = as_float(shape_words[i * 20u + 6]), y2 = as_float(shape_words[i * 20u + 8]);
            const int in_x = (flags & 0x40u) != 0u || (x2 >= tx0 && x1 <= tx0 + TILE_DOTS + 2.0f);
            const int in_y = (flags & 0x80u) != 0u || (y2 >= ty0 && y1 <= ty0 + TILE_DOTS + 2.0f);
            if (in_x && in_y)
                tile_list[t][tile_count[t]++] = i;
        }
    }
}

/* --- the host's side: signatures, and the overlay buffer ---------------------------------------------------- */
static std::vector<uint32_t> ov_lo(TEXELS_W * TEXELS_H), ov_hi(TEXELS_W * TEXELS_H);
static KhdaysOvRing ring_now[2]; /* what each compose of the upper / lower 2D wrote (compose2d's ring) */

/* a compose of 2D `e` is dispatched: whole (w < 0) or the DS rectangle (x0, y0, w, h) widened to the 8-dot groups */
static void compose_of(uint e, int x0, int y0, int w, int h)
{
    khdays_ov_ring_push_whole(&ring_now[e]);
    if (w >= 0) {
        KhdaysOvRect r;
        r.x0 = x0 & ~7;
        r.y0 = y0 & ~7;
        r.x1 = (x0 + w + 7) & ~7;
        r.y1 = (y0 + h + 7) & ~7;
        static unsigned turn;
        if (++turn % 2u != 0u) {
            khdays_ov_ring_refine(&ring_now[e], &r, 1);
        } else { /* PICDIRTY: the same place as cells */
            uint32_t cells[24] = {0};
            for (int y = r.y0 < 0 ? 0 : r.y0; y < r.y1 && y < 192; ++y) {
                for (int x = r.x0 < 0 ? 0 : r.x0; x < r.x1 && x < 256; ++x) {
                    cells[y / 8] |= 1u << (x / 8);
                }
            }
            khdays_ov_ring_cells(&ring_now[e], cells);
        }
    }
}

static int all_texels_of(uint t, int *x0, int *y0)
{
    *x0 = (int)(t % TILES_X) * TILE_DOTS * SCALE;
    *y0 = (int)(t / TILES_X) * TILE_DOTS * SCALE;
    return TILE_DOTS * SCALE;
}

static int read_image(uint32_t id, uint32_t x, uint32_t y, uint32_t *rgba)
{
    if (x >= IMAGE_W || y >= IMAGE_H)
        return 0;
    *rgba = image_texels[id][y][x];
    return 1;
}

int main(void)
{
    long try_checked = 0, try_wrong = 0;
    int failures = 0;
    long cmp = 0, exact_free = 0, ground_texels = 0, off_by_one = 0, off_more = 0, free_off = 0;
    long tiles_replayed = 0, tiles_recorded = 0, why[KHDAYS_OVD_COUNT] = {0};
    long image_shapes = 0;
    long tiles_fallback = 0, kept_by_rect = 0;
    uint rule = 0, masters = 0, a_upper = 0;
    KhdaysOv ovs;
    uint32_t global_words[8];
    int max_diff = 0;
    memset(&ovs, 0, sizeof(ovs));
    for (int i = 0; i < 192 * 256; ++i) {
        upper_src[i / 256][i % 256] = fuzz_colour();
        lower_src[i / 256][i % 256] = fuzz_colour();
    }
    for (uint k = 0; k < IMAGES; ++k)
        fill_image(k);
    for (int k = 0; k < KEYS; ++k)
        key_words[k] = ref::ko_bgr555(upper_src[fuzz_word() % 192u][fuzz_word() % 256u]);
    shape_count = SHAPES;
    for (uint i = 0; i < SHAPES; ++i)
        make_shape(i);
    rule = fuzz_word() % 5u;
    masters = fuzz_word();
    a_upper = fuzz_word() & 1u;

    for (int frame = 0; frame < 600; ++frame) {
        /* one random mutation: 0 the 3D alone (most frames), 1 the upper 2D, 2 the lower 2D, 3 a shape word,
         * 4 a colour key, 5 a picture-wide input, 6 nothing at all */
        const uint what = frame == 0 ? 6u : fuzz_word() % 10u;
        const float texel = 1.0f / (float)SCALE, half_x = (float)DOTS_W / 2.0f;
        KhdaysOvFrame f;
        uint64_t shape_sig[SHAPES];
        int ok;
        int rect_frame = 0;
        if (what <= 2u) {
            ground_seed += 1u + fuzz_word() % 3u; /* the 3D alone changes */
        } else if (what == 3u || what == 4u) {
            /* a 2D change under the one screen: a patch of texels, the screen's serial moves (compose2d's) */
            const uint e = what == 3u ? 0u : 1u;
            const uint form = fuzz_word() % 4u; /* a patch (big or a dot or two wide), a rect with no change, whole */
            const int pw = form == 0u ? 40 : form == 1u ? 1 + (int)(fuzz_word() % 2u) : 12;
            const int ph = form == 0u ? 30 : form == 1u ? 1 + (int)(fuzz_word() % 2u) : 12;
            const int x0 = (int)(fuzz_word() % (uint)(256 - pw)), y0 = (int)(fuzz_word() % (uint)(192 - ph));
            if (form != 2u) {
                for (int y = y0; y < y0 + ph; ++y)
                    for (int x = x0; x < x0 + pw; ++x)
                        (e == 0u ? upper_src : lower_src)[y][x] = fuzz_colour();
            }
            if (form == 3u) {
                compose_of(e, 0, 0, -1, 0); /* the whole screen composed (the patch is in it) */
            } else {
                compose_of(e, x0, y0, pw, ph); /* form 2: a compose that wrote elsewhere, nothing changed here */
            }
            rect_frame = form != 3u;
        } else if (what == 5u) {
            make_shape(fuzz_word() % SHAPES); /* a shape's words */
        } else if (what == 6u && frame != 0) {
            key_words[fuzz_word() % KEYS] ^= 1u << (fuzz_word() % 15u);
        } else if (what == 7u) {
            masters = fuzz_word(); /* a picture-wide input */
            if (fuzz_word() % 2u)
                rule = fuzz_word() % 5u;
        } else if (what == 9u) {
            fill_image(fuzz_word() % (uint)IMAGES); /* new pixels under the same id */
        } else if (what == 8u) {
            ground_seed += 1u;
            compose_of(0, 0, 0, -1, 0); /* the 3D and a 2D together: a whole compose, the pixels the same */
        }
        make_lists();
        ov::Params.a_upper = a_upper;
        ov::Params.rule = rule;
        ov::Params.masters = masters;
        global_words[0] = rule;
        global_words[1] = masters;
        global_words[2] = a_upper;
        global_words[3] = TEXELS_W;
        global_words[4] = TEXELS_H;
        ok = khdays_ov_begin(&ovs, TILES, khdays_ov_global_sig(global_words, 5));
        if (!ok) {
            fprintf(stderr, "FAIL: no memory\n");
            return 1;
        }
        for (uint i = 0; i < SHAPES; ++i) {
            shape_sig[i] = khdays_ov_shape_sig(shape_words + i * 20u, key_words, KEYS);
            if ((shape_words[i * 20u] & KHDAYS_OV_KOF_IMAGE) != 0u) {
                const uint id = shape_words[i * 20u + 14];
                shape_sig[i] = khdays_ov_image_sig(shape_sig[i], id * 4096u, image_fills[id]);
            }
        }
        f.split = 1;
        f.animated = 0;
        f.over2d = 0;
        for (uint t = 0; t < TILES; ++t) {
            uint32_t tile_flags = 0u, reads = 0u;
            uint64_t sig;
            int x0, y0, n, verdict, klass;
            for (uint k = 0; k < tile_count[t]; ++k) {
                const uint flags = shape_words[tile_list[t][k] * 20u];
                tile_flags |= khdays_ov_class_flags(flags, 1);
                if ((flags & KHDAYS_OV_KOF_IMAGE) != 0u)
                    ++image_shapes;
                else
                    reads |= (flags & 1u) != 0u ? 2u : 1u;
            }
            sig = tile_count[t] != 0u ? khdays_ov_tile_sig(shape_sig, tile_list[t], tile_count[t]) : 0u;
            klass = khdays_ov_tile_class(&f, tile_count[t], 0u, tile_flags, sig != 0u);
            n = all_texels_of(t, &x0, &y0);
            cur_list = tile_list[t];
            if (klass != KHDAYS_OVF_OK) {
                ++tiles_fallback; /* walked as today: nothing to replay */
                continue;
            }
            {
                int box[2][4];
                const KhdaysOvRing *rings[2] = {&ring_now[0], &ring_now[1]};
                khdays_ov_tile_box(shape_words, tile_list[t], tile_count[t], t % TILES_X, t / TILES_X, box);
                verdict = khdays_ov_tile_verdict(&ovs, t, sig, reads, rings, box);
            }
            ++why[verdict];
            if (verdict == KHDAYS_OVD_CLEAN) {
                ++tiles_replayed;
                kept_by_rect += rect_frame && ovs.tile[t].valid;
            } else {
                ++tiles_recorded;
                for (int y = y0; y < y0 + n; ++y) {
                    for (int x = x0; x < x0 + n; ++x) {
                        const float px = ((float)x + 0.5f) / (float)SCALE, py = ((float)y + 0.5f) / (float)SCALE;
                        ov::ko_sym_rest(px, py, texel, 0u, tile_count[t]);
                        ov_lo[(size_t)y * TEXELS_W + x] = ov::ov_pack_lo();
                        ov_hi[(size_t)y * TEXELS_W + x] = ov::ov_pack_hi();
                        {
                            uint32_t e[2]; /* the console's own check of the image tiles */
                            if (khdays_ov_expect(shape_words, tile_list[t], tile_count[t], px, py, read_image, e)) {
                                ++try_checked;
                                try_wrong += e[0] != ov_lo[(size_t)y * TEXELS_W + x] ||
                                             e[1] != (ov_hi[(size_t)y * TEXELS_W + x] & KHDAYS_OV_TRY_MASK);
                            }
                        }
                    }
                }
                {
                    const uint32_t ser[2] = {ring_now[0].serial, ring_now[1].serial};
                    khdays_ov_tile_recorded(&ovs, t, sig, reads, ser);
                }
            }
            /* every texel of the tile, replayed or just recorded, from what is stored, over this frame's ground */
            for (int y = y0; y < y0 + n; ++y) {
                for (int x = x0; x < x0 + n; ++x) {
                    const float px = ((float)x + 0.5f) / (float)SCALE, py = ((float)y + 0.5f) / (float)SCALE;
                    const uint x3d = x3d_at(x, y), back = backdrop_at(x, y);
                    uint want, got, under = 0u, raw = 0u;
                    int free_of_ground;
                    ov::ov_unpack(ov_lo[(size_t)y * TEXELS_W + x], ov_hi[(size_t)y * TEXELS_W + x]);
                    free_of_ground = ov::ov_reads_ground() == 0u;
                    if (!free_of_ground) {
                        raw = x3d;
                        under = (x3d & 0x1000000u) != 0u ? x3d & 0xffffffu : back;
                    }
                    got = ov::ov_eval(raw, under, px, half_x);
                    want = ref::ko_pixel(px, py, texel, x3d, tile_count[t], rule, masters, back, half_x, a_upper);
                    ++cmp;
                    {
                        int d = 0;
                        for (uint c = 0; c < 3u; ++c) {
                            const int a = (int)((got >> (8u * c)) & 255u), b = (int)((want >> (8u * c)) & 255u);
                            const int e = a > b ? a - b : b - a;
                            d = e > d ? e : d;
                        }
                        if (free_of_ground) {
                            ++exact_free;
                            if (d != 0)
                                ++free_off;
                        } else {
                            ++ground_texels;
                        }
                        max_diff = d > max_diff ? d : max_diff;
                        if (d == 1)
                            ++off_by_one;
                        if (d > 1) {
                            if (off_more++ < 6)
                                fprintf(stderr, "frame %d tile %u texel (%d,%d) what %u: want %06x got %06x\n", frame, t,
                                        x, y, what, want, got);
                        }
                    }
                }
            }
        }
        (void)what;
    }
    printf("pic_overlay: %ld texels compared; replayed %ld tiles, recorded %ld (first %ld, global %ld, shapes %ld, 2d_rect %ld, 2d_whole %ld), "
           "%ld walked as before; %ld replayed in a rect-compose frame\n",
           cmp, tiles_replayed, tiles_recorded, why[KHDAYS_OVD_FIRST], why[KHDAYS_OVD_GLOBAL], why[KHDAYS_OVD_SHAPES],
           why[KHDAYS_OVD_2D_RECT], why[KHDAYS_OVD_2D_WHOLE], tiles_fallback, kept_by_rect);
    printf("pic_overlay: ground-free texels %ld (off from the reference: %ld), ground-reading texels %ld, one level off "
           "%ld, more %ld (max %d)\n",
           exact_free, free_off, ground_texels, off_by_one, off_more, max_diff);
    if (image_shapes < 1000 || tiles_replayed < 500 || tiles_recorded < 500 || why[KHDAYS_OVD_GLOBAL] == 0 || why[KHDAYS_OVD_SHAPES] == 0 ||
        why[KHDAYS_OVD_2D_RECT] == 0 || why[KHDAYS_OVD_2D_WHOLE] == 0 || kept_by_rect < 200 || exact_free < 100000 || ground_texels < 100000) {
        fprintf(stderr, "FAIL: the fuzz did not cover every case\n");
        ++failures;
    }
    printf("pic_overlay: the console's check: %ld texels, %ld not as expected\n", try_checked, try_wrong);
    if (try_checked < 5000 || try_wrong != 0) {
        fprintf(stderr, "FAIL: the console's check of the image tiles\n");
        ++failures;
    }
    if (khdays_ov_try_verdict(511u, 0u) != KHDAYS_OV_TRY_UNTESTED || khdays_ov_try_verdict(600u, 0u) != KHDAYS_OV_TRY_GOOD ||
        khdays_ov_try_verdict(600u, 6u) != KHDAYS_OV_TRY_GOOD || khdays_ov_try_verdict(600u, 7u) != KHDAYS_OV_TRY_BAD) {
        fprintf(stderr, "FAIL: the check's verdict\n");
        ++failures;
    }
    if (free_off != 0) {
        fprintf(stderr, "FAIL: %ld ground-free texels are not bit for bit the reference's\n", free_off);
        ++failures;
    }
    if (off_more != 0) {
        fprintf(stderr, "FAIL: %ld texels differ from the reference by more than one level (max %d)\n", off_more,
                max_diff);
        ++failures;
    }
    {
        /* an image shape (KOF_IMAGE, KOF_NATIVE_FADE): words 14/15 are not colour keys, so the tile reads "flags", not
         * "unreadable"; a keyed shape whose keys lie outside the buffer still reads "unreadable" */
        uint32_t img[20] = {0}, keyed[20] = {0};
        KhdaysOvFrame f = {1, 0, 0};
        img[0] = 0x10000u;
        img[14] = 7u;
        img[15] = 999999u;
        keyed[14] = 5u;
        keyed[15] = 3u;
        const uint64_t img_sig = khdays_ov_shape_sig(img, NULL, 0u);
        if (img_sig == 0u || khdays_ov_tile_class(&f, 1u, 0u, 0x10000u, img_sig != 0u) != KHDAYS_OVF_FLAGS) {
            fprintf(stderr, "FAIL: an image shape's tile is not classed by its flag\n");
            ++failures;
        }
        img[0] = 0x20000u;
        if (khdays_ov_shape_sig(img, NULL, 0u) == 0u) {
            fprintf(stderr, "FAIL: a native-fade shape's group read as keys\n");
            ++failures;
        }
        if (khdays_ov_shape_sig(keyed, NULL, 0u) != 0u) {
            fprintf(stderr, "FAIL: a keyed shape with no keys is readable\n");
            ++failures;
        }
    }
    if (failures != 0)
        return 1;
    printf("PASS: record, then change only the 3D: replay == the full walk (bit for bit without ground, within one "
           "level with it); every non-3D change marked its tiles dirty\n");
    return 0;
}
