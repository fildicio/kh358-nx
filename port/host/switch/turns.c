/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* turns.h */
#include "turns.h"
#include <pthread.h>
#include <time.h>

int khdays_switch_sys_pin(int core, const char *who); /* switch_sys.c */
#define TURN_MS 4.0

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t changed = PTHREAD_COND_INITIALIZER;
static pthread_t thread;
static int running;  /* the window thread's: a job is started and not collected */
static int job_turn; /* under `lock`: 1 the job's, 0 the window's */
static int wants, done, turns;
static double longest;
static double since; /* the job's own: its turn's start */
static _Thread_local int is_job;
static void (*job_fn)(void *);
static void *job_ctx;

static double now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1000.0 + (double)t.tv_nsec / 1e6;
}

void khdays_turns_in(void)
{
    if (!is_job) {
        return;
    }
    pthread_mutex_lock(&lock);
    wants = 1;
    pthread_cond_broadcast(&changed);
    while (!job_turn) {
        pthread_cond_wait(&changed, &lock);
    }
    wants = 0;
    ++turns;
    pthread_mutex_unlock(&lock);
    since = now_ms();
}

void khdays_turns_out(void)
{
    if (!is_job) {
        return;
    }
    pthread_mutex_lock(&lock);
    longest = now_ms() - since > longest ? now_ms() - since : longest;
    job_turn = 0;
    pthread_cond_broadcast(&changed);
    pthread_mutex_unlock(&lock);
}

void khdays_turns_yield(void)
{
    if (is_job && now_ms() - since >= TURN_MS) {
        khdays_turns_out();
        khdays_turns_in();
    }
}

static void *job_main(void *unused)
{
    (void)unused;
    is_job = 1;
    khdays_switch_sys_pin(2, "the title's pictures");
    khdays_turns_in();
    job_fn(job_ctx);
    khdays_turns_out();
    pthread_mutex_lock(&lock);
    done = 1;
    pthread_cond_broadcast(&changed);
    pthread_mutex_unlock(&lock);
    return NULL;
}

int khdays_turns_start(void (*job)(void *), void *ctx)
{
    pthread_attr_t attr;
    if (running) {
        return 0;
    }
    job_fn = job;
    job_ctx = ctx;
    job_turn = wants = done = turns = 0;
    longest = 0.0;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 1024 * 1024);
    running = pthread_create(&thread, &attr, job_main, NULL) == 0;
    pthread_attr_destroy(&attr);
    return running;
}

/* `whole`: the job waited for while it is out, until it is done */
static int give(int whole)
{
    int over;
    if (!running) {
        return 1;
    }
    pthread_mutex_lock(&lock);
    do {
        while (whole && !wants && !done) {
            pthread_cond_wait(&changed, &lock);
        }
        if (wants && !done) {
            job_turn = 1;
            pthread_cond_broadcast(&changed);
            while (job_turn) {
                pthread_cond_wait(&changed, &lock);
            }
        }
    } while (whole && !done);
    over = done;
    pthread_mutex_unlock(&lock);
    if (over) {
        pthread_join(thread, NULL);
        running = 0;
    }
    return over;
}

int khdays_turns_give(void) { return give(0); }
void khdays_turns_finish(void) { (void)give(1); }
int khdays_turns_running(void) { return running; }
void khdays_turns_said(int *n, double *ms)
{
    *n = turns;
    *ms = longest;
}
