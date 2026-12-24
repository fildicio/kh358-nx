/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The HUD worker's jobs handed over without a lock. A mutex with a condition variable stopped the window's thread for
 * 30-40 ms (1223b's wait_watch): the wake-up hands the mutex to the worker before it runs, and while the game's tasks hold
 * core 3 it does not run. Here each slot has one owner by its state, and nobody waits:
 *   FREE, DONE: the window's thread; QUEUED: whoever takes it first (a compare and swap); DRAWING: the worker's.
 * What a slot holds is written before the state that gives it away (release) and read after it is seen (acquire).
 * Test: tools/tests/seq_jobs_test.sh (two threads under ThreadSanitizer). */
#ifndef KHDAYS_SEQ_JOBS_H
#define KHDAYS_SEQ_JOBS_H
#include <stdatomic.h>
#include <stdint.h>
#ifdef __SWITCH__
#include <switch.h>
typedef LEvent KhdaysSeqWake;
#define khdays_seq_wake_clear(w) leventClear(w)
#define khdays_seq_wake_wait(w) leventWait(w, UINT64_MAX)
#define khdays_seq_wake_signal(w) leventSignal(w)
#else /* the test's own, which behaves as libnx's */
typedef struct KhdaysSeqWake KhdaysSeqWake;
void khdays_seq_wake_clear(KhdaysSeqWake *w);
void khdays_seq_wake_wait(KhdaysSeqWake *w);
void khdays_seq_wake_signal(KhdaysSeqWake *w);
#endif

enum { JOB_FREE, JOB_QUEUED, JOB_DRAWING, JOB_DONE };
typedef struct {
    atomic_int state;
    uint32_t ticket; /* the queue's order: set while FREE, kept while a queued job is rewritten */
} KhdaysSeqSlot;

static inline int khdays_seq_state(KhdaysSeqSlot *s)
{
    return atomic_load_explicit(&s->state, memory_order_acquire);
}
/* the owner gives the slot away (QUEUED, DONE, FREE) */
static inline void khdays_seq_give(KhdaysSeqSlot *s, int state)
{
    atomic_store_explicit(&s->state, state, memory_order_release);
}
/* a QUEUED slot taken as `to` (the worker: DRAWING; the window, to rewrite it: FREE): 0 when the other side has it */
static inline int khdays_seq_take(KhdaysSeqSlot *s, int to)
{
    int was = JOB_QUEUED;
    return atomic_compare_exchange_strong_explicit(&s->state, &was, to, memory_order_acq_rel, memory_order_acquire);
}
/* The worker's next job, the oldest queued, taken as DRAWING; it sleeps until there is one. `slots`: the first of `n`,
 * `stride` bytes apart. libnx's leventWait on an event already set returns at once and leaves it set, autoclear or not:
 * so it is cleared here before every look. Not cleared, the worker never slept again (1223c: it held core 3 and the
 * loads and the log's thread below it never ran: the world never loaded). */
static inline int khdays_seq_next(void *slots, int n, uint32_t stride, KhdaysSeqWake *wake)
{
    for (;;) {
        KhdaysSeqSlot *oldest = 0;
        int at = 0;
        khdays_seq_wake_clear(wake); /* a job given after this sets it again; one given before is seen below */
        for (int i = 0; i < n; ++i) {
            KhdaysSeqSlot *s = (KhdaysSeqSlot *)(void *)((char *)slots + (uint32_t)i * stride);
            if (khdays_seq_state(s) == JOB_QUEUED && (oldest == 0 || (int32_t)(s->ticket - oldest->ticket) < 0)) {
                oldest = s;
                at = i;
            }
        }
        if (oldest != 0 && khdays_seq_take(oldest, JOB_DRAWING)) {
            return at;
        }
        khdays_seq_wake_wait(wake); /* none, or the window rewrites it this moment and sets `wake` after */
    }
}
#endif
