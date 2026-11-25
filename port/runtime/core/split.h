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
