/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
#ifndef KHDAYS_TURNS_H
#define KHDAYS_TURNS_H
/* A long job of the window thread's, done a little a picture (turns.c). The job runs on a thread of its own, but only while
 * the window thread stands in khdays_turns_give: the two never run together, so the job may use everything the window
 * thread does. Around work that touches nothing shared (a PNG decoded) it steps out, and the window goes on meanwhile. */
#ifdef __cplusplus
extern "C" {
#endif
/* The window thread's. */
int khdays_turns_start(void (*job)(void *), void *ctx); /* 0: no thread; the caller does the job itself */
int khdays_turns_give(void);    /* one turn; 1 when the job is done (and none is left) */
void khdays_turns_finish(void); /* its whole rest, waited for */
int khdays_turns_running(void);
void khdays_turns_said(int *turns, double *longest_ms); /* the last job's */
/* The job's; on any other thread nothing happens. */
void khdays_turns_out(void);  /* the turn given back until khdays_turns_in */
void khdays_turns_in(void);
void khdays_turns_yield(void); /* given back when it has had TURN_MS */
#ifdef __cplusplus
}
#endif
#endif
