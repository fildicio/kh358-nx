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
#endif
