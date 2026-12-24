/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* core/split.c's cpu_trim cut on the host: the yield-spin the caller waits on a helper with becomes
 * a condvar wait behind cpu_trim -- same pieces, same results, only how the caller sleeps until the
 * helper's chunk. The test builds split.c for real (-DKHDAYS_SWITCH) with tools/tests/
 * cpu_split_stubs.c and drives a job whose two chunks block on gates, so the helper is guaranteed to
 * take one (chunk 0 waits for chunk 1 to start) and its chunk is guaranteed to outlast the caller's
 * (only the helper's thread sleeps 300 ms past the release). Then:
 *   - with the stub's cpu_trim off: khdays_split must return only when BOTH chunks are done (today's
 *     yield-spin waits), and the window's line says yield-spun;
 *   - with it on: the same, and the line says waited on the condition;
 *   - with -DCPU_TRIM_SPLIT_SABOTAGE (the wait skipped -- the careless cut): khdays_split returns
 *     while the helper's chunk is still out, so a chunk is unfinished at the return: FAIL.
 *     cc -O2 -std=c11 -DKHDAYS_SWITCH -I port/runtime/core -o build/tests/cpu_split \
 *        tools/tests/cpu_split_test.c tools/tests/cpu_split_stubs.c \
 *        port/runtime/core/split.c                                          # PASS
 *     cc -O2 -std=c11 -DKHDAYS_SWITCH -DCPU_TRIM_SPLIT_SABOTAGE ...          # FAIL (exit 1)
 * or tools/tests/cpu_split_test.sh, which does both and says which it expects. */
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "../../port/runtime/core/split.h"

extern int stub_cpu_trim_on; /* cpu_split_stubs.c */
extern char stub_log[512];

static int failures;

#define CHECK(c, what)                                                                                                 \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, what);                                             \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

static unsigned long long now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000000000ull + (unsigned long long)ts.tv_nsec;
}

/* The gated job: two chunks, each marked done only after its gates pass */
static volatile int started0, started1, release_gate, done0, done1;
static pthread_t main_thread;

static int on_main(void)
{
    return pthread_equal(pthread_self(), main_thread);
}

static int wait_for(const volatile int *flag, double deadline_s)
{
    const unsigned long long end = now_ns() + (unsigned long long)(deadline_s * 1e9);
    while (!*flag) {
        if (now_ns() > end) {
            return 0;
        }
        usleep(100);
    }
    return 1;
}

static void slow_if_helper(void)
{
    if (!on_main()) {
        usleep(300000); /* the helper's chunk outlasts the caller's: a skipped wait sees it unfinished */
    }
}

static void gated(void *ctx, int begin, int end)
{
    (void)ctx;
    (void)end;
    if (begin == 0) {
        started0 = 1;
        if (wait_for(&started1, 5.0)) { /* the helper holds chunk 1 while this holds chunk 0 */
            wait_for(&release_gate, 5.0);
            slow_if_helper();
        }
        done0 = 1;
    } else {
        started1 = 1;
        wait_for(&release_gate, 5.0);
        slow_if_helper();
        done1 = 1;
    }
}

static void plain(void *ctx, int begin, int end)
{
    (void)ctx;
    (void)begin;
    (void)end;
}

static void *timer_main(void *unused)
{
    (void)unused;
    if (wait_for(&started0, 5.0) && wait_for(&started1, 5.0)) {
        usleep(250000); /* both chunks held: hold them a moment, then let them finish */
    }
    release_gate = 1;
    return NULL;
}

static void run_pass(int trim_on, const char *label, const char *wants)
{
    pthread_t timer;
    stub_cpu_trim_on = trim_on;
    started0 = started1 = release_gate = done0 = done1 = 0;
    stub_log[0] = '\0';
    pthread_create(&timer, NULL, timer_main, NULL);
    khdays_split(gated, NULL, 2, 1);
    CHECK(done0 && done1, "khdays_split returned with a chunk unfinished (its wait was skipped)");
    pthread_join(timer, NULL);
    khdays_split_stats_log(label);
    CHECK(strstr(stub_log, wants) != NULL, "the window's line does not say how the caller waited");
    CHECK(strstr(stub_log, label) != NULL, "the window's line does not carry its label");
}

int main(void)
{
    alarm(60); /* a hang is a failure the shell also catches */
    main_thread = pthread_self();
    khdays_split(plain, NULL, 2, 1); /* the helper thread up (it may or may not join this one) */

    run_pass(0, "off", "yield-spun (");
    run_pass(1, "on", "waited on the condition (");

    if (failures != 0) {
        printf("cpu_split_test: FAIL (%d)\n", failures);
        return 1;
    }
    printf("cpu_split_test: PASS\n");
    return 0;
}
