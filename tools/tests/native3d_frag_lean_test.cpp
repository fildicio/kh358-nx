/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* native3d_frag_lean_test.sh */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef unsigned uint;
#define V(t, n, name) typedef t name __attribute__((ext_vector_type(n)));
V(float, 2, vec2) V(float, 3, vec3) V(float, 4, vec4) V(int, 2, ivec2) V(int, 3, ivec3) V(int, 4, ivec4) V(uint, 2, uvec2) V(uint, 3, uvec3) V(uint, 4, uvec4)
static vec2 mk_vec2(float a) { return (vec2){a, a}; }
static vec3 mk_vec3(float a) { return (vec3){a, a, a}; }
static vec3 mk_vec3(ivec3 a) { return (vec3){(float)a.x, (float)a.y, (float)a.z}; }
static vec4 mk_vec4(float a) { return (vec4){a, a, a, a}; }
static vec4 mk_vec4(float a, float b, float c, float d) { return (vec4){a, b, c, d}; }
static vec4 mk_vec4(vec3 a, float d) { return (vec4){a.x, a.y, a.z, d}; }
static ivec2 mk_ivec2(int a, int b) { return (ivec2){a, b}; }
static ivec3 mk_ivec3(int a) { return (ivec3){a, a, a}; }
static ivec3 mk_ivec3(int a, int b, int c) { return (ivec3){a, b, c}; }
static ivec4 mk_ivec4(int a, int b, int c, int d) { return (ivec4){a, b, c, d}; }
static uvec2 mk_uvec2(uint a, uint b) { return (uvec2){a, b}; }
static uvec4 mk_uvec4(vec4 a) { return (uvec4){(uint)a.x, (uint)a.y, (uint)a.z, (uint)a.w}; }
static float length(vec2 a) { return sqrtf(a.x * a.x + a.y * a.y); }
static float roundEven(float a) { return nearbyintf(a); }
static float max(float a, float b) { return a > b ? a : b; }
static uint max(uint a, uint b) { return a > b ? a : b; }
static float min(float a, float b) { return a < b ? a : b; }
static float clamp(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static int clamp(int v, int a, int b) { return v < a ? a : v > b ? b : v; }
static vec4 clamp(vec4 v, vec4 a, vec4 b) { return (vec4){clamp(v.x, a.x, b.x), clamp(v.y, a.y, b.y), clamp(v.z, a.z, b.z), clamp(v.w, a.w, b.w)}; }
static vec2 step_x, step_y, uv_now;
static float dFdx(float a) { return a == uv_now.x ? step_x.x : step_x.y; }
static float dFdy(float a) { return a == uv_now.x ? step_y.x : step_y.y; }
static vec2 dFdx(vec2) { return step_x; }
static vec2 dFdy(vec2) { return step_y; }
static int dropped, fetched[3];
static vec4 texel;
struct sampler2D { sampler2D(uvec2) {} };
static vec4 texelFetch(sampler2D, ivec2 at, int level) { fetched[0] = at.x, fetched[1] = at.y, fetched[2] = level; return texel; }
static struct { uint disp3dcnt, alpha_ref, fine; } Params;
#define main shade
namespace was {
#include "old.inc"
}
namespace now {
#include "new.inc"
}
#undef main
static float r01(void) { return (float)rand() / (float)RAND_MAX; }

int main(void)
{
    int drops = 0;
    srand(358);
    for (int i = 0; i < 2000000; ++i) {
        Params.fine = rand() & 1;
        Params.disp3dcnt = (uint)rand() & 0x1fu;
        Params.alpha_ref = (uint)rand() & 31u;
        if ((Params.disp3dcnt & 4u) && Params.alpha_ref == 31u) Params.alpha_ref = 30u; /* whole_now's rule */
        step_x = (vec2){r01() * 4 - 2, r01() * 4 - 2}, step_y = (vec2){r01() * 4 - 2, r01() * 4 - 2};
        texel = (vec4){(float)(rand() & 255) / 255, (float)(rand() & 255) / 255, (float)(rand() & 255) / 255, (float)(248 + rand() % 8) / 255};
        vec4 colour = {r01() * 1.1f - .05f, r01(), r01(), 1.0f - r01() * (.49f / 31)};
        const vec2 uv = {r01() * 40000 - 20000, r01() * 40000 - 20000};
        const float depth = r01() * 2.4f - 1.2f;
        const uvec3 image = {rand() % 50 ? 1u + (uint)rand() % 4000u : 0u, 1u << rand() % 11, 1u << rand() % 11};
        const vec4 size = {(float)(8 << rand() % 8), (float)(8 << rand() % 8), r01() * 16, (float)(rand() % 11)};
        /* the opaque draw (1), any wrap, a mod's vertex alpha or not, alpha 31 */
#ifndef WHOLE
        if (rand() % 2) colour.w = r01() * 1.2f - .1f;
#endif
        uv_now = uv * 0.0625f;
#ifdef WHOLE
        const uint flags = 1u | ((uint)rand() & 0x7ffcu) | 31u << 16;
#else
        const uint flags = ((uint)rand() & 0x7fffu) | (rand() % 3 ? 31u : (uint)rand() & 31u) << 16;
        if (rand() % 2) texel.w = (float)(rand() & 255) / 255;
#endif
        was::in_var_COLOR0 = now::in_var_COLOR0 = colour;
        was::in_var_TEXCOORD0 = now::in_var_TEXCOORD0 = uv;
        was::in_var_TEXCOORD1 = depth;
        was::in_var_TEXCOORD2 = now::in_var_TEXCOORD2 = image;
        was::in_var_TEXCOORD3 = now::in_var_TEXCOORD3 = size;
        was::in_var_TEXCOORD4 = now::in_var_TEXCOORD4 = flags;
        int at[3];
        dropped = 0, fetched[0] = fetched[1] = fetched[2] = -1;
        was::shade();
        const int was_dropped = dropped;
        memcpy(at, fetched, sizeof(at));
        dropped = 0, fetched[0] = fetched[1] = fetched[2] = -1;
        now::shade();
        int same = was_dropped == dropped;
        drops += dropped;
        if (!dropped) {
            same &= memcmp(at, fetched, sizeof(at)) == 0;
#define SAME(t) for (int c = 0; c < 4; ++c) same &= roundf(was::t[c] * 255) == roundf(now::t[c] * 255);
            SAME(out_var_SV_Target0) SAME(out_var_SV_Target4)
        }
        if (!same) {
            printf("pixel %d: dropped %d/%d, texel %d,%d,%d / %d,%d,%d, or another colour: FAIL\n", i, was_dropped, dropped, at[0], at[1], at[2], fetched[0], fetched[1], fetched[2]);
            return 1;
        }
    }
    printf("native3d_frag_lean_test: 2000000 pixels, %d dropped by both, the same texel and targets\n", drops);
    return 0;
}
