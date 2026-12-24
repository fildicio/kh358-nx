/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gpu_skin_needed's rule (port/host/switch/skin_needed.h, skin_lean.comp.glsl's `outside`): a triangle it
 * says is wholly past a side of the drawn view must have no point inside it (|x| <= widen * w, |y| <= w,
 * w > 0; the one-screen 3D is drawn widened to 342/256) -- the hardware clips the triangle's homogeneous hull,
 * so every convex mix of its three clip corners is tested. The request's sides are 2 * widen and 2
 * (khdays_g3d_mod_cull_sides). Built with -DSKIN_NEEDED_SABOTAGE (the widen lost: the sides at +-w, the rule
 * gpu_skin_needed first shipped with, which dropped the floor's triangles in the side columns) this must fail.
 *   cc -O2 -std=c11 -I port/host/switch -o build/tests/skin_needed_test tools/tests/skin_needed_test.c */
#include <stdint.h>
#include <stdio.h>

#include "skin_needed.h"

static uint32_t seed = 0x1234567u;
static float rnd(float lo, float hi)
{
    seed = seed * 1664525u + 1013904223u;
    return lo + (hi - lo) * (float)(seed >> 8) / 16777216.0f;
}

int main(void)
{
    int trial, outside = 0, wrong = 0, behind = 0, kept = 0;
    for (trial = 0; trial < 200000; ++trial) {
        float v[3][4];
        const float widen = trial & 1 ? 342.0f / 256.0f : 1.0f;
        int k;
        for (k = 0; k < 3; ++k) {
            v[k][3] = trial % 3 == 0 ? rnd(-2.0f, 4.0f) : rnd(0.01f, 4.0f);
            v[k][0] = rnd(-12.0f, 12.0f);
            v[k][1] = rnd(-12.0f, 12.0f);
            v[k][2] = rnd(-4.0f, 4.0f);
        }
        if (!khdays_skin_outside(v[0], v[1], v[2], trial % 7 == 0 ? 0.0f : 2.0f * widen, 2.0f)) {
            continue;
        }
        kept += trial % 7 == 0;
        ++outside;
        behind += v[0][3] <= 0.0f || v[1][3] <= 0.0f || v[2][3] <= 0.0f;
        for (int i = 0; i <= 40; ++i) {
            for (int j = 0; i + j <= 40; ++j) {
                const float a = (float)i / 40.0f, b = (float)j / 40.0f, c = 1.0f - a - b;
                const float x = a * v[0][0] + b * v[1][0] + c * v[2][0];
                const float y = a * v[0][1] + b * v[1][1] + c * v[2][1];
                const float w = a * v[0][3] + b * v[1][3] + c * v[2][3];
                if (w > 0.0f && x >= -widen * w && x <= widen * w && y >= -w && y <= w) {
                    ++wrong;
                    i = 41;
                    break;
                }
            }
        }
    }
    printf("skin_needed: %d of 200000 triangles outside (%d with a corner behind), %d with a point in view, %d without sides\n",
           outside, behind, wrong, kept);
    if (outside < 10000 || wrong != 0 || kept != 0) {
        fprintf(stderr, "skin_needed: FAIL\n");
        return 1;
    }
    printf("skin_needed: PASS\n");
    return 0;
}
