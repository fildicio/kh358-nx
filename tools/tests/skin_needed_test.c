/* gpu_skin_needed's rule (port/host/switch/skin_needed.h, skin_lean.comp.glsl's `outside`): a triangle it
 * says is wholly past a side of the view must have no point inside the view volume finish_mod_polygon clips
 * to (|x| <= widen * w, |y| <= w, w > 0) -- the hardware clips the triangle's homogeneous hull, so every
 * convex mix of its three clip corners is tested. The request's sides are the ones models.cpp sends
 * (KHDAYS_G3D_CULL_MARGIN 2 times widen and 1): the DS's 4:3, the Switch's one-screen 16:9 (342/256: its side
 * strips held the black holes when the rule read |x| <= w) and none (nothing may be dropped). Built with
 * -DSKIN_NEEDED_SABOTAGE (the widen lost on one corner) this must fail.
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
    static const float widens[] = {1.0f, 342.0f / 256.0f, 0.0f};
    int failed = 0;
    for (int s = 0; s < 3; ++s) {
        const float widen = widens[s], side_x = 2.0f * widen, side_y = widen > 0.0f ? 2.0f : 0.0f;
        const float kx = widen > 0.0f ? widen : 1e30f; /* no sides: the whole half-space ahead is in view */
        int trial, outside = 0, wrong = 0, behind = 0, strips = 0;
        for (trial = 0; trial < 200000; ++trial) {
            float v[3][4];
            int k, strip = 1;
            for (k = 0; k < 3; ++k) {
                v[k][3] = trial % 3 == 0 ? rnd(-2.0f, 4.0f) : rnd(0.01f, 4.0f);
                v[k][0] = rnd(-12.0f, 12.0f);
                v[k][1] = rnd(-12.0f, 12.0f);
                v[k][2] = rnd(-4.0f, 4.0f);
                if (trial % 4 == 1 && widen > 1.0f) {
                    /* a wall or floor piece wholly in the widened picture's right strip */
                    v[k][3] = rnd(0.1f, 4.0f);
                    v[k][0] = rnd(1.0f, widen) * v[k][3];
                    v[k][1] = rnd(-1.0f, 1.0f) * v[k][3];
                }
                /* the widened picture's right strip, past the DS's 4:3 side: what the old rule dropped */
                strip = strip && v[k][3] > 0.0f && v[k][0] > v[k][3] && v[k][0] < kx * v[k][3] &&
                        v[k][1] > -v[k][3] && v[k][1] < v[k][3];
            }
            strips += strip;
            if (!khdays_skin_outside(v[0], v[1], v[2], side_x, side_y)) {
                continue;
            }
            ++outside;
            behind += v[0][3] <= 0.0f || v[1][3] <= 0.0f || v[2][3] <= 0.0f;
            for (int i = 0; i <= 40; ++i) {
                for (int j = 0; i + j <= 40; ++j) {
                    const float a = (float)i / 40.0f, b = (float)j / 40.0f, c = 1.0f - a - b;
                    const float x = a * v[0][0] + b * v[1][0] + c * v[2][0];
                    const float y = a * v[0][1] + b * v[1][1] + c * v[2][1];
                    const float w = a * v[0][3] + b * v[1][3] + c * v[2][3];
                    if (w > 0.0f && x >= -kx * w && x <= kx * w && y >= -w && y <= w) {
                        ++wrong;
                        i = 41;
                        break;
                    }
                }
            }
        }
        printf("skin_needed: widen %.4f: %d of 200000 triangles outside (%d with a corner behind), %d in the 16:9 "
               "strip, %d with a point in view\n",
               (double)widen, outside, behind, strips, wrong);
        /* the rule must still drop plenty where there are sides, and nothing where there are none */
        if (wrong != 0 || (widen > 0.0f ? outside < 10000 : outside != 0) || (widen > 1.0f && strips < 100)) {
            failed = 1;
        }
    }
    if (failed) {
        fprintf(stderr, "skin_needed: FAIL\n");
        return 1;
    }
    printf("skin_needed: PASS\n");
    return 0;
}
