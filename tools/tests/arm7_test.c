/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* arm7_fast's decisions on the host (arm7_fast.h): the off lever queues the sound command lists
 * as ever (byte for byte: no list rerouted), on runs each accepted list at once in the driver's
 * message-2 run and never reroutes the wake word 0 or the small FIFO words, ab turns every 300
 * frames, and the counts say where the lists ran. No game data, no sound.
 *
 * Build and run (the host's cc), from the repository root:
 *   tools/tests/arm7_test.sh
 * or by hand:
 *   mkdir -p build/tests && cc -std=c11 -O2 -Wall -Wextra -I port/host/switch \
 *      -o build/tests/arm7_test tools/tests/arm7_test.c && build/tests/arm7_test
 * Sabotage (must print FAIL and exit 1): the same with -DARM7_FAST_SABOTAGE.
 */
#include <stdio.h>

#include "arm7_fast.h"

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
    CHECK(!khdays_arm7_fast_wants(0, 0));
    CHECK(!khdays_arm7_fast_wants(0, 1));
    CHECK(khdays_arm7_fast_wants(1, 0));
    CHECK(khdays_arm7_fast_wants(1, 1));
    for (unsigned turn = 0; turn < 8; ++turn) {
        CHECK(khdays_arm7_fast_wants(2, turn) == (int)(turn & 1u));
    }
}

static void test_off_is_old_behaviour(void)
{
    /* off (and ab's off turn): no list is rerouted -- byte for byte the old queueing (the sabotage
     * build fails here: it runs the lists at once whatever the lever) */
    CHECK(!khdays_arm7_fast_routes(0, 0x02000000u));
    CHECK(!khdays_arm7_fast_routes(0, 0x03800000u));
    CHECK(!khdays_arm7_fast_routes(0, 0xffffffffu));
    CHECK(!khdays_arm7_fast_routes(khdays_arm7_fast_wants(2, 0), 0x02000000u)); /* ab's off turn */
}

static void test_on_routes_lists_only(void)
{
    /* on: a queued list runs at once; the wake word 0 and the small words keep their own paths */
    CHECK(khdays_arm7_fast_routes(1, 0x02000000u));
    CHECK(khdays_arm7_fast_routes(1, 0x03800000u));
    CHECK(khdays_arm7_fast_routes(1, 0xffffffffu));
    CHECK(!khdays_arm7_fast_routes(1, 0));           /* word 0 wakes the driver itself */
    CHECK(!khdays_arm7_fast_routes(1, 1));           /* the small FIFO words: their own paths */
    CHECK(!khdays_arm7_fast_routes(1, 0x01000000u)); /* under the list addresses' floor */
    CHECK(khdays_arm7_fast_routes(khdays_arm7_fast_wants(2, 1), 0x02000000u)); /* ab's on turn */
}

static void test_counts(void)
{
    /* each accepted list is counted once and named by where it ran; the other words count nothing */
    KhdaysArm7Fast s = {0, 0, 0};
    khdays_arm7_fast_seen(&s, 0, 0x02000000u);
    khdays_arm7_fast_seen(&s, 0, 0x03000000u);
    khdays_arm7_fast_seen(&s, 1, 0x02000000u);
    khdays_arm7_fast_seen(&s, 1, 0);
    khdays_arm7_fast_seen(&s, 1, 7);
    CHECK(s.lists == 3 && s.now == 1 && s.tick == 2);
}
static int run(void)
{
    test_wants();
    test_off_is_old_behaviour();
    test_on_routes_lists_only();
    test_counts();
    return failures != 0;
}

int main(void)
{
    const int failed = run();
    if (failed) {
        printf("arm7_test: FAIL (%d checks)\n", failures);
        return 1;
    }
    printf("arm7_test: PASS\n");
    return 0;
}
