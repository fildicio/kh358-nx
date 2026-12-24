/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* alpha_kind.h against the texel by texel look it replaced (opaque_replacement's, with the shaders' own decode), on
 * made-up pictures and, given paths, on real .kbc files; the two timed on those. */
#include "../../port/host/switch/alpha_kind.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
typedef unsigned int uint;
#include "../../port/shaders/bc_decode.hlsli"
static int old_kind(const uint32_t *words, uint32_t w, uint32_t h, int bc) /* 0 RGBA8, 1 BC1, 3 BC3 */
{
    size_t clear = 0, between = 0;
    const uint32_t per = bc == 1 ? 2u : 4u, across = (w + 3u) / 4u;
    if (bc) {
        for (uint32_t by = 0; by < (h + 3u) / 4u; ++by)
            for (uint32_t bx = 0; bx < across; ++bx) {
                const uint32_t *block = words + ((size_t)by * across + bx) * per;
                for (uint32_t ly = 0; ly < 4u && by * 4u + ly < h; ++ly)
                    for (uint32_t lx = 0; lx < 4u && bx * 4u + lx < w; ++lx) {
                        const unsigned a = per == 2u ? bc1_texel(block[0], block[1], lx, ly) >> 24
                                                     : bc3_alpha(block[0], block[1], lx, ly);
                        clear += a < 8u;
                        between += a >= 8u && a < 248u;
                    }
            }
    } else
        for (size_t k = 0; k < (size_t)w * h; ++k) {
            const unsigned a = words[k] >> 24;
            clear += a < 8u;
            between += a >= 8u && a < 248u;
        }
    return clear == 0u && between == 0u ? 1 : between == 0u && bc != 3 ? 3 : 2;
}
static int new_kind(const uint32_t *words, uint32_t w, uint32_t h, int bc)
{
    return bc == 1 ? khdays_alpha_kind_bc1(words, w, h) : bc == 3 ? khdays_alpha_kind_bc3(words, w, h)
                                                                 : khdays_alpha_kind_rgba(words, (size_t)w * h);
}
static uint32_t seed = 1;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; return seed ^= seed << 5; }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
int main(int argc, char **argv)
{
    static uint32_t words[64 * 64];
    int seen[4][4] = {{0}}, bad = 0;
    for (int n = 0; n < 600000 && !bad; ++n) {
        static const int kinds[3] = {0, 1, 3};
        const int bc = kinds[rnd() % 3u];
        const uint32_t w = 1u + rnd() % 13u, h = 1u + rnd() % 13u, style = rnd() % 6u;
        const uint32_t count = bc == 0 ? w * h : ((w + 3u) / 4u) * ((h + 3u) / 4u) * (bc == 1 ? 2u : 4u);
        for (uint32_t k = 0; k < count; ++k) words[k] = rnd();
        if (bc == 0) /* mostly solid, now and then an edge value */
            for (uint32_t k = 0; k < count; ++k) {
                static const uint32_t e[6] = {0u, 7u, 8u, 247u, 248u, 255u};
                words[k] = (words[k] & 0xffffffu) | (rnd() % 40u == 0u && style ? e[rnd() % (style < 3 ? 6u : 2u)] : 255u) << 24;
            }
        if (bc == 1)
            for (uint32_t k = 0; k < count; k += 2) {
                if (style) { uint32_t a = words[k] & 0xffffu, b = words[k] >> 16; words[k] = a > b ? a | b << 16 : b | a << 16; }
                if (rnd() % 9u == 0u) { words[k] = rnd() % 2u ? 0u : 0xffff0000u; words[k + 1] = 3u << (2u * (rnd() % 16u)); }
            }
        if (bc == 3)
            for (uint32_t k = 0; k < count; k += 4) {
                const uint32_t a0 = 246u + rnd() % 10u, a1 = 246u + rnd() % 10u;
                if (style) words[k] = (style > 3 ? 255u | 255u << 8 : a0 | a1 << 8) | (style & 1u ? 0u : words[k] & 0xffff0000u);
                if (style & 1u) words[k + 1] = rnd() % 7u ? 0u : 6u << (3u * (rnd() % 10u));
            }
        const int a = old_kind(words, w, h, bc), b = new_kind(words, w, h, bc);
        ++seen[bc][a];
        if (a != b) { printf("picture %d (kind %d, %ux%u): was %d, now %d\n", n, bc, w, h, a, b); bad = 1; }
    }
    if (!bad && (!seen[0][1] || !seen[0][2] || !seen[0][3] || !seen[1][1] || !seen[1][3] || !seen[3][1] || !seen[3][2])) {
        printf("an answer never came up\n"); bad = 1;
    }
    double was = 0, is = 0; int files = 0, k1 = 0, k2 = 0, k3 = 0;
    for (int i = 1; i < argc && !bad; ++i) {
        uint32_t head[5]; FILE *f = fopen(argv[i], "rb");
        if (!f) continue;
        if (fread(head, 1, 20, f) == 20 && !memcmp(head, "KBC1", 4) && (head[3] == 1 || head[3] == 3)) {
            const size_t bytes = (size_t)((head[1] + 3) / 4) * ((head[2] + 3) / 4) * (head[3] == 1 ? 8 : 16);
            uint32_t *t = malloc(bytes);
            if (fread(t, 1, bytes, f) == bytes) {
                double t0 = now(); const int a = old_kind(t, head[1], head[2], (int)head[3]);
                double t1 = now(); const int b = new_kind(t, head[1], head[2], (int)head[3]);
                double t2 = now(); was += t1 - t0; is += t2 - t1; ++files; k1 += b == 1; k2 += b == 2; k3 += b == 3;
                if (a != b) { printf("%s: was %d, now %d\n", argv[i], a, b); bad = 1; }
            }
            free(t);
        }
        fclose(f);
    }
    if (files) printf("%d files (%d solid, %d mixed, %d cut-out): texel by texel %.2f ms, by blocks %.3f ms\n", files, k1, k2, k3, was, is);
    return bad;
}
