/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* Work the game's thread splits with a helper thread (the Switch's third core): the chunks of [0, n)
 * taken by whichever thread is free, so a helper busy elsewhere costs nothing but its own chunk.
 * Elsewhere (the PC) the caller runs them all, in order. */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Runs fn(ctx, begin, end) over [0, n) in pieces of `grain`; returns when all have run. The pieces
 * may run at once on two threads: each must touch only its own part of what it writes. */
typedef void (*KhdaysSplitFn)(void *ctx, int begin, int end);
void khdays_split(KhdaysSplitFn fn, void *ctx, int n, int grain);

/* CPU_TRIM's window's numbers (compose2d_deko3d.c's cpu_trim line, once per 300 frames): the
 * helper waits and how the caller waited for them (a yield-spin today, a condvar wait behind
 * cpu_trim), said under `label` (the window that just ran). */
void khdays_split_stats_log(const char *label);

/* Work posted to run later on the helper core's worker, one at a time in the order posted, while the
 * game's thread goes on: its ticket, to wait for it with (0: it ran here already, the queue full or no
 * worker). Elsewhere (the PC) a task runs where it is posted and khdays_tasks_later() is 0. */
typedef void (*KhdaysTaskFn)(void *ctx);
int khdays_tasks_later(void);
unsigned long long khdays_task_post(KhdaysTaskFn fn, void *ctx);
void khdays_task_wait(unsigned long long ticket);
int khdays_task_done(unsigned long long ticket); /* without waiting: 1 once it has run */

#ifdef __cplusplus
}
#endif
