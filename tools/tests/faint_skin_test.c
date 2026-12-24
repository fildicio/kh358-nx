/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The see-through triangles' kinds (gfx/g3d.h khdays_g3d_translucent_kind) and the draw they leave out
 * (native3d_once.h khdays_native3d_faint_skin), against the shader's own step: a pixel's alpha is
 * (int)(31 x its corners' alpha there + 0.5) (g3d_polygon.hlsli polygon_alpha), its opaque draw takes 31 alone and a
 * texel only lowers it. Every pair of corner alphas with a third, at places all over the triangle. */
#include "../../port/gfx/g3d.h"
#include "../../port/host/switch/native3d_once.h"
#include <stdio.h>

int main(void)
{
    long lost = 0, part = 0, faint = 0, whole = 0;
    for (int a = 0; a < 256; ++a) {
        for (int b = 0; b < 256; ++b) {
            for (int c = 0; c < 256; c += c < 240 ? 24 : 1) {
                const int kind = khdays_g3d_translucent_kind((unsigned)a, (unsigned)b, (unsigned)c);
                const int skip = khdays_native3d_faint_skin(kind);
                faint += skip;
                whole += kind == KHDAYS_G3D_TRANSLUCENT_WHOLE;
                if (!skip && kind != KHDAYS_G3D_TRANSLUCENT_WHOLE) {
                    continue;
                }
                for (int i = 0; i <= 8; ++i) {
                    for (int j = 0; i + j <= 8; ++j) {
                        const float u = (float)i / 8.0f, v = (float)j / 8.0f, w = 1.0f - u - v;
                        const float at = (float)a / 255.0f * u + (float)b / 255.0f * v + (float)c / 255.0f * w;
                        const int alpha = (int)(31.0f * (at > 1.0f ? 1.0f : at) + 0.5f);
                        lost += skip && alpha == 31;
                        part += !skip && alpha != 31;
                    }
                }
            }
        }
    }
    if (lost || part || faint == 0 || whole == 0 || khdays_native3d_faint_skin(0) ||
        khdays_native3d_faint_skin(KHDAYS_G3D_TRANSLUCENT_WHOLE)) {
        printf("faint_skin_test: FAIL: %ld whole pixels lost, %ld in-between ones in a whole triangle\n", lost, part);
        return 1;
    }
    printf("faint_skin_test: PASS (%ld corner sets without their solid draw, %ld whole)\n", faint, whole);
    return 0;
}
