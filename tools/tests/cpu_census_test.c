/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* CPU2's host test (cpu_census.h's math): the census's ticks -> ms/frame -> share-of-33.3 numbers
 * must match exact reference values (dyadic cases where any correct formula is bit-exact), and the
 * -DCPU_CENSUS_SABOTAGE build (the frame count + 1, the frame 33.0 ms) must be caught: FAIL.
 *     cc -O2 -std=c11 -I port/host/switch/include -o build/tests/cpu_census \
 *        tools/tests/cpu_census_test.c && ./build/tests/cpu_census
 * Or just: tools/tests/cpu_census_test.sh
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>

#include "cpu_census.h"

static int fails;

static void check_ms(uint64_t before, uint64_t now, uint32_t frames, double want)
{
    /* exact: the cases are dyadic (e.g. 80.0 ms / 320 frames = 0.25), so any correct formula
     * lands on the same double -- a wrong frame count cannot hide behind rounding */
    const double got = khdays_cpu_census_ms_per_frame(before, now, frames);
    if (got != want) {
        printf("FAIL ms_per_frame(%llu, %llu, %u) = %.17g, want exactly %.17g\n",
               (unsigned long long)before, (unsigned long long)now, frames, got, want);
        ++fails;
    }
}

static void check_share(double ms_per_frame, double want)
{
    /* 33.3 is not dyadic, so the reference is a differently-associated formula within 1e-9
     * (the sabotage's 33.0 differs by ~1%, far outside it) */
    const double got = khdays_cpu_census_share(ms_per_frame);
    if (fabs(got - want) > 1e-9) {
        printf("FAIL share(%.17g) = %.17g, want %.17g (within 1e-9)\n", ms_per_frame, got, want);
        ++fails;
    }
}

int main(void)
{
    /* 19200 ticks = 1 ms on the Switch's thread CPU clock */
    check_ms(0, 19200ull * 300u, 300u, 1.0);            /* 1 ms/frame */
    check_ms(1000, 1000ull + 19200ull * 900u, 300u, 3.0); /* 3 ms/frame, offset baseline */
    check_ms(0, 19200ull * 80u, 320u, 0.25);            /* 0.25 ms/frame, dyadic */
    check_ms(0, 19200ull * 640u, 320u, 2.0);            /* 2.0 ms/frame */
    check_ms(0, 0, 300u, 0.0);                          /* an idle thread */
    check_ms(0, 19200ull * 333u, 300u, 333.0 / 300.0);  /* 1.11 ms/frame */

    check_share(1.0, 1.0 * 100.0 / 33.3);
    check_share(3.0, 3.0 * 100.0 / 33.3);
    check_share(24.2, 24.2 * 100.0 / 33.3);  /* the game thread's measured budget */
    check_share(0.25, 0.25 * 100.0 / 33.3);
    check_share(33.3, 33.3 * 100.0 / 33.3);  /* a full frame */

    if (fails != 0) {
        printf("cpu_census_test.c: FAIL (%d)\n", fails);
        return 1;
    }
    printf("cpu_census_test.c: PASS\n");
    return 0;
}
