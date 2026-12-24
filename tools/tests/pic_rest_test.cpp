/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* pic_fast (settings.ini): port/switch/shaders/onescreen_rest.comp.glsl's ko_pixel_rest, the hand-written walk
 * the picture's full tiles take instead of the generated onescreen.comp, gives every texel the reference
 * gives -- port/gfx/onescreen.h's ko_pixel_fast (hd_pic_fast on) and ko_pixel (hd_pic_fast off, over2d 1).
 * The shader's part between its `BEGIN pic_rest_host` and `END pic_rest_host` lines is compiled here as C++
 * (GLSL's uint(x)/float(x) are C++'s functional casts; its float literals carry `f`), fed the same shapes,
 * keys, sources, HD images, 3D and backdrop as the reference, and fuzzed over every effect: 3D, images and
 * their native-fade groups, round, repeat x/y, see-through, keys, shrinking taps, mirrors, force, weight, dim.
 *
 * Built with -DPIC_REST_SABOTAGE the shader's region drops the image group's flush, and this must fail.
 *
 * pic_slim_anim (pic_fast.h): the rounds whose shapes carry only the slim's allow-list bits are the class
 * that lever routes to the slim shader of an animated picture (their ground there is the flat word, which
 * is what both stubs read): they are counted on their own ("routed") and must match with zero differences.
 *
 * pic_full_fast (PICFULL; tools/tests/pic_full_fast_test.sh): built with -DPIC_FULL_FAST_CLASS the fuzz keeps to
 * the class that lever hands this walk (every shape's flags the slim's allow-list or KOF_LOWER / KOF_IMAGE: no
 * 3D, no unnamed bit), counts the texels of li tiles (pic_fast.h's khdays_pic_li_tile) by the feature they
 * carry -- a lower-screen shape, an HD image, both -- and demands zero differences from the reference there.
 *
 * Build and run (the host's clang; no game data, no GPU), from the repository root:
 *   mkdir -p build/tests && sed -n '/BEGIN pic_rest_host/,/END pic_rest_host/p' \
 *      port/switch/shaders/onescreen_rest.comp.glsl > build/tests/pic_rest_region.inc && \
 *   c++ -std=c++17 -O2 -ffp-contract=off -Wall -Wno-unused-function -Wno-unused-variable \
 *      -I port -I build/tests -o build/tests/pic_rest_test tools/tests/pic_rest_test.cpp && \
 *   build/tests/pic_rest_test
 * Sabotage (must print FAIL and exit 1): the same with -DPIC_REST_SABOTAGE.
 */
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "host/switch/pic_fast.h" /* pic_slim_anim: the routed class is KHDAYS_PIC_SLIM_FLAGS' */

typedef unsigned uint;
using std::floor;

/* --- the data both walks read ---------------------------------------------------------------------------- */
enum { SHAPES = 8, LIST_FIRST = 5, IMAGES = 3, IMAGE_AT = 16, HD_WORDS = 1 << 16 };
static uint shape_words[SHAPES * 20];
static uint list_words[64];    /* the tile's list: shape indices from LIST_FIRST */
static uint key_words[8];
static uint hd_words[HD_WORDS]; /* the HD images: each {first, w, h, 0} at image * 4, then their texels */
static uint upper_src[192][256], lower_src[192][256];
static uint test_x3d, test_backdrop;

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

/* the one source read (a texel of the 2D at scale 1), the same for both */
static uint host_source(uint lower, float x, float y)
{
    int tx = (int)floorf(x), ty = (int)floorf(y);
    tx = tx < 0 ? 0 : tx > 255 ? 255 : tx;
    ty = ty < 0 ? 0 : ty > 191 ? 191 : ty;
    return lower != 0u ? lower_src[ty][tx] : upper_src[ty][tx];
}

/* --- the shader's region, with what it reads outside it ---------------------------------------------------- */
namespace rest {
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
static uint nx_texel(uint slot)
{
    return hd_words[slot]; /* the RGBA8 slots (format bits 0): onescreen.comp's own nx_texel, copied */
}
static uint source_at(uint lower, float x, float y)
{
    return host_source(lower, x, y);
}
static uint ko_x3d(uint, uint)
{
    return test_x3d;
}
static uint ko_backdrop(uint, uint)
{
    return test_backdrop;
}
static uint ko_key(uint at)
{
    return key_words[at];
}
static uint ko_list(uint at)
{
    return list_words[at];
}
static uint nx_mark3d; /* the shader's global (the 3D mark): not compared here */
#include "pic_rest_region.inc"
} // namespace rest

/* --- the reference: gfx/onescreen.h, its shapes through the tile's list as onescreen.hlsl's KO_SHAPE --------- */
namespace ref {
#define KO_STEPS
#define KO_FN static
#define KO_SHAPE(i, w) shape_words[list_words[LIST_FIRST + (i)] * 20u + (w)]
#define KO_KEY(i) key_words[(i)]
#define KO_ASFLOAT(u) as_float(u)
#define KO_FLOOR(f) floorf(f)
#define KO_ABS(i) abs(i)
#define KO_SOURCE(lower, x, y) host_source((lower), (x), (y))
/* onescreen.hlsl's image_at */
static uint ref_image(uint image, float x, float y)
{
    const uint first = hd_words[image * 4u], w = hd_words[image * 4u + 1u], h = hd_words[image * 4u + 2u];
    if (x < 0.0f || y < 0.0f || x >= (float)w || y >= (float)h)
        return 0u;
    return hd_words[first + (uint)y * w + (uint)x];
}
#define KO_IMAGE(image, x, y) ref_image((image), (x), (y))
#define KO_X3D(at_x, at_y) test_x3d
#define KO_BACKDROP(at_x, at_y) test_backdrop
#include "gfx/onescreen.h"
} // namespace ref

/* --- fuzz ------------------------------------------------------------------------------------------------- */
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
static void put_float(uint i, uint w, float f)
{
    shape_words[i * 20u + w] = as_uint(f);
}

/* a source colour: a few colours (so keys and see-through match), holes (alpha 0) */
static uint fuzz_colour(void)
{
    const uint c = (fuzz_word() % 6u) * 0x2a1b0cu & 0xf8f8f8u;
    return fuzz_word() % 4u == 0u ? c : c | (1u + fuzz_word() % 255u) << 24;
}

static void fill_images(void)
{
    uint at = IMAGE_AT;
    for (uint image = 0; image < IMAGES; ++image) {
        const uint w = 20u + fuzz_word() % 100u, h = 20u + fuzz_word() % 100u;
        hd_words[image * 4u] = at;
        hd_words[image * 4u + 1u] = w;
        hd_words[image * 4u + 2u] = h;
        for (uint t = 0; t < w * h; ++t) {
            const uint a = fuzz_word() % 3u == 0u ? 0u : fuzz_word() % 3u == 0u ? 255u : fuzz_word() % 256u;
            hd_words[at + t] = (fuzz_word() & 0xffffffu) | a << 24;
        }
        at += w * h;
    }
}

int main(void)
{
#ifdef PIC_FULL_FAST_CLASS
    /* the li class: no KOF_3D (0x8000) -- those tiles stay the generated shader's */
    static const uint effect[] = {0x1u,   0x4u,    0x8u,    0x40u,   0x80u,    0x100u,  0x400u,
                                  0x800u, 0x2000u, 0x4000u, 0x10000u, 0x20000u};
    int li_cmp = 0, li_mismatches = 0, li_lower_texels = 0, li_image_texels = 0, li_both_texels = 0;
#else
    static const uint effect[] = {0x1u,   0x4u,    0x8u,    0x40u,   0x80u,    0x100u,  0x400u,
                                  0x800u, 0x2000u, 0x4000u, 0x8000u, 0x10000u, 0x20000u};
#endif
    int mismatches = 0, eager_mismatches = 0, failures = 0;
    int routed_cmp = 0, routed_mismatches = 0;
    int imaged = 0, groups = 0, seen_through = 0, rounded = 0, repeated = 0, tapped = 0, keyed = 0, threed = 0;
    for (int i = 0; i < 192 * 256; ++i) {
        upper_src[i / 256][i % 256] = fuzz_colour();
        lower_src[i / 256][i % 256] = fuzz_colour();
    }
    fill_images();
    for (int round = 0; round < 200000; ++round) {
        const uint n = 1u + fuzz_word() % SHAPES;
        uint rule, masters, a_upper, want, want_eager, got, prev_group = 0;
        int routed = 1;
        uint tile_flags = 0u;
        float px, py, texel;
        for (uint i = 0; i < n; ++i) {
            const float x1 = fuzz_float(-30, 300), y1 = fuzz_float(-30, 180);
            float scale_x, scale_y;
            uint flags = 0;
            memset(shape_words + i * 20u, 0, 20u * sizeof(uint));
            for (uint f = 0; f < sizeof(effect) / sizeof(effect[0]); ++f)
                if (fuzz_word() % (effect[f] == 0x8000u ? 12u : effect[f] >= 0x10000u ? 3u : 4u) == 0u)
                    flags |= effect[f];
            shape_words[i * 20u] = flags;
            tile_flags |= flags;
            if (khdays_pic_rest_flagged(flags) != 0)
                routed = 0; /* a banned bit: not the class pic_slim_anim routes to the slim */
            scale_x = fuzz_word() % 4u == 0u ? fuzz_float(1, 2) : fuzz_float(.3f, 1);
            scale_y = fuzz_word() % 3u == 0u ? scale_x : fuzz_float(.3f, 1.5f);
            put_float(i, 1, fuzz_float(-8, 200));
            put_float(i, 2, fuzz_float(-8, 150));
            put_float(i, 3, fuzz_float(1, 128));
            put_float(i, 4, fuzz_float(1, 128));
            put_float(i, 5, x1);
            put_float(i, 6, y1);
            put_float(i, 7, x1 + fuzz_float(8, 200));
            put_float(i, 8, y1 + fuzz_float(8, 150));
            put_float(i, 16, scale_x);
            put_float(i, 17, scale_y);
            put_float(i, 13, fuzz_float(0, 1));
            for (uint f = 0; f < 4; ++f)
                put_float(i, 9 + f, fuzz_word() % 3u == 0u ? 0.0f : fuzz_float(0, 24));
            if ((flags & 0x10000u) != 0u) {
                /* an image: its id, its group (neighbours often share one), the group's alpha */
                shape_words[i * 20u + 14] = fuzz_word() % IMAGES;
                prev_group = fuzz_word() % 3u == 0u ? prev_group : fuzz_word() % 4u;
                shape_words[i * 20u + 15] = prev_group;
                put_float(i, 1, fuzz_float(-10, 60));
                put_float(i, 2, fuzz_float(-10, 60));
                put_float(i, 19, fuzz_word() % 4u == 0u ? 0.0f : fuzz_float(0, 1));
            } else {
                shape_words[i * 20u + 14] = fuzz_word() % 4u;
                shape_words[i * 20u + 15] = fuzz_word() % 3u;
                put_float(i, 19, fuzz_float(0, 40));
                shape_words[i * 20u + 18] =
                    ref::ko_bgr555(upper_src[fuzz_word() % 192u][fuzz_word() % 256u]) | (fuzz_word() % 256u) << 16;
            }
            /* the list holds the shapes in a scrambled order of their indices */
            list_words[LIST_FIRST + i] = i;
        }
        for (uint i = n - 1u; i > 0u; --i) {
            const uint j = fuzz_word() % (i + 1u), t = list_words[LIST_FIRST + i];
            list_words[LIST_FIRST + i] = list_words[LIST_FIRST + j];
            list_words[LIST_FIRST + j] = t;
        }
        for (int k = 0; k < 8; ++k)
            key_words[k] = ref::ko_bgr555(upper_src[fuzz_word() % 192u][fuzz_word() % 256u]);
        test_x3d = (fuzz_word() & 0xff000000u) | (fuzz_word() & 0xffffffu);
        test_backdrop = fuzz_word() & 0xffffffu;
        rule = fuzz_word() % 5u;
        masters = fuzz_word();
        a_upper = fuzz_word() & 1u;
        px = fuzz_float(-10, 300);
        py = fuzz_float(-10, 200);
        texel = 1.0f / (float)(2u + fuzz_word() % 3u);
        rest::Params.a_upper = a_upper;
        rest::Params.rule = rule;
        rest::Params.masters = masters;

        /* what the round covers (the reference's shapes that reach the texel) */
        for (uint i = 0; i < n; ++i) {
            const uint flags = shape_words[i * 20u];
            const float x1 = as_float(shape_words[i * 20u + 5]), x2 = as_float(shape_words[i * 20u + 7]);
            const float y1 = as_float(shape_words[i * 20u + 6]), y2 = as_float(shape_words[i * 20u + 8]);
            if (!(((px >= x1 && px <= x2) || (flags & 0x40u)) && ((py >= y1 && py <= y2) || (flags & 0x80u))))
                continue;
            imaged += (flags & 0x10000u) != 0u;
            groups += (flags & 0x30000u) == 0x30000u;
            seen_through += (flags & 0x12000u) == 0x2000u;
            rounded += (flags & 0x10400u) == 0x400u;
            repeated += (flags & 0x100c0u) != 0u && (flags & 0x10000u) == 0u;
            tapped += (as_float(shape_words[i * 20u + 16]) < 1.0f) && (flags & 0x10000u) == 0u;
            keyed += shape_words[i * 20u + 15] != 0u && (flags & 0x10000u) == 0u;
            threed += (flags & 0x8000u) != 0u;
        }

        for (uint over2d = 0; over2d < 2u; ++over2d) {
            if (over2d == 0u && (test_x3d & (1u << 25)) != 0u)
                continue; /* over2d 0 says no 3D is drawn over the 2D: bit 25 clear */
            want = ref::ko_pixel_fast(px, py, texel, 0u, 0u, n, rule, masters, 171.0f, a_upper, over2d);
            got = rest::ko_pixel_rest(px, py, texel, 0u, 0u, LIST_FIRST, n, 171.0f, over2d);
            if (got != want && mismatches++ < 5)
                fprintf(stderr, "round %d over2d %u: want %06x got %06x\n", round, over2d, want, got);
            if (routed != 0) {
                ++routed_cmp;
                routed_mismatches += got != want;
            }
#ifdef PIC_FULL_FAST_CLASS
            if (khdays_pic_li_tile(1, 0u, 0, 0, tile_flags) != 0) {
                uint reach = 0u; /* the flags of the shapes that reach this texel: what the texel can carry */
                for (uint i = 0; i < n; ++i) {
                    const uint flags = shape_words[i * 20u];
                    const float x1 = as_float(shape_words[i * 20u + 5]), x2 = as_float(shape_words[i * 20u + 7]);
                    const float y1 = as_float(shape_words[i * 20u + 6]), y2 = as_float(shape_words[i * 20u + 8]);
                    if (((px >= x1 && px <= x2) || (flags & 0x40u)) && ((py >= y1 && py <= y2) || (flags & 0x80u)))
                        reach |= flags;
                }
                ++li_cmp;
                li_mismatches += got != want;
                li_lower_texels += (reach & 0x10001u) == 0x1u;
                li_image_texels += (reach & 0x10001u) == 0x10000u;
                li_both_texels += (reach & 0x10001u) == 0x10001u;
            }
#endif
        }
        /* hd_pic_fast off: onescreen.comp's eager ko_pixel, matched by the shader's over2d 1 */
        want_eager = ref::ko_pixel(px, py, texel, test_x3d, n, rule, masters, test_backdrop, 171.0f, a_upper);
        eager_mismatches += rest::ko_pixel_rest(px, py, texel, 0u, 0u, LIST_FIRST, n, 171.0f, 1u) != want_eager;
    }
    printf("pic_rest: images %d (native-fade %d), see-through %d, round %d, repeat %d, taps %d, keyed %d, 3D %d\n",
           imaged, groups, seen_through, rounded, repeated, tapped, keyed, threed);
    if (imaged < 20000 || groups < 5000 || seen_through < 5000 || rounded < 5000 || repeated < 5000 ||
        tapped < 20000 || keyed < 20000 ||
#ifdef PIC_FULL_FAST_CLASS
        threed != 0) { /* the li class has no KOF_3D shape */
#else
        threed < 2000) {
#endif
        fprintf(stderr, "FAIL: the fuzz did not cover every effect\n");
        ++failures;
    }
    if (mismatches != 0 || eager_mismatches != 0) {
        fprintf(stderr, "FAIL: %d texels differ from ko_pixel_fast's, %d from ko_pixel's\n", mismatches,
                eager_mismatches);
        ++failures;
    }
    if (routed_cmp < 5000 || routed_mismatches != 0) {
        fprintf(stderr, "FAIL: %d of the %d routed-class texels differ (the tiles pic_slim_anim routes)\n",
                routed_mismatches, routed_cmp);
        ++failures;
    }
#ifdef PIC_FULL_FAST_CLASS
    printf("pic_full_fast li class: %d texels (lower only %d, image only %d, both %d)\n", li_cmp, li_lower_texels,
           li_image_texels, li_both_texels);
    /* 15 Dec: KOF_IMAGE left the li class (pic_fast.h); the image walk stays fuzzed (same shader text) for the slim's use
     * should the class take images again, but only the lower texels are the class's coverage now */
    if (li_cmp < 20000 || li_lower_texels < 5000) {
        fprintf(stderr, "FAIL: the fuzz did not cover the li class (lower %d, image %d, both %d)\n", li_lower_texels,
                li_image_texels, li_both_texels);
        ++failures;
    }
    if (li_mismatches != 0) {
        fprintf(stderr, "FAIL: %d of the %d li-class texels differ from the generated shader's math\n", li_mismatches,
                li_cmp);
        ++failures;
    }
#endif
    if (failures != 0)
        return 1;
    printf("PASS: 200000 texels the same as onescreen.h's ko_pixel_fast and ko_pixel (%d of them the"
           " routed class pic_slim_anim sends the slim, 0 differences)\n", routed_cmp);
    return 0;
}
