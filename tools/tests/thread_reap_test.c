/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* thread_reap_test: threads that end by themselves are freed, one still at work is left alone. */
#include "../../port/runtime/core/thread_reap.h"
#include <stdatomic.h>
#include <stdio.h>
#include <unistd.h>
static atomic_int ran, hold = 1;
static void *quick(void *arg) { atomic_fetch_add(&ran, *(int *)arg); return NULL; }
static void *slow(void *arg) { (void)arg; while (atomic_load(&hold)) usleep(1000); return NULL; }
static void *starter(void *arg)
{
    for (int i = 0; i < 200; ++i) if (khdays_thread_run(NULL, quick, arg) != 0) return arg;
    return NULL;
}
int main(void)
{
    int one = 1, most = 0, left = 0;
    pthread_t t[3];
    if (khdays_thread_run(NULL, slow, NULL) != 0) return 1;
    for (int i = 0; i < 400; ++i) {
        if (khdays_thread_run(NULL, quick, &one) != 0) return 1;
        usleep(200);
        left = khdays_thread_reap();
        most = left > most ? left : most;
    }
    for (int i = 0; i < 3; ++i) pthread_create(&t[i], NULL, starter, &one); /* started from several threads at once */
    for (int i = 0; i < 3; ++i) pthread_join(t[i], NULL);
    for (int i = 0; i < 200 && khdays_thread_reap() > 1; ++i) usleep(1000);
    left = khdays_thread_reap();
    if (atomic_load(&ran) != 1000 || left != 1 || most > 60) {
        printf("FAIL: ran %d, left %d (the one at work), most kept %d\n", atomic_load(&ran), left, most);
        return 1;
    }
    atomic_store(&hold, 0);
    for (int i = 0; i < 1000 && khdays_thread_reap() != 0; ++i) usleep(1000);
    if (khdays_thread_reap() != 0) { printf("FAIL: the slow one is kept\n"); return 1; }
    printf("thread_reap_test: PASS\n");
    return 0;
}
