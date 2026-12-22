/* The window hands pictures over and rewrites them, the worker draws them: nothing torn, nothing lost, oldest first. */
#include "seq_jobs.h"
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#define JOBS 4
#define PICTURES 6
#define LAST 60000u
#define WORDS 64
typedef struct { KhdaysSeqSlot slot; uint32_t output, words[WORDS], drawn; } Job;
static Job jobs[JOBS];
static atomic_int stop, bad;
static void *worker(void *u)
{
    (void)u;
    while (!atomic_load(&stop)) {
        Job *j = 0;
        for (int i = 0; i < JOBS; ++i)
            if (khdays_seq_state(&jobs[i].slot) == JOB_QUEUED && (!j || (int32_t)(jobs[i].slot.ticket - j->slot.ticket) < 0)) j = &jobs[i];
        if (!j || !khdays_seq_take(&j->slot, JOB_DRAWING)) { sched_yield(); continue; }
        for (int w = 1; w < WORDS; ++w) if (j->words[w] != j->words[0]) atomic_store(&bad, 1); /* torn */
        j->drawn = j->words[0];
        khdays_seq_give(&j->slot, JOB_DONE);
    }
    return 0;
}
int main(void)
{
    uint32_t shown[PICTURES] = {0}, tickets = 0xfffffff0u; unsigned rewritten = 0, drew = 0;
    pthread_t t; pthread_create(&t, 0, worker, 0);
    for (uint32_t n = 1; ; ++n) {
        const uint32_t want = n < LAST ? n : LAST; int left = 0;
        for (int i = 0; i < JOBS; ++i) if (khdays_seq_state(&jobs[i].slot) == JOB_DONE) {
            if (jobs[i].drawn < shown[jobs[i].output]) atomic_store(&bad, 2); /* an older one after a newer */
            shown[jobs[i].output] = jobs[i].drawn; ++drew;
            khdays_seq_give(&jobs[i].slot, JOB_FREE);
        }
        for (uint32_t p = 0; p < PICTURES; ++p) {
            Job *j = 0, *f = 0;
            if (shown[p] == want) continue;
            ++left;
            for (int i = 0; i < JOBS; ++i)
                if (khdays_seq_state(&jobs[i].slot) == JOB_FREE) f = f ? f : &jobs[i];
                else if (jobs[i].output == p) j = &jobs[i];
            if (j && !khdays_seq_take(&j->slot, JOB_FREE)) continue;
            rewritten += j != 0;
            if (!j) { if (!f) continue; j = f; j->slot.ticket = tickets++; }
            for (int w = 0; w < WORDS; ++w) j->words[w] = want;
            j->output = p;
            khdays_seq_give(&j->slot, JOB_QUEUED);
        }
        if (n >= LAST && !left) break;
        if (n > LAST + 50000000u) { atomic_store(&bad, 3); break; } /* one never drawn */
        if (n % 7 == 0) sched_yield();
    }
    atomic_store(&stop, 1); pthread_join(t, 0);
    printf("drew %u, rewrote %u, bad %d\n", drew, rewritten, atomic_load(&bad));
    return atomic_load(&bad) || !rewritten || !drew;
}
