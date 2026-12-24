/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* What holds the window's thread in a slow picture: each step's time and how much of it the thread ran (the rest it
 * waited: a lock, the GPU, another thread on its core). A picture with a step over WW_STEP_MS says one line, its worst
 * steps first. Counted only. The window's thread alone calls it. Pure C: tools/tests/wait_watch_test.sh. */
#ifndef KHDAYS_WAIT_WATCH_H
#define KHDAYS_WAIT_WATCH_H
#ifdef __cplusplus
extern "C" {
#endif
#define WW_STEP_MS 15.0
#define WW_GAP_S 1.0 /* between two lines */
#define WW_LINES 150u
void khdays_ww_begin(double wall_ms, double ran_ms);                   /* a picture starts */
void khdays_ww_mark(const char *step, double wall_ms, double ran_ms);  /* `step` (a literal) ends now */
/* The picture ends: 1 and its line in `text` when a step was slow (and a line is due), else 0. */
int khdays_ww_end(double wall_ms, double ran_ms, char *text, int size);
/* onescreen_switch.c's: the mark with the thread's own clocks */
void khdays_ww_step(const char *step);
#ifdef __cplusplus
}
#endif
#endif
