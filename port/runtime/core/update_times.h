/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* update_times: which of the game's object updates (Obj_UpdateAll's) a late frame's time went to. Plain bookkeeping on
 * a clock given by the caller, the game's thread alone; the waits inside an update are left out. A `late:' frame names
 * the longest ones by address (addr2line -e khdays.elf). tools/tests/update_times_test.sh. */
#ifndef KHDAYS_UPDATE_TIMES_H
#define KHDAYS_UPDATE_TIMES_H
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum { KHDAYS_UPDATE_TIMES = 24 };
typedef struct KhdaysUpdateTimes {
    uint64_t mark;  /* the running update began, or its last wait ended */
    uint64_t held;  /* what it ran before that wait */
    uint64_t total; /* every update's since the last take */
    uint64_t took[KHDAYS_UPDATE_TIMES];
    uintptr_t fn[KHDAYS_UPDATE_TIMES];
    int n, running;
} KhdaysUpdateTimes;

static inline void khdays_update_times_begin(KhdaysUpdateTimes *t, uint64_t now)
{
    t->mark = now;
    t->held = 0u;
    t->running = 1;
}

/* The game's thread begins / ends a wait. */
static inline void khdays_update_times_wait(KhdaysUpdateTimes *t, uint64_t now)
{
    t->held += t->running ? now - t->mark : 0u;
    t->mark = now;
}
static inline void khdays_update_times_resume(KhdaysUpdateTimes *t, uint64_t now)
{
#ifndef UPDATE_TIMES_SABOTAGE
    t->mark = now;
#endif
}

static inline void khdays_update_times_ended(KhdaysUpdateTimes *t, uintptr_t fn, uint64_t now)
{
    uint64_t took;
    int i = 0;
    if (!t->running) {
        return;
    }
    took = t->held + (now - t->mark);
    t->held = 0u;
    t->mark = now;
    t->total += took;
    while (i < t->n && t->fn[i] != fn) {
        ++i;
    }
    if (i == t->n) {
        if (t->n == KHDAYS_UPDATE_TIMES) {
            return; /* in the total alone */
        }
        ++t->n;
        t->fn[i] = fn;
        t->took[i] = 0u;
    }
    t->took[i] += took;
}

/* The updates since the last take: all of them, and the three longest over `least` (line NULL: only forgotten). */
static inline void khdays_update_times_take(KhdaysUpdateTimes *t, char *line, int size, uint64_t hz, uint64_t least,
                                            uintptr_t base)
{
    if (line != NULL && size > 0) {
        int at = snprintf(line, (size_t)size, "%.1f in all", (double)t->total * 1000.0 / (double)hz);
        for (int k = 0; k < 3 && at < size - 40; ++k) {
            int most = -1;
            for (int i = 0; i < t->n; ++i) {
                most = t->took[i] >= least && t->took[i] > 0u && (most < 0 || t->took[i] > t->took[most]) ? i : most;
            }
            if (most < 0) {
                break;
            }
            at += snprintf(line + at, (size_t)(size - at), ", @%llx %.1f", (unsigned long long)(t->fn[most] - base),
                           (double)t->took[most] * 1000.0 / (double)hz);
            t->took[most] = 0u;
        }
    }
    t->n = 0;
    t->total = 0u;
}
#endif
