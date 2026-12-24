/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* pic_raster (port/gfx/onescreen_raster.h, settings.ini pic_raster): the quad path's bit-exactness host
 * test (PLAN step 2, the GHOST lesson). The picture pass's per-texel walk (port/gfx/onescreen.h's
 * ko_pixel_at) against the quad path's CPU model (onescreen_raster.h's ko_raster_pixel_at) on scripted and
 * fuzzed shape lists: every texel identical. The class the quads take is the lean tile's own (split_tiles'
 * plain in onescreen_deko3d.c): no flag but KOF_LOWER, no colour keys, not shrunk (scale >= 1), over2d 0 --
 * every other kind (mirror, repeat, round, weight, see-through, dim, 3D, image, native fade, keys) stays on
 * today's compute pass and never enters the records, so the model is only ever asked what it draws.
 *
 * What the scenarios pin:
 *  - overlaps: the records run the shape list backwards, so "replace or discard, the last replace standing"
 *    IS the walk's "first shape shown gives the texel" (its break) -- an overlap's winner must be the same;
 *  - invisible texels (source alpha 0) and texels outside a shape: the quad discards, what is under it
 *    stands (the walk goes on / falls to the ground);
 *  - the destination's edges inclusive (px <= x2: the walk's test, the quad's vertex slack's job on the GPU);
 *  - KOF_LOWER and a_upper on both sides (the over3d mix's side), the 3D's shown/hidden word, the rule's
 *    five forms and both masters, x3d/backdrop given and lazily read;
 *  - the GHOST scenario: a box moving over frames and then vanishing -- each frame's records rebuilt, each
 *    frame bit-for-bit, nothing kept from the frame before;
 *  - the records' build (khdays_onescreen_raster_records): the ground first, the lean tiles' plain shapes
 *    once each, the list backwards, piece ids never, room too small answered 0.
 *
 * Build and run (the host's cc; no game data, no GPU), from the repository root:
 *   tools/tests/pic_raster_test.sh
 * or by hand:
 *   mkdir -p build/tests && cc -std=c11 -O2 -Wall -Wextra -I port -I port/host/switch \
 *      -o build/tests/pic_raster_test tools/tests/pic_raster_test.c && build/tests/pic_raster_test
 * Sabotage (must print FAIL and exit 1): the same with -DPIC_RASTER_SABOTAGE (onescreen_raster.h's two
 * hooks: the records forwards instead of backwards, an invisible texel drawn instead of the discard) --
 * the script checks both are caught.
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

/* --- the picture's sources: the two screens (alpha holes), the 3D's word, the backdrop's ------------------- */
#define SCREEN_W 256u
#define SCREEN_H 192u
#define MAX_SHAPES 8u
#define MAX_RECORDS (MAX_SHAPES + 1u)

static uint shape_words[MAX_SHAPES * 20u];
static uint key_words[64];
static uint screen_words[2][SCREEN_W * SCREEN_H];
static uint x3d_word, backdrop_word; /* the lazy reads' words (KO_X3D/KO_BACKDROP) */
static int x3d_reads, backdrop_reads; /* ... and how often they were taken (the lazy path's truth) */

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

/* the sources as the shaders read them: floor, clamped to the screen (gen-switch-compute.py's source_at) */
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

static uint x3d_at_fn(uint at_x, uint at_y)
{
    ++x3d_reads;
    return ((at_x ^ at_y) & 1u) != 0u ? x3d_word : (x3d_word & 0xffffffu) | ((x3d_word >> 24u) << 24u);
}

static uint backdrop_at_fn(uint at_x, uint at_y)
{
    ++backdrop_reads;
    return backdrop_word + (at_x & 3u) + (at_y & 3u) * 4u;
}

/* --- the walk's environment (port/gfx/onescreen.h's includer contract), then the two under test ------------ */
#define KO_STEPS /* the walk (ko_pixel_at) itself: what the model is checked against */
#define KO_FN static
#define KO_SHAPE(i, w) shape_words[(i)*20u + (w)]
#define KO_KEY(i) key_words[(i)]
#define KO_ASFLOAT(u) as_float(u)
#define KO_FLOOR(f) floorf(f)
#define KO_ABS(i) abs(i)
#define KO_SOURCE(lower, x, y) host_source((lower), (x), (y))
#define KO_IMAGE(image, x, y) 0u /* the quads take no image kind (KOF_IMAGE never enters the records) */
#define KO_X3D(at_x, at_y) x3d_at_fn((at_x), (at_y))
#define KO_BACKDROP(at_x, at_y) backdrop_at_fn((at_x), (at_y))
#include "gfx/onescreen.h"
#include "gfx/onescreen_raster.h"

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
    /* a few exact edges the fuzz floats would never hit */
    screen_words[0][0] = 0x010203u | 0xffu << 24;
    screen_words[1][0] = 0x040506u | 1u << 24;
}

/* one plain shape (split_tiles' class): flags 0 or KOF_LOWER, no keys, scales >= 1 */
static void fuzz_shape(uint i)
{
    const float sx = fuzz_float(1.0f, 6.0f), sy = fuzz_float(1.0f, 6.0f);
    const float w = fuzz_float(1.0f, 40.0f), h = fuzz_float(1.0f, 40.0f);
    const float x1 = fuzz_float(-40.0f, 240.0f), y1 = fuzz_float(-30.0f, 170.0f);
    uint k;
    for (k = 0u; k < 20u; ++k) {
        shape_words[i * 20u + k] = 0u;
    }
    shape_words[i * 20u + KO_FLAGS] = fuzz_word() % 2u != 0u ? KOF_LOWER : 0u;
    shape_words[i * 20u + KO_SRC_X] = as_uint(fuzz_float(0.0f, 200.0f));
    shape_words[i * 20u + KO_SRC_Y] = as_uint(fuzz_float(0.0f, 150.0f));
    shape_words[i * 20u + KO_SRC_W] = as_uint(w);
    shape_words[i * 20u + KO_SRC_H] = as_uint(h);
    shape_words[i * 20u + KO_DST_X1] = as_uint(x1);
    shape_words[i * 20u + KO_DST_Y1] = as_uint(y1);
    shape_words[i * 20u + KO_DST_X2] = as_uint(x1 + w * sx);
    shape_words[i * 20u + KO_DST_Y2] = as_uint(y1 + h * sy);
    shape_words[i * 20u + KO_SCALE_X] = as_uint(sx);
    shape_words[i * 20u + KO_SCALE_Y] = as_uint(sy);
}

/* the records the quad path draws for a list of `count` shapes at 0..count-1: the ground, then the list
 * backwards (onescreen_raster.h's draw order -- built by hand here so the fuzz is about the pixels) */
static uint32_t whole_records(uint count, uint32_t *records)
{
    uint32_t n = 0u, i;
    records[n++] = KHDAYS_RASTER_GROUND;
    for (i = count; i-- > 0u;) {
        records[n++] = i;
    }
    return n;
}

static void compare_picture(uint count, const uint32_t *records, uint32_t record_n, uint rule, uint masters,
                            float half, uint a_upper, int given, int *pairs)
{
    for (uint at_y = 0u; at_y < SCREEN_H; at_y += 3u) {
        for (uint at_x = 0u; at_x < SCREEN_W; at_x += 3u) {
            const float px = ((float)at_x + 0.5f) / 3.0f, py = ((float)at_y + 0.5f) / 3.0f;
            const uint under = ko_pixel_at(px, py, 1.0f / 3.0f, at_x, at_y, count, rule, masters, half, a_upper,
                                           0u, x3d_word, backdrop_word, (uint)given);
            const uint quads = ko_raster_pixel_at(px, py, at_x, at_y, records, record_n, rule, masters, half,
                                                  a_upper, x3d_word, backdrop_word, (uint)given);
            ++*pairs;
            if (under != quads) {
                if (failures < 8) {
                    fprintf(stderr,
                            "FAIL walk %08x != model %08x at (%u, %u): %u shapes, rule %u, masters %08x, "
                            "half %.1f, a_upper %u, given %d\n",
                            under, quads, at_x, at_y, count, rule, masters, half, a_upper, given);
                }
                ++failures;
            }
        }
    }
}

/* every plain-class list over every rule side: the walk and the quad model must agree at every texel */
static void test_walk_parity(void)
{
    uint32_t records[MAX_RECORDS];
    int pairs = 0;
    for (uint round = 0u; round < 40u; ++round) {
        const uint count = fuzz_word() % (MAX_SHAPES + 1u);
        for (uint i = 0u; i < count; ++i) {
            fuzz_shape(i);
        }
        x3d_word = fuzz_word() & 0xffffffu | ((fuzz_word() % 2u != 0u ? 1u : 0u) | (fuzz_word() % 32u << 1)) << 24;
        backdrop_word = fuzz_word() & 0xffffffu;
        {
            const uint32_t record_n = whole_records(count, records);
            const uint rule = fuzz_word() % 5u;
            const uint masters = (fuzz_word() & 0x7fffu) | ((fuzz_word() & 0x7fffu) << 16);
            const float half = fuzz_float(60.0f, 200.0f);
            compare_picture(count, records, record_n, rule, masters, half, fuzz_word() % 2u, 1, &pairs);
            compare_picture(count, records, record_n, rule, masters, half, fuzz_word() % 2u, 0, &pairs);
        }
    }
    fprintf(stderr, "pic_raster_test: the walk and the quad model agree at %d texels\n", pairs);
}

/* the destination's edges inclusive (the walk's px <= x2): the four sides must take the shape */
static void test_edges(void)
{
    uint32_t records[MAX_RECORDS];
    uint32_t record_n;
    int pairs = 0;
    for (uint i = 0u; i < 20u; ++i) {
        shape_words[i] = 0u;
    }
    shape_words[KO_FLAGS] = 0u;
    shape_words[KO_SRC_X] = as_uint(1.0f);
    shape_words[KO_SRC_Y] = as_uint(1.0f);
    shape_words[KO_SRC_W] = as_uint(4.0f);
    shape_words[KO_SRC_H] = as_uint(4.0f);
    shape_words[KO_DST_X1] = as_uint(10.0f);
    shape_words[KO_DST_Y1] = as_uint(10.0f);
    shape_words[KO_DST_X2] = as_uint(20.0f);
    shape_words[KO_DST_Y2] = as_uint(20.0f);
    shape_words[KO_SCALE_X] = as_uint(1.0f);
    shape_words[KO_SCALE_Y] = as_uint(1.0f);
    {
        record_n = whole_records(1u, records);
        static const float at[][2] = {{10.0f, 10.0f}, {20.0f, 20.0f}, {10.0f, 20.0f}, {20.0f, 10.0f},
                                      {9.99f, 15.0f}, {20.01f, 15.0f}, {15.0f, 9.99f}, {15.0f, 20.01f}};
        for (uint k = 0u; k < sizeof(at) / sizeof(at[0]); ++k) {
            const uint under = ko_pixel_at(at[k][0], at[k][1], 1.0f / 3.0f, (uint)(at[k][0] * 3.0f),
                                           (uint)(at[k][1] * 3.0f), 1u, 0u, 0x4210u, 128.0f, 0u, 0u, x3d_word,
                                           backdrop_word, 1u);
            const uint quads = ko_raster_pixel_at(at[k][0], at[k][1], (uint)(at[k][0] * 3.0f),
                                                  (uint)(at[k][1] * 3.0f), records, record_n, 0u, 0x4210u, 128.0f,
                                                  0u, x3d_word, backdrop_word, 1u);
            ++pairs;
            CHECK(under == quads);
        }
    }
    /* the inside takes the shape, the outside the ground: the test is only true if both do */
    CHECK(ko_raster_pixel_at(15.0f, 15.0f, 45u, 45u, records, record_n, 0u, 0u, 128.0f, 0u, x3d_word,
                             backdrop_word, 1u) ==
          ko_pixel_at(15.0f, 15.0f, 1.0f / 3.0f, 45u, 45u, 1u, 0u, 0u, 128.0f, 0u, 0u, x3d_word, backdrop_word, 1u));
    fprintf(stderr, "pic_raster_test: the edges agree at %d texels\n", pairs);
}

/* the GHOST scenario: a plain box moving over frames and then gone. Each frame's records are rebuilt from
 * the tile lists; the picture is never kept -- the vanishing box's texels must fall to the ground at once,
 * bit for bit with the walk's */
static void test_ghost_box(void)
{
    uint32_t scratch[MAX_SHAPES], records[MAX_RECORDS];
    int pairs = 0;
    for (int frame = -1; frame < 6; ++frame) {
        const uint count = frame < 0 ? 0u : (frame < 4 ? 1u : 0u); /* frame 4 on: the box is gone */
        /* tiles_x 3 (three tiles in a row): the ranges' words first (tiles + 1 a range table), the ids
         * after them -- the box in tile 1 and tile 2 both (it straddles), no piece ever */
        uint32_t bins[10] = {8u, 8u, 9u, 10u, 10u, 10u, 10u, 10u, 0u, 0u};
        uint32_t lean[3];
        if (count == 0u) {
            bins[1] = bins[2] = 8u; /* no shape in any tile */
        }
        for (uint i = 0u; i < 20u; ++i) {
            shape_words[i] = 0u;
        }
        if (count != 0u) {
            const float x1 = 30.0f + (float)frame * 17.0f, y1 = 60.0f + (float)frame * 5.0f;
            shape_words[KO_SRC_X] = as_uint(2.0f);
            shape_words[KO_SRC_Y] = as_uint(2.0f);
            shape_words[KO_SRC_W] = as_uint(20.0f);
            shape_words[KO_SRC_H] = as_uint(12.0f);
            shape_words[KO_DST_X1] = as_uint(x1);
            shape_words[KO_DST_Y1] = as_uint(y1);
            shape_words[KO_DST_X2] = as_uint(x1 + 20.0f * 2.0f);
            shape_words[KO_DST_Y2] = as_uint(y1 + 12.0f * 2.0f);
            shape_words[KO_SCALE_X] = as_uint(2.0f);
            shape_words[KO_SCALE_Y] = as_uint(2.0f);
        }
        lean[0] = 0u | (0u << 16);
        lean[1] = 1u | (0u << 16);
        lean[2] = 2u | (0u << 16);
        {
            const uint32_t record_n =
                khdays_onescreen_raster_records(bins, 3u, lean, 3u, count, scratch, records, MAX_RECORDS);
            CHECK(record_n == (count != 0u ? 2u : 1u)); /* the ground, the box once (deduped over its tiles) */
            compare_picture(count, records, record_n, 0u, 0x4210u, 128.0f, 0u, 1, &pairs);
        }
    }
    fprintf(stderr, "pic_raster_test: the moving/vanishing box agrees at %d texels\n", pairs);
}

/* the records' build: the ground first, the lean tiles' plain shapes once each, the shape list backwards */
static void test_records(void)
{
    uint32_t scratch[8], out[8];
    uint32_t n;
    /* 3 tiles in a row (tiles_x 3): tile 0 one shape (id 3), tile 1 none, tile 2 one shape (id 5) and
     * one piece (id 7) -- the ranges' words first (tiles + 1 a range table), the ids after them */
    static const uint32_t bins[] = {
        8u, 9u, 9u, 10u,  /* the shape ranges: 1, 0, 1 shapes */
        11u, 11u, 11u, 12u, /* the piece ranges: 0, 0, 1 pieces */
        3u, 5u, /* the shape ids (positions 8 and 9) */
        7u      /* the piece id (position 11): >= shape_count 6, never a record */
    };
    static const uint32_t lean[] = {0u, 1u, 2u};
    /* the pieces' ids are never records and a shape over two tiles is one record: the list backwards */
    n = khdays_onescreen_raster_records(bins, 3u, lean, 3u, 6u, scratch, out, 8u);
    CHECK(n == 3u);
    CHECK(out[0] == KHDAYS_RASTER_GROUND);
    CHECK(out[1] == 5u); /* the list backwards: 5 before 3 */
    CHECK(out[2] == 3u);
    /* room too small: answered 0, never half a list */
    CHECK(khdays_onescreen_raster_records(bins, 3u, lean, 3u, 6u, scratch, out, 2u) == 0u);
    /* no lean tiles: just the ground */
    n = khdays_onescreen_raster_records(bins, 3u, lean, 0u, 6u, scratch, out, 8u);
    CHECK(n == 1u);
    CHECK(out[0] == KHDAYS_RASTER_GROUND);
    /* the order's contract, future steps' whole: two plain shapes over two lean tiles whose quads overlap
     * at a texel -- the records draw the list backwards, so the list's first shown shape is the last
     * replace standing (the walk's break), and the pixels prove it */
    {
        /* 2 tiles in a row (tiles_x 2): tile 0 shape 0, tile 1 shape 1, no pieces */
        uint32_t list_bins[] = {6u, 7u, 8u, 8u, 8u, 8u, 0u, 1u};
        uint32_t two_lean[] = {0u, 1u};
        uint32_t records[4];
        for (uint i = 0u; i < 40u; ++i) {
            shape_words[i] = 0u;
        }
        /* both plain and the same whole-picture place: at a texel both show, shape 0 (the list's first)
         * must win -- the walk's first-shown, the quads' last replace standing */
        for (uint s = 0u; s < 2u; ++s) {
            shape_words[s * 20u + KO_SRC_X] = as_uint(0.0f);
            shape_words[s * 20u + KO_SRC_Y] = as_uint(0.0f);
            shape_words[s * 20u + KO_SRC_W] = as_uint(256.0f);
            shape_words[s * 20u + KO_SRC_H] = as_uint(192.0f);
            shape_words[s * 20u + KO_DST_X1] = as_uint(0.0f);
            shape_words[s * 20u + KO_DST_Y1] = as_uint(0.0f);
            shape_words[s * 20u + KO_DST_X2] = as_uint(256.0f);
            shape_words[s * 20u + KO_DST_Y2] = as_uint(192.0f);
            shape_words[s * 20u + KO_SCALE_X] = as_uint(1.0f);
            shape_words[s * 20u + KO_SCALE_Y] = as_uint(1.0f);
        }
        fuzz_sources(); /* the holes make the two shapes both shown only where both are visible */
        n = khdays_onescreen_raster_records(list_bins, 2u, two_lean, 2u, 2u, scratch, records, 4u);
        CHECK(n == 3u);
        CHECK(records[1] == 1u && records[2] == 0u); /* the list backwards */
        {
            int pairs = 0;
            compare_picture(2u, records, n, 0u, 0u, 128.0f, 0u, 1, &pairs);
            CHECK(pairs != 0);
        }
    }
}

int main(void)
{
    fuzz_sources();
    x3d_word = 0x010203u | (1u | 8u << 1) << 24;
    backdrop_word = 0x405060u;
    test_walk_parity();
    test_edges();
    test_ghost_box();
    test_records();
    if (failures != 0) {
        fprintf(stderr, "pic_raster_test: FAIL (%d)\n", failures);
        return 1;
    }
    printf("pic_raster_test: PASS\n");
    return 0;
}
