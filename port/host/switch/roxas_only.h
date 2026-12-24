/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* roxas_only (settings.ini mem_roxas_only): in the story's memories the game draws Roxas's fight and
 * Sora's one VBlank each, engine A swapping screens in turn (display.c engine_swaps, the situation
 * field-3d-both). With mem_onescreen on only the upper screen (Roxas) is shown, but every VBlank's
 * picture was still captured: frame_skip dropped Roxas's as often as Sora's, and a Sora package could
 * overwrite a Roxas one in the window's mailbox before it was drawn -- Roxas's view updated ~13 times a
 * second of the ~30 the alternation allows.
 *
 * The rule per step (VBlank), only while the lever is on AND mem_onescreen is engaged AND engine A is
 * still alternating (a swap in the last 8 VBlanks):
 *   - Sora's turn (engine A on the lower screen): its picture is never captured (the game's step goes
 *     on; the next capture shows its state, as with any dropped picture). Never more than `max_run` in
 *     a row, so a stuck engine can never starve the window of packages (the situation is decided on
 *     them: no package, no disengage).
 *   - Roxas's turn: its picture is dropped only when the step came over a frame late (the old merge),
 *     never because the window is busy or frame_skip says so.
 * Anywhere else the frame_skip lever's own answer stands, byte for byte.
 * Game state is never touched: this decides only which finished pictures are captured.
 * Pure C: tools/tests/roxas_only_test.c checks it on the host. */
#ifndef KHDAYS_ROXAS_ONLY_H
#define KHDAYS_ROXAS_ONLY_H

#ifdef __cplusplus
extern "C" {
#endif

#define KHDAYS_ROXAS_ONLY_ENTER_SWAPS 6 /* of the last 8 VBlanks, to engage */
#define KHDAYS_ROXAS_ONLY_STAY_SWAPS 3  /* ... to stay engaged */

typedef struct KhdaysRoxasOnly {
    unsigned sora_dropped; /* Sora's pictures not captured */
    unsigned roxas_kept;   /* Roxas's pictures taken that frame_skip would have dropped */
    unsigned sora_run;     /* Sora's pictures dropped in a row, now */
    unsigned engaged;      /* 1 while the rule applies (for the log line's edge) */
} KhdaysRoxasOnly;

/* 1: this step's picture is dropped. `fs_drop`: frame_skip's answer; `late`: the step came over a frame
 * late; `roxas_turn`: engine A is on the upper screen (POWCNT1 bit 15); `swaps`: how many of the last 8 VBlanks engine A
 * swapped screens in; `engaged`: mem_onescreen shows the sequence. */
static inline int khdays_roxas_only_step(KhdaysRoxasOnly *s, int lever, int engaged, int swaps,
                                         int roxas_turn, int fs_drop, int late, unsigned max_run)
{
    /* Fail safe: the memories swap engine A on (nearly) every VBlank; an ordinary cutscene whose 3D
     * lands on both screens now and then swaps rarely. Engage only on a near-every-VBlank swap rate, keep
     * on a looser one (the game skips a swap now and then); when unsure, draw normally. */
#ifdef ROXAS_ONLY_SABOTAGE_LOOSE
    const int enter = 1, stay = 1; /* any swap at all engages: an ordinary cutscene is caught */
#else
    const int enter = KHDAYS_ROXAS_ONLY_ENTER_SWAPS, stay = KHDAYS_ROXAS_ONLY_STAY_SWAPS;
#endif
    const int active = lever && engaged && swaps >= (s->engaged ? stay : enter);
    s->engaged = (unsigned)active;
    if (!active) {
        s->sora_run = 0;
        return fs_drop;
    }
    if (!roxas_turn) {
#ifdef ROXAS_ONLY_SABOTAGE_NOCAP
        (void)max_run;
        ++s->sora_dropped;
        return 1; /* the cap forgotten: a stuck engine starves the window */
#else
        if (s->sora_run < max_run) {
            ++s->sora_run;
            ++s->sora_dropped;
            return 1;
        }
        s->sora_run = 0;
        return fs_drop; /* the cap reached: frame_skip decides, the window gets a package */
#endif
    }
    s->sora_run = 0;
#ifdef ROXAS_ONLY_SABOTAGE_ROXAS
    return fs_drop; /* the lever's old answer: Roxas's picture dropped when busy */
#else
    if (fs_drop && !late) {
        ++s->roxas_kept;
    }
    return late;
#endif
}

#ifdef __cplusplus
}
#endif

#endif
