/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* tt_test (settings.ini, default on; counted only): Twilight Town's own answer in the log. For each of its rooms: the new
 * pictures a second (a picture whose 3D is not the last one's: the present's and frame_skip's counts take repeats and
 * steps), the freezes and what held each (the window thread's steps, or its wait for the game), the GPU's time, and the
 * lean HD pixel shaders against the old ones, by turns of 8 pictures in the same scene for the first 90 s (the same
 * picture). Pure C: tools/tests/tt_test_test.c. The room's calls come from the game's thread, the rest from the window's. */
#ifndef KHDAYS_TT_TEST_H
#define KHDAYS_TT_TEST_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum { TT_PARTS = 9, TT_OTHER = 9, TT_GAME = 10, TT_CAUSES = 11 };
typedef struct KhdaysTtFrame {
    double at;              /* seconds: when the window took the picture up */
    double cost;            /* ms it held the window's thread */
    double busy;            /* of them, ms the thread ran (else it waited); < 0 unknown */
    double part[TT_PARTS];  /* ms: onescreen_switch.c's hd_split_ms, 0-8 */
    uint32_t signature;     /* of its 3D: the same as the last's, no new picture */
    unsigned number, polys;
} KhdaysTtFrame;
typedef void (*KhdaysTtSay)(const char *line);
void khdays_tt_reset(void);
void khdays_tt_seen(double now);        /* a Twilight Town room's model drawn */
void khdays_tt_room(const char *name);  /* the room now on screen */
void khdays_tt_frame(const KhdaysTtFrame *f, KhdaysTtSay say);
void khdays_tt_gpu(double d2, double d3, double picture); /* a finished frame's GPU ms */
int khdays_tt_lean(double now, int lean); /* the side the next native 3D is drawn with: `lean` outside the test's turns */
void khdays_tt_draws(int lean, double ms); /* that picture's draws, timed */
#ifdef __cplusplus
}
#endif
#endif
