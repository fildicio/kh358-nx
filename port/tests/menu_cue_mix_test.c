/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The Switch's menu cue voices (host/switch/menu_cue_mix.c) on a Mac or Linux: the resample to 48 kHz
 * stereo, and the mix into a buffer -- gained, saturated, two voices together, ended at their last frame.
 * Prints "all menu cue checks passed" and exits 0, or names each failure.
 *
 *   cc -std=gnu17 -I port/host/switch port/host/switch/menu_cue_mix.c port/tests/menu_cue_mix_test.c -lpthread */
#include "menu_cue_mix.h"

#include <stdio.h>
#include <string.h>

static int failures;

#define CHECK(condition)                                                                                               \
    do {                                                                                                               \
        if (!(condition)) {                                                                                            \
            fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);                                    \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

int main(void)
{
    /* mono 24 kHz: twice the frames, both sides the same, the halfway samples between */
    {
        static const int16_t mono[3] = {0, 1000, -1000};
        int16_t out[6 * 2];
        CHECK(khdays_cue_resampled_frames(3, 24000) == 6);
        khdays_cue_resample(mono, 3, 1, 24000, out);
        CHECK(out[0] == 0 && out[1] == 0);
        CHECK(out[2] == 500 && out[3] == 500);
        CHECK(out[4] == 1000 && out[5] == 1000);
        CHECK(out[6] == 0 && out[7] == 0);
        CHECK(out[8] == -1000 && out[10] == -1000); /* the last held past the end */
    }
    /* stereo at 48 kHz: the same samples */
    {
        static const int16_t stereo[4] = {100, -200, 300, -400};
        int16_t out[4];
        CHECK(khdays_cue_resampled_frames(2, 48000) == 2);
        khdays_cue_resample(stereo, 2, 2, 48000, out);
        CHECK(memcmp(out, stereo, sizeof(out)) == 0);
    }
    /* the mix: gained, saturated both ways, two voices summed, a voice ended at its last frame */
    {
        static const int16_t loud[2 * 2] = {20000, -20000, 20000, -20000};
        static const int16_t soft[3 * 2] = {100, 100, 100, 100, 100, 100};
        int16_t out[4 * 2] = {20000, -20000, 0, 0, 0, 0, 0, 0};
        khdays_cue_play(loud, 2, 1.0f);
        khdays_cue_play(soft, 3, 0.5f);
        CHECK(khdays_cue_mix(out, 4) == 2);
        CHECK(out[0] == 32767 && out[1] == -32768);
        CHECK(out[2] == 20050 && out[3] == -19950);
        CHECK(out[4] == 50 && out[5] == 50);
        CHECK(out[6] == 0 && out[7] == 0);
        memset(out, 0, sizeof(out));
        CHECK(khdays_cue_mix(out, 4) == 0);
        CHECK(out[0] == 0);
    }
    /* a voice longer than a buffer goes on in the next */
    {
        static const int16_t tone[3 * 2] = {1, 1, 2, 2, 3, 3};
        int16_t out[2 * 2] = {0};
        khdays_cue_play(tone, 3, 1.0f);
        CHECK(khdays_cue_mix(out, 2) == 1 && out[0] == 1 && out[2] == 2);
        memset(out, 0, sizeof(out));
        CHECK(khdays_cue_mix(out, 2) == 1 && out[0] == 3 && out[2] == 0);
        CHECK(khdays_cue_mix(out, 2) == 0);
    }
    if (failures == 0) {
        printf("all menu cue checks passed\n");
    }
    return failures == 0 ? 0 : 1;
}
