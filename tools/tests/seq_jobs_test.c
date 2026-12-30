/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The window hands pictures over and rewrites them, the worker draws them: nothing torn, nothing lost, oldest first. */
#include "seq_jobs.h"
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <unistd.h>
/* libnx's levent.c and the kernel's address arbiter (kern_k_address_arbiter.cpp), step for step. The word: 0 clear,
 * 1 clear with a waiter, 2 set. The auto-clearing signal's kernel call sets a lone waiter's word to 0, not 2. */
struct KhdaysSeqWake { atomic_uint word; int autoclear; };
static struct KhdaysSeqWake wake;
static pthread_mutex_t kernel = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t woken = PTHREAD_COND_INITIALIZER;
static int waiting, wakes;
static atomic_uint waits;
void khdays_seq_wake_init(KhdaysSeqWake *w) { atomic_store(&w->word, 0); w->autoclear = KHDAYS_SEQ_WAKE_AUTOCLEAR; }
void khdays_seq_wake_clear(KhdaysSeqWake *w) { unsigned set = 2; atomic_compare_exchange_strong(&w->word, &set, 0); }
void khdays_seq_wake_signal(KhdaysSeqWake *w)
{
    for (;;) {
        unsigned was = 0;
        if (atomic_compare_exchange_strong(&w->word, &was, 2) || was == 2) return;
        pthread_mutex_lock(&kernel);
        was = 1;
        const unsigned to = !w->autoclear || waiting == 0 ? 2 : waiting == 1 ? 0 : 1;
        const int done = atomic_compare_exchange_strong(&w->word, &was, to);
        if (done && waiting) { ++wakes; pthread_cond_broadcast(&woken); }
        pthread_mutex_unlock(&kernel);
        if (done) return;
    }
}
void khdays_seq_wake_wait(KhdaysSeqWake *w)
{
    atomic_fetch_add(&waits, 1);
    for (unsigned was = atomic_load(&w->word); was != 2;) {
        if (was == 0) { if (atomic_compare_exchange_strong(&w->word, &was, 1)) was = 1; continue; }
        pthread_mutex_lock(&kernel);
        if (atomic_load(&w->word) == 1) {
            const int before = wakes;
            ++waiting;
            while (wakes == before) pthread_cond_wait(&woken, &kernel);
            --waiting;
        }
        pthread_mutex_unlock(&kernel);
        if (!w->autoclear) return;
        was = 2;
        if (atomic_compare_exchange_strong(&w->word, &was, 0)) return;
    }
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
    int run = 0;
    (void)u;
    while (!atomic_load(&stop)) {
        Job *j = &jobs[khdays_seq_next(&jobs[0].slot, JOBS, sizeof(Job), &wake, &run)];
        for (int w = 1; w < WORDS; ++w) if (j->words[w] != j->words[0]) atomic_store(&bad, 1); /* torn */
        j->drawn = j->words[0];
        khdays_seq_give(&j->slot, JOB_DONE);
    }
    return 0;
}
/* The HP gauges' turn: before older pictures, but never more than KHDAYS_SEQ_URGENT_RUN in a row past one that waits. */
static int turns(void)
{
    static KhdaysSeqSlot q[4];
    int run = 0, since = 0, plain = 0;
    q[0].ticket = 5, q[1].ticket = 2, q[2].ticket = 9, q[3].ticket = 7;
    q[2].urgent = q[3].urgent = 1;
    for (int i = 0; i < 4; ++i) khdays_seq_give(&q[i], JOB_QUEUED);
    const int want[4] = {3, 2, 1, 0};
    for (int i = 0; i < 4; ++i)
        if (khdays_seq_next(q, 4, sizeof(q[0]), &wake, &run) != want[i]) return 0;
    /* two gauges that ask again after every drawing, two others that do too: all go on */
    for (int n = 0; n < 60; ++n) {
        for (int i = 0; i < 4; ++i)
            if (khdays_seq_state(&q[i]) != JOB_QUEUED) { q[i].ticket = 20u + (uint32_t)n; khdays_seq_give(&q[i], JOB_QUEUED); }
        const int at = khdays_seq_next(q, 4, sizeof(q[0]), &wake, &run);
        since = at >= 2 ? since + 1 : 0;
        plain += at < 2;
        if (since > KHDAYS_SEQ_URGENT_RUN) return 0;
    }
    return plain == 20;
}
/* khdays_seq_place: a kept one found again, the least lately used thrown out */
static int places(void)
{
    struct { uint32_t output, other, used; } t[3] = {{0}};
    int fresh, ok = 1;
#define PLACE(o, now) khdays_seq_place(&t[0].output, &t[0].used, 3, sizeof(t[0]), o, now, &fresh)
    const int a = PLACE(0, 1); ok &= fresh; /* output 0 is one like any other */
    const int b = PLACE(8, 2); ok &= fresh && b != a;
    const int c = PLACE(9, 3); ok &= fresh && c != a && c != b;
    ok &= PLACE(0, 4) == a && !fresh;
    ok &= PLACE(10, 5) == b && fresh; /* 8, the oldest */
    ok &= PLACE(9, 6) == c && !fresh;
    ok &= PLACE(8, 7) == a && fresh;
    return ok;
}
int main(void)
{
    khdays_seq_wake_init(&wake);
    if (!turns() || !places()) { printf("turns %d places %d\n", turns(), places()); return 1; }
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
    /* one picture, one signal, the worker asleep: drawn at once, each time (1230c slept on: the HP bars stood still) */
    for (int n = 0; n < 20 && !atomic_load(&bad); ++n) {
        Job *j = &jobs[0];
        int ms = 0;
        for (int w = 0; w < WORDS; ++w) j->words[w] = LAST + 1u + (uint32_t)n;
        khdays_seq_give(&j->slot, JOB_QUEUED);
        khdays_seq_wake_signal(&wake);
        while (khdays_seq_state(&j->slot) != JOB_DONE && ms < 2000) { usleep(1000); ++ms; }
        if (ms >= 2000) { atomic_store(&bad, 5); break; }
        khdays_seq_give(&j->slot, JOB_FREE);
        usleep(2000); /* it goes back to sleep */
    }
    atomic_store(&stop, 1); /* (the worker sleeps on: the process ends it) */
    printf("drew %u, rewrote %u, bad %d\n", drew, rewritten, atomic_load(&bad));
    return atomic_load(&bad) || !rewritten || !drew;
}
