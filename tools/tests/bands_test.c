/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 fildicio and contributors */
/* bands.h: every piece done once and before the wait returns, by three threads and by one alone, work after work. */
#include "../../port/host/switch/bands.h"
#include <stdio.h>
#include <string.h>

static KhdaysBands bands = KHDAYS_BANDS_INITIALIZER;
static int cells[64], frame; /* not atomic: the sanitizer sees a piece taken twice or read early */
static void piece(int k)
{
    for (volatile int i = 0; i < 200; ++i) {
    }
    cells[k] += frame;
}
static void *own(void *unused)
{
    khdays_bands_take(&bands, 1);
    return unused;
}
int main(void)
{
    for (int threads = 0; threads < 3; ++threads) {
        for (frame = 1; frame <= 3000; ++frame) {
            const int count = 1 + frame % 48;
            memset(cells, 0, sizeof(cells));
            khdays_bands_begin(&bands, count, piece);
            khdays_bands_take(&bands, 0);
#ifndef BANDS_SABOTAGE
            khdays_bands_wait(&bands);
#endif
            for (int k = 0; k < 64; ++k) {
                if (cells[k] != (k < count ? frame : 0)) {
                    printf("bands: frame %d piece %d: %d\n", frame, k, cells[k]);
                    return 1;
                }
            }
        }
        pthread_t t;
        pthread_create(&t, NULL, own, NULL);
    }
    return 0;
}
