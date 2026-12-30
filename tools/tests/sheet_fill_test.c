/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* A new sheet's smaller copies (gfx/mips.c) and its empty tiles' summary (hd_empty.h), made with few divisions: byte for
 * byte those of the plain loops they replace, kept here as the reference; and faster. */
#include "gfx/mips.h"
#include "hd_empty.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static void mips_plain(const uint8_t *rgba, uint32_t w, uint32_t h, uint8_t *out)
{
    const uint8_t *from = rgba;
    while (w > 1 || h > 1) {
        const uint32_t nw = w > 1 ? w / 2 : 1, nh = h > 1 ? h / 2 : 1;
        for (uint32_t y = 0; y < nh; ++y)
            for (uint32_t x = 0; x < nw; ++x) {
                uint32_t c[3] = {0, 0, 0}, plain[3] = {0, 0, 0}, a = 0;
                uint8_t *o = out + ((size_t)y * nw + x) * 4u;
                for (uint32_t k = 0; k < 4; ++k) {
                    const uint32_t tx = x * 2u + (k & 1u), ty = y * 2u + (k >> 1);
                    const uint32_t sx = tx < w - 1u ? tx : w - 1u, sy = ty < h - 1u ? ty : h - 1u;
                    const uint8_t *t = from + ((size_t)sy * w + sx) * 4u;
                    for (int i = 0; i < 3; ++i) { c[i] += (uint32_t)t[i] * t[3]; plain[i] += t[i]; }
                    a += t[3];
                }
                for (int i = 0; i < 3; ++i)
                    o[i] = (uint8_t)(a > 0 ? (c[i] + a / 2u) / a : (plain[i] + 2u) / 4u);
                o[3] = (uint8_t)((a + 2u) / 4u);
            }
        from = out;
        out += (size_t)nw * nh * 4u;
        w = nw;
        h = nh;
    }
}

static void empty_plain(uint32_t *out, const uint32_t *level0, const uint32_t *mips, uint32_t w, uint32_t h, uint32_t info)
{
    const uint32_t words = khdays_empty_words(w, h, info);
    if (words == 0u) return;
    memset(out, 0, (size_t)words * 4u);
    if (khdays_empty_is_sheet(info)) {
        const uint32_t columns = info >> 16;
        uint32_t side = 8u * ((info >> 8) & 0xffu), lw = w, lh = h;
        const uint32_t tiles = columns * ((h + side - 1u) / side);
        const uint32_t *texels = level0;
        out[0] = (KHDAYS_EMPTY_TILES << 28) | tiles;
        for (;;) {
            for (uint32_t y = 0; y < lh; ++y)
                for (uint32_t x = 0; x < lw; ++x) {
                    const uint32_t t = texels[(size_t)y * lw + x];
                    const int shows = (info & 1u) != 0u ? (t & 0xffu) != 0u : (t >> 24) != 0u;
                    const uint32_t col = x / side, tile = (y / side) * columns + col;
                    if (shows && col < columns && tile < tiles) out[1u + tile / 32u] |= 1u << (tile % 32u);
                }
            if ((info & 8u) == 0u || mips == NULL || (side & 1u) != 0u) break;
            texels = texels == level0 ? mips : texels + (size_t)lw * lh;
            lw = lw > 1u ? lw >> 1 : 1u;
            lh = lh > 1u ? lh >> 1 : 1u;
            side >>= 1;
        }
        return;
    }
    const uint32_t bw = (w + 7u) / 8u, per = (bw * ((h + 7u) / 8u) + 31u) / 32u;
    out[0] = (KHDAYS_EMPTY_BLOCKS << 28) | per;
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x) {
            const uint32_t t = level0[(size_t)y * w + x], bit = (y / 8u) * bw + x / 8u;
            if ((t >> 24) != 0u) out[1u + bit / 32u] |= 1u << (bit % 32u);
            if ((t & 0x100u) != 0u) out[1u + per + bit / 32u] |= 1u << (bit % 32u);
        }
}

static uint32_t seed = 9u;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; return seed ^= seed << 5; }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6; }

/* pictures as sheets are: clear and solid patches, soft edges, noise; `kind` how much of each */
static void paint(uint32_t *p, uint32_t w, uint32_t h, uint32_t kind)
{
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x) {
            const uint32_t patch = (x / 23u * 7u + y / 19u * 13u + seed % 3u) % 5u;
            const uint32_t a = kind == 0 ? rnd() & 255u : kind == 1 ? (patch < 3u ? 0u : 255u)
                             : kind == 2 ? (patch == 0u ? rnd() & 255u : patch < 3u ? 0u : 255u) : rnd() % 997u == 0u;
            p[(size_t)y * w + x] = kind == 3 && a == 0u ? 0u : (rnd() & 0xffffffu) | a << 24;
        }
}

int main(void)
{
    for (unsigned n = 0; n < 1500; ++n) {
        const uint32_t scale = 1u + rnd() % 9u, columns = 1u + rnd() % 12u, sheet = n % 3u != 0u;
        /* a sheet is at least a tile each way (tiles2d.c sheet_met takes no other), its last row or column cut at times */
        const uint32_t least = sheet ? 8u * scale : 1u;
        const uint32_t w = sheet && n % 5u ? columns * 8u * scale : least + rnd() % 200u, h = least + rnd() % 200u;
        const uint32_t info = sheet ? columns << 16 | scale << 8 | 2u | (n % 4u == 1u ? 1u : 8u) : 0u;
        const uint32_t m = khdays_mips_words(w, h), e = khdays_empty_words(w, h, info);
        uint32_t *p = malloc((size_t)w * h * 4u), *a = malloc((m + 1u) * 4u), *b = malloc((m + 1u) * 4u);
        uint32_t *c = malloc((e + 1u) * 4u), *d = malloc((e + 1u) * 4u);
        paint(p, w, h, n / 3u % 4u);
        a[m] = b[m] = c[e] = d[e] = 0x5a5a5a5au;
        mips_plain((uint8_t *)p, w, h, (uint8_t *)a);
        khdays_mips_make((uint8_t *)p, w, h, (uint8_t *)b);
        if (memcmp(a, b, (m + 1u) * 4u)) { printf("smaller copies differ: %ux%u\n", w, h); return 1; }
        empty_plain(c, p, n % 7u ? a : NULL, w, h, info);
        khdays_empty_build(d, p, n % 7u ? a : NULL, w, h, info);
        if (memcmp(c, d, (e + 1u) * 4u)) { printf("summary differs: %ux%u info %08x\n", w, h, info); return 1; }
        free(p); free(a); free(b); free(c); free(d);
    }
    { /* res_en.p2's size */
        const uint32_t w = 1024, h = 2816, info = 32u << 16 | 4u << 8 | 10u, m = khdays_mips_words(w, h);
        uint32_t *p = malloc((size_t)w * h * 4u), *a = malloc((size_t)m * 4u), out[4096];
        double t[5];
        paint(p, w, h, 2);
        t[0] = now(); mips_plain((uint8_t *)p, w, h, (uint8_t *)a);
        t[1] = now(); khdays_mips_make((uint8_t *)p, w, h, (uint8_t *)a);
        t[2] = now(); empty_plain(out, p, a, w, h, info);
        t[3] = now(); khdays_empty_build(out, p, a, w, h, info);
        t[4] = now();
        printf("1024x2816: smaller copies %.1f -> %.1f ms, summary %.1f -> %.1f ms\n", t[1] - t[0], t[2] - t[1], t[3] - t[2], t[4] - t[3]);
        free(p); free(a);
    }
    printf("sheet_fill_test: ok\n");
    return 0;
}
