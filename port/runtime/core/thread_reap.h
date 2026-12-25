/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* Threads that run once and end by themselves. libnx has no __syscall_thread_detach: pthread_detach and
 * PTHREAD_CREATE_DETACHED do nothing there, so such a thread's stack and handle stay for ever (a session of 25 Dec
 * went from 36 to 130 stack mappings; the program may hold 512 handles, and none left is a crash). These are kept in
 * a list and joined once the kernel says they have ended; nobody ever waits. tools/tests/thread_reap_test.sh. */
#ifndef KHDAYS_THREAD_REAP_H
#define KHDAYS_THREAD_REAP_H

#include <pthread.h>

#ifdef __cplusplus
extern "C" {
#endif

/* As pthread_create, for a thread nobody joins or detaches; first frees those that ended. 0 when it started. */
int khdays_thread_run(const pthread_attr_t *attr, void *(*entry)(void *), void *arg);
/* Frees the ended ones now; how many are still kept. */
int khdays_thread_reap(void);

#ifdef __cplusplus
}
#endif

#endif
