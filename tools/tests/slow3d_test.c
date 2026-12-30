/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* slow3d.h proved on the host: the 3D falls to the DS's dots for a scene too heavy, never for a menu's or for a frame
 * the GPU drew with its clock down. Built with -DKHDAYS_SLOW3D_SABOTAGE (the rule up to build 1230d) it must FAIL.
 * Run by tools/tests/slow3d_test.sh. */
#include "slow3d.h"

#include <stdio.h>
#include <string.h>

static int failed;

#define CHECK(what, cond)                                                                                              \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            printf("FAIL %s: %s (line %d)\n", what, #cond, __LINE__);                                                  \
            ++failed;                                                                                                  \
        }                                                                                                              \
    } while (0)

#define N 3

/* One frame as the window's thread makes it: its scale asked, drawn, its time told. Returns the scale. */
static int frame(KhdaysSlow3d *s, double ms_at_n, int in_camp, int npolys, int low_clock, int *did)
{
    const int menu = khdays_slow3d_menu(in_camp, npolys), scale = khdays_slow3d_scale(s, N, menu);
    const int r = khdays_slow3d_step(s, scale > 1 ? ms_at_n : ms_at_n / (N * N), scale, menu, low_clock, 0);
    if (did != NULL) {
        *did = r;
    }
    return scale;
}

int main(void)
{
    KhdaysSlow3d s;
    int did, ds = 0;

    /* 1: 30 Dec, vblanks 69000-69900: Holo-Missions' first 3D drawn in the fade's boost, then the menu again */
    memset(&s, 0, sizeof(s));
    ds += frame(&s, 109.1, 1, 90, 1, &did) != N;
    CHECK("1 told in the log", did == SLOW3D_LOW_CLOCK);
    for (int i = 0; i < 40; ++i) {
        ds += frame(&s, 9.7, 1, 90, 0, NULL) != N;
    }
    for (int i = 0; i < 120; ++i) {
        ds += frame(&s, 9.7, 1, 121, 0, NULL) != N;
    }
    CHECK("1 Roxas never in the DS's dots", ds == 0);

    /* 2: the same boost over a room's list */
    memset(&s, 0, sizeof(s));
    for (int i = 0; i < 10; ++i) {
        CHECK("2 the clock, not the scene", frame(&s, 120.0, 0, 1200, 1, NULL) == N);
    }
    CHECK("2 nothing kept of them", !s.latched && s.slow_frames == 0);

    /* 3: one hitch, or two running, in the field */
    frame(&s, 150.0, 0, 1200, 0, NULL);
    frame(&s, 150.0, 0, 1200, 0, NULL);
    frame(&s, 20.0, 0, 1200, 0, NULL);
    CHECK("3 a hitch is no heavy scene", frame(&s, 20.0, 0, 1200, 0, NULL) == N);

    /* 4: a scene truly too heavy falls, and the menu opened over it does not */
    memset(&s, 0, sizeof(s));
    frame(&s, 65.0, 0, 3246, 0, NULL);
    frame(&s, 65.0, 0, 3246, 0, NULL);
    frame(&s, 65.0, 0, 3246, 0, &did);
    CHECK("4 falls at the third", did == SLOW3D_DROP);
    CHECK("4 the field at 1x", frame(&s, 65.0, 0, 3246, 0, NULL) == 1);
    CHECK("4 the camp's character at N", frame(&s, 12.0, 1, 900, 0, NULL) == N);
    CHECK("4 a small list at N", frame(&s, 12.0, 0, 121, 0, NULL) == N);
    CHECK("4 the field still at 1x", frame(&s, 65.0, 0, 3246, 0, NULL) == 1);

    /* 5: and climbs back after 60 quiet frames, the next time after 120 */
    for (int i = 0; i < 59; ++i) {
        CHECK("5 not yet", frame(&s, 20.0, 0, 800, 0, &did) == 1 && did == SLOW3D_NOTHING);
    }
    frame(&s, 20.0, 0, 800, 0, &did);
    CHECK("5 back", did == SLOW3D_BACK && frame(&s, 20.0, 0, 800, 0, NULL) == N);
    for (int i = 0; i < 3; ++i) {
        frame(&s, 65.0, 0, 3246, 0, &did);
    }
    CHECK("5 again, twice as long", did == SLOW3D_DROP && khdays_slow3d_quiet_needed(&s) == 120);

    /* 6: near a hung GPU one frame is enough */
    memset(&s, 0, sizeof(s));
    frame(&s, 900.0, 0, 3246, 0, &did);
    CHECK("6 900 ms once", did == SLOW3D_DROP);

    /* 7: hd_3d_keep never falls */
    memset(&s, 0, sizeof(s));
    for (int i = 0; i < 10; ++i) {
        CHECK("7 kept", khdays_slow3d_step(&s, 900.0, N, 0, 0, 1) == SLOW3D_NOTHING && !s.latched);
    }

    printf(failed ? "slow3d_test: %d FAILED\n" : "slow3d_test: all passed\n", failed);
    return failed != 0;
}
