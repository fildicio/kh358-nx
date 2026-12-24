/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* wide_cells_test.sh */
#include "describe.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "frame.h"
void old_khdays_gfx_describe_wide(uint32_t *, const KhdaysGfxMemory *, int);
void new_khdays_gfx_describe_wide(uint32_t *, const KhdaysGfxMemory *, int);
static uint32_t seed = 7;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static uint8_t vram[32][KHDAYS_VRAM_PAGE], palette[0x800];
static double ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1e3 + t.tv_nsec / 1e6; }
int main(void)
{
    static KhdaysVramPages pages;
    uint32_t versions[32];
    KhdaysGfxMemory m;
    double told = 0, tnew = 0;
    long marked = 0, wide = 0, texts = 0;
    memset(&m, 0, sizeof m);
    m.vram = &pages; m.palette = palette; m.bg_versions = versions;
    for (int i = 0; i < 0x800; ++i) palette[i] = (uint8_t)rnd();
    for (int step = 0; step < 6000; ++step) {
        uint32_t a[KHDAYS_DESC_WORDS] = {0}, b[KHDAYS_DESC_WORDS];
        /* sparse characters: most tiles clear, some with one pixel, some full */
        memset(vram, 0, sizeof vram);
        for (int n = rnd() % (step % 4 ? 40 : 600); n > 0; --n) {
            uint8_t *t = &vram[rnd() % 32][(rnd() % (KHDAYS_VRAM_PAGE / 32)) * 32];
            if (rnd() % 3) t[rnd() % 32] = (uint8_t)(1u << rnd() % 8);
            else for (int i = 0; i < 32; ++i) t[i] = (uint8_t)rnd();
        }
        for (int p = 0; p < 32; ++p) { pages.page[KHDAYS_AREA_ABG][p] = rnd() % 12 ? vram[p] : NULL; versions[p] = rnd(); }
        a[KD_FLAGS] = 1u | KDF_BG0_IS_3D | (1u << KDF_BG_ON_SHIFT) | ((step % 3 ? 1u << rnd() % 3 : rnd() % 8) << (KDF_BG_ON_SHIFT + 1));
        a[KD_MOSAIC] = (1 + rnd() % 8) | (1 + rnd() % 8) << 8;
        for (int l = 0; l < 4; ++l) {
            uint32_t *w = a + KD_LAYERS + l * KD_LAYER_WORDS;
            uint32_t kind = l == 0 ? KDK_3D : rnd() % 6 ? KDK_TEXT : KDK_AFFINE;
            texts += kind == KDK_TEXT;
            if (kind == KDK_TEXT && rnd() % 2) kind |= KDL_256COLOURS;
            if (rnd() % 8 == 0) kind |= KDL_MOSAIC;
            w[KDL_KIND] = kind;
            w[KDL_WIDTH] = 256u << rnd() % 2; w[KDL_HEIGHT] = 256u << rnd() % 2;
            w[KDL_MAP] = (rnd() % 32) * 0x800u + (rnd() % 4) * 0x10000u; w[KDL_CHARS] = (rnd() % 16) * 0x4000u;
            w[KDL_HOFS] = rnd() % 512; w[KDL_VOFS] = rnd() % 512;
            if ((kind & 0xff) == KDK_AFFINE) { w[KDL_PAPB] = 0x100; w[KDL_PCPD] = 0x100u << 16; }
            /* a map of mostly one clear tile */
            if ((kind & 0xff) == KDK_TEXT)
                for (int n = step % 4 ? 2 + rnd() % 60 : rnd() % 200; n > 0; --n) {
                    uint32_t at = (w[KDL_MAP] + (rnd() % 0x1000) * 2) & 0x7ffff;
                    uint16_t e = (uint16_t)rnd();
                    if (step % 4) { /* a tile of this layer's that shows something */
                        uint32_t t = (e & 0x3ffu) * ((kind & KDL_256COLOURS) ? 64u : 32u) + w[KDL_CHARS];
                        t &= 0x7ffff;
                        vram[t / KHDAYS_VRAM_PAGE][t % KHDAYS_VRAM_PAGE + rnd() % 32] |= (uint8_t)(1u << rnd() % 8);
                    }
                    memcpy(&vram[at / KHDAYS_VRAM_PAGE][at % KHDAYS_VRAM_PAGE], &e, 2);
                }
        }
        memcpy(b, a, sizeof a);
        double t0 = ms(); old_khdays_gfx_describe_wide(a, &m, 344); double t1 = ms(); new_khdays_gfx_describe_wide(b, &m, 344);
        told += t1 - t0; tnew += ms() - t1;
        wide += a[KD_WIDE] != 0;
        for (int i = 0; i < 48; ++i) marked += a[KD_SIDES + i] != 0;
        if (memcmp(a, b, sizeof a) != 0) { printf("wide_cells_test: FAIL at step %d\n", step); return 1; }
    }
    printf("wide_cells_test: 6000 descriptions the same (%ld wide, %ld side words set, %ld text layers); %.3f ms each before, %.3f now\n", wide, marked, texts, told / 6000, tnew / 6000);
    return marked < 1000;
}
