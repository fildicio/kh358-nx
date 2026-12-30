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
/* The wake-up is NOT libnx's auto-clearing kind: that one loses a signal sent to a sleeping waiter. For a lone waiter the
 * kernel's SignalAndModifyByWaitingCountIfEqual sets the word to 0 (not 2, signalled), and leventWait, waking to a 0, takes
 * it for "not signalled" and sleeps again; only a second signal before the thread had run got through (1223c to 1230c: of
 * 340 pictures asked for each 300 frames 19 were drawn, and the HP bars stood still for seconds). */
#ifndef KHDAYS_SEQ_WAKE_AUTOCLEAR
#define KHDAYS_SEQ_WAKE_AUTOCLEAR 0
#endif
#ifdef __SWITCH__
#include <switch.h>
typedef LEvent KhdaysSeqWake;
#define khdays_seq_wake_init(w) leventInit(w, false, KHDAYS_SEQ_WAKE_AUTOCLEAR)
#define khdays_seq_wake_clear(w) leventClear(w)
#define khdays_seq_wake_wait(w) leventWait(w, UINT64_MAX)
#define khdays_seq_wake_signal(w) leventSignal(w)
#else /* the test's own, which behaves as libnx's */
typedef struct KhdaysSeqWake KhdaysSeqWake;
void khdays_seq_wake_init(KhdaysSeqWake *w);
void khdays_seq_wake_clear(KhdaysSeqWake *w);
void khdays_seq_wake_wait(KhdaysSeqWake *w);
void khdays_seq_wake_signal(KhdaysSeqWake *w);
#endif

enum { JOB_FREE, JOB_QUEUED, JOB_DRAWING, JOB_DONE };
typedef struct {
    atomic_int state;
    uint32_t ticket; /* the queue's order: set while FREE, kept while a queued job is rewritten */
    int urgent;      /* the HP gauges: before the older ones (khdays_seq_next); set as `ticket' is */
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
/* The worker's next job, taken as DRAWING; it sleeps until there is one. The oldest urgent one, else the oldest; after
 * KHDAYS_SEQ_URGENT_RUN urgent ones in a row the oldest of the others has its turn (`run`: the worker's count), so an HP
 * gauge that moves every frame never keeps the map or the portrait's face waiting for good. `slots`: the first of `n`,
 * `stride` bytes apart. leventWait on an event already set returns at once and leaves it set: so it is cleared here
 * before every look. Not cleared, the worker never slept again (1223c: it held core 3 and the
 * loads and the log's thread below it never ran: the world never loaded). */
enum { KHDAYS_SEQ_URGENT_RUN = 2 }; /* the player's gauge and the enemy's: one of each */
static inline int khdays_seq_next(void *slots, int n, uint32_t stride, KhdaysSeqWake *wake, int *run)
{
    for (;;) {
        KhdaysSeqSlot *best[2] = {0, 0}; /* the oldest of the others, of the urgent ones */
        int at[2] = {0, 0};
        khdays_seq_wake_clear(wake); /* a job given after this sets it again; one given before is seen below */
        for (int i = 0; i < n; ++i) {
            KhdaysSeqSlot *s = (KhdaysSeqSlot *)(void *)((char *)slots + (uint32_t)i * stride);
            if (khdays_seq_state(s) == JOB_QUEUED) {
                const int u = s->urgent != 0;
                if (best[u] == 0 || (int32_t)(s->ticket - best[u]->ticket) < 0) {
                    best[u] = s;
                    at[u] = i;
                }
            }
        }
        const int u = best[1] != 0 && (best[0] == 0 || *run < KHDAYS_SEQ_URGENT_RUN);
        if (best[u] != 0 && khdays_seq_take(best[u], JOB_DRAWING)) {
            *run = u ? *run + 1 : 0;
            return at[u];
        }
        khdays_seq_wake_wait(wake); /* none, or the window rewrites it this moment and sets `wake` after */
    }
}
/* `output`'s place among `n` kept ones, or the place least lately used, cleared for it (*fresh 1): `at` its `output` words
 * and `used` its last frames, both `stride` bytes apart. (A full table took no more: a session's 33rd picture was drawn
 * again every frame.) */
static inline int khdays_seq_place(uint32_t *at, uint32_t *used, int n, uint32_t stride, uint32_t output, uint32_t now, int *fresh)
{
    int oldest = 0;
    uint32_t age = 0;
    for (int i = 0; i < n; ++i) {
        uint32_t *const o = (uint32_t *)(void *)((char *)at + (uint32_t)i * stride);
        uint32_t *const u = (uint32_t *)(void *)((char *)used + (uint32_t)i * stride);
        if (*u != 0u && *o == output) {
            *u = now;
            *fresh = 0;
            return i;
        }
        const uint32_t since = *u == 0u ? 0xffffffffu : now - *u; /* 0: never used (`now` starts at 1) */
        if (since > age) {
            age = since;
            oldest = i;
        }
    }
    *(uint32_t *)(void *)((char *)at + (uint32_t)oldest * stride) = output;
    *(uint32_t *)(void *)((char *)used + (uint32_t)oldest * stride) = now;
    *fresh = 1;
    return oldest;
}
#endif
