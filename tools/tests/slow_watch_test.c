/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* slow_watch.h's two gates: a model absent for `after` draws in a row says so once and says when it is back
 * (a flicker says nothing); a slow window frame says its split at most once per gap and cap times.
 * tools/tests/slow_watch_test.sh builds it plain (must PASS) and with -DSLOW_WATCH_SABOTAGE_EARLY /
 * _NOBACK / _NOCAP / _NOGAP (each must FAIL). */
#include <stdio.h>

#include "slow_watch.h"

static int failures;
#define CHECK(c)                                                                            \
    do {                                                                                    \
        if (!(c)) {                                                                         \
            if (failures < 20) fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            ++failures;                                                                     \
        }                                                                                   \
    } while (0)

static void test_absent(void)
{
    KhdaysAbsentRun r = {0, 0};
    int says = 0, backs = 0, i;
    /* a flicker of 29 absent draws says nothing, and nothing when it returns */
    for (i = 0; i < 29; ++i) CHECK(khdays_absent_step(&r, 1, 30) == KHDAYS_ABSENT_NONE);
    CHECK(khdays_absent_step(&r, 0, 30) == KHDAYS_ABSENT_NONE);
    /* 100 absent draws: said once, at the 30th */
    for (i = 1; i <= 100; ++i) {
        const int v = khdays_absent_step(&r, 1, 30);
        if (v == KHDAYS_ABSENT_SAY) {
            ++says;
            CHECK(i == 30);
        }
    }
    CHECK(says == 1);
    CHECK(r.run == 100);
    /* the return says so once, then nothing */
    if (khdays_absent_step(&r, 0, 30) == KHDAYS_ABSENT_BACK) ++backs;
    CHECK(backs == 1);
    CHECK(khdays_absent_step(&r, 0, 30) == KHDAYS_ABSENT_NONE);
    /* a second run says again */
    for (i = 0; i < 30; ++i) {
        if (khdays_absent_step(&r, 1, 30) == KHDAYS_ABSENT_SAY) ++says;
    }
    CHECK(says == 2);
}

static void test_slow(void)
{
    KhdaysSlowLimiter l = {0.0, 0};
    unsigned said = 0, i;
    CHECK(khdays_slow_say(&l, 10.0, 99.0, 100.0, 2.0, 40) == 0); /* under the threshold */
    CHECK(khdays_slow_say(&l, 10.0, 450.0, 100.0, 2.0, 40) == 1);
    CHECK(khdays_slow_say(&l, 10.5, 450.0, 100.0, 2.0, 40) == 0); /* inside the gap */
    CHECK(khdays_slow_say(&l, 12.1, 450.0, 100.0, 2.0, 40) == 1);
    /* a slideshow of 450 ms frames for 10 minutes: never over the cap */
    for (i = 0; i < 2000; ++i) {
        if (khdays_slow_say(&l, 13.0 + 0.45 * i, 450.0, 100.0, 0.0, 40)) ++said;
    }
    CHECK(l.said == 40);
    CHECK(said + 2 == 40);
}

int main(void)
{
    test_absent();
    test_slow();
    if (failures) {
        fprintf(stderr, "slow_watch_test: %d FAILED\n", failures);
        return 1;
    }
    printf("slow_watch_test: PASS\n");
    return 0;
}
