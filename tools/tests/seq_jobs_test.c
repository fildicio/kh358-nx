/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The window hands pictures over and rewrites them, the worker draws them: nothing torn, nothing lost, oldest first. */
#include "seq_jobs.h"
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <unistd.h>
/* libnx's levent, its machine code read 22 Dec: 0 clear, 2 set; a wait on a set one returns at once and LEAVES it set, a
 * wait that slept takes it */
struct KhdaysSeqWake { pthread_mutex_t m; pthread_cond_t c; int set; };
static struct KhdaysSeqWake wake = {PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, 0};
static atomic_uint waits;
void khdays_seq_wake_clear(KhdaysSeqWake *w) { pthread_mutex_lock(&w->m); w->set = 0; pthread_mutex_unlock(&w->m); }
void khdays_seq_wake_signal(KhdaysSeqWake *w) { pthread_mutex_lock(&w->m); w->set = 1; pthread_cond_signal(&w->c); pthread_mutex_unlock(&w->m); }
void khdays_seq_wake_wait(KhdaysSeqWake *w)
{
    atomic_fetch_add(&waits, 1);
    pthread_mutex_lock(&w->m);
    if (!w->set) { while (!w->set) pthread_cond_wait(&w->c, &w->m); w->set = 0; }
    pthread_mutex_unlock(&w->m);
}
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
        Job *j = &jobs[khdays_seq_next(&jobs[0].slot, JOBS, sizeof(Job), &wake)];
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
            khdays_seq_wake_signal(&wake);
        }
        if (n >= LAST && !left) break;
        if (n > LAST + 2000u) { atomic_store(&bad, 3); break; } /* one never drawn */
        if (n >= LAST) usleep(1000);
        else if (n % 7 == 0) sched_yield();
    }
    /* idle, once signalled with nothing to do (a job taken before its signal came): it must sleep */
    khdays_seq_wake_signal(&wake);
    usleep(20000);
    { const unsigned was = atomic_load(&waits); usleep(100000); if (atomic_load(&waits) - was > 2) atomic_store(&bad, 4); }
    atomic_store(&stop, 1); /* (the worker sleeps on: the process ends it) */
    printf("drew %u, rewrote %u, bad %d\n", drew, rewritten, atomic_load(&bad));
    return atomic_load(&bad) || !rewritten || !drew;
}
