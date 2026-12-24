/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
#ifndef KHDAYS_SKIN_CLIP_H
#define KHDAYS_SKIN_CLIP_H
#include <stdint.h>
#include <string.h>

/* skin_fast (skin_fast.comp.glsl): what the CPU works out once so the kernel does not at every corner.
 * tools/tests/skin_fast_test.sh runs these with both kernels. */

/* a joint's matrix times the projection, column by column (m[col * 4 + row]); a sky's joint keeps its turn and
 * loses its place, as the kernels' skin_vec */
static inline void khdays_skin_clip_matrix(const float *proj, const float *joint, int sky, float *out)
{
    for (int c = 0; c < 4; ++c) {
        const float x = joint[c * 4], y = joint[c * 4 + 1], z = joint[c * 4 + 2];
        for (int r = 0; r < 4; ++r) {
            if (c < 3) {
                out[c * 4 + r] = proj[r] * x + proj[4 + r] * y + proj[8 + r] * z;
            } else {
                out[c * 4 + r] = sky ? proj[12 + r] : proj[r] * x + proj[4 + r] * y + proj[8 + r] * z + proj[12 + r];
            }
        }
    }
}

#define KHDAYS_SKIN_MANY (-1)
#define KHDAYS_SKIN_NONE 0x7fffffff /* no vertex has a weight: `unskinned` */

/* the one joint a mesh's vertices all hang on whole (weight 1 and no other), KHDAYS_SKIN_NONE, or
 * KHDAYS_SKIN_MANY. `neutral`: 68 bytes a vertex, the joints at 36 and the weights at 52 */
static inline int32_t khdays_skin_one_joint(const void *neutral, int32_t vertices)
{
    int32_t one = KHDAYS_SKIN_MANY;
    for (int32_t v = 0; v < vertices; ++v) {
        const uint8_t *at = (const uint8_t *)neutral + (size_t)v * 68u;
        uint32_t joints[4];
        float weights[4];
        int32_t mine = KHDAYS_SKIN_NONE;
        memcpy(joints, at + 36, sizeof(joints));
        memcpy(weights, at + 52, sizeof(weights));
        for (int w = 0; w < 4; ++w) {
            if (!(weights[w] > 0.0f)) {
                continue;
            }
            if (mine != KHDAYS_SKIN_NONE || weights[w] != 1.0f || joints[w] >= (uint32_t)KHDAYS_SKIN_NONE) {
                return KHDAYS_SKIN_MANY;
            }
            mine = (int32_t)joints[w];
        }
        if (v != 0 && mine != one) {
#ifndef SKIN_FAST_SABOTAGE_ONE
            return KHDAYS_SKIN_MANY;
#endif
        }
        one = v == 0 ? mine : one;
    }
    return one;
}

#endif
