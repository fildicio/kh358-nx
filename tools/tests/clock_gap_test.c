/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* clock_gap.h's decision on the host: a gap between two clock readings that is a console asleep
 * (minutes) is taken out of the DS's time but one frame; ordinary gaps (a frame, a long load) and the
 * first reading are left alone. Run by clock_gap_test.sh (plain must pass; -DCLOCK_GAP_SABOTAGE must fail). */
#include <stdio.h>

#include "runtime/core/clock_gap.h"

static int failures;
#define CHECK(c, what)                                                                                                 \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            printf("FAIL: %s\n", what);                                                                                \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

int main(void)
{
    const long long hz = 19200000, limit = 4 * hz, keep = hz / 60;
    long long time = 1000;
    long long forgiven = 0, last = 0;
    long long t;

    CHECK(khdays_clock_gap_excess(500, 0, limit, keep) == 0, "the first reading (last 0) is never a gap");
    CHECK(khdays_clock_gap_excess(1000 + keep, 1000, limit, keep) == 0, "a frame is no gap");
    CHECK(khdays_clock_gap_excess(1000 + 3 * hz, 1000, limit, keep) == 0, "a 3 s load is no gap");
    CHECK(khdays_clock_gap_excess(1000 + limit, 1000, limit, keep) == 0, "exactly the limit is no gap");
    /* the 324 s sleep of the 15 Dec run: all but one frame comes out */
    t = khdays_clock_gap_excess(1000 + 324 * hz, 1000, limit, keep);
    CHECK(t == 324 * hz - keep, "a 324 s sleep leaves one frame");
    /* the DS's time (counter less forgiven) moves one frame across the sleep, not 324 s */
    last = 1000;
    for (int i = 0; i < 3; ++i) { /* readings every 5 ms, a sleep, readings on */
        time = last + hz / 200;
        forgiven += khdays_clock_gap_excess(time, last, limit, keep);
        last = time;
    }
    time = last + 324 * hz;
    forgiven += khdays_clock_gap_excess(time, last, limit, keep);
    CHECK(time - forgiven - (last) <= keep, "the DS's time moved at most a frame across the sleep");
    if (failures == 0) {
        printf("clock_gap_test: all checks passed\n");
    }
    return failures == 0 ? 0 : 1;
}
