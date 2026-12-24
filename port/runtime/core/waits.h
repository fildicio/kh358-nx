/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The game thread's waits, each attributed to its cause (events.c's `waits_by:' line).
 *
 * The game thread has one real wait: its halt (khdays_wait_point, OS_Halt, SWI Halt, the RTC's,
 * the press pace) in events.c's wait_for_interrupt, where the clock runs forward to the next
 * VBlank or alarm and the thread sleeps until then -- or until a reply wakes it (khdays_clock_wake,
 * the sound's). Everything the halt's loop body does before the interrupt reaches the game (the
 * picture's capture, a lock it waits on) is part of the same span the `wait:' line counts as
 * waiting. A span is split here into causes: the measured pieces go each to its own, the rest to
 * the cause the halt ended on (the interrupt that was pending), and anything under
 * KHDAYS_WAITS_MIN to `other' -- so each second's causes sum to the `wait:' line's waiting.
 *
 * Usage (a wait inside a halt span is counted; one while the game runs is not, for the `wait:'
 * line only counts the halts -- it costs one tick read and adds nothing there):
 *      const unsigned long long at = khdays_waits_begin();
 *      ... the wait ...
 *      khdays_waits_end(KHDAYS_WAITS_SPLIT, at);
 *
 * Implemented in events.c beside the `wait:' line (no build-list change, the frameskip.h rule).
 * The span belongs to the game's thread alone: khdays_waits_begin answers 0 to every other
 * (the window's thread shares the skinning lock's spin, which must not enter the game's span). */
#ifndef KHDAYS_WAITS_H
#define KHDAYS_WAITS_H

typedef enum KhdaysWaitCause {
    /* The halts, named by the interrupt each ended on (events.c's halt_cause): */
    KHDAYS_WAITS_PACING,     /* the next VBlank or a timer's: the frame's pace (idle, fine) */
    KHDAYS_WAITS_MOVIE_ALARM, /* timer 1's, the movie's frame alarm (a cutscene's pace) */
    KHDAYS_WAITS_ARM7,       /* a PXI reply (IRQ 18): the sound's, or the RTC's */
    KHDAYS_WAITS_CARD,       /* a card read's completion (IRQ 19) */
    KHDAYS_WAITS_GXFIFO,     /* the GX FIFO (IRQ 21) */
    /* The pieces a halt's loop body spent on its way: */
    KHDAYS_WAITS_PICTURE,    /* the picture's capture and package fill (display.c) */
    KHDAYS_WAITS_SPLIT,      /* the game's split helper finishing a piece (split.c's spin) */
    KHDAYS_WAITS_TASK,       /* a cloth task on the tasks' worker (split.c's wait) */
    KHDAYS_WAITS_SKIN,       /* the GPU skinning's lock (skin_deko3d.c's spin) */
    KHDAYS_WAITS_MOVIE,      /* the HD movie's open, its decoder thread (movie_hd_switch.c) */
    KHDAYS_WAITS_HOST,       /* the finished picture handed to the window's thread (khdays_host_frame) */
    KHDAYS_WAITS_THREAD,     /* another thread's work, that thread ending the wait (khdays_runtime_wait_or) */
    KHDAYS_WAITS_OTHER,      /* the unexplained remainder: kept last, printed without a count */
    KHDAYS_WAITS_COUNT
} KhdaysWaitCause;

/* A tick now (armGetSystemTick on the Switch, the PC's counter otherwise). */
unsigned long long khdays_waits_ticks(void);

/* What a span of those ticks came to in milliseconds (the host tick rate read once), for waits a
 * split's caller counts beside the halts (core/split.c's cpu_trim line). */
double khdays_waits_ms(unsigned long long ticks);

/* The tick a wait began at, or 0 when no halt span is open on this thread (then
 * khdays_waits_end adds nothing): the call sites cost no measuring when the game runs. */
unsigned long long khdays_waits_begin(void);

/* The wait since `began' (khdays_waits_begin's answer) added to `cause'; 0 adds nothing. */
void khdays_waits_end(KhdaysWaitCause cause, unsigned long long began);

#endif
