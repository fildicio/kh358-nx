/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* hd_half.h: a sheet at 8 times the DS's size without its full-size level gives the shader's own code (compose.h)
 * the same colour at every output pixel of every tile, the 2D at 1 to 4 times; and its summary of the clear tiles
 * never hides one that shows. HALF_SABOTAGE leaves the info word as it was: must be caught. */
#include "../../port/host/switch/gl2d/compose_host.c"
#include "../../port/gfx/mips.h"
#include "../../port/host/switch/hd_empty.h"
#include "../../port/host/switch/hd_half.h"
#include <stdlib.h>
enum { COLS = 5, ROWS = 6, W = COLS * 64, H = ROWS * 64 };
int main(void)
{
    const uint32_t mips = khdays_mips_words(W, H), info = 2u | 8u << 8 | COLS << 16, first = 8u;
    uint32_t *hd = calloc(first + W * H + 2u * mips, 4), *base = hd + first, *half = base + W * H + mips;
    const uint32_t half_info = khdays_hd_half_info(info | 8u);
    uint32_t *sum = malloc(4u * khdays_empty_words(W / 2, H / 2, half_info));
    unsigned long long compared = 0, shown = 0, wrong = 0, hidden = 0, past = 0;
    srand(7);
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const int tile = y / 64 * COLS + x / 64;
            const uint32_t a = tile % 7 == 3 ? 0u : tile % 3 == 0 ? (uint32_t)rand() & 255u : rand() % 4 ? 255u : 0u;
            base[y * W + x] = a << 24 | ((uint32_t)rand() & 0xffffffu);
        }
    }
    khdays_mips_make((const uint8_t *)base, W, H, (uint8_t *)(base + W * H));
    khdays_mips_make((const uint8_t *)base, W, H, (uint8_t *)half);
    hd[0] = first, hd[1] = W, hd[2] = H, hd[3] = info | 8u;
    hd[4] = first + W * H + mips, hd[5] = W / 2, hd[6] = H / 2;
#ifdef HALF_SABOTAGE
    hd[7] = info | 8u;
#else
    hd[7] = half_info;
#endif
    ch_hd = hd;
    if (!khdays_hd_half_can(info, 2u, 5u, 1, W, H, 4) || khdays_hd_half_can(info, 2u, 5u, 1, W, H, 5) ||
        khdays_hd_half_can(info | 1u, 2u, 5u, 1, W, H, 4) || khdays_hd_half_can(info, 2u, 5u, 0, W, H, 4)) {
        puts("the rule is wrong");
        return 1;
    }
    khdays_empty_build(sum, half, half + (W / 2) * (H / 2), W / 2, H / 2, half_info);
    for (int s = 1; s <= 5; ++s) {
        const float r = 1.0f / (float)s;
        for (uint32_t t = 0; t < COLS * ROWS; ++t) {
            for (int y = 0; y < 8 * s; ++y) {
                for (int x = 0; x < 8 * s; ++x) {
                    const float u = ((float)x + 0.5f) * r, v = ((float)y + 0.5f) * r;
                    const uint32_t one = kd_hd_colour(0, t, u, v, r, r), two = kd_hd_colour(1, t, u, v, r, r);
                    if (s == 5) {
                        past += one != two;
                        continue;
                    }
                    ++compared;
                    shown += one != 0u;
                    wrong += one != two;
                    hidden += two != 0u && (sum[1u + t / 32u] >> (t % 32u) & 1u) == 0u;
                }
            }
        }
    }
    printf("%llu pixels (%llu show): %llu differ, %llu hidden by the summary; at 5 times %llu differ (it is refused there)\n",
           compared, shown, wrong, hidden, past);
    return wrong || hidden || !shown || !past;
}
