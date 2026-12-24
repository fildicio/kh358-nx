/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* frameskip (settings.ini frame_skip): the game's step goes on when the picture is late -- while the
 * frame before is still being drawn or presented at the step's VBlank, the step runs anyway and its
 * picture is dropped (merged into the next capture, which shows that step's state too). The game's
 * time then follows the console's instead of the picture's cost: a game-thread frame over 33 ms is
 * slow motion (the game steps once per finished frame). Pure C, no host:
 * tools/tests/frameskip_test.c checks it on the host.
 *
 * The rule per step (VBlank): drop the picture when the lever is on (on, or ab's turn) and the
 * previous frame is still in flight (`busy`), or when the step came over a frame late (the old
 * merge, whatever the lever says). Never more than `max_run` drops in a row (frame_skip_max): the
 * next step captures however busy, so the screen always updates and the picture shown trails the
 * game by at most max_run steps (the input lag the cap keeps bounded). Off drops only a late step's
 * picture, exactly as before the lever existed.
 *
 * ab: on and off in turn every 300 frames (the turn's bit 0).
 */
#ifndef KHDAYS_FRAMESKIP_H
#define KHDAYS_FRAMESKIP_H

#ifdef __cplusplus
extern "C" {
#endif

/* The lever's running count on the game's thread (zero at the start) */
typedef struct KhdaysFrameSkip {
    unsigned steps;   /* the steps seen (every VBlank) */
    unsigned shown;   /* steps whose picture was taken */
    unsigned skipped; /* steps whose picture was dropped */
    unsigned longest; /* the longest run of dropped pictures */
    unsigned run;     /* the run of dropped pictures going on now */
} KhdaysFrameSkip;

/* frameskip's way this step: 0 off, 1 on, 2 ab (`turn`'s bit 0) */
static inline int khdays_frameskip_wants(int setting, unsigned turn)
{
    return setting == 1 || (setting == 2 && (turn & 1u) != 0);
}

/* One step's decision: 1 when its picture is dropped (the step itself always goes on). `busy`: the
 * previous frame is still being drawn or presented when this step is due; `late`: the step came over
 * a frame late (its picture merges whatever the lever says, as ever); `max_run`: never more than
 * this many drops in a row (frame_skip_max). */
static inline int khdays_frameskip_step(KhdaysFrameSkip *s, int setting, unsigned turn, int busy, int late,
                                        int max_run)
{
    int drop;
    ++s->steps;
    if (khdays_frameskip_wants(setting, turn)) {
#ifdef FRAMESKIP_SABOTAGE
        (void)max_run;
        drop = late || busy; /* the cap forgotten: the screen can go dark while the window is behind */
#else
        drop = (late || busy) && (int)s->run < max_run;
#endif
    } else {
        drop = late;
    }
    if (drop) {
        ++s->skipped;
        ++s->run;
        if (s->run > s->longest) {
            s->longest = s->run;
        }
    } else {
        ++s->shown;
        s->run = 0;
    }
    return drop;
}

#ifdef __cplusplus
}
#endif

#endif
