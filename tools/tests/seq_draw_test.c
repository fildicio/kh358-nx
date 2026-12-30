/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The HUD pictures' texels: seq_draw.h against the plain way (seq_draw_ref.h) on random programs -- every blend, depth,
 * tint, filter, the text inserted or on top, the radar, half size, a changed box alone -- and the two ways' time on a
 * radar and an HP gauge. Built twice into objects (each has static state), linked here. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "sequence_image.h"
typedef struct { int width, height, stride, half, shrink, part, box[4]; } How;
void draw_new(const unsigned *words, const How *how, uint32_t *out);
void draw_ref(const unsigned *words, const How *how, uint32_t *out);

enum { PICS = 5, SIDE = 256 };
uint32_t test_pics[PICS][SIDE * SIDE];
const int test_w[PICS] = {256, 64, 96, 200, 1}, test_h[PICS] = {256, 16, 40, 60, 1};
static unsigned words[KSI_WORDS];
static uint32_t *a, *b, seed = 7;
static uint32_t rnd(uint32_t n) { seed = seed * 1664525u + 1013904223u; return (seed >> 8) % n; }
static void num(unsigned at, float v) { memcpy(&words[at], &v, 4); }
static float real(float lo, float hi) { return lo + (hi - lo) * (float)rnd(10001) / 10000.0f; }

static void quad(unsigned q, float x, float y, float w, float h, float slant, uint32_t colour, int many, uint32_t flags, uint32_t blend)
{
    const unsigned at = KSI_HEADER + q * KSI_QUAD_WORDS;
    const float px[4] = {x, x + w, x + slant, x + w + slant}, py[4] = {y, y + slant / 2, y + h, y + h + slant / 2};
    const float u0 = real(0, 60), v0 = real(0, 10), u1 = real(0, 60), v1 = real(0, 16);
    for (unsigned c = 0; c < 4; ++c) {
        num(at + c * 5u, px[c]);
        num(at + c * 5u + 1u, py[c]);
        num(at + c * 5u + 2u, c & 1u ? u1 : u0);
        num(at + c * 5u + 3u, c & 2u ? v1 : v0);
        words[at + c * 5u + 4u] = many ? rnd(0xffffffffu) ^ (rnd(256) << 24) : colour;
    }
    words[at + KSI_FLAGS] = flags;
    words[at + KSI_DEPTH] = rnd(4);
    words[at + KSI_BLEND] = blend;
}

static void header(int w, int h, unsigned count)
{
    memset(words, 0, sizeof(words));
    words[KSI_WIDTH] = (unsigned)w, words[KSI_HEIGHT] = (unsigned)h, words[KSI_COUNT] = count;
    words[KSI_ATLAS] = 0, words[KSI_LOGICAL_W] = 128, words[KSI_LOGICAL_H] = 128;
    words[KSI_FACE] = words[KSI_HD_FACE] = 0xffffffffu;
    num(KSI_SCALE, 3.0f);
}

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }

static int timed(const char *what, const How *how)
{
    double at = now(), plain, fast;
    for (int i = 0; i < 40; ++i) draw_ref(words, how, a);
    plain = (now() - at) / 40, at = now();
    for (int i = 0; i < 40; ++i) draw_new(words, how, b);
    fast = (now() - at) / 40;
    printf("%s: %.2f ms the plain way, %.2f ms now (%.1fx)\n", what, plain, fast, plain / fast);
    return fast < plain;
}

int main(void)
{
    unsigned long long texels = 0, off_one = 0;
    a = malloc(400 * 400 * 4), b = malloc(400 * 400 * 4);
    for (int p = 0; p < PICS; ++p)
        for (int i = 0; i < SIDE * SIDE; ++i)
            test_pics[p][i] = rnd(3) ? rnd(0xffffffffu) ^ (rnd(256) << 24) : rnd(2) ? 0u : 0xff000000u | rnd(0xffffff);
    for (int n = 0; n < 1500; ++n) {
        How how = {0};
        const unsigned count = rnd(12);
        const int w = 1 + (int)rnd(200), h = 1 + (int)rnd(120);
        header(w, h, count);
        for (unsigned q = 0; q < count; ++q)
            quad(q, real(-20, 70), real(-20, 50), real(rnd(9) ? 1 : 0, 60), real(1, 40), rnd(3) ? 0 : real(-20, 20),
                 rnd(2) ? 0x80808080u : 0x40ff8020u, rnd(3) == 0, rnd(32) | (rnd(5) ? 4u : 0u), rnd(4) ? 0u : 1u + rnd(2));
        num(KSI_VIEW_X, real(-10, 10)), num(KSI_VIEW_Y, real(-10, 10));
        if (rnd(2)) {
            words[KSI_FACE] = 2, words[KSI_HD_FACE] = rnd(2) ? 3 : 0xffffffffu;
            num(KSI_FACE_X, real(-20, 60)), num(KSI_FACE_Y, real(-10, 40)), num(KSI_FACE_W, 96), num(KSI_FACE_H, 40);
            if (rnd(2)) {
                words[KSI_TEXT_INSERT] = 1u + rnd(count + 2u);
                num(KSI_TEXT_SCALE, real(0.5f, 2)), num(KSI_TEXT_ALPHA, real(0, 1));
                num(KSI_TEXT_CLIP_X, real(-10, 30)), num(KSI_TEXT_CLIP_Y, real(-10, 30));
                num(KSI_TEXT_CLIP_W, real(0, 100)), num(KSI_TEXT_CLIP_H, real(0, 60));
            }
        }
        if (rnd(4) == 0) {
            words[KSI_RADAR_MASK] = 2, words[KSI_RADAR_ICONS] = 3, words[KSI_RADAR_ICON_W] = 64, words[KSI_RADAR_ICON_H] = 64;
            num(KSI_RADAR_ALPHA, real(0.2f, 1));
        }
        how.width = w, how.height = h, how.stride = w + (int)rnd(5);
        how.half = rnd(4) == 0, how.shrink = how.half && rnd(2);
        if (how.shrink) how.stride = (w + 1) / 2;
        if (rnd(3) == 0) {
            how.part = 1;
            how.box[0] = (int)rnd((uint32_t)w), how.box[1] = (int)rnd((uint32_t)h);
            how.box[2] = how.box[0] + 1 + (int)rnd((uint32_t)(w - how.box[0])), how.box[3] = how.box[1] + 1 + (int)rnd((uint32_t)(h - how.box[1]));
        }
        memset(a, 0x5a, 400 * 400 * 4), memset(b, 0x5a, 400 * 400 * 4);
        draw_ref(words, &how, a), draw_new(words, &how, b);
        for (int i = 0; i < 400 * 400; ++i) {
            if (a[i] == b[i]) continue;
            for (int k = 0; k < 32; k += 8) {
                const int d = (int)((a[i] >> k) & 255u) - (int)((b[i] >> k) & 255u);
                if (d > 1 || d < -1) { printf("FAIL program %d texel %d: plain %08x, now %08x\n", n, i, a[i], b[i]); return 1; }
            }
            ++off_one;
        }
        texels += (unsigned)(w * h);
    }
    printf("1500 programs, %llu texels: %llu one step apart in a channel (rounding), none further\n", texels, off_one);
    if (off_one * 1000 > texels) return 1;
    How radar = {288, 288, 288, 0, 0, 0, {0}}, gauge = {360, 288, 360, 0, 0, 0, {0}};
    header(288, 288, 6);
    quad(0, 0, 0, 96, 96, 0, 0x80808080u, 0, 4 | 8 | 16, 0);
    for (unsigned q = 1; q < 6; ++q) quad(q, 10.f * q, 9.f * q, 12, 12, 3, 0x80808080u, 0, 4 | 8 | 16, 0);
    words[KSI_RADAR_MASK] = 2, words[KSI_RADAR_ICONS] = 3, words[KSI_RADAR_ICON_W] = 64, words[KSI_RADAR_ICON_H] = 64;
    num(KSI_RADAR_ALPHA, 0.8f);
    if (!timed("radar 288x288", &radar)) return 1;
    header(360, 288, 30);
    for (unsigned q = 0; q < 30; ++q) quad(q, 60 + 2.f * (q % 12), 40 + 5.f * (q % 9), 14, 10, 4, 0x80808080u, q & 1, 4 | 8 | 16, 0);
    return !timed("gauge 360x288", &gauge);
}
