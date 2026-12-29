/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* split.c's tasks with two workers: every task runs once; a wait or a `done' for a ticket means that very one is over,
 * however late it was among the others; bodies whose last tick still runs are not posted again; two do run at once. */
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <unistd.h>
#include "../../port/runtime/core/split.h"

int stub_cpu_trim_on;
int khdays_switch_cpu_trim_on(void) { return 0; }
int khdays_switch_sys_pin(int core, const char *who) { (void)who; return core; }
int khdays_switch_sys_pin_spare(int fallback, const char *who) { (void)fallback; (void)who; return 3; }
int khdays_switch_cloth_core(void) { return 3; }
void khdays_switch_sys_raise(int steps, const char *who) { (void)steps; (void)who; }
unsigned long long khdays_waits_begin(void) { return 0; }
unsigned long long khdays_waits_ticks(void) { return 0; }
double khdays_waits_ms(unsigned long long ticks) { (void)ticks; return 0; }
void khdays_waits_end(int cause, unsigned long long at) { (void)cause; (void)at; }
void log_present(const char *format, ...) { (void)format; }

enum { BODIES = 6 };
static struct Body {
    int ticks; /* plain on purpose: the sanitizer sees a tick read before it is over */
    int us;
    unsigned long long ticket;
} bodies[BODIES];
static atomic_int inside, most;
static void tick(void *ctx)
{
    struct Body *b = ctx;
    const int now = atomic_fetch_add(&inside, 1) + 1;
    if (now > atomic_load(&most))
        atomic_store(&most, now);
    usleep((unsigned)b->us);
    ++b->ticks;
    atomic_fetch_sub(&inside, 1);
}
static void nothing(void *ctx) { atomic_fetch_add((atomic_int *)ctx, 1); }
int main(void)
{
    int posted[BODIES] = {0}, bad = 0;
    for (int frame = 0; frame < 400; ++frame) {
        for (int i = 0; i < BODIES; ++i) {
            struct Body *b = &bodies[i];
            if (!khdays_task_done(b->ticket))
                continue; /* drawn as held */
            bad += b->ticks != posted[i];
            b->us = i == frame % BODIES ? 900 : 60;
            b->ticket = khdays_task_post(tick, b);
            ++posted[i];
        }
        if (frame % 7 == 0) { /* a body let go of: only its own tick waited for */
            struct Body *b = &bodies[frame % BODIES];
            khdays_task_wait(b->ticket);
            bad += b->ticks != posted[frame % BODIES];
        }
        usleep(300);
    }
    for (int i = 0; i < BODIES; ++i) {
        khdays_task_wait(bodies[i].ticket);
        bad += bodies[i].ticks != posted[i];
    }
    /* more at once than the ring holds: the rest run where posted */
    static atomic_int ran;
    unsigned long long last[500];
    for (int i = 0; i < 500; ++i)
        last[i] = khdays_task_post(nothing, &ran);
    for (int i = 0; i < 500; ++i)
        khdays_task_wait(last[i]);
    bad += atomic_load(&ran) != 500;
    printf("tasks_test: %d wrong, %d at once at most\n", bad, atomic_load(&most));
    return bad != 0 || atomic_load(&most) != 2;
}
