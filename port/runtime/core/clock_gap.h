/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The DS's clock against a console that was put to sleep (fix-standby): the counter goes on while
 * the whole process is suspended, so the first reading after the wake is minutes ahead of the
 * last one -- and the game's VBlanks (events.c catches up one by one, thousands of them, ~4 ms
 * each) and the sound driver (sound_bridge.c advance, under the lock the game's thread needs)
 * would run all that time at once: a frozen game for minutes. clock.c takes the excess out of
 * the DS's time instead, here as a pure function (tools/tests/clock_gap_test.c). */
#ifndef KHDAYS_CLOCK_GAP_H
#define KHDAYS_CLOCK_GAP_H

/* `now`, `last`: counter readings (ticks) of this call and of the last one by any thread;
 * `limit`: a gap over this many ticks is a suspension (no thread of the game goes unheard that
 * long otherwise: the sound thread asks every few ms); `keep`: ticks of the gap that stay (one
 * frame: the game sees time go on). Returns the ticks to take out of the DS's time; 0 for none. */
static inline long long khdays_clock_gap_excess(long long now, long long last, long long limit, long long keep)
{
    long long gap = now - last;
#ifdef CLOCK_GAP_SABOTAGE
    (void)limit;
    (void)keep;
    return 0 * gap; /* the gap forgotten: the DS's time jumps */
#else
    if (last <= 0 || gap <= limit || gap <= keep) {
        return 0;
    }
    return gap - keep;
#endif
}

#endif
