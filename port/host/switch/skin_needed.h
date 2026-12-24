/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gpu_skin_needed: when a skinned triangle can be drawn at all (skin_lean.comp.glsl's rule, mirrored here for
 * skin_deko3d.c's validate and tools/tests/skin_needed_test.c). A triangle whose three corners are in front of
 * the camera (w > 0) and all past the same side of the drawn view (x < -kx*w, x > kx*w, y < -ky*w or
 * y > ky*w, clip space) lies wholly in that side's half-space, which the hardware clips away: its rows are
 * written as nothing and its normals, lights, colours and texture coordinates are never computed. Corners are
 * clip rows (x, y, z, w at 0-3, KhdaysG3dClipVertex). kx, ky are half the request's sides (Params' side at
 * 468: khdays_g3d_mod_cull_sides' 2 * widen and 2): the one-screen 3D is drawn widened, x out to 342/256 * w,
 * so x = +-w is not a side. Without sides (0) nothing is left out. Keep this and the shader's `outside` the
 * same expression. */
#ifndef KHDAYS_SKIN_NEEDED_H
#define KHDAYS_SKIN_NEEDED_H

static inline int khdays_skin_outside(const float *v0, const float *v1, const float *v2, float side_x, float side_y)
{
#ifndef SKIN_NEEDED_SABOTAGE
    const float kx = side_x * 0.5f, ky = side_y * 0.5f;
#else
    const float kx = side_x > 0.0f ? 1.0f : 0.0f, ky = side_y * 0.5f; /* the widen lost: must be caught */
#endif
    /* (any convex mix of corners all past one plane is past it too, whatever their w's sign: `ahead` only
     * keeps place()'s divide by w away from the corners behind the camera) */
    const int ahead = kx > 0.0f && ky > 0.0f && v0[3] > 0.0f && v1[3] > 0.0f && v2[3] > 0.0f;
    return ahead && ((v0[0] < -kx * v0[3] && v1[0] < -kx * v1[3] && v2[0] < -kx * v2[3]) ||
                     (v0[0] > kx * v0[3] && v1[0] > kx * v1[3] && v2[0] > kx * v2[3]) ||
                     (v0[1] < -ky * v0[3] && v1[1] < -ky * v1[3] && v2[1] < -ky * v2[3]) ||
                     (v0[1] > ky * v0[3] && v1[1] > ky * v1[3] && v2[1] > ky * v2[3]));
}

#endif
