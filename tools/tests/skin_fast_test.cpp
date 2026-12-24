/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* skin_fast_test.sh: skin_lean.comp and skin_fast.comp's own text as C++, the same made-up requests through both, the
 * stage written as skin_deko3d.c's record writes it. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../port/host/switch/skin_clip.h"
typedef unsigned uint;
#define V(t, n, name) typedef t name __attribute__((ext_vector_type(n)));
V(float, 2, vec2) V(float, 3, vec3) V(float, 4, vec4) V(uint, 3, uvec3)
static vec2 mk_vec2(float a) { return (vec2){a, a}; }
static vec2 mk_vec2(float a, float b) { return (vec2){a, b}; }
static vec3 mk_vec3(float a) { return (vec3){a, a, a}; }
static vec3 mk_vec3(float a, float b, float c) { return (vec3){a, b, c}; }
static vec4 mk_vec4(float a) { return (vec4){a, a, a, a}; }
static vec4 mk_vec4(float a, float b, float c, float d) { return (vec4){a, b, c, d}; }
static float length(vec3 a) { return sqrtf(a.x * a.x + a.y * a.y + a.z * a.z); }
static vec3 min(vec3 a, vec3 b) { return (vec3){fminf(a.x, b.x), fminf(a.y, b.y), fminf(a.z, b.z)}; }
static uint min(uint a, uint b) { return a < b ? a : b; }
static float fma_(float a, float b, float c) { return fmaf(a, b, c); }
#define fma fma_
#define abs fabsf
static float uintBitsToFloat(uint a) { float f; memcpy(&f, &a, 4); return f; }
static uint floatBitsToUint(float a) { uint u; memcpy(&u, &a, 4); return u; }
static uvec3 gl_WorkGroupID, gl_LocalInvocationID, gl_GlobalInvocationID;
#define out
#define main kernel
#define VERTS 24u
#define TRIS 40u
#define JOINTS 5u
struct Buf { uint _data[1 << 15]; };
namespace was {
static Buf neutral_1, stage_1, out_rows_1, lit_1, out_cull_1;
#include "old.inc"
}
namespace now {
static Buf neutral_1, stage_1, out_rows_1, lit_1, out_cull_1;
#include "new.inc"
}
#undef main
#undef out
#undef abs
static float r01(void) { return (float)rand() / (float)RAND_MAX; }
static float rr(float a) { return (r01() * 2 - 1) * a; }
static void turn(float *m, float far) /* a rotation, a scale, a place in front of the camera */
{
    float q[4], n = 0;
    for (int i = 0; i < 4; ++i) q[i] = rr(1), n += q[i] * q[i];
    n = 1 / sqrtf(n + 1e-9f);
    for (int i = 0; i < 4; ++i) q[i] *= n;
    const float x = q[0], y = q[1], z = q[2], w = q[3], s = .5f + r01();
    const float t[16] = {1 - 2 * (y * y + z * z), 2 * (x * y + z * w), 2 * (x * z - y * w), 0, 2 * (x * y - z * w), 1 - 2 * (x * x + z * z), 2 * (y * z + x * w), 0,
                         2 * (x * z + y * w), 2 * (y * z - x * w), 1 - 2 * (x * x + y * y), 0, rr(12), rr(8), -far * r01(), 1};
    for (int i = 0; i < 16; ++i) m[i] = i < 12 ? t[i] * s : t[i];
}
static void put(void *at, uint byte, const void *from, size_t n) { memcpy((uint8_t *)at + byte, from, n); }
static void putu(void *at, uint byte, uint v) { put(at, byte, &v, 4); }
static void putf(void *at, uint byte, float v) { put(at, byte, &v, 4); }

int main(void)
{
    long drawn = 0, gone = 0, ones = 0, near_edge = 0, exact = 0, kept = 0;
    double worst = 0;
    srand(358);
    for (int n = 0; n < 30000; ++n) {
        uint8_t *neutral = (uint8_t *)was::neutral_1._data, *stage = (uint8_t *)was::stage_1._data;
        const uint joints = (uint)rand() % (JOINTS + 1), mode = (uint)rand() % 3, sky = rand() % 9 == 0;
        const int kind = rand() % 4; /* 0, 1: one joint; 2: a joint a vertex; 3: blended */
        const uint mine = (uint)rand() % (joints + 2u);
        for (uint v = 0; v < VERTS; ++v) {
            uint8_t *at = neutral + v * 68;
            for (int c = 0; c < 3; ++c) putf(at, c * 4, rr(20)), putf(at, 24 + c * 4, rr(1));
            putf(at, 12, rr(2)), putf(at, 16, rr(2)), putu(at, 20, (uint)rand() * 2654435761u);
            float left = 1;
            for (uint w = 0; w < 4; ++w) {
                const float share = kind < 3 ? (w == 0) : w == 3 ? left : left * r01();
                left -= kind < 3 ? 0 : share;
                putu(at, 36 + w * 4, kind < 2 ? mine : (uint)rand() % (joints + 1u));
                putf(at, 52 + w * 4, kind == 1 && n % 5 == 0 ? 0.0f : kind == 3 && n % 3 == 0 ? share * .7f : share); /* weights short of 1 too */
            }
        }
        const uint index_at = VERTS * 68;
        for (uint i = 0; i < TRIS * 3; ++i) putu(neutral, index_at + i * 4, (uint)rand() % VERTS);
        /* the stage: the table, the palette, the clip palette, the params */
        float pal[JOINTS * 16 + 16], proj[16] = {0}, unskinned[16], clip[16];
        for (uint j = 0; j < joints; ++j) turn(pal + j * 16, 60);
        turn(unskinned, 60);
        proj[0] = 1 + r01(), proj[5] = 1.3f + r01(), proj[10] = -1.01f, proj[11] = -1, proj[14] = -.5f;
        uint at = 32 + 32;
        const uint palette_at = at;
        put(stage, at, pal, joints * 64), at += joints * 64;
        const uint clip_at = at;
        for (uint j = 0; j <= joints; ++j, at += 64) khdays_skin_clip_matrix(proj, j < joints ? pal + j * 16 : unskinned, sky != 0, clip), put(stage, at, clip, 64);
        const uint pa = at;
        for (uint i = 0; i < 560; i += 4) putu(stage, pa + i, (uint)rand() & 31u);
        put(stage, pa, unskinned, 64), put(stage, pa + 64, proj, 64);
        putu(stage, pa + 128, (uint)rand() & 15u);
        for (uint i = 0; i < 24; ++i) putu(stage, pa + 192 + i * 4, (uint)(rand() % 1024 - 512));
        putu(stage, pa + 464, (uint)rand() & 1u);
        putf(stage, pa + 468, 2.67f), putf(stage, pa + 472, 2.f), putf(stage, pa + 476, rr(4)), putf(stage, pa + 480, rr(4));
        putf(stage, pa + 484, 64), putf(stage, pa + 488, 128), putu(stage, pa + 492, rand() % 4 != 0), putu(stage, pa + 500, sky);
        putu(stage, pa + 504, (uint)rand() & 1u);
        for (uint i = 0; i < 3; ++i) putf(stage, pa + 508 + i * 4, r01() * 63);
        const float vp[4] = {rr(50), rr(20), 256, 192};
        put(stage, pa + 528, vp, 16);
        putu(stage, pa + 544, rand() % 5 == 0 ? 0x100u : (uint)(rand() % 4) << 6);
        putu(stage, pa + 552, mode), putu(stage, pa + 556, 64);
        const int32_t one = khdays_skin_one_joint(neutral, (int32_t)VERTS);
        ones += one != KHDAYS_SKIN_MANY;
        putu(stage, pa + 496, clip_at);
        putu(stage, pa + 520, one == KHDAYS_SKIN_MANY ? 0 : clip_at + (one < (int32_t)joints ? (uint)one : joints) * 64);
        putu(stage, 0, 1), putu(stage, 4, 0), putu(stage, 8, 0);
        const uint entry[8] = {0, index_at, palette_at, pa, 40, 40 + TRIS * 120, TRIS, joints};
        put(stage, 32, entry, 32);
        for (uint i = 0; i < 1 << 15; ++i) was::lit_1._data[i] = floatBitsToUint(r01());
        now::neutral_1 = was::neutral_1, now::stage_1 = was::stage_1, now::lit_1 = was::lit_1;
        memset(&was::out_rows_1, 0x55, sizeof(Buf)), memset(&now::out_rows_1, 0x55, sizeof(Buf));
        for (uint t = 0; t < TRIS + 3; ++t) {
            gl_GlobalInvocationID = (uvec3){t, 0, 0};
            was::kernel(), now::kernel();
        }
        /* a joint's meshes meet exactly: the one-joint road against the blended one, bit for bit */
        if (one != KHDAYS_SKIN_MANY) {
            now::stage_1._data[(pa + 520) / 4] = 0;
            Buf *rows = new Buf(now::out_rows_1);
            for (uint t = 0; t < TRIS; ++t) gl_GlobalInvocationID = (uvec3){t, 0, 0}, now::kernel();
            if (memcmp(rows, &now::out_rows_1, sizeof(Buf))) { printf("request %d: the one-joint road is not the blended one's bits\n", n); return 1; }
            ++exact;
            delete rows;
        }
        if (memcmp(&was::lit_1, &now::lit_1, sizeof(Buf))) { printf("request %d (mode %u): the kept light differs\n", n, mode); return 1; }
        kept += mode == 1;
        for (uint t = 0; t < TRIS; ++t) {
            const float *a = (const float *)was::out_rows_1._data + 10 + t * 30, *b = (const float *)now::out_rows_1._data + 10 + t * 30;
            const uint ca = was::out_cull_1._data[(40 + TRIS * 120) / 4 + t], cb = now::out_cull_1._data[(40 + TRIS * 120) / 4 + t];
            const bool ga = !memcmp(a, a + 10, 16) && !memcmp(a, a + 20, 16), gb = !memcmp(b, b + 10, 16) && !memcmp(b, b + 20, 16);
            if (ca != cb || ga != gb) { ++near_edge; continue; } /* a triangle edge on, or its corner on the view's side: a rounding apart */
            if (ga) { ++gone; continue; }
            ++drawn;
            for (int c = 0; c < 3; ++c) {
                for (int f = 0; f < 4; ++f) {
                    /* before the divide by w: near the eye's plane it grows any rounding. In the scene's units */
                    const double wa = fabsf(a[c * 10 + 3]) / 4096.0, wb = fabsf(b[c * 10 + 3]) / 4096.0;
                    const double x = f < 3 ? a[c * 10 + f] * wa : wa, y = f < 3 ? b[c * 10 + f] * wb : wb;
                    const double d = fabs(x - y) / (f < 2 ? 256 * (30 + wa) : 30 + wa);
                    if (d > worst) worst = d;
                }
                if (memcmp(a + c * 10 + 4, b + c * 10 + 4, 24)) { printf("request %d triangle %u: colour or texture differs\n", n, t); return 1; }
            }
        }
    }
    printf("%ld triangles drawn alike (worst place %.2g), %ld left out alike, %ld a rounding from an edge; %ld one-joint meshes, %ld bit for bit; %ld fills\n",
           drawn, worst, gone, near_edge, ones, exact, kept);
    return worst > 2e-6 || near_edge * 20000 > drawn + gone || !drawn || !gone || !exact || ones == 30000;
}
