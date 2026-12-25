/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* See thread_reap.h. */
#include "thread_reap.h"

#include <stdatomic.h>
#include <stdlib.h>
#ifdef KHDAYS_SWITCH
#include <switch.h>
#endif

typedef struct Kept {
    struct Kept *next;
    pthread_t thread;
    void *(*entry)(void *);
    void *arg;
    atomic_uint handle; /* the kernel's, written by the thread itself before its work; 0 = not run yet */
    atomic_int ended;   /* its work is over: only then is the kernel asked */
} Kept;

static pthread_mutex_t gate = PTHREAD_MUTEX_INITIALIZER;
static Kept *kept;

static void *run(void *data)
{
    Kept *k = data;
#ifdef KHDAYS_SWITCH
    atomic_store(&k->handle, (unsigned)threadGetCurHandle());
#endif
    k->entry(k->arg);
    atomic_store(&k->ended, 1);
    return NULL;
}

/* Whether joining it returns at once. The flag alone is not enough on the console: a low-priority thread can be
 * held between the flag and its exit, and the game's thread would wait for it. */
static int over(Kept *k)
{
    if (!atomic_load(&k->ended)) {
        return 0;
    }
#ifdef KHDAYS_SWITCH
    return R_SUCCEEDED(waitSingleHandle((Handle)atomic_load(&k->handle), 0));
#else
    return 1;
#endif
}

int khdays_thread_reap(void)
{
    int left = 0;
    pthread_mutex_lock(&gate);
    for (Kept **at = &kept; *at != NULL;) {
        Kept *k = *at;
#ifdef THREAD_REAP_SABOTAGE
        if (0) {
#else
        if (over(k)) {
#endif
            *at = k->next;
            pthread_join(k->thread, NULL);
            free(k);
        } else {
            at = &k->next;
            ++left;
        }
    }
    pthread_mutex_unlock(&gate);
    return left;
}

int khdays_thread_run(const pthread_attr_t *attr, void *(*entry)(void *), void *arg)
{
    Kept *k = calloc(1, sizeof(*k));
    int failed;
    if (k == NULL) {
        return -1;
    }
    k->entry = entry;
    k->arg = arg;
    khdays_thread_reap();
    pthread_mutex_lock(&gate); /* held over the start: k->thread is written before anyone can join it */
    failed = pthread_create(&k->thread, attr, run, k);
    if (failed == 0) {
        k->next = kept;
        kept = k;
    }
    pthread_mutex_unlock(&gate);
    if (failed != 0) {
        free(k);
    }
    return failed;
}
