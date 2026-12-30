/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* fsr_mask's CPU model (FSRMASK), two halves:
 *  (1) the picture pass's mark (port/gfx/onescreen.h with KO_MARK3D defined, as the shaders do): a picture
 *      with a 3D region (the ground's 3D, and a KOF_3D shape showing it) and a 2D HUD region (a plain
 *      shape, an image composite, blends) is marked 1 where the final colour is the 3D's own and 0 where
 *      any 2D shows -- dimmed 3D counts as the 3D's, a half-covering blend does not.
 *  (2) the present's masked grow (present_fsr_mask.frag.glsl's math, restated): on a picture with a 3D
 *      region and a 2D HUD region the masked grow must equal EASU + the light RCAS on the 3D region's
 *      output pixels and the plain bilinear on the 2D region's. Two sabotages must FAIL that check: the
 *      mask ignored (EASU everywhere) and the mask inverted. Exit 0 when the model and both sabotage
 *      detectors hold. tools/tests/fsr_mask_test.sh runs it. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../port/gfx/onescreen.h" /* the KOF_* and KO_* words alone (no KO_STEPS) */

static int fails;
static void check(int ok, const char *what)
{
    if (!ok) {
        printf("fsr_mask_test: %s\n", what);
        ++fails;
    }
}

/* --- (1) the mark: a tiny harness around gfx/onescreen.h, as port/tests/onescreen_test.c's ---------- */
typedef unsigned uint;
static uint shape_words[8][KO_WORDS];
static uint key_words[8];
static uint ko_test_x3d, ko_test_backdrop;
static float as_float(uint u)
{
    float f;
    memcpy(&f, &u, sizeof(f));
    return f;
}
static void put_float(uint *w, int at, float f)
{
    memcpy(&w[at], &f, sizeof(f));
}
static uint source(uint lower, float x, float y)
{
    (void)lower;
    (void)x;
    (void)y;
    return 0xff102030u; /* an opaque 2D texel: shown over the 3D (alpha 0 would fall to the ground) */
}
static uint image_sample(uint image, float x, float y)
{
    (void)image;
    (void)x;
    (void)y;
    return 0x804020c0u; /* a half-transparent grey */
}
static uint nx_mark3d;

#define KO_STEPS
#define KO_FN static inline
#define KO_SHAPE(i, w) shape_words[(i)][(w)]
#define KO_KEY(i) key_words[(i)]
#define KO_ASFLOAT(u) as_float((u))
#define KO_FLOOR(f) floorf(f)
#define KO_ABS(i) abs(i)
#define KO_SOURCE(lower, x, y) source((lower), (x), (y))
#define KO_IMAGE(image, x, y) image_sample((image), (x), (y))
#define KO_X3D(at_x, at_y) ko_test_x3d
#define KO_BACKDROP(at_x, at_y) ko_test_backdrop
#define KO_MARK3D(v) (nx_mark3d = (v))
#include "../../port/gfx/onescreen.h"

/* one shape of the plain class at 0,0..2,2 (a HUD panel over the pixel at 1,1) */
static void plain_shape(void)
{
    memset(shape_words, 0, sizeof(shape_words));
    put_float(shape_words[0], KO_SRC_X, 0.0f);
    put_float(shape_words[0], KO_SRC_Y, 0.0f);
    put_float(shape_words[0], KO_SRC_W, 2.0f);
    put_float(shape_words[0], KO_SRC_H, 2.0f);
    put_float(shape_words[0], KO_DST_X1, 0.0f);
    put_float(shape_words[0], KO_DST_Y1, 0.0f);
    put_float(shape_words[0], KO_DST_X2, 2.0f);
    put_float(shape_words[0], KO_DST_Y2, 2.0f);
    put_float(shape_words[0], KO_SCALE_X, 1.0f);
    put_float(shape_words[0], KO_SCALE_Y, 1.0f);
}

static uint mark_at(uint x3d, uint backdrop, uint shapes, uint over2d)
{
    nx_mark3d = 0xdeadbeefu;
    ko_test_x3d = x3d;
    ko_test_backdrop = backdrop;
    ko_pixel_fast(1.0f, 1.0f, 1.0f, 0u, 0u, shapes, KOB_DEFAULT, 0u, 1.0f, 1u, over2d);
    return nx_mark3d;
}

static void mark_model(void)
{
    const uint three_d = 0x010203u | (1u << 24); /* the 3D shows here */
    const uint backdrop = 0x402010u;             /* the frame's backdrop */
    plain_shape();
    /* the ground: the 3D where it shows (1), the backdrop elsewhere (0) */
    check(mark_at(three_d, backdrop, 0u, 0u) == 1u, "ground's 3D is not marked");
    check(mark_at(three_d & 0xffffffu, backdrop, 0u, 0u) == 0u, "the backdrop is marked");
    /* a plain 2D shape over it: 2D's texel, never marked (the lean and walk passes agree, line for line) */
    check(mark_at(three_d, backdrop, 1u, 0u) == 0u, "a 2D shape's texel is marked");
    /* a KOF_3D shape showing the 3D (dim allowed): the 3D's own texel */
    shape_words[0][KO_FLAGS] = KOF_3D;
    check(mark_at(three_d, backdrop, 1u, 0u) == 1u, "a KOF_3D shape's 3D is not marked");
    shape_words[0][KO_FLAGS] = KOF_3D | KOF_DIM;
    put_float(shape_words[0], KO_OPACITY, 0.5f);
    check(mark_at(three_d, backdrop, 1u, 0u) == 1u, "a dimmed KOF_3D shape's 3D is not marked");
    shape_words[0][KO_FLAGS] = KOF_3D;
    check(mark_at(three_d & 0xffffffu, backdrop, 1u, 0u) == 0u,
          "a KOF_3D shape over the backdrop is marked");
    /* over2d: a 3D drawn over all the 2D (bit 25) -- marked where it covers the texel whole (its alpha
     * 31) and the 3D shows; a half-covering blend leaves 2D in the texel and is not marked */
    plain_shape();
    check(mark_at(three_d | (1u << 25) | (16u << 26), backdrop, 1u, 1u) == 0u,
          "a half-covering 3D over 2D is marked");
    check(mark_at(three_d | (1u << 25) | (31u << 26), backdrop, 1u, 1u) == 1u,
          "a whole-covering 3D over 2D is not marked");
    check(mark_at((three_d & ~(1u << 24)) | (1u << 25) | (31u << 26), backdrop, 1u, 1u) == 0u,
          "a whole-covering 3D over 2D is marked where no 3D shows");
    /* an image composite covers part of the texel: 2D content, not marked */
    shape_words[0][KO_FLAGS] = KOF_IMAGE;
    put_float(shape_words[0], KO_IMAGE_ALPHA, 1.0f);
    check(mark_at(three_d, backdrop, 1u, 0u) == 0u, "an image composite is marked");
}

/* --- (2) the masked grow: present_fsr_mask.frag.glsl's math, restated ------------------------------- */
#define GW 32 /* the source picture's texels: the left half a 3D region, the right half a 2D HUD region */
#define GH 24
static float pic_r[GH][GW], pic_g[GH][GW], pic_b[GH][GW];
static int pic_mark[GH][GW];

static void picture(void)
{
    for (int y = 0; y < GH; ++y) {
        for (int x = 0; x < GW; ++x) {
            if (x < GW / 2) { /* the 3D: a hard checkerboard, where EASU and bilinear differ */
                const int v = ((x + y) & 1) != 0 ? 255 : 0;
                pic_r[y][x] = pic_g[y][x] = pic_b[y][x] = (float)v;
                pic_mark[y][x] = 1;
            } else { /* the 2D HUD: hard-edged stripes (text's kind of contrast), never marked */
                const int v = ((y >> 1) & 1) != 0 ? 220 : 40;
                pic_r[y][x] = (float)v;
                pic_g[y][x] = (float)(255 - v);
                pic_b[y][x] = 80.0f;
                pic_mark[y][x] = 0;
            }
        }
    }
}

static void tap(int x, int y, float out[3])
{
    if (x < 0)
        x = 0;
    if (y < 0)
        y = 0;
    if (x >= GW)
        x = GW - 1;
    if (y >= GH)
        y = GH - 1;
    out[0] = pic_r[y][x];
    out[1] = pic_g[y][x];
    out[2] = pic_b[y][x];
}

static float luma(const float c[3])
{
    return c[2] * 0.5f + (c[0] * 0.5f + c[1]);
}

static void bilinear(float u, float v, float out[3])
{
    const float fx = u * (float)GW - 0.5f, fy = v * (float)GH - 0.5f;
    const int x0 = (int)floorf(fx), y0 = (int)floorf(fy);
    const float sx = fx - (float)x0, sy = fy - (float)y0;
    for (int n = 0; n < 3; ++n) {
        float c00[3], c10[3], c01[3], c11[3], a, b;
        tap(x0, y0, c00);
        tap(x0 + 1, y0, c10);
        tap(x0, y0 + 1, c01);
        tap(x0 + 1, y0 + 1, c11);
        a = c00[n] + (c10[n] - c00[n]) * sx;
        b = c01[n] + (c11[n] - c01[n]) * sx;
        out[n] = a + (b - a) * sy;
    }
}

static void easu_set(float dir[2], float *len, float w, float la, float lb, float lc, float ld, float le)
{
    float dc = ld - lc, cb = lc - lb;
    float len_x = 1.0f / fmaxf(fmaxf(fabsf(dc), fabsf(cb)), 1.0f / 32768.0f);
    float dir_x = ld - lb;
    dir[0] += dir_x * w;
    len_x = fminf(fmaxf(fabsf(dir_x) * len_x, 0.0f), 1.0f);
    *len += len_x * len_x * w;
    {
        float ec = le - lc, ca = lc - la;
        float len_y = 1.0f / fmaxf(fmaxf(fabsf(ec), fabsf(ca)), 1.0f / 32768.0f);
        float dir_y = le - la;
        dir[1] += dir_y * w;
        len_y = fminf(fmaxf(fabsf(dir_y) * len_y, 0.0f), 1.0f);
        *len += len_y * len_y * w;
    }
}

static void easu_tap(float ac[3], float *aw, const float off[2], const float dir[2], const float len[2], float lob,
                     float clp, const float c[3])
{
    const float v0 = off[0] * dir[0] + off[1] * dir[1], v1 = off[0] * -dir[1] + off[1] * dir[0];
    const float d2 = fminf(v0 * v0 * len[0] * len[0] + v1 * v1 * len[1] * len[1], clp);
    float wb = 2.0f / 5.0f * d2 - 1.0f;
    float wa = lob * d2 - 1.0f;
    float w;
    wb *= wb;
    wa *= wa;
    wb = 25.0f / 16.0f * wb - (25.0f / 16.0f - 1.0f);
    w = wb * wa;
    for (int n = 0; n < 3; ++n)
        ac[n] += c[n] * w;
    *aw += w;
}

/* EASU + the light RCAS (the shader's, both functions) at the output pixel's place */
static void easu_rcas(float u, float v, float out[3])
{
    const float ppx = u * (float)GW - 0.5f, ppy = v * (float)GH - 0.5f;
    const float fx = floorf(ppx), fy = floorf(ppy);
    const float pp[2] = {ppx - fx, ppy - fy};
    const int px = (int)fx, py = (int)fy;
    float c[12][3], l[12];
    static const int at[12][2] = {{0, -1}, {1, -1}, {-1, 0}, {0, 0}, {1, 0}, {2, 0},
                                  {-1, 1}, {0, 1},  {1, 1},  {2, 1}, {0, 2}, {1, 2}};
    for (int t = 0; t < 12; ++t) {
        tap(px + at[t][0], py + at[t][1], c[t]);
        l[t] = luma(c[t]);
    }
    float dir[2] = {0.0f, 0.0f}, len = 0.0f;
    easu_set(dir, &len, (1.0f - pp[0]) * (1.0f - pp[1]), l[0], l[2], l[3], l[4], l[7]);
    easu_set(dir, &len, pp[0] * (1.0f - pp[1]), l[1], l[3], l[4], l[5], l[8]);
    easu_set(dir, &len, (1.0f - pp[0]) * pp[1], l[3], l[6], l[7], l[8], l[10]);
    easu_set(dir, &len, pp[0] * pp[1], l[4], l[7], l[8], l[9], l[11]);
    {
        float dir_r = dir[0] * dir[0] + dir[1] * dir[1];
        const int zero = dir_r < 1.0f / 32768.0f;
        dir_r = zero ? 1.0f : 1.0f / sqrtf(dir_r);
        dir[0] = zero ? 1.0f : dir[0];
        dir[0] *= dir_r;
        dir[1] *= dir_r;
    }
    len = len * 0.5f;
    len *= len;
    {
        const float stretch = (dir[0] * dir[0] + dir[1] * dir[1]) / fmaxf(fabsf(dir[0]), fabsf(dir[1]));
        const float len2[2] = {1.0f + (stretch - 1.0f) * len, 1.0f - 0.5f * len};
        const float lob = 0.5f + ((1.0f / 4.0f - 0.04f) - 0.5f) * len;
        const float clp = 1.0f / lob;
        float lo[3], hi[3], ac[3] = {0.0f, 0.0f, 0.0f}, aw = 0.0f, centre[3], grown[3], gain[3];
        /* the same taps in the same order as the shader's easu_tap calls */
        static const float off[12][2] = {{0, -1},  {1, -1}, {-1, 1}, {0, 1}, {0, 0}, {-1, 0},
                                         {1, 1},  {2, 1},  {2, 0},  {1, 0}, {1, 2}, {0, 2}};
        static const int tap_of[12] = {0, 1, 6, 7, 3, 2, 8, 9, 5, 4, 11, 10};
        for (int n = 0; n < 3; ++n) {
            lo[n] = fminf(fminf(c[3][n], c[4][n]), fminf(c[7][n], c[8][n]));
            hi[n] = fmaxf(fmaxf(c[3][n], c[4][n]), fmaxf(c[7][n], c[8][n]));
        }
        for (int t = 0; t < 12; ++t) {
            const float o[2] = {off[t][0] - pp[0], off[t][1] - pp[1]};
            easu_tap(ac, &aw, o, dir, len2, lob, clp, c[tap_of[t]]);
        }
        for (int n = 0; n < 3; ++n) {
            grown[n] = fminf(hi[n], fmaxf(lo[n], ac[n] / aw));
            centre[n] = (c[3][n] + c[4][n] + c[7][n] + c[8][n]) * 0.25f;
            gain[n] = 0.75f / (1.0f + 2.0f * (hi[n] - lo[n]));
            out[n] = fminf(hi[n], fmaxf(lo[n], grown[n] + (grown[n] - centre[n]) * gain[n]));
        }
    }
}

/* the masked grow at (u, v): mode 0 the real marks, 1 the "mask ignored" sabotage, 2 the "mask inverted" */
static void masked_grow(int mode, float u, float v, float out[3])
{
    const int sx = (int)floorf(u * (float)GW), sy = (int)floorf(v * (float)GH);
    int mark = pic_mark[sy < 0 ? 0 : sy >= GH ? GH - 1 : sy][sx < 0 ? 0 : sx >= GW ? GW - 1 : sx];
    if (mode == 1)
        mark = 1;
    else if (mode == 2)
        mark = !mark;
    if (!mark) {
        bilinear(u, v, out);
        return;
    }
    easu_rcas(u, v, out);
}

/* the shader's four reads where the four source texels lie within 1/64: their mix, sharpened the same */
static int flat_grow(float u, float v, float out[3])
{
    const float fx = u * (float)GW - 0.5f, fy = v * (float)GH - 0.5f;
    const int x0 = (int)floorf(fx), y0 = (int)floorf(fy);
    const float sx = fx - (float)x0, sy = fy - (float)y0;
    float c[4][3];
    for (int t = 0; t < 4; ++t)
        tap(x0 + (t & 1), y0 + (t >> 1), c[t]);
    for (int n = 0; n < 3; ++n) {
        const float lo = fminf(fminf(c[0][n], c[1][n]), fminf(c[2][n], c[3][n]));
        const float hi = fmaxf(fmaxf(c[0][n], c[1][n]), fmaxf(c[2][n], c[3][n]));
        const float centre = (c[0][n] + c[1][n] + c[2][n] + c[3][n]) * 0.25f;
        const float top = c[0][n] + (c[1][n] - c[0][n]) * sx, low = c[2][n] + (c[3][n] - c[2][n]) * sx;
        const float grown = top + (low - top) * sy;
        if (hi - lo >= 1.0f / 64.0f)
            return 0;
        out[n] = fminf(hi, fmaxf(lo, grown + (grown - centre) * 0.75f / (1.0f + 2.0f * (hi - lo))));
    }
    return 1;
}

/* never more than those 4 levels of 255 from EASU's answer, and taken on a soft picture only */
static void flat_model(void)
{
    static float kept[3][GH][GW];
    float (*const pic[3])[GW] = {pic_r, pic_g, pic_b};
    int taken = 0;
    float worst = 0.0f;
    for (int n = 0; n < 3; ++n)
        memcpy(kept[n], pic[n], sizeof(kept[n]));
    for (int y = 0; y < GH; ++y)
        for (int x = 0; x < GW; ++x)
            for (int n = 0; n < 3; ++n)
                pic[n][y][x] = 0.5f + (float)((x * 7 + y * 13 + n * 5) % 5) * 0.8f / 255.0f + (float)x * 0.4f / 255.0f;
    for (int oy = 0; oy < GH * 3; ++oy)
        for (int ox = 0; ox < GW * 3; ++ox) {
            const float u = ((float)ox + 0.5f) / (float)(GW * 3), v = ((float)oy + 0.5f) / (float)(GH * 3);
            float a[3], b[3];
            if (!flat_grow(u, v, a))
                continue;
            ++taken;
            easu_rcas(u, v, b);
            for (int n = 0; n < 3; ++n)
                worst = fmaxf(worst, fabsf(a[n] - b[n]));
        }
    check(taken > 0, "the flat grow was never taken on a soft picture");
    check(worst <= 1.0f / 64.0f, "the flat grow is further than 1/64 from EASU's");
    for (int n = 0; n < 3; ++n)
        memcpy(pic[n], kept[n], sizeof(kept[n]));
}

static void grow_model(void)
{
    int bad[3] = {0, 0, 0};
    int easu_seen = 0, bilinear_seen = 0, differ = 0;
    picture();
    for (int oy = 0; oy < GH * 3; ++oy) {
        for (int ox = 0; ox < GW * 3; ++ox) {
            const float u = ((float)ox + 0.5f) / (float)(GW * 3), v = ((float)oy + 0.5f) / (float)(GH * 3);
            float got[3], want[3], plain[3];
            const int sx = (int)floorf(u * (float)GW), sy = (int)floorf(v * (float)GH);
            for (int mode = 0; mode < 3; ++mode) {
                int wrong = 0;
                masked_grow(mode, u, v, got);
                if (pic_mark[sy][sx]) {
                    easu_rcas(u, v, want);
                    if (mode == 0)
                        ++easu_seen;
                } else {
                    bilinear(u, v, want);
                    if (mode == 0)
                        ++bilinear_seen;
                }
                for (int n = 0; n < 3; ++n) {
                    if (fabsf(got[n] - want[n]) > 0.01f)
                        wrong = 1;
                }
                bad[mode] += wrong;
                if (mode == 0 && pic_mark[sy][sx]) {
                    /* the check is not vacuous: EASU + RCAS must differ from the plain bilinear somewhere
                     * on the 3D region (at the texel centres they legitimately agree) */
                    bilinear(u, v, plain);
                    if (fabsf(got[0] - plain[0]) > 0.01f || fabsf(got[1] - plain[1]) > 0.01f ||
                        fabsf(got[2] - plain[2]) > 0.01f) {
                        ++differ;
                    }
                }
            }
        }
    }
    check(easu_seen > 0 && bilinear_seen > 0, "the picture did not cover both regions");
    check(differ > 0, "EASU equals bilinear everywhere on the 3D region: the check would be vacuous");
    check(bad[0] == 0, "the masked grow is not EASU on the 3D region and bilinear on the 2D region");
    check(bad[1] > 0, "SABOTAGE (mask ignored) NOT caught");
    check(bad[2] > 0, "SABOTAGE (mask inverted) NOT caught");
    if (fails == 0) {
        printf("fsr_mask_test: the mark's model and the masked grow ok (EASU + RCAS on the 3D region, "
               "bilinear on the 2D region; both sabotages caught)\n");
    }
}

int main(void)
{
    mark_model();
    grow_model();
    flat_model();
    return fails != 0;
}
