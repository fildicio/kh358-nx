/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* compose_cpu.c's near walk (only the sprites and elements near a few pixels) against the whole walk
 * (khdays_gfx_pixel_cpu: every sprite and element at every pixel), pixel for pixel, on random screens. */
#include "../../port/gfx/describe.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static uint32_t state = 1;
static uint32_t rnd(void)
{
    state ^= state << 13, state ^= state >> 17, state ^= state << 5;
    return state;
}
static uint8_t io[0x2000], palette[0x800], oam[0x800], vram[40][KHDAYS_VRAM_PAGE], bank[4][0x20000], left_obj[16], left_cells[4096 / 8 * 4];
static uint32_t texels[64 * 64], records[200 * KE_WORDS], layer3d[256 * 192], got[256 * 192], want[256 * 192];
static const uint32_t *image(uint32_t i)
{
    return i % 5 == 4 ? NULL : texels;
}
static void put16(uint8_t *at, uint32_t v)
{
    at[0] = (uint8_t)v, at[1] = (uint8_t)(v >> 8);
}
static float place(int whole, int range, int from)
{
    const float v = (float)((int)(rnd() % (unsigned)range) + from);
    return whole ? v : v + (float)(rnd() % 16) / 16.0f;
}
static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1000.0 + (double)t.tv_nsec / 1e6;
}
int main(int argc, char **argv)
{
    const int seeds = argc > 1 ? atoi(argv[1]) : 300;
    static KhdaysVramPages pages;
    long wrong = 0, with_elements = 0, with_sprites = 0, shown = 0;
    double near_ms = 0, whole_ms = 0;
    for (int seed = 1; seed <= seeds; ++seed) {
        KhdaysGfxMemory m;
        KhdaysGfxLatch latch = {{0, 0}};
        uint32_t desc[KHDAYS_DESC_WORDS];
        const int engine = seed & 1;
        uint8_t *const regs = io + (engine ? 0x1000 : 0);
        const uint32_t split = seed % 3 == 0 ? (KDF_SPLIT | KDF_FINE) : seed % 3 == 1 ? (uint32_t)KDF_FINE : 0u;
        state = (uint32_t)seed * 2654435761u | 1u;
        for (size_t i = 0; i < sizeof(io); ++i) io[i] = (uint8_t)rnd();
        for (size_t i = 0; i < sizeof(palette); ++i) palette[i] = (uint8_t)rnd();
        for (size_t i = 0; i < sizeof(oam); ++i) oam[i] = (uint8_t)rnd();
        for (int p = 0; p < 40; ++p)
            for (int i = 0; i < KHDAYS_VRAM_PAGE; ++i) vram[p][i] = rnd() % 3 ? (uint8_t)rnd() : 0;
        for (int b = 0; b < 4; ++b) for (int i = 0; i < 0x20000; i += 97) bank[b][i] = (uint8_t)rnd();
        for (size_t i = 0; i < 64 * 64; ++i) texels[i] = rnd() % 3 ? rnd() : 0;
        for (int i = 0; i < 256 * 192; ++i) layer3d[i] = rnd() % 4 ? (rnd() & 0x3f3f3fu) | 31u << 24 : 0;
        for (size_t i = 0; i < sizeof(left_obj); ++i) left_obj[i] = (uint8_t)(rnd() & rnd() & rnd());
        memset(left_cells, 0, sizeof(left_cells));
        /* the layers on, a display that is one most of the time */
        regs[2] = (uint8_t)(rnd() % 10 ? 1 : rnd() % 4);
        regs[0] &= 0x7fu;
        regs[1] |= 0x10u;
        if (seed % 4 == 0) put16(regs + 0x6c, 0);
        for (int i = 0; i < 128; ++i) { /* most sprites on the screen; some hidden */
            uint8_t *s = oam + (engine ? 0x400 : 0) + i * 8;
            if (rnd() % 4) s[0] = (uint8_t)(rnd() % 192);
            if (rnd() % 4) s[3] &= 0xfeu;
        }
        memset(&pages, 0, sizeof(pages));
        for (size_t a = 0; a < sizeof(pages.page) / sizeof(pages.page[0]); ++a)
            for (size_t p = 0; p < sizeof(pages.page[0]) / sizeof(pages.page[0][0]); ++p)
                pages.page[a][p] = vram[(a * 7 + p) % 40];
        memset(&m, 0, sizeof(m));
        m.vram = &pages, m.palette = palette, m.elements = records, m.element_texels = image;
        m.left_out_cells = left_cells, m.left_out_obj = left_obj, m.layer3d = engine == 0 && seed % 5 ? layer3d : NULL;
        for (int b = 0; b < 4; ++b) m.bank[b] = bank[b];
        khdays_gfx_describe(io, palette, oam, engine, &latch, desc);
        desc[KD_FLAGS] = (desc[KD_FLAGS] & ~(uint32_t)(KDF_SPLIT | KDF_FINE)) | split;
        desc[KD_LEFT_OUT] = seed % 2;
        desc[KD_ELEMENTS] = seed % 7 == 0 ? 0u : seed % 7 == 1 ? 150u : 1u + rnd() % 60u;
        for (uint32_t e = 0; e < desc[KD_ELEMENTS]; ++e) {
            uint32_t *r = records + e * KE_WORDS;
            const int whole = rnd() % 2;
            const float x = place(whole, 280, -20), y = place(whole, 210, -12);
            const float w = place(whole, seed % 7 == 1 ? 250 : 60, 0), h = place(whole, 24, 0);
            r[KE_SLOT] = rnd() & 0x7fu;
            memcpy(&r[KE_X], &x, 4), memcpy(&r[KE_Y], &y, 4), memcpy(&r[KE_W], &w, 4), memcpy(&r[KE_H], &h, 4);
            r[KE_IMAGE] = rnd() % 10, r[KE_IW] = rnd() % 65, r[KE_IH] = rnd() % 65;
        }
        with_elements += desc[KD_ELEMENTS] != 0;
        with_sprites += (desc[KD_FLAGS] & KDF_OBJ_ON) != 0;
        {
            const double a = now();
            double b;
            khdays_gfx_compose_cpu_split(desc, &m, got);
            b = now();
            for (int y = 0; y < 192; ++y) for (int x = 0; x < 256; ++x) want[y * 256 + x] = khdays_gfx_pixel_cpu(desc, &m, x, y);
            near_ms += b - a, whole_ms += now() - b;
        }
        for (int i = 0; i < 256 * 192; ++i) wrong += got[i] != want[i], shown += want[i] != want[0];
        { /* a rectangle of it: its own pixels only, the same ones, in 8 bits a channel */
            const int x0 = (int)(rnd() % 200), y0 = (int)(rnd() % 150), x1 = x0 + 1 + (int)(rnd() % 90), y1 = y0 + 1 + (int)(rnd() % 60);
            for (int i = 0; i < 256 * 192; ++i) got[i] = 0xdeadbeefu;
            khdays_gfx_compose_cpu_rect(desc, &m, got, x0, y0, x1, y1);
            for (int y = 0; y < 192; ++y) for (int x = 0; x < 256; ++x) {
                const uint32_t c = want[y * 256 + x], r = c & 63, g = (c >> 8) & 63, b = (c >> 16) & 63;
                const uint32_t w = x >= x0 && x < x1 && y >= y0 && y < y1
                                       ? ((r << 2) | (r >> 4)) << 16 | ((g << 2) | (g >> 4)) << 8 | ((b << 2) | (b >> 4)) : 0xdeadbeefu;
                wrong += got[y * 256 + x] != w;
            }
        }
    }
    printf("compose_near_test: %s (%d screens, %ld with elements, %ld with sprites, %ld%% of the pixels not the first's; %ld wrong)\n",
           wrong || !shown ? "FAIL" : "PASS", seeds, with_elements, with_sprites, shown * 100 / ((long)seeds * 256 * 192), wrong);
    printf("  near %.2f ms a screen, whole %.2f\n", near_ms / seeds, whole_ms / seeds);
    return wrong || !shown;
}
