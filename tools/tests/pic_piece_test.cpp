/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* pic_piece_lean (settings.ini): an animated picture's tile that a piece reaches and that holds no shape, or one plain
 * shape, is drawn by port/switch/shaders/onescreen_piece.comp instead of the generated shader. This test runs the
 * piece pass's ground on the host, with the shader's own text:
 *
 *   - the `pic_piece_walk` region of onescreen_piece.comp.glsl (backdrop_texel, animated_at, backdrop_at) is compiled
 *     here as C++ over a small GLSL shim (vec3/vec4/mix/clamp ...), reading the same words the shader reads: the
 *     tile's piece list from the bins, the pieces' 32 words, the atlas;
 *   - the tile's list is built as onescreen_deko3d.c's bin_tiles builds it (pic_tilebox.h's khdays_pic_piece_box, the
 *     pieces in their own order), and the shader's ground at every texel of random tiles is compared with a plain
 *     double-precision walk of ALL the pieces (the animated picture's definition: the flat word, then each piece over
 *     it, in order; onescreen.hlsl's animated_at).
 *
 * What "the same" means (stated): the shader works in float32, the reference in double; the packed 8-bit colour of a
 * texel may differ by at most ONE level in a channel (the rounding of the last step). The test counts the exact ones
 * and the one-level ones and fails on any second level.
 *
 * The host's classification (pic_piece.h) is checked as a truth table: only a tile that a piece reaches, of an animated
 * picture, with the lever on and the shader loaded, holding no shape or one plain shape, is the piece pass's.
 *
 * Sabotage (each must make this test FAIL, tools/tests/pic_piece_test.sh checks it):
 *   -DPIC_PIECE_SABOTAGE_PLAIN   a tile with any shape goes to the piece pass (which draws none of them);
 *   -DPIC_TILEBOX_SABOTAGE       the last tile of every piece's box left out of the lists (a piece goes unseen);
 *   a build whose extracted shader region has the ADD blend's case renumbered (the .sh makes it with sed). */
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "host/switch/pic_piece.h"
#include "host/switch/pic_tilebox.h"

typedef unsigned uint;
using std::floor;

/* --- a GLSL shim: only what the region uses ---------------------------------------------------------------- */
struct vec3 {
    float x, y, z;
    vec3() : x(0), y(0), z(0) {}
    explicit vec3(float a) : x(a), y(a), z(a) {}
    vec3(float a, float b, float c) : x(a), y(b), z(c) {}
};
struct vec4 {
    float x, y, z, w;
    vec4() : x(0), y(0), z(0), w(0) {}
    explicit vec4(float a) : x(a), y(a), z(a), w(a) {}
    vec4(float a, float b, float c, float d) : x(a), y(b), z(c), w(d) {}
    vec3 xyz_() const { return vec3(x, y, z); }
};
struct uvec4 {
    uint x, y, z, w;
    uvec4(uint a, uint b, uint c, uint d) : x(a), y(b), z(c), w(d) {}
};
struct ivec2 {
    int x, y;
    ivec2(int a, int b) : x(a), y(b) {}
};
struct uvec2 {
    uint x, y;
    uvec2(uint a, uint b) : x(a), y(b) {}
};
static vec3 operator*(vec3 a, vec3 b) { return vec3(a.x * b.x, a.y * b.y, a.z * b.z); }
static vec3 operator*(vec3 a, float b) { return vec3(a.x * b, a.y * b, a.z * b); }
static vec3 operator*(float b, vec3 a) { return a * b; }
static vec3 operator+(vec3 a, vec3 b) { return vec3(a.x + b.x, a.y + b.y, a.z + b.z); }
static vec3 operator-(vec3 a, vec3 b) { return vec3(a.x - b.x, a.y - b.y, a.z - b.z); }
static vec4 operator*(vec4 a, vec4 b) { return vec4(a.x * b.x, a.y * b.y, a.z * b.z, a.w * b.w); }
static vec4 operator+(vec4 a, vec4 b) { return vec4(a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w); }
static vec4 operator-(vec4 a, vec4 b) { return vec4(a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w); }
static float mixf(float a, float b, float t) { return a * (1.0f - t) + b * t; }
static vec4 mix(vec4 a, vec4 b, float t) { return vec4(mixf(a.x, b.x, t), mixf(a.y, b.y, t), mixf(a.z, b.z, t), mixf(a.w, b.w, t)); }
static vec4 mix(vec4 a, vec4 b, vec4 t) { return vec4(mixf(a.x, b.x, t.x), mixf(a.y, b.y, t.y), mixf(a.z, b.z, t.z), mixf(a.w, b.w, t.w)); }
static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static int clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static vec4 clamp(vec4 v, vec4 lo, vec4 hi) { return vec4(clampf(v.x, lo.x, hi.x), clampf(v.y, lo.y, hi.y), clampf(v.z, lo.z, hi.z), clampf(v.w, lo.w, hi.w)); }
static vec3 clamp(vec3 v, vec3 lo, vec3 hi) { return vec3(clampf(v.x, lo.x, hi.x), clampf(v.y, lo.y, hi.y), clampf(v.z, lo.z, hi.z)); }
static float min(float a, float b) { return a < b ? a : b; }
static float max(float a, float b) { return a > b ? a : b; }
static float uintBitsToFloat(uint u) { float f; memcpy(&f, &u, 4); return f; }
static vec4 uintBitsToFloat(uvec4 u) { return vec4(uintBitsToFloat(u.x), uintBitsToFloat(u.y), uintBitsToFloat(u.z), uintBitsToFloat(u.w)); }
static float as_float(uint u) { return uintBitsToFloat(u); }
static uint as_uint(float f) { uint u; memcpy(&u, &f, 4); return u; }
#define xyz xyz_()
static vec3 vec3_from(const vec3 &v) { return v; }

/* --- the frame: what the shader reads ---------------------------------------------------------------------- */
enum { ATLAS = 64, SCALE = 2, DOTS_W = 64, DOTS_H = 32, TILE_DOTS = 8 };
enum { TILES_X = DOTS_W / TILE_DOTS, TILES_Y = DOTS_H / TILE_DOTS, TILES = TILES_X * TILES_Y, MAX_PIECES = 48 };
static uint atlas[ATLAS][ATLAS]; /* RGBA8, red in the low byte */
static uint piece_mem[MAX_PIECES * 32];
static std::vector<uint> lists; /* the shaders' `shapes` buffer: the piece slices (absolute indices into it) */

namespace pp {
static struct {
    uint backdrop;
    float backdrop_x, backdrop_y, backdrop_scale;
} Params;
static struct {
    uint *_m0;
} shapes, pieces_1;
static vec4 imageLoad(int, ivec2 at)
{
    const uint v = atlas[at.y][at.x];
    return vec4((float)(v & 255u) / 255.0f, (float)((v >> 8) & 255u) / 255.0f, (float)((v >> 16) & 255u) / 255.0f,
                (float)(v >> 24) / 255.0f);
}
static const int backdrop_image = 5;
#include "pic_piece_walk.inc"
} // namespace pp

/* --- the reference: the animated picture's definition, in double, over ALL the pieces ----------------------- */
struct Piece {
    float rect[4], texels[4], corners[16];
    uint blend;
};
static Piece pieces[MAX_PIECES];
static int piece_count;
static uint ground_word;

static double sat(double v) { return v < 0.0 ? 0.0 : v > 1.0 ? 1.0 : v; }
static void ref_texel(int ix, int iy, int x0, int y0, int x1, int y1, double fxd, double fyd, double out[4])
{
    (void)fxd; (void)fyd; (void)ix; (void)iy; (void)x0; (void)y0; (void)x1; (void)y1; (void)out;
}
static uint reference(float px, float py)
{
    double c[3] = {(double)(ground_word & 255u) / 255.0, (double)((ground_word >> 8) & 255u) / 255.0,
                   (double)((ground_word >> 16) & 255u) / 255.0};
    for (int n = 0; n < piece_count; ++n) {
        const Piece &p = pieces[n];
        if (px < p.rect[0] || py < p.rect[1] || px >= p.rect[2] || py >= p.rect[3]) {
            continue;
        }
        const double fx = ((double)px - p.rect[0]) / ((double)p.rect[2] - p.rect[0]);
        const double fy = ((double)py - p.rect[1]) / ((double)p.rect[3] - p.rect[1]);
        const double u = p.texels[0] + fx * p.texels[2] , v = p.texels[1] + fy * p.texels[3];
        const int lo_x = (int)std::fmin(p.texels[0], p.texels[0] + p.texels[2]);
        const int lo_y = (int)std::fmin(p.texels[1], p.texels[1] + p.texels[3]);
        const int hi_x = (int)std::fmax(p.texels[0], p.texels[0] + p.texels[2]) - 1;
        const int hi_y = (int)std::fmax(p.texels[1], p.texels[1] + p.texels[3]) - 1;
        const int ix = (int)std::floor(u - 0.5), iy = (int)std::floor(v - 0.5);
        const double tx = u - 0.5 - ix, ty = v - 0.5 - iy;
        const int ax = clamp(ix, lo_x, hi_x), bx = clamp(ix + 1, lo_x, hi_x);
        const int ay = clamp(iy, lo_y, hi_y), by = clamp(iy + 1, lo_y, hi_y);
        double s[4];
        for (int k = 0; k < 4; ++k) {
            const double a = (double)((atlas[ay][ax] >> (8 * k)) & 255u) / 255.0;
            const double b = (double)((atlas[ay][bx] >> (8 * k)) & 255u) / 255.0;
            const double c0 = (double)((atlas[by][ax] >> (8 * k)) & 255u) / 255.0;
            const double d = (double)((atlas[by][bx] >> (8 * k)) & 255u) / 255.0;
            const double top = a * (1 - tx) + b * tx, bottom = c0 * (1 - tx) + d * tx;
            const double texel = top * (1 - ty) + bottom * ty;
            const double ctop = p.corners[k] * (1 - fx) + p.corners[4 + k] * fx;
            const double cbot = p.corners[8 + k] * (1 - fx) + p.corners[12 + k] * fx;
            s[k] = sat(texel * (ctop * (1 - fy) + cbot * fy));
        }
        for (int k = 0; k < 3; ++k) {
            if (p.blend == 1u) {
                c[k] = sat(c[k] + s[k] * s[3]);
            } else if (p.blend == 2u) {
                c[k] = sat(c[k] - s[k] * s[3]);
            } else {
                c[k] = c[k] * (1.0 - s[3]) + s[k] * s[3];
            }
        }
    }
    return (uint)(c[0] * 255.0 + 0.5) | ((uint)(c[1] * 255.0 + 0.5) << 8) | ((uint)(c[2] * 255.0 + 0.5) << 16);
}

static uint32_t fuzz_state = 0xabcdef1u;
static uint fuzz_word(void)
{
    fuzz_state ^= fuzz_state << 13;
    fuzz_state ^= fuzz_state >> 17;
    fuzz_state ^= fuzz_state << 5;
    return fuzz_state;
}
static float fuzz_float(float lo, float hi) { return lo + (hi - lo) * (float)(fuzz_word() & 0xffffffu) / 16777216.0f; }

int main(void)
{
    int fails = 0;
    long exact = 0, one = 0, texels = 0, shown = 0;
    /* (1) the classification's truth table */
    {
        for (int active = 0; active < 2; ++active)
            for (int ready = 0; ready < 2; ++ready)
                for (int animated = 0; animated < 2; ++animated)
                    for (uint placed = 0; placed < 3; ++placed)
                        for (int plain = 0; plain < 2; ++plain) {
                            const int got = khdays_pic_piece_tile(active, ready, animated, placed, plain);
                            const int want = !active ? KHDAYS_PPF_OFF : !ready ? KHDAYS_PPF_NO_SHADER
                                             : !animated ? KHDAYS_PPF_NOT_ANIM : placed == 0 ? KHDAYS_PPF_NO_PIECE
                                             : !plain ? KHDAYS_PPF_SHAPES : KHDAYS_PPF_OK;
                            if (got != want) {
                                ++fails;
                                printf("FAIL class active %d ready %d anim %d placed %u plain %d: got %d want %d\n", active,
                                       ready, animated, placed, plain, got, want);
                            }
                        }
        if (khdays_pic_piece_active(0, 1) || !khdays_pic_piece_active(1, 0) || khdays_pic_piece_active(2, 0) ||
            !khdays_pic_piece_active(2, 1)) {
            ++fails;
            printf("FAIL the ab way\n");
        }
    }
    /* (2) the ground, frame after frame over random scenes */
    for (int frame = 0; frame < 60; ++frame) {
        const float bscale = fuzz_float(0.6f, 3.2f), bx = fuzz_float(-40.0f, 40.0f), by = fuzz_float(-20.0f, 20.0f);
        piece_count = 1 + (int)(fuzz_word() % 40u);
        ground_word = fuzz_word() & 0xffffffu;
        for (int y = 0; y < ATLAS; ++y)
            for (int x = 0; x < ATLAS; ++x)
                atlas[y][x] = fuzz_word();
        const float picture_w = (float)(DOTS_W * SCALE), picture_h = (float)(DOTS_H * SCALE);
        for (int n = 0; n < piece_count; ++n) {
            Piece &p = pieces[n];
            const float w = fuzz_float(4.0f, picture_w / bscale), h = fuzz_float(4.0f, picture_h / bscale);
            p.rect[0] = fuzz_float(-20.0f, picture_w / bscale);
            p.rect[1] = fuzz_float(-20.0f, picture_h / bscale);
            p.rect[2] = p.rect[0] + w;
            p.rect[3] = p.rect[1] + h;
            p.texels[0] = fuzz_float(0.0f, (float)ATLAS - 8.0f);
            p.texels[1] = fuzz_float(0.0f, (float)ATLAS - 8.0f);
            p.texels[2] = fuzz_float(2.0f, (float)ATLAS - p.texels[0]);
            p.texels[3] = fuzz_float(2.0f, (float)ATLAS - p.texels[1]);
            if (fuzz_word() % 5u == 0u) { /* turned over: a negative width or height */
                p.texels[0] += p.texels[2];
                p.texels[2] = -p.texels[2];
            }
            if (fuzz_word() % 7u == 0u) {
                p.texels[1] += p.texels[3];
                p.texels[3] = -p.texels[3];
            }
            for (int k = 0; k < 16; ++k)
                p.corners[k] = fuzz_word() % 4u == 0u ? fuzz_float(0.0f, 1.0f) : 1.0f;
            p.blend = fuzz_word() % 3u;
            memcpy(piece_mem + n * 32 + 0, p.rect, 16);
            memcpy(piece_mem + n * 32 + 4, p.texels, 16);
            memcpy(piece_mem + n * 32 + 8, p.corners, 64);
            piece_mem[n * 32 + 24] = p.blend;
        }
        /* the bins as bin_tiles makes them: tile t's shapes first (none here), then its pieces in order */
        std::vector<uint> bins;
        std::vector<std::vector<uint>> per(TILES);
        for (int n = 0; n < piece_count; ++n) {
            int x0, x1, y0, y1;
            khdays_pic_piece_box(pieces[n].rect, bscale, bx, by, (float)SCALE, TILES_X, TILES_Y, 1.0f / 64.0f, &x0, &x1,
                                 &y0, &y1);
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x)
                    per[y * TILES_X + x].push_back((uint)n);
        }
        const uint tiles = TILES;
        bins.assign(2 * (tiles + 1), 0);
        uint at = 2 * (tiles + 1);
        for (uint t = 0; t < tiles; ++t) { bins[t] = at; }                      /* no shapes */
        bins[tiles] = at;
        for (uint t = 0; t < tiles; ++t) {
            bins[tiles + 1 + t] = at;
            for (uint idx : per[t]) { bins.push_back(idx); ++at; }
        }
        bins[2 * tiles + 1] = at;
        lists = bins;
        pp::Params.backdrop = ground_word;
        pp::Params.backdrop_x = bx;
        pp::Params.backdrop_y = by;
        pp::Params.backdrop_scale = bscale;
        pp::shapes._m0 = lists.data();
        pp::pieces_1._m0 = piece_mem;
        for (uint t = 0; t < tiles; ++t) {
            uint first, count;
            khdays_pic_piece_slice(lists.data(), tiles, t, &first, &count);
            pp::piece_first = first;
            pp::piece_count = count;
            const uint tx = t % TILES_X, ty = t / TILES_X;
            for (uint iy = 0; iy < TILE_DOTS * SCALE; ++iy)
                for (uint ix = 0; ix < TILE_DOTS * SCALE; ++ix) {
                    const uint x = tx * TILE_DOTS * SCALE + ix, y = ty * TILE_DOTS * SCALE + iy;
                    const float px = ((float)x + 0.5f - bx) / bscale, py = ((float)y + 0.5f - by) / bscale;
                    const uint got = pp::backdrop_at(uvec2(x, y));
                    const uint want = reference(px, py);
                    ++texels;
                    if (got == want) {
                        ++exact;
                    } else {
                        int worst = 0;
                        for (int k = 0; k < 3; ++k) {
                            const int d = std::abs((int)((got >> (8 * k)) & 255u) - (int)((want >> (8 * k)) & 255u));
                            worst = d > worst ? d : worst;
                        }
                        if (worst <= 1) {
                            ++one;
                        } else if (++shown <= 5) {
                            ++fails;
                            printf("FAIL frame %d tile %u texel (%u,%u): shader %06x reference %06x\n", frame, t, x, y,
                                   got, want);
                        } else {
                            ++fails;
                        }
                    }
                }
        }
    }
    printf("pic_piece_test: %ld texels, %ld exact, %ld within one level, %d failures\n", texels, exact, one, fails);
    (void)ref_texel; (void)vec3_from; (void)as_float; (void)as_uint;
    return fails != 0 ? 1 : 0;
}
