/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* dyn_res_fsr = sharp proved on the host (port/host/switch/dynres.c's khdays_dynres_sharp, the same sums as
 * port/switch/shaders/native3d_pack_dyn_sharp.comp.glsl -- no deko3d, no GPU):
 *
 * 1. identity on flat areas: a block whose four drawn corners and bilinear centre are one colour is unchanged;
 * 2. bounded output: every colour stays inside the corners' own min..max range (never a new extreme, never
 *    outside 0..1 when the corners are not);
 * 3. edge contrast up: a step edge upscaled 2.0x-from-3.0x (rx 2/3) comes out steeper than bilinear alone
 *    (less blur energy across the transition, a bigger peak slope), and the plateaus are untouched;
 * 4. contrast-adaptive: the same correction is applied less where the block's contrast is higher (hard edges
 *    get no halos), by the same gain the shader uses.
 *
 * The sabotage: -DDYN_RES_SHARP_SABOTAGE drops the sharpen's clamp -- check 2 (and the crafted case) must FAIL.
 *
 * Build and run (host cc):
 *   cc -std=c11 -O2 -Wall -Wextra -I port/host/switch -o build/dyn_res_sharp_test tools/tests/dyn_res_sharp_test.c \
 *      port/host/switch/dynres.c -lm && build/dyn_res_sharp_test
 * The sabotage (must FAIL):
 *   cc -std=c11 -O2 -DDYN_RES_SHARP_SABOTAGE -I port/host/switch -o build/dyn_res_sharp_sabotage \
 *      tools/tests/dyn_res_sharp_test.c port/host/switch/dynres.c -lm && build/dyn_res_sharp_sabotage */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "dynres.h"

static int failures;

#define CHECK(cond, ...)                                                                                               \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            if (failures++ < 20) {                                                                                     \
                printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                            \
                printf(__VA_ARGS__);                                                                                   \
                printf("\n");                                                                                          \
            }                                                                                                          \
        }                                                                                                              \
    } while (0)

static void sharp(const float f[3], const float g[3], const float j[3], const float k[3], const float e[3],
                  float out[3])
{
    khdays_dynres_sharp(f, g, j, k, e, out);
}

static void set3(float v[3], float x)
{
    v[0] = v[1] = v[2] = x;
}

static float frand(void)
{
    return (float)rand() / (float)RAND_MAX;
}

static void check_flat(void)
{
    for (int n = 0; n < 100; ++n) {
        float c[3], f[3], g[3], j[3], k[3], out[3];
        for (int ch = 0; ch < 3; ++ch) {
            c[ch] = frand();
            f[ch] = g[ch] = j[ch] = k[ch] = c[ch];
        }
        sharp(f, g, j, k, c, out);
        for (int ch = 0; ch < 3; ++ch) {
            CHECK(fabsf(out[ch] - c[ch]) <= 1e-6f, "flat not the identity: %.6f of %.6f", out[ch], c[ch]);
        }
    }
}

static void check_bounded(void)
{
    for (int n = 0; n < 2000; ++n) {
        float f[3], g[3], j[3], k[3], e[3], out[3];
        for (int ch = 0; ch < 3; ++ch) {
            f[ch] = frand();
            g[ch] = frand();
            j[ch] = frand();
            k[ch] = frand();
            e[ch] = frand();
        }
        sharp(f, g, j, k, e, out);
        for (int ch = 0; ch < 3; ++ch) {
            float mn = f[ch], mx = f[ch];
            const float four[4] = {f[ch], g[ch], j[ch], k[ch]};
            for (int i = 0; i < 4; ++i) {
                mn = four[i] < mn ? four[i] : mn;
                mx = four[i] > mx ? four[i] : mx;
            }
            CHECK(out[ch] >= mn - 1e-6f && out[ch] <= mx + 1e-6f, "not bounded: %.6f outside %.6f..%.6f", out[ch],
                  mn, mx);
            CHECK(out[ch] >= 0.0f && out[ch] <= 1.0f, "outside 0..1: %.6f", out[ch]);
        }
    }
    {   /* the crafted case: the unsharpened centre already on the block's maximum -- only the clamp holds it */
        float f[3], g[3], j[3], k[3], e[3], out[3];
        set3(f, 0.1f);
        set3(g, 0.1f);
        set3(j, 0.9f);
        set3(k, 0.9f);
        set3(e, 0.9f);
        sharp(f, g, j, k, e, out);
        for (int ch = 0; ch < 3; ++ch) {
            CHECK(out[ch] <= 0.9f + 1e-6f, "clamped at the block's top: %.6f", out[ch]);
        }
    }
}

static void check_adaptive(void)
{
    /* the same centre (0.53, off the corners' centroid 0.5) and the same spread span (0.1 vs 1.0): the wider
     * block is the higher-contrast one and gets less correction */
    float f[3], g[3], j[3], k[3], e[3], out1[3], out2[3];
    set3(e, 0.53f);
    set3(f, 0.45f);
    set3(g, 0.45f);
    set3(j, 0.55f);
    set3(k, 0.55f);
    sharp(f, g, j, k, e, out1);
    set3(f, 0.0f);
    set3(g, 0.0f);
    set3(j, 1.0f);
    set3(k, 1.0f);
    sharp(f, g, j, k, e, out2);
    for (int ch = 0; ch < 3; ++ch) {
        CHECK(fabsf(out1[ch] - e[ch]) > fabsf(out2[ch] - e[ch]) + 1e-6f,
              "not contrast-adaptive: %.6f corrected as much on the wide block as %.6f", out1[ch] - e[ch],
              out2[ch] - e[ch]);
        CHECK(fabsf(out2[ch] - e[ch]) < 1e-6f || (out2[ch] - e[ch]) * (0.53f - 0.5f) > 0.0f,
              "correction the wrong way: %.6f", out2[ch] - e[ch]);
    }
}

/* The test image, upscaled the pack's way (rx = dyn.x = 2/3, 2.0x from 3.0x): the drawn image is a flat left
 * third (0.25), a bar (0.75) and a gentle gradient; each output pixel is the block's bilinear, sharpened by
 * khdays_dynres_sharp or left bilinear for comparison. */
#define IW 24
#define IH 16
#define IW_OUT ((IW * 3) / 2)

static float drawn[IH][IW];

static void make_image(void)
{
    for (int y = 0; y < IH; ++y) {
        for (int x = 0; x < IW; ++x) {
            drawn[y][x] = x < IW / 2 ? 0.25f : x < 3 * IW / 4 ? 0.75f : 0.25f + (float)(x - 3 * IW / 4) / 32.0f;
        }
    }
}

static float corner(int x, int y)
{
    x = x < 0 ? 0 : x > IW - 1 ? IW - 1 : x;
    y = y < 0 ? 0 : y > IH - 1 ? IH - 1 : y;
    return drawn[y][x];
}

/* the pack's per-pixel sums (native3d_pack_dyn_sharp.comp.glsl's main), one row of output pixels */
static void upscale_row(int oy, float out[IW_OUT], int sharpen)
{
    const float rx = 2.0f / 3.0f;
    for (int ox = 0; ox < IW_OUT; ++ox) {
        float f[3], g[3], j[3], k[3], e[3], v[3];
        const float u = ((float)ox + 0.5f) * rx;
        const float fpos = u - 0.5f, i0 = floorf(fpos), t = fpos - i0;
        const int lo = (int)i0;
        const float fl = corner(lo, oy), gl = corner(lo + 1, oy), jl = corner(lo, oy + 1), kl = corner(lo + 1, oy + 1);
        set3(f, fl);
        set3(g, gl);
        set3(j, jl);
        set3(k, kl);
        set3(e, fl + (gl - fl) * t); /* the image is the same in every row: t.y does nothing */
        if (sharpen) {
            sharp(f, g, j, k, e, v);
            out[ox] = v[0];
        } else {
            out[ox] = e[0];
        }
    }
}

static void check_image(void)
{
    float plain[IW_OUT], hard[IW_OUT];
    make_image();
    for (int oy = 0; oy < IH; ++oy) {
        upscale_row(oy, plain, 0);
        upscale_row(oy, hard, 1);
        for (int ox = 0; ox < IW_OUT; ++ox) {
            const float lo = 0.25f, hi = 0.75f;
            CHECK(hard[ox] >= lo - 1e-6f && hard[ox] <= hi + 1e-6f, "image: %.6f outside the drawn levels",
                  hard[ox]);
            /* identity on flat areas: the flat plateaus are untouched */
            if (plain[ox] == lo || plain[ox] == hi) {
                CHECK(fabsf(hard[ox] - plain[ox]) <= 1e-6f, "image: plateau moved %.6f -> %.6f", plain[ox], hard[ox]);
            }
        }
    }
    {   /* edge contrast up: the bar's left step edge (0.25 -> 0.75 at ox 18), less blur and a steeper jump; only
         * that neighbourhood (ox 10..25: the plateau, the edge, the bar) -- the ramp's own pixels sit between the
         * two drawn levels and sharpening there legitimately moves them further from both */
        float blur_plain = 0.0f, blur_hard = 0.0f, slope_plain = 0.0f, slope_hard = 0.0f;
        for (int x = 10; x + 1 < 26; ++x) {
            const float d0 = fabsf(plain[x] - 0.25f), d1 = fabsf(plain[x] - 0.75f);
            const float h0 = fabsf(hard[x] - 0.25f), h1 = fabsf(hard[x] - 0.75f);
            blur_plain += d0 < d1 ? d0 : d1;
            blur_hard += h0 < h1 ? h0 : h1;
            if (fabsf(plain[x + 1] - plain[x]) > slope_plain) {
                slope_plain = fabsf(plain[x + 1] - plain[x]);
            }
            if (fabsf(hard[x + 1] - hard[x]) > slope_hard) {
                slope_hard = fabsf(hard[x + 1] - hard[x]);
            }
        }
        CHECK(blur_hard < blur_plain, "edge: not less blur (sharpened %.4f, bilinear %.4f)", blur_hard, blur_plain);
        CHECK(slope_hard > slope_plain, "edge: not steeper (sharpened %.4f, bilinear %.4f)", slope_hard, slope_plain);
    }
}

int main(void)
{
    srand(20261210);
    check_flat();
    check_bounded();
    check_adaptive();
    check_image();
    if (failures != 0) {
        printf("dyn_res_sharp_test: FAIL (%d)\n", failures);
        return 1;
    }
    printf("dyn_res_sharp_test: PASS (flat identity, bounded, edge contrast, contrast-adaptive)\n");
    return 0;
}
