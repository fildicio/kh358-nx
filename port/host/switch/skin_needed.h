/* gpu_skin_needed: when a skinned triangle can be drawn at all (skin_lean.comp.glsl's rule, mirrored here for
 * skin_deko3d.c's validate and tools/tests/skin_needed_test.c). A triangle whose three corners are in front of
 * the camera (w > 0) and all past the same side of the view (x < -w, x > w, y < -w or y > w, clip space)
 * lies wholly in that side's half-space, which the hardware clips away: its rows are written as nothing and
 * its normals, lights, colours and texture coordinates are never computed. Corners are clip rows
 * (x, y, z, w at 0-3, KhdaysG3dClipVertex). Keep this and the shader's `outside` the same expression. */
#ifndef KHDAYS_SKIN_NEEDED_H
#define KHDAYS_SKIN_NEEDED_H

static inline int khdays_skin_outside(const float *v0, const float *v1, const float *v2)
{
    /* (any convex mix of corners all past one plane is past it too, whatever their w's sign: `ahead` only
     * keeps place()'s divide by w away from the corners behind the camera) */
    const int ahead = v0[3] > 0.0f && v1[3] > 0.0f && v2[3] > 0.0f;
#ifndef SKIN_NEEDED_SABOTAGE
    return ahead && ((v0[0] < -v0[3] && v1[0] < -v1[3] && v2[0] < -v2[3]) ||
#else
    return ahead && ((v0[0] < v0[3] && v1[0] < -v1[3] && v2[0] < -v2[3]) || /* a minus lost: must be caught */
#endif
                     (v0[0] > v0[3] && v1[0] > v1[3] && v2[0] > v2[3]) ||
                     (v0[1] < -v0[3] && v1[1] < -v1[3] && v2[1] < -v2[3]) ||
                     (v0[1] > v0[3] && v1[1] > v1[3] && v2[1] > v2[3]));
}

#endif
