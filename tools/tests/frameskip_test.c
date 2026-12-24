/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* frameskip's decisions on the host (frameskip.h): the off lever keeps the old behaviour (only a
 * late step's picture merges), on drops the picture while the frame before is still in flight,
 * frame_skip_max caps the drops so the screen always updates, ab turns every 300 frames, and the
 * counts say what happened. No game data, no GPU.
 *
 * Build and run (the host's cc), from the repository root:
 *   tools/tests/frameskip_test.sh
 * or by hand:
 *   mkdir -p build/tests && cc -std=c11 -O2 -Wall -Wextra -I port/host/switch \
 *      -o build/tests/frameskip_test tools/tests/frameskip_test.c && build/tests/frameskip_test
 * Sabotage (must print FAIL and exit 1): the same with -DFRAMESKIP_SABOTAGE.
 */
#include <stdio.h>

#include "frameskip.h"

static int failures;

#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            if (failures < 20) {                                                                                       \
                fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                           \
            }                                                                                                          \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

static void test_wants(void)
{
    /* off: never; on: always; ab: its turn's bit */
    CHECK(!khdays_frameskip_wants(0, 0));
    CHECK(!khdays_frameskip_wants(0, 1));
    CHECK(khdays_frameskip_wants(1, 0));
    CHECK(khdays_frameskip_wants(1, 1));
    for (unsigned turn = 0; turn < 8; ++turn) {
        CHECK(khdays_frameskip_wants(2, turn) == (int)(turn & 1u));
    }
}

static void test_off_is_old_behaviour(void)
{
    /* off: the picture drops only on a late step, however busy -- byte for byte the old merge */
    KhdaysFrameSkip s = {0, 0, 0, 0, 0};
    for (int busy = 0; busy <= 1; ++busy) {
        for (int late = 0; late <= 1; ++late) {
            CHECK(khdays_frameskip_step(&s, 0, 0, busy, late, 2) == late);
            CHECK(khdays_frameskip_step(&s, 0, 1, busy, late, 2) == late);
            CHECK(khdays_frameskip_step(&s, 2, 0, busy, late, 2) == late); /* ab's off turn */
        }
    }
    CHECK(s.steps == 12 && s.shown == 6 && s.skipped == 6);
}

static void test_busy_drops(void)
{
    KhdaysFrameSkip s = {0, 0, 0, 0, 0};

    /* on: the previous frame still in flight drops this step's picture; calm takes it */
    CHECK(khdays_frameskip_step(&s, 1, 0, 1, 0, 2) == 1);
    CHECK(s.run == 1 && s.skipped == 1);
    CHECK(khdays_frameskip_step(&s, 1, 0, 0, 0, 2) == 0); /* calm: shown, the run ends */
    CHECK(s.run == 0 && s.shown == 1 && s.longest == 1);
    CHECK(khdays_frameskip_step(&s, 1, 0, 0, 1, 2) == 1); /* late: merged whatever the lever says */
    CHECK(s.run == 1 && s.skipped == 2);

    /* ab: the turn's bit alone decides */
    CHECK(khdays_frameskip_step(&s, 2, 0, 1, 0, 2) == 0); /* off turn: calm-keeping, not busy-dropping */
    CHECK(khdays_frameskip_step(&s, 2, 1, 1, 0, 2) == 1); /* on turn: dropped */
}

static void test_cap(void)
{
    /* the screen always updates: never more than max_run drops in a row however busy */
    for (int max_run = 1; max_run <= 3; ++max_run) {
        KhdaysFrameSkip s = {0, 0, 0, 0, 0};
        unsigned before = 0;
        for (int i = 0; i < 100; ++i) {
            const int drop = khdays_frameskip_step(&s, 1, 0, 1, 0, max_run);
            CHECK(drop == (int)(before < (unsigned)max_run));
            CHECK(s.run == (drop ? before + 1u : 0u));
            CHECK((int)s.run <= max_run); /* the cap itself: the sabotage build fails here */
            CHECK((int)s.longest <= max_run);
            before = s.run;
        }
        CHECK(s.steps == 100 && s.shown == (unsigned)(100 / (max_run + 1)));
    }

    /* the cap holds across late steps too: they fill the run, and the forced capture may land on one */
    {
        KhdaysFrameSkip s = {0, 0, 0, 0, 0};
        CHECK(khdays_frameskip_step(&s, 1, 0, 0, 1, 2) == 1); /* late */
        CHECK(khdays_frameskip_step(&s, 1, 0, 0, 1, 2) == 1); /* late */
        CHECK(khdays_frameskip_step(&s, 1, 0, 0, 1, 2) == 0); /* late, but the run is full: shown now */
        CHECK(s.run == 0 && s.shown == 1);
        CHECK(khdays_frameskip_step(&s, 1, 0, 1, 0, 2) == 1); /* busy again from a fresh run */
        CHECK(s.longest == 2);
    }

    /* max_run 0 keeps every step's picture (the parser clamps at 1, the rule holds anyway) */
    {
        KhdaysFrameSkip s = {0, 0, 0, 0, 0};
        for (int i = 0; i < 10; ++i) {
            CHECK(khdays_frameskip_step(&s, 1, 0, 1, 0, 0) == 0);
        }
        CHECK(s.shown == 10 && s.skipped == 0);
    }
}

static void test_counts(void)
{
    /* the log's four numbers: steps, shown, skipped, the longest run */
    KhdaysFrameSkip s = {0, 0, 0, 0, 0};
    for (int i = 0; i < 9; ++i) {
        (void)khdays_frameskip_step(&s, 1, 0, 1, 0, 2); /* drop, drop, show, ... */
    }
    CHECK(s.steps == 9);
    CHECK(s.shown == 3 && s.skipped == 6);
    CHECK(s.longest == 2);
}

int main(void)
{
    test_wants();
    test_off_is_old_behaviour();
    test_busy_drops();
    test_cap();
    test_counts();
    if (failures != 0) {
        fprintf(stderr, "frameskip_test: %d FAILURES\n", failures);
        return 1;
    }
    printf("frameskip_test: pass\n");
    return 0;
}
