/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* pic_quads (port/gfx/pic_quads.h, port/switch/shaders/picquads_math.glsl, settings.ini pic_quads): the
 * quad path's bit-exactness host test (DESIGN.md 8). The picture pass's per-texel walk (port/gfx/onescreen.h's
 * ko_pixel_at) against the quad path's CPU model (picquads_math.glsl's koq_pixel_at -- the SAME text
 * picquads.frag.glsl compiles as GLSL) on scripted and fuzzed shape lists: opaque, keyed, see-through, dim,
 * mirrored, repeated, rounded, shrunk (box-filter taps), KOF_3D, over3d, weight/fade, images, overlapping,
 * over the 3D. Every shape feature the quads take (pic_quads.h's qualify: the class (a)/(b) set of
 * DESIGN.md 2) is in the fuzz; the frames are what the GPU path would draw.
 *
 * The verdict: image-free frames are IDENTICAL (the walk's mixes are against the ground and each quad
 * recomputes them; replaces are integer-exact). Frames with KOF_IMAGE shapes differ only by the
 * framebuffer's per-draw rounding -- the walk rounds its premultiplied image stack once at the end, the
 * quads round each blend -- and the test measures the worst deviation it sees per channel and checks it
 * stays inside the stated bound (the script prints it; REPORT.md quotes the run's number).
 *
 * What the scenarios pin:
 *  - the overlap's winner (the records run the list backwards: "replace or discard, the last replace
 *    standing" IS ko_pixel_at's break): an overlap's winner must be the walk's;
 *  - hidden source texels, keyed texels and everything outside a shape: the quad discards, what is under
 *    it stands (the walk goes on / falls to the ground), and shown_count == 0 goes on the same way;
 *  - the destination's edges inclusive (px <= x2: the walk's test);
 *  - the taps' averaging with hidden taps contributing `under`, the clamp keeping the footprint in the
 *    source rectangle, mirror's axis turn, repeat's period, round's corner test BEFORE them;
 *  - KOF_DIM and KOF_WEIGHT against the ground (never the framebuffer), ko_over3d's K + F x X and its
 *    `from_a` side, KOF_3D's break, the over2d mix;
 *  - the image stack's order (earlier-listed on top), the winner erasing the images listed after it,
 *    the KOF_NATIVE_FADE run's opacity folding into its single image, the brightness rule's `from`
 *    (the winner's, the first contributing image's, the ground's -1) under all five rules;
 *  - the records' build (khdays_pic_quads_records): the ground first, every shape once, the list
 *    backwards, a too-small room answered 0;
 *  - the vertex stage's emission (picquads_rect.glsl, shared text with picquads.vert.glsl): a
 *    KOF_REPEAT_X/Y shape's quad spans the whole picture on the repeat's axis -- the 15 Dec
 *    world-selector bar (test_repeat_band): the band's texels outside the bar's destination
 *    rectangle must draw the bar, not the ground under it.
 *
 * Build and run (the host's cc; no game data, no GPU), from the repository root:
 *   tools/tests/pic_quads_test.sh
 * Sabotage (must FAIL): the same with -DPIC_QUADS_SABOTAGE (pic_quads.h's records forwards instead of
 * backwards, picquads_math.glsl's colour keys ignored) or -DPIC_QUADS_SABOTAGE_RECT (the emission
 * clipped to the destination rectangle only -- the pre-fix vertex stage) -- the script checks all are caught.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef unsigned int uint;

static int failures;

#define CHECK(c)                                                                                                   \
    do {                                                                                                           \
        if (!(c)) {                                                                                                \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                           \
            ++failures;                                                                                            \
        }                                                                                                          \
    } while (0)

/* --- the picture's sources: the two screens (alpha holes), the HD images, the 3D's word, the backdrop --- */
#define SCREEN_W 256u
#define SCREEN_H 192u
#define MAX_SHAPES 6u
#define MAX_RECORDS (MAX_SHAPES + 1u)
#define N_IMAGES 3u
#define IMG_SIDE 24u

static uint shape_words[MAX_SHAPES * 20u]; /* KO_WORDS == 20 (onescreen.h), checked in main */
static uint key_words[64];
static uint screen_words[2][SCREEN_W * SCREEN_H];
static uint image_words[N_IMAGES * IMG_SIDE * IMG_SIDE];
static uint x3d_word, backdrop_word;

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

/* the screens as the shaders read them (source_at: floor, clamped to the screen) */
static uint host_source(uint lower, float x, float y)
{
    int ix = (int)floorf(x), iy = (int)floorf(y);
    if (ix < 0)
        ix = 0;
    if (iy < 0)
        iy = 0;
    if (ix >= (int)SCREEN_W)
        ix = (int)SCREEN_W - 1;
    if (iy >= (int)SCREEN_H)
        iy = (int)SCREEN_H - 1;
    return screen_words[lower != 0u][iy * (int)SCREEN_W + ix];
}

/* the HD images as image_at reads them (onescreen_rest.comp.glsl: 0 outside, truncating both axes) */
static uint host_image(uint image, float x, float y)
{
    const uint w = IMG_SIDE, h = IMG_SIDE;
    if (image >= N_IMAGES || x < 0.0f || y < 0.0f || x >= (float)w || y >= (float)h) {
        return 0u;
    }
    return image_words[image * w * h + (uint)y * w + (uint)x];
}

static uint x3d_at_fn(uint at_x, uint at_y)
{
    /* both ground branches and both over2d bits across the picture */
    uint w = x3d_word + (at_x & 3u) * 7u + (at_y & 1u) * 256u;
    return ((at_x ^ at_y) & 1u) != 0u ? w : (w & 0x00ffffffu);
}

static uint backdrop_at_fn(uint at_x, uint at_y)
{
    return backdrop_word + (at_x & 3u) + (at_y & 3u) * 4u;
}

/* --- the walk's environment (port/gfx/onescreen.h's includer contract), the quad model, the frame check -- */
static uint walk_mark; /* the walk's fsr_mask mark at the texel: KO_MARK3D's rule, a texel marked iff
                        * its final colour came from the 3D (REPORT-quadsfsr.md) */
#define KO_MARK3D(v) (walk_mark = (v))
#define KO_STEPS /* the walk (ko_pixel_at) itself: what the model is checked against */
#define KO_FN static
#define KO_SHAPE(i, w) shape_words[(i) * KO_WORDS + (w)]
#define KO_KEY(i) key_words[(i)]
#define KO_ASFLOAT(u) as_float(u)
#define KO_FLOOR(f) floorf(f)
#define KO_ABS(i) abs(i)
#define KO_SOURCE(lower, x, y) host_source((lower), (x), (y))
#define KO_IMAGE(image, x, y) host_image((image), (x), (y))
#define KO_X3D(at_x, at_y) x3d_at_fn((at_x), (at_y))
#define KO_BACKDROP(at_x, at_y) backdrop_at_fn((at_x), (at_y))
#include "gfx/onescreen.h"

/* the quad model: the same text picquads.frag.glsl compiles, drawn as the records say */
static uint32_t test_records[MAX_RECORDS];
#define KOQ_RECORD(k) test_records[(k)]
/* the shared text spells its conversions as macros: C casts here, constructors in GLSL */
#define KOQ_F(x) ((float)(x))
#define KOQ_U(x) ((uint)(x))
#define KOQ_I(x) ((int)(x))
/* the vertex stage's emission (picquads_rect.glsl, shared text with picquads.vert.glsl): a record's
 * fragment runs only where its quad was rasterised. KOQ_RECORD_COVERS gates the model with it -- the
 * algebra alone cannot see the 15 Dec world-selector bar bug: both CPU walks reach a KOF_REPEAT_X
 * shape at every column and agree there, while the quads' quad (pre-fix: the destination rectangle
 * only) never rasterised the repeated band (shot-bar-missing.jpg). The sabotage build
 * (PIC_QUADS_SABOTAGE_RECT: the pre-fix rule) must fail test_repeat_band and the fuzz below */
static float koq_picture_w = (float)SCREEN_W, koq_picture_h = (float)SCREEN_H;
#define KOQ_WORD(i, w) shape_words[(i) * KO_WORDS + (w)]
#define KOQ_FLOAT(i, w) as_float(shape_words[(i) * KO_WORDS + (w)])
#include "switch/shaders/picquads_rect.glsl"
#define KOQ_RECORD_COVERS(s)                                                                    \
    (koq_record_rect((s), (texel), koq_picture_w, koq_picture_h),                               \
     (px) + (texel) * 0.5f >= koq_rect_x1 && (px) - (texel) * 0.5f <= koq_rect_x2 &&           \
         (py) + (texel) * 0.5f >= koq_rect_y1 && (py) - (texel) * 0.5f <= koq_rect_y2)
#include "switch/shaders/picquads_math.glsl"

/* the frame check and the records' build (pic_quads.h) */
#define KOQ_WORD(i, w) shape_words[(i) * KO_WORDS + (w)]
#define KOQ_FLOAT(i, w) as_float(shape_words[(i) * KO_WORDS + (w)])
#include "gfx/pic_quads.h"

/* --- the scenarios' pictures -------------------------------------------------------------------------------- */
static uint32_t fuzz_state = 0x9e3779b9u;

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

static void fuzz_sources(void)
{
    for (uint s = 0u; s < 2u * SCREEN_W * SCREEN_H; ++s) {
        const uint c = (fuzz_word() % 8u) * 0x211315u & 0xffffffu;
        const uint a = fuzz_word() % 5u == 0u ? 0u : (fuzz_word() % 4u == 0u ? 1u : fuzz_word() % 256u);
        screen_words[0][s] = c | a << 24;
    }
    for (uint s = 0u; s < N_IMAGES * IMG_SIDE * IMG_SIDE; ++s) {
        const uint c = (fuzz_word() % 8u) * 0x132211u & 0xffffffu;
        const uint a = fuzz_word() % 6u == 0u ? 0u : (fuzz_word() % 5u == 0u ? 1u : fuzz_word() % 256u);
        image_words[s] = c | a << 24;
    }
    /* a few exact edges the fuzz floats would never hit */
    screen_words[0][0] = 0x010203u | 0xffu << 24;
    screen_words[1][0] = 0x040506u | 1u << 24;
}

/* one shape with any feature the quads take (DESIGN.md 2's (a)/(b) set); `kind` picks the flavour */
static void fuzz_shape(uint i, uint kind)
{
    const float sx = fuzz_float((kind & 1u) != 0u ? 0.4f : 1.0f, 3.0f), sy = fuzz_float(0.5f, 3.0f);
    const float w = fuzz_float(2.0f, 30.0f), h = fuzz_float(2.0f, 30.0f);
    const float x1 = fuzz_float(-20.0f, 70.0f), y1 = fuzz_float(-15.0f, 55.0f);
    uint flags = 0u, k;
    for (k = 0u; k < KO_WORDS; ++k) {
        shape_words[i * KO_WORDS + k] = 0u;
    }
    if (fuzz_word() % 2u != 0u)
        flags |= KOF_LOWER;
    if (fuzz_word() % 3u == 0u)
        flags |= KOF_MIRROR_X;
    if (fuzz_word() % 3u == 0u)
        flags |= KOF_MIRROR_Y;
    if (fuzz_word() % 3u == 0u)
        flags |= KOF_REPEAT_X;
    if (fuzz_word() % 3u == 0u)
        flags |= KOF_REPEAT_Y;
    if (fuzz_word() % 3u == 0u)
        flags |= KOF_FORCE;
    if (fuzz_word() % 3u == 0u)
        flags |= KOF_DIM;
    if (fuzz_word() % 3u == 0u)
        flags |= KOF_WEIGHT;
    if (fuzz_word() % 4u == 0u)
        flags |= KOF_SEE_THROUGH;
    if (fuzz_word() % 5u == 0u)
        flags |= KOF_ROUND;
    if (kind == 3u) {
        flags |= KOF_3D; /* the picture's own 3D: reach, then the ground, and the walk breaks */
    } else if (kind == 2u) {
        flags |= KOF_IMAGE; /* an independent image; a fade run of its own keeps the fold exact */
        if (fuzz_word() % 2u != 0u) {
            flags |= KOF_NATIVE_FADE;
            shape_words[i * KO_WORDS + KO_IMAGE_GROUP] = 1000u + i; /* unique: a run of one image */
        }
        shape_words[i * KO_WORDS + KO_IMAGE_ALPHA] = as_uint(fuzz_float(0.0f, 1.0f));
        shape_words[i * KO_WORDS + KO_KEYS] = fuzz_word() % N_IMAGES;
    } else if (kind == 1u) {
        shape_words[i * KO_WORDS + KO_ROUND] = as_uint(fuzz_float(1.0f, 12.0f));
    }
    if ((flags & (KOF_IMAGE | KOF_3D)) == 0u) {
        const uint n_keys = fuzz_word() % 3u;
        shape_words[i * KO_WORDS + KO_KEYS] = (i * 3u) % 32u;
        shape_words[i * KO_WORDS + KO_KEY_COUNT] = n_keys;
        for (k = 0u; k < n_keys; ++k) {
            key_words[(i * 3u + k) % 64u] = fuzz_word() & 0x7fffu;
        }
    }
    shape_words[i * KO_WORDS + KO_FLAGS] = flags;
    shape_words[i * KO_WORDS + KO_SRC_X] = as_uint(fuzz_float(0.0f, 200.0f));
    shape_words[i * KO_WORDS + KO_SRC_Y] = as_uint(fuzz_float(0.0f, 150.0f));
    shape_words[i * KO_WORDS + KO_SRC_W] = as_uint(w);
    shape_words[i * KO_WORDS + KO_SRC_H] = as_uint(h);
    shape_words[i * KO_WORDS + KO_DST_X1] = as_uint(x1);
    shape_words[i * KO_WORDS + KO_DST_Y1] = as_uint(y1);
    shape_words[i * KO_WORDS + KO_DST_X2] = as_uint(x1 + w * sx);
    shape_words[i * KO_WORDS + KO_DST_Y2] = as_uint(y1 + h * sy);
    shape_words[i * KO_WORDS + KO_SCALE_X] = as_uint(sx);
    shape_words[i * KO_WORDS + KO_SCALE_Y] = as_uint(sy);
    shape_words[i * KO_WORDS + KO_OPACITY] = as_uint(fuzz_float(0.0f, 1.0f));
    shape_words[i * KO_WORDS + KO_SEE_THROUGH] = (fuzz_word() & 0x7fffu) | ((fuzz_word() % 256u) << 16);
    shape_words[i * KO_WORDS + KO_FADE] = as_uint(fuzz_float(0.0f, 8.0f));
    shape_words[i * KO_WORDS + KO_FADE + 1] = as_uint(fuzz_float(0.0f, 8.0f));
    shape_words[i * KO_WORDS + KO_FADE + 2] = as_uint(fuzz_float(0.0f, 8.0f));
    shape_words[i * KO_WORDS + KO_FADE + 3] = as_uint(fuzz_float(0.0f, 8.0f));
}

/* walk vs model at every sampled texel of the frame; mismatches beyond `slack` levels a channel are
 * failures, the rest count as the framebuffer's rounding and track the worst deviation seen */
static int compare_picture(uint count, uint rule, uint masters, float half, uint a_upper, uint over2d,
                           uint32_t scale, int *pairs, int *worst, int slack, int *rounded, int debug)
{
    int bad = 0;
    koq_picture_w = (float)SCREEN_W / (float)scale; /* the frame's DS dots: the emission's picture */
    koq_picture_h = (float)SCREEN_H / (float)scale;
    for (uint at_y = 0u; at_y < SCREEN_H; at_y += 2u) {
        for (uint at_x = 0u; at_x < SCREEN_W; at_x += 2u) {
            const float px = ((float)at_x + 0.5f) / (float)scale, py = ((float)at_y + 0.5f) / (float)scale;
            const uint under = ko_pixel_at(px, py, 1.0f / (float)scale, at_x, at_y, count, rule, masters, half,
                                           a_upper, over2d, x3d_word, backdrop_word, 0u);
            const uint quads = koq_pixel_at(px, py, 1.0f / (float)scale, at_x, at_y, count + 1u, rule, masters,
                                            half, a_upper, over2d);
            if ((walk_mark != 0u) != (koq_mark != 0u)) {
                if (failures < 8) {
                    fprintf(stderr, "FAIL mark walk %u != model %u at (%u, %u): %u shapes, rule %u\n",
                            walk_mark, koq_mark, at_x, at_y, count, rule);
                }
                ++failures;
                bad = 1;
            }
            int d = 0;
            ++*pairs;
            for (uint n = 0u; n < 3u; ++n) {
                const int v = (int)ko_channel(under, n) - (int)ko_channel(quads, n);
                if (v < 0 ? -v > d : v > d) {
                    d = v < 0 ? -v : v;
                }
            }
            if (d > *worst) {
                *worst = d;
            }
            if (under != quads) {
                if (d <= slack) {
                    ++*rounded; /* the per-draw rounding's share (the bound the test states) */
                } else {
                    if (failures < 8) {
                        fprintf(stderr,
                                "FAIL walk %08x != model %08x at (%u, %u): %u shapes, rule %u, masters %08x, "
                                "over2d %u\n",
                                under, quads, at_x, at_y, count, rule, masters, over2d);
                    }
                    if (debug) {
                        uint i2, k2;
                        for (i2 = 0u; i2 < count; ++i2) {
                            for (k2 = 0u; k2 < KO_WORDS; ++k2) {
                                fprintf(stderr, " [%u][%u]=%08x", i2, k2, shape_words[i2 * KO_WORDS + k2]);
                            }
                            fprintf(stderr, "\n");
                        }
                        debug = 0;
                    }
                    ++failures;
                    bad = 1;
                }
            }
        }
    }
    return bad;
}

/* one scripted texel: walk and model must give `want` (or deviate by <= `slack` a channel) */
static void expect_pixel(const char *what, float px, float py, float texel, uint at_x, uint at_y, uint count,
                         uint rule, uint masters, float half, uint a_upper, uint over2d, uint want, int slack)
{
    const uint under = ko_pixel_at(px, py, texel, at_x, at_y, count, rule, masters, half, a_upper, over2d,
                                   x3d_word, backdrop_word, 0u);
    uint quads;
    int d = 0;
    koq_picture_w = (float)SCREEN_W * texel; /* the frame's DS dots (texel = 1 / scale) */
    koq_picture_h = (float)SCREEN_H * texel;
    CHECK(khdays_pic_quads_records(count, test_records, MAX_RECORDS) == count + 1u);
    quads = koq_pixel_at(px, py, texel, at_x, at_y, count + 1u, rule, masters, half, a_upper, over2d);
    if ((walk_mark != 0u) != (koq_mark != 0u)) {
        fprintf(stderr, "FAIL %s: mark walk %u != model %u at (%.2f, %.2f)\n", what, walk_mark, koq_mark, px, py);
        ++failures;
    }
    for (uint n = 0u; n < 3u; ++n) {
        const int v = (int)ko_channel(under, n) - (int)ko_channel(quads, n);
        if (v < 0 ? -v > d : v > d) {
            d = v < 0 ? -v : v;
        }
    }
    if (under != quads && d > slack) {
        fprintf(stderr, "FAIL %s: walk %08x != model %08x at (%.2f, %.2f)\n", what, under, quads, px, py);
        ++failures;
    }
    if (want != 0xffffffffu && under != want) {
        fprintf(stderr, "FAIL %s: walk %08x != pinned %08x at (%.2f, %.2f)\n", what, under, want, px, py);
        ++failures;
    }
}

/* a shape's words set by hand (the scripted cases below) */
static void clear_shapes(uint count)
{
    memset(shape_words, 0, sizeof(shape_words));
    memset(key_words, 0, sizeof(key_words));
    (void)count;
}

static void set_shape(uint i, uint flags, float x1, float y1, float x2, float y2, float sx, float sy, float w,
                      float h, float src_x, float src_y)
{
    shape_words[i * KO_WORDS + KO_FLAGS] = flags;
    shape_words[i * KO_WORDS + KO_SRC_X] = as_uint(src_x);
    shape_words[i * KO_WORDS + KO_SRC_Y] = as_uint(src_y);
    shape_words[i * KO_WORDS + KO_SRC_W] = as_uint(w);
    shape_words[i * KO_WORDS + KO_SRC_H] = as_uint(h);
    shape_words[i * KO_WORDS + KO_DST_X1] = as_uint(x1);
    shape_words[i * KO_WORDS + KO_DST_Y1] = as_uint(y1);
    shape_words[i * KO_WORDS + KO_DST_X2] = as_uint(x2);
    shape_words[i * KO_WORDS + KO_DST_Y2] = as_uint(y2);
    shape_words[i * KO_WORDS + KO_SCALE_X] = as_uint(sx);
    shape_words[i * KO_WORDS + KO_SCALE_Y] = as_uint(sy);
}

/* --- the fsr_mask marks (REPORT-quadsfsr.md) ---------------------------------------------------------------- */
/* one scripted texel's mark: the walk's and the model's must agree, and the walk's must be `want`
 * (gfx/onescreen.h's KO_MARK3D: a texel is marked iff its final colour came from the 3D). The sources
 * are set by hand (the fuzz's are random): x3d_at_fn shows the 3D on the odd-parity texels only */
static void expect_mark(const char *what, float px, float py, uint at_x, uint at_y, uint count, uint want)
{
    uint walk, model;
    (void)ko_pixel_at(px, py, 1.0f, at_x, at_y, count, KOB_DEFAULT, 0x000f000fu, 20.0f, 1u, 0u, x3d_word,
                      backdrop_word, 0u);
    walk = walk_mark;
    CHECK(khdays_pic_quads_records(count, test_records, MAX_RECORDS) == count + 1u);
    (void)koq_pixel_at(px, py, 1.0f, at_x, at_y, count + 1u, KOB_DEFAULT, 0x000f000fu, 20.0f, 1u, 0u);
    model = koq_mark;
    if (walk != want) {
        fprintf(stderr, "FAIL %s: the walk's mark %u != pinned %u at (%.2f, %.2f)\n", what, walk, want, px, py);
        ++failures;
    }
    if (walk != model) {
        fprintf(stderr, "FAIL %s: mark walk %u != model %u at (%.2f, %.2f)\n", what, walk, model, px, py);
        ++failures;
    }
}

static void test_marks(void)
{
    /* the 3D's word: bit 24 set -- x3d_at_fn keeps it on the odd-parity texels only */
    x3d_word = 0x01000000u;
    backdrop_word = 0x00201020u;
    /* 1. 3D under an opaque HUD: the HUD's texel won -- no mark in it; beside the HUD the ground's own
     * 3D shows -- marked (x3d_at_fn: (5,4) and (25,24) odd parity, the 3D is there) */
    clear_shapes(1);
    set_shape(0, 0u, 0.0f, 0.0f, 20.0f, 20.0f, 1.0f, 1.0f, 20.0f, 20.0f, 1.0f, 1.0f);
    screen_words[0][4 * SCREEN_W + 5] = 0x102030u | 0xffu << 24; /* the HUD's opaque source at (5, 4) */
    expect_mark("3d under opaque hud", 5.5f, 4.5f, 5u, 4u, 1u, 0u);
    expect_mark("3d beside the hud", 25.5f, 24.5f, 25u, 24u, 1u, 1u);
    /* 2. 3D under a translucent window: the window's see-through texel mixes the 3D's colour through at
     * its opacity -- but the window's texel won, so there is no mark (KO_MARK3D's rule, line for line:
     * "a 2D shape's texel won: no 3D mark, whatever blends over it below") */
    clear_shapes(1);
    set_shape(0, KOF_SEE_THROUGH, 0.0f, 0.0f, 20.0f, 20.0f, 1.0f, 1.0f, 20.0f, 20.0f, 1.0f, 1.0f);
    screen_words[0][4 * SCREEN_W + 5] = 0x102030u | 0xffu << 24;
    shape_words[0 * KO_WORDS + KO_SEE_THROUGH] = ko_bgr555(0x102030u) | (128u << 16); /* that colour at half */
    expect_mark("3d under translucent window", 5.5f, 4.5f, 5u, 4u, 1u, 0u);
    expect_mark("3d beside the window", 25.5f, 24.5f, 25u, 24u, 1u, 1u);
    /* 3. an image over the 3D: its pixels are 2D content and clear the mark where it covers (the walk's
     * `through` drops below 1); where its own alpha is 0 (nothing of it there) or it does not reach, the
     * ground's mark stands */
    clear_shapes(1);
    set_shape(0, KOF_IMAGE, 0.0f, 0.0f, 20.0f, 20.0f, 1.0f, 1.0f, (float)IMG_SIDE, (float)IMG_SIDE, 0.0f, 0.0f);
    shape_words[0 * KO_WORDS + KO_KEYS] = 0u;
    image_words[4 * IMG_SIDE + 5] = 0x304050u | 0xffu << 24; /* the image's opaque texel at (5, 4) */
    image_words[9 * IMG_SIDE + 10] = 0x304050u;              /* alpha 0 at (10, 9): nothing of it there */
    expect_mark("image over the 3d", 5.5f, 4.5f, 5u, 4u, 1u, 0u);
    expect_mark("the image's hole keeps the mark", 10.5f, 9.5f, 10u, 9u, 1u, 1u);
    expect_mark("beside the image", 25.5f, 24.5f, 25u, 24u, 1u, 1u);
    /* 4. no 3D in the picture at all: nothing anywhere gets a mark */
    x3d_word = 0u;
    clear_shapes(1);
    set_shape(0, 0u, 0.0f, 0.0f, 20.0f, 20.0f, 1.0f, 1.0f, 20.0f, 20.0f, 1.0f, 1.0f);
    expect_mark("no 3d under the hud", 5.5f, 4.5f, 5u, 4u, 1u, 0u);
    expect_mark("no 3d beside the hud", 25.5f, 24.5f, 25u, 24u, 1u, 0u);
    x3d_word = 0x01000000u; /* the fuzz re-randomises; keep the globals sane all the same */
}

/* --- the scripted cases ------------------------------------------------------------------------------------- */
static void test_scripted(void)
{
    uint masters;
    clear_shapes(2);
    /* 1. two opaque shapes overlapping: the FIRST in the list gives the texel (the break) */
    set_shape(0, KOF_LOWER, 0.0f, 0.0f, 20.0f, 20.0f, 1.0f, 1.0f, 20.0f, 20.0f, 1.0f, 1.0f);
    set_shape(1, 0u, 0.0f, 0.0f, 20.0f, 20.0f, 1.0f, 1.0f, 20.0f, 20.0f, 1.0f, 1.0f);
    expect_pixel("overlap", 10.5f, 10.5f, 1.0f, 10u, 10u, 2u, KOB_DEFAULT, 0x000f000fu, 20.0f, 1u, 0u, 0xffffffffu, 0);
    /* 2. the destination's edges inclusive */
    expect_pixel("edge x2", 20.0f, 10.5f, 1.0f, 20u, 10u, 2u, KOB_DEFAULT, 0u, 20.0f, 1u, 0u, 0xffffffffu, 0);
    /* 3. a keyed texel: the shape shows nothing, the walk goes on */
    clear_shapes(2);
    set_shape(0, KOF_LOWER, 0.0f, 0.0f, 20.0f, 20.0f, 1.0f, 1.0f, 20.0f, 20.0f, 1.0f, 1.0f);
    shape_words[0 * KO_WORDS + KO_KEYS] = 0u;
    shape_words[0 * KO_WORDS + KO_KEY_COUNT] = 1u;
    key_words[0] = ko_bgr555(host_source(1u, 3.5f, 3.5f)); /* fx + src_x = 2.5 + 1.0 at px 2.5 */
    set_shape(1, 0u, 0.0f, 0.0f, 20.0f, 20.0f, 1.0f, 1.0f, 20.0f, 20.0f, 1.0f, 1.0f);
    expect_pixel("keyed", 2.5f, 2.5f, 1.0f, 2u, 2u, 2u, KOB_DEFAULT, 0u, 20.0f, 1u, 0u, 0xffffffffu, 0);
    /* 4. KOF_3D dimmed: the ground's colour, and the walk breaks (shape 1 does not show) */
    clear_shapes(2);
    set_shape(0, KOF_3D | KOF_DIM, 0.0f, 0.0f, 20.0f, 20.0f, 1.0f, 1.0f, 20.0f, 20.0f, 0.0f, 0.0f);
    shape_words[0 * KO_WORDS + KO_OPACITY] = as_uint(0.5f);
    set_shape(1, 0u, 0.0f, 0.0f, 20.0f, 20.0f, 1.0f, 1.0f, 20.0f, 20.0f, 1.0f, 1.0f);
    expect_pixel("3d dim", 5.5f, 5.5f, 1.0f, 5u, 5u, 2u, KOB_DEFAULT, 0u, 20.0f, 1u, 0u, 0xffffffffu, 0);
    /* 5. the image stack: an image over the winner, and one listed after the winner erased by it */
    clear_shapes(3);
    set_shape(0, KOF_IMAGE, 0.0f, 0.0f, 20.0f, 20.0f, 1.0f, 1.0f, (float)IMG_SIDE, (float)IMG_SIDE, 0.0f, 0.0f);
    shape_words[0 * KO_WORDS + KO_KEYS] = 0u;
    set_shape(1, 0u, 0.0f, 0.0f, 20.0f, 20.0f, 1.0f, 1.0f, 20.0f, 20.0f, 1.0f, 1.0f);
    set_shape(2, KOF_IMAGE, 0.0f, 0.0f, 20.0f, 20.0f, 1.0f, 1.0f, (float)IMG_SIDE, (float)IMG_SIDE, 0.0f, 0.0f);
    shape_words[2 * KO_WORDS + KO_KEYS] = 1u;
    expect_pixel("image over/under", 5.5f, 5.5f, 1.0f, 5u, 5u, 3u, KOB_DEFAULT, 0u, 20.0f, 1u, 0u, 0xffffffffu, 1);
    /* 6. KOB_OWN's `from`: the winner's screen, and -1 where the ground gives it (no images: exact) */
    clear_shapes(1);
    set_shape(0, KOF_LOWER, 0.0f, 0.0f, 20.0f, 20.0f, 1.0f, 1.0f, 20.0f, 20.0f, 1.0f, 1.0f);
    masters = 0x000f000fu;
    expect_pixel("own rule", 5.5f, 5.5f, 1.0f, 5u, 5u, 1u, KOB_OWN, masters, 20.0f, 1u, 0u, 0xffffffffu, 0);
    expect_pixel("own rule ground", 99.5f, 99.5f, 1.0f, 99u, 99u, 1u, KOB_OWN, masters, 20.0f, 1u, 0u, 0xffffffffu, 0);
    /* 7. KOB_HALVES around the half line */
    expect_pixel("halves left", 5.5f, 5.5f, 1.0f, 5u, 5u, 1u, KOB_HALVES, 0x00030002u, 10.0f, 1u, 0u, 0xffffffffu, 0);
    expect_pixel("halves right", 15.5f, 5.5f, 1.0f, 15u, 5u, 1u, KOB_HALVES, 0x00030002u, 10.0f, 1u, 0u, 0xffffffffu, 0);
}

/* the 15 Dec world-selector bar (port/ui/compositions/port_days.txt's `repeat x` shape in
 * [world-selector], shot-bar-missing.jpg): a KOF_REPEAT_X/Y shape reaches EVERY column/row
 * (port/gfx/onescreen.h's reach test) though its destination rectangle is a few dots at the
 * picture's edge -- the quads path must rasterise the whole span (picquads_rect.glsl) or the
 * repeated band shows whatever the earlier-drawn quads wrote there (the ground) */
static void test_repeat_band(void)
{
    int pairs = 0, worst = 0, rounded = 0;
    uint want;
    /* the title under the band's left, the bar (a tiny dst rect at top-left, repeated along x),
     * the label at the right */
    clear_shapes(3);
    set_shape(0, 0u, 0.0f, 8.0f, 40.0f, 20.0f, 1.0f, 1.0f, 40.0f, 12.0f, 0.0f, 0.0f);
    set_shape(1, KOF_REPEAT_X, 0.0f, 0.0f, 4.0f, 4.0f, 1.0f, 1.0f, 4.0f, 4.0f, 0.0f, 0.0f);
    set_shape(2, 0u, 200.0f, 0.0f, 240.0f, 12.0f, 1.0f, 1.0f, 40.0f, 12.0f, 0.0f, 0.0f);
    CHECK(khdays_pic_quads_qualify(3u, KOB_DEFAULT, 0u, 0u, 0u) == KHDAYS_QUADS_OK);
    /* the band's middle (x 100.5, outside the bar's dst rect) shows the bar's wrapped source: the
     * same texel as the bar's own rectangle one period away (the pin is the walk's own colour) */
    want = ko_pixel_at(0.5f, 2.0f, 1.0f, 0u, 2u, 3u, KOB_DEFAULT, 0u, 20.0f, 1u, 0u, x3d_word, backdrop_word, 0u);
    expect_pixel("repeat x band", 100.5f, 2.0f, 1.0f, 100u, 2u, 3u, KOB_DEFAULT, 0u, 20.0f, 1u, 0u, want, 0);
    expect_pixel("repeat x rect", 0.5f, 2.0f, 1.0f, 0u, 2u, 3u, KOB_DEFAULT, 0u, 20.0f, 1u, 0u, 0xffffffffu, 0);
    /* and the whole frame: the model must draw what the walk draws in the band too */
    CHECK(!compare_picture(3u, KOB_DEFAULT, 0u, 20.0f, 1u, 0u, 1u, &pairs, &worst, 0, &rounded, 1));
    /* the same bar repeated along y (KOF_REPEAT_Y reaches every row) */
    clear_shapes(3);
    set_shape(0, 0u, 0.0f, 0.0f, 12.0f, 40.0f, 1.0f, 1.0f, 12.0f, 40.0f, 0.0f, 0.0f);
    set_shape(1, KOF_REPEAT_Y, 0.0f, 0.0f, 4.0f, 4.0f, 1.0f, 1.0f, 4.0f, 4.0f, 0.0f, 0.0f);
    set_shape(2, 0u, 0.0f, 200.0f, 12.0f, 240.0f, 1.0f, 1.0f, 12.0f, 40.0f, 0.0f, 0.0f);
    CHECK(khdays_pic_quads_qualify(3u, KOB_DEFAULT, 0u, 0u, 0u) == KHDAYS_QUADS_OK);
    want = ko_pixel_at(2.0f, 0.5f, 1.0f, 2u, 0u, 3u, KOB_DEFAULT, 0u, 20.0f, 1u, 0u, x3d_word, backdrop_word, 0u);
    expect_pixel("repeat y band", 2.0f, 100.5f, 1.0f, 2u, 100u, 3u, KOB_DEFAULT, 0u, 20.0f, 1u, 0u, want, 0);
    CHECK(!compare_picture(3u, KOB_DEFAULT, 0u, 20.0f, 1u, 0u, 1u, &pairs, &worst, 0, &rounded, 1));
}

/* --- the records and the frame check ------------------------------------------------------------------------ */
static void test_records_build(void)
{
    uint32_t out[MAX_RECORDS];
    uint32_t n = khdays_pic_quads_records(3u, out, MAX_RECORDS);
    CHECK(n == 4u);
    CHECK(out[0] == KHDAYS_QUADS_GROUND);
    CHECK(out[1] == 2u && out[2] == 1u && out[3] == 0u);
    CHECK(khdays_pic_quads_records(3u, out, 3u) == 0u); /* no room: answered 0 */
}

static void test_qualify(void)
{
    clear_shapes(3);
    set_shape(0, KOF_LOWER | KOF_MIRROR_X | KOF_REPEAT_Y | KOF_FORCE | KOF_ROUND | KOF_WEIGHT | KOF_SEE_THROUGH |
                     KOF_DIM,
              0.0f, 0.0f, 20.0f, 20.0f, 1.0f, 1.0f, 20.0f, 20.0f, 0.0f, 0.0f);
    set_shape(1, KOF_3D, 0.0f, 0.0f, 20.0f, 20.0f, 1.0f, 1.0f, 20.0f, 20.0f, 0.0f, 0.0f);
    set_shape(2, KOF_IMAGE, 0.0f, 0.0f, 20.0f, 20.0f, 1.0f, 1.0f, 20.0f, 20.0f, 0.0f, 0.0f);
    CHECK(khdays_pic_quads_qualify(3u, KOB_DEFAULT, 0u, 0u, 0u) == KHDAYS_QUADS_OK);
    CHECK(khdays_pic_quads_qualify(3u, KOB_DEFAULT, 1u, 0u, 0u) == KHDAYS_QUADS_OVER2D);
    CHECK(khdays_pic_quads_qualify(3u, KOB_DEFAULT, 0u, 4u, 0u) == KHDAYS_QUADS_PIECES);
    CHECK(khdays_pic_quads_qualify(3u, KOB_DEFAULT, 0u, 0u, 1u) == KHDAYS_QUADS_PIECES);
    CHECK(khdays_pic_quads_qualify(3u, KOB_OWN, 0u, 0u, 0u) == KHDAYS_QUADS_OWN_RULE);
    shape_words[0 * KO_WORDS + KO_FLAGS] |= 0x1000u; /* a flag with no named semantics */
    CHECK(khdays_pic_quads_qualify(3u, KOB_DEFAULT, 0u, 0u, 0u) == KHDAYS_QUADS_FLAGS);
    shape_words[0 * KO_WORDS + KO_FLAGS] &= ~0x1000u;
    /* a native-fade run of two images at opacity < 1 cannot fold */
    clear_shapes(3);
    set_shape(0, KOF_IMAGE | KOF_NATIVE_FADE, 0.0f, 0.0f, 20.0f, 20.0f, 1.0f, 1.0f, 20.0f, 20.0f, 0.0f, 0.0f);
    shape_words[0 * KO_WORDS + KO_IMAGE_GROUP] = 7u;
    shape_words[0 * KO_WORDS + KO_IMAGE_ALPHA] = as_uint(0.5f);
    set_shape(1, KOF_IMAGE | KOF_NATIVE_FADE, 0.0f, 0.0f, 20.0f, 20.0f, 1.0f, 1.0f, 20.0f, 20.0f, 0.0f, 0.0f);
    shape_words[1 * KO_WORDS + KO_IMAGE_GROUP] = 7u;
    shape_words[1 * KO_WORDS + KO_IMAGE_ALPHA] = as_uint(0.5f);
    CHECK(khdays_pic_quads_qualify(2u, KOB_DEFAULT, 0u, 0u, 0u) == KHDAYS_QUADS_NATIVE_FADE);
    shape_words[0 * KO_WORDS + KO_IMAGE_ALPHA] = as_uint(1.0f); /* full opacity: the chain stays */
    CHECK(khdays_pic_quads_qualify(2u, KOB_DEFAULT, 0u, 0u, 0u) == KHDAYS_QUADS_OK);
}

/* --- the fuzz ----------------------------------------------------------------------------------------------- */
static void test_fuzz(void)
{
    int pairs = 0, image_pairs = 0, worst = 0, image_worst = 0, rounded = 0;
    for (uint round = 0u; round < 300u; ++round) {
        const uint count = fuzz_word() % (MAX_SHAPES + 1u);
        const uint rule = fuzz_word() % 5u;
        const uint over2d = fuzz_word() % 8u == 0u ? 1u : 0u;
        const uint masters = (fuzz_word() & 0xffffu) | ((fuzz_word() & 0xffffu) << 16);
        const float half = fuzz_float(0.0f, 80.0f);
        const uint a_upper = fuzz_word() % 2u;
        const uint32_t scale = 1u + fuzz_word() % 3u;
        int has_image = 0;
        for (uint i = 0u; i < count; ++i) {
            uint kind = fuzz_word() % 8u == 0u ? 3u : (fuzz_word() % 5u == 0u ? 2u : (fuzz_word() % 4u == 0u ? 1u : 0u));
            if (kind == 2u) {
                has_image = 1;
            }
            fuzz_shape(i, kind);
        }
        /* only the frames the GPU path would draw (pic_quads.h's qualify) are compared */
        if (khdays_pic_quads_qualify(count, rule, over2d, 0u, 0u) != KHDAYS_QUADS_OK) {
            continue;
        }
        if (khdays_pic_quads_records(count, test_records, MAX_RECORDS) != count + 1u) {
            CHECK(0 && "records");
            continue;
        }
        CHECK(test_records[0] == KHDAYS_QUADS_GROUND);
        {
            int before = pairs, w = 0;
            const int bad =
                compare_picture(count, rule, masters, half, a_upper, over2d, scale, &pairs, &w,
                                has_image ? 1 : 0, &rounded, !has_image);
            if (has_image) {
                image_pairs += pairs - before;
                if (w > image_worst) {
                    image_worst = w;
                }
            } else {
                CHECK(!bad); /* image-free frames: identical, no exceptions */
            }
            if (w > worst) {
                worst = w;
            }
        }
    }
    printf("pic_quads_test: %d texels compared, %d rounded by the per-draw image blend, worst deviation "
           "%d levels (%d with images, worst %d)\n",
           pairs, rounded, worst, image_pairs, image_worst);
    CHECK(image_worst <= 1); /* the framebuffer's per-draw rounding: within 1 level a channel */
}

int main(void)
{
    CHECK(KO_WORDS == 20u); /* shape_words' fixed stride */
    fuzz_sources();
    x3d_word = 0x2f010203u;
    backdrop_word = 0x0a0b0cu;
    test_records_build();
    test_qualify();
    test_scripted();
    test_marks();
    test_repeat_band();
    test_fuzz();
    if (failures != 0) {
        printf("pic_quads_test: FAIL (%d)\n", failures);
        return 1;
    }
    printf("pic_quads_test: PASS\n");
    return 0;
}
