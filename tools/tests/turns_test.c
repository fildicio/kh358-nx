/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* turns.c: the job and the window never run together (the thread sanitizer sees the plain variables both write), the window
 * is not held while the job is out, and a job wanted at once is finished. */
#include "../../port/host/switch/turns.h"
#include <stdio.h>
#include <time.h>
#include <unistd.h>
#define CHECK(x) ((x) ? (void)0 : (void)(++failures, printf("%d: %s\n", __LINE__, #x)))
static int failures, shared, parts; /* plain: only turns.c keeps them apart */
int khdays_switch_sys_pin(int core, const char *who) { (void)who; return core; }
static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1000.0 + (double)t.tv_nsec / 1e6;
}
static void job(void *ctx)
{
    for (int i = 0; i < *(int *)ctx; ++i) {
        const double at = now();
        khdays_turns_out();
        usleep(20000); /* a picture decoded */
        khdays_turns_in();
        while (now() - at < 26.0) {
            ++shared; /* its texture made */
        }
        ++parts;
        khdays_turns_yield();
    }
}
int main(void)
{
    int n = 8, passes = 0, turns;
    double longest, worst = 0.0;
    khdays_turns_out(), khdays_turns_in(), khdays_turns_yield(); /* not the job's thread: nothing */
    CHECK(!khdays_turns_running() && khdays_turns_give() == 1);
    CHECK(khdays_turns_start(job, &n) && khdays_turns_running() && !khdays_turns_start(job, &n));
    for (;;) {
        const double at = now();
        const int over = khdays_turns_give();
        worst = now() - at > worst ? now() - at : worst;
        ++shared, ++passes;
        if (over) {
            break;
        }
        usleep(4000); /* a picture presented */
    }
    khdays_turns_said(&turns, &longest);
    CHECK(parts == 8 && !khdays_turns_running() && passes > 16 && turns >= 8);
    CHECK(worst < 100.0); /* 208 ms of work: never the whole of it at once */
    parts = 0; /* wanted at once: one turn, then the rest */
    CHECK(khdays_turns_start(job, &n));
    khdays_turns_give();
    ++shared;
    khdays_turns_finish();
    ++shared;
    CHECK(parts == 8 && !khdays_turns_running());
    n = 0, parts = 0; /* an empty job */
    CHECK(khdays_turns_start(job, &n));
    khdays_turns_finish();
    CHECK(!khdays_turns_running() && parts == 0);
    printf(failures ? "turns_test: %d FAILED\n" : "turns_test: PASS (%d passes, the longest %.1f ms)\n", failures ? failures : passes, worst);
    return failures != 0;
}
