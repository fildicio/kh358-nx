/* gpu_skin_needed: when a skinned triangle can be drawn at all (skin_lean.comp.glsl's rule, mirrored here for
 * skin_deko3d.c's validate and tools/tests/skin_needed_test.c). A triangle whose three corners are in front of
 * the camera (w > 0) and all past the same side of the view (x < -kx * w, x > kx * w, y < -ky * w or
 * y > ky * w, clip space) lies wholly in that side's half-space, which the hardware clips away: its rows are
 * written as nothing and its normals, lights, colours and texture coordinates are never computed. kx and ky
 * are the request's cull sides halved (side_x * 0.5 = the list's widen, 342/256 in the one-screen 16:9; side_y
 * * 0.5 = 1): finish_mod_polygon's clip volume. The DS's |x| <= w alone dropped the widened picture's side
 * strips (black holes). No sides (side_x or side_y <= 0): nothing is dropped. Corners are clip rows
 * (x, y, z, w at 0-3, KhdaysG3dClipVertex). Keep this and the shader's `outside` the same expression. */
#ifndef KHDAYS_SKIN_NEEDED_H
#define KHDAYS_SKIN_NEEDED_H

static inline int khdays_skin_outside(const float *v0, const float *v1, const float *v2, float side_x, float side_y)
{
    const float kx = side_x * 0.5f, ky = side_y * 0.5f; /* a power of two: the shader's product bit for bit */
    /* (any convex mix of corners all past one plane is past it too, whatever their w's sign: `ahead` only
     * keeps place()'s divide by w away from the corners behind the camera) */
    const int ahead = kx > 0.0f && ky > 0.0f && v0[3] > 0.0f && v1[3] > 0.0f && v2[3] > 0.0f;
#ifndef SKIN_NEEDED_SABOTAGE
    return ahead && ((v0[0] < -kx * v0[3] && v1[0] < -kx * v1[3] && v2[0] < -kx * v2[3]) ||
#else
    return ahead && ((v0[0] < -v0[3] && v1[0] < -kx * v1[3] && v2[0] < -kx * v2[3]) || /* the widen lost: caught */
#endif
                     (v0[0] > kx * v0[3] && v1[0] > kx * v1[3] && v2[0] > kx * v2[3]) ||
                     (v0[1] < -ky * v0[3] && v1[1] < -ky * v1[3] && v2[1] < -ky * v2[3]) ||
                     (v0[1] > ky * v0[3] && v1[1] > ky * v1[3] && v2[1] > ky * v2[3]));
}

#endif
