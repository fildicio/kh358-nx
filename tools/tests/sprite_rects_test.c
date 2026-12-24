/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* SPRITES2D's proof (port/host/switch/sprite_rects.h): every dot a changed sprite covers in the old or the
 * new description lies inside an output rect; a change outside the sprites' words, or a mosaic, is refused.
 * -DSPRITE_RECTS_SABOTAGE drops the old boxes: the test must FAIL.
 *     tools/tests/sprite_rects_test.sh */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../port/host/switch/sprite_rects.h"

#define WORDS (KD_WIDE + 64)
static uint32_t st = 777u;
static uint32_t rnd(void) { st ^= st << 13; st ^= st >> 17; st ^= st << 5; return st; }

static int covers(const uint32_t *d, uint32_t i, int x, int y)
{
    const uint32_t b = KD_SPRITES + i * KD_SPRITE_WORDS, box = d[b + KDS_BOX];
    const int sx = (int)d[b + KDS_X], sy = (int)(box & 0xffu), bw = (int)((box >> 8) & 0xffu),
              bh = (int)((box >> 16) & 0xffu);
    if (!(d[b + KDS_SIZE] & KDS_SHOWN)) return 0;
    return x >= sx && x < sx + bw && (((y - sy) & 255) < bh);
}

static void rand_sprite(uint32_t *d, uint32_t i)
{
    const uint32_t b = KD_SPRITES + i * KD_SPRITE_WORDS;
    d[b + KDS_X] = (uint32_t)((int)(rnd() % 512u) - 256);
    d[b + KDS_BOX] = (rnd() % 256u) | (8u + rnd() % 120u) << 8 | (8u + rnd() % 120u) << 16;
    d[b + KDS_SIZE] = (rnd() % 3u ? KDS_SHOWN : 0u) | 0x4040u;
    d[b + KDS_TILE] = rnd() & 0xf3ffu;
}

int main(void)
{
    static uint32_t a[WORDS], b[WORDS];
    KhdaysSpriteRect out[64];
    uint32_t n;
    for (int t = 0; t < 2000; ++t) {
        memset(a, 0, sizeof(a));
        for (uint32_t i = 0; i < 128u; ++i) rand_sprite(a, i);
        memcpy(b, a, sizeof(a));
        for (int c = (int)(rnd() % 6u) + 1; c > 0; --c) rand_sprite(b, rnd() % 128u);
        const int r = khdays_sprite_rects(a, b, WORDS, out, 8u, &n);
        if (r == SPRITE_RECTS_NONE) {
            continue; /* only hidden sprites changed: no dot to bound */
        }
        if (r != SPRITE_RECTS_OK) { printf("FAIL: refused %d\n", r); return 1; }
        for (uint32_t i = 0; i < 128u; ++i) {
            if (!memcmp(a + KD_SPRITES + i * 6, b + KD_SPRITES + i * 6, 24)) continue;
            for (int y = 0; y < 192; ++y)
                for (int x = 0; x < 256; ++x) {
                    int hit = covers(b, i, x, y);
                    hit |= covers(a, i, x, y);
                    if (!hit) continue;
                    int in = 0;
                    for (uint32_t k = 0; k < n; ++k)
                        in |= x >= out[k].x0 && x < out[k].x1 && y >= out[k].y0 && y < out[k].y1;
                    if (!in) { printf("FAIL: sprite %u dot %d,%d outside the rects (trial %d)\n", i, x, y, t); return 1; }
                }
        }
    }
    memset(a, 0, sizeof(a)); memcpy(b, a, sizeof(a));
    b[KD_WIDE + 3] = 1u;
    if (khdays_sprite_rects(a, b, WORDS, out, 8u, &n) != SPRITE_RECTS_OTHER) { printf("FAIL: tail change\n"); return 1; }
    memcpy(b, a, sizeof(a)); b[KD_FLAGS] = 1u;
    if (khdays_sprite_rects(a, b, WORDS, out, 8u, &n) != SPRITE_RECTS_OTHER) { printf("FAIL: head change\n"); return 1; }
    memcpy(b, a, sizeof(a)); a[KD_MOSAIC] = b[KD_MOSAIC] = 0x0101u; rand_sprite(b, 3);
    if (khdays_sprite_rects(a, b, WORDS, out, 8u, &n) != SPRITE_RECTS_MOSAIC) { printf("FAIL: mosaic\n"); return 1; }
    if (!khdays_sprites_candidate(1u << 13, 1u << 13, 0, 0) || khdays_sprites_candidate(1u << 13, 1u << 13, 1, 0) ||
        khdays_sprites_candidate(1u << 13, 1u << 13, 0, 1) ||
        khdays_sprites_candidate((1u << 13) | 2u, 1u << 13, 0, 0)) {
        printf("FAIL: trigger\n"); return 1;
    }
    printf("sprite_rects_test: PASS\n");
    return 0;
}
