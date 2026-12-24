/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The save writer thread (savequeue.h). */
#include "savequeue.h"

#include "session_log.h"
#include "../../host/app/files.h"

#ifndef _WIN32
#include <pthread.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>


volatile int khdays_hitch_io;
volatile unsigned khdays_hitch_hd_waits, khdays_hitch_hd_hits;
volatile double khdays_hitch_hd_wait_ms;
volatile unsigned khdays_hitch_slot_cached, khdays_hitch_slot_read;

#ifdef _WIN32
/* the PC writes at the save as it always did (hitch_io is the Switch's): no queue */
int khdays_save_write(const char *path, const void *data, size_t size)
{
    return khdays_host_write_file_atomic(path, data, size);
}
void khdays_save_sync(void)
{
}
int khdays_save_stats_line(char *line, size_t room)
{
    (void)line;
    (void)room;
    return 0;
}
#else

typedef struct Job {
    struct Job *next;
    char *path;
    unsigned char *data;
    size_t size;
    int started; /* the writer has taken it: no longer replaceable */
} Job;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER; /* the writer: a job came */
static pthread_cond_t idle = PTHREAD_COND_INITIALIZER; /* the flushers: a job is done */
static Job *head, *tail;
static int thread_up, thread_failed, flushing;
static pthread_t thread;
static unsigned queued, written, coalesced, failed;
static double max_ms;
static unsigned slot_cached_last, slot_read_last;

static double now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1000.0 + (double)t.tv_nsec / 1e6;
}

static void free_job(Job *job)
{
    free(job->path);
    free(job->data);
    free(job);
}

static void *writer(void *unused)
{
    (void)unused;
    pthread_mutex_lock(&lock);
    for (;;) {
        Job *job;
        double start, took;
        int ok;
        while (head == NULL) {
            pthread_cond_wait(&wake, &lock);
        }
        job = head;
        job->started = 1;
        pthread_mutex_unlock(&lock);
        start = now_ms();
        ok = khdays_host_write_file_atomic(job->path, job->data, job->size);
        took = now_ms() - start;
        pthread_mutex_lock(&lock);
        if (!ok && !flushing) {
            /* kept at the head, replaceable by a newer one for the path, and tried again in a moment:
             * the card may be only busy. A flush (exit, focus loss) gives it one more try, then drops it. */
            struct timespec until;
            ++failed;
            khdays_log("hitch_io: the write of %s failed; kept, tried again in a second", job->path);
            job->started = 0;
            clock_gettime(CLOCK_REALTIME, &until);
            until.tv_sec += 1;
            pthread_cond_timedwait(&wake, &lock, &until);
            continue;
        }
        if (!ok) {
            ++failed;
            khdays_log("hitch_io: the write of %s failed at the flush; its data is lost, the next save writes anew",
                            job->path);
        } else {
            ++written;
            if (took > max_ms) {
                max_ms = took;
            }
        }
        head = job->next;
        if (head == NULL) {
            tail = NULL;
        }
        free_job(job);
        pthread_cond_broadcast(&idle);
    }
    return NULL;
}

static void exit_flush(void)
{
    khdays_save_sync();
}

/* Under the lock: the writer thread, started once. */
static int start_thread(void)
{
    if (thread_up) {
        return 1;
    }
    if (thread_failed || pthread_create(&thread, NULL, writer, NULL) != 0) {
        thread_failed = 1;
        return 0;
    }
    thread_up = 1;
    atexit(exit_flush);
    return 1;
}

static int submit(const char *path, const void *data, size_t size)
{
    Job *job;
    pthread_mutex_lock(&lock);
    if (!start_thread()) {
        pthread_mutex_unlock(&lock);
        return 0;
    }
    /* a job for the path the writer has not begun: its data is replaced, never a second write */
    for (job = head; job != NULL; job = job->next) {
        if (!job->started && strcmp(job->path, path) == 0) {
            unsigned char *copy = (unsigned char *)malloc(size > 0 ? size : 1);
            if (copy == NULL) {
                pthread_mutex_unlock(&lock);
                return 0;
            }
            memcpy(copy, data, size);
            free(job->data);
            job->data = copy;
            job->size = size;
            ++queued;
            ++coalesced;
            pthread_mutex_unlock(&lock);
            return 1;
        }
    }
    job = (Job *)calloc(1, sizeof(*job));
    if (job != NULL) {
        job->path = strdup(path);
        job->data = (unsigned char *)malloc(size > 0 ? size : 1);
    }
    if (job == NULL || job->path == NULL || job->data == NULL) {
        if (job != NULL) {
            free_job(job);
        }
        pthread_mutex_unlock(&lock);
        return 0;
    }
    memcpy(job->data, data, size);
    job->size = size;
#ifdef SAVEQUEUE_SABOTAGE
    /* the host test's broken build: a newer write goes first, so an older one lands after it */
    job->next = head;
    head = job;
    if (tail == NULL) {
        tail = job;
    }
#else
    if (tail != NULL) {
        tail->next = job;
    } else {
        head = job;
    }
    tail = job;
#endif
    ++queued;
    pthread_cond_broadcast(&wake);
    pthread_mutex_unlock(&lock);
    return 1;
}

void khdays_save_sync(void)
{
    pthread_mutex_lock(&lock);
    if (head != NULL && thread_up) {
        flushing = 1;
        pthread_cond_broadcast(&wake); /* a job waiting out a retry goes at once */
        while (head != NULL) {
            pthread_cond_wait(&idle, &lock);
        }
        flushing = 0;
    }
    pthread_mutex_unlock(&lock);
}

int khdays_save_write(const char *path, const void *data, size_t size)
{
    if (khdays_hitch_io == 1 && submit(path, data, size)) {
        return 1;
    }
    /* hitch_io off (or ab's window just turned it off), or no memory/thread: every queued write
     * first, so an older one never lands after this one */
    khdays_save_sync();
    {
        const double start = now_ms();
        const int ok = khdays_host_write_file_atomic(path, data, size);
        const double took = now_ms() - start;
        pthread_mutex_lock(&lock); /* counted as the queue's are: the off windows' numbers to compare */
        ++queued;
        if (ok) {
            ++written;
        } else {
            ++failed;
        }
        if (took > max_ms) {
            max_ms = took;
        }
        pthread_mutex_unlock(&lock);
        return ok;
    }
}

int khdays_save_stats_line(char *line, size_t room)
{
    /* (the caller asks only when the setting is on or ab; the writes are counted either way) */
    unsigned q, w, c, f, cached, read, hw, hh;
    double mx, hms;
    pthread_mutex_lock(&lock);
    q = queued;
    w = written;
    c = coalesced;
    f = failed;
    mx = max_ms;
    queued = written = coalesced = failed = 0;
    max_ms = 0.0;
    pthread_mutex_unlock(&lock);
    cached = khdays_hitch_slot_cached - slot_cached_last;
    read = khdays_hitch_slot_read - slot_read_last;
    slot_cached_last = khdays_hitch_slot_cached;
    slot_read_last = khdays_hitch_slot_read;
    hw = khdays_hitch_hd_waits;
    hh = khdays_hitch_hd_hits;
    hms = khdays_hitch_hd_wait_ms;
    khdays_hitch_hd_waits = khdays_hitch_hd_hits = 0;
    khdays_hitch_hd_wait_ms = 0.0;
    snprintf(line, room, "hitch_io: saves queued %u, written %u, coalesced %u, failed %u, max write %.1f ms; slot reads cached %u, "
                    "read %u; hd_open_part waits %u, %.1f ms total, prefetched hits %u",
             q, w, c, f, mx, cached, read, hw, hms, hh);
    return 1;
}

#endif /* _WIN32 */
