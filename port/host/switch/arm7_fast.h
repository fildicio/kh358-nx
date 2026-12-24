/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* arm7_fast (settings.ini arm7_fast_reply): the game's sound command lists take up to 5.21 ms to
 * reach its result -- a list (a FIFO word of 0x02000000 or more, its address) is queued and runs
 * in the driver's next periodic tick (snd7_driver.c's alarm, every 0xaa8 = 2728 ticks, message 1),
 * while the wake word 0 has always run the same work at once (message 2). Lever on: the queued
 * list runs at once too (the driver's message-2 run, snd7_thread_loop: the command, the shared
 * status, the replies), so the command takes effect when the game sends it; the periodic run's
 * sequencer and channel steps stay on the tick (is_periodic is 0), so sound timing is unchanged
 * apart from commands landing up to 5 ms sooner. Off (or ab's off turn) queues as ever, byte for
 * byte. Pure C, no host: tools/tests/arm7_test.c checks it on the host.
 *
 * ab: on and off in turn every 300 frames (the turn's bit 0).
 */
#ifndef KHDAYS_ARM7_FAST_H
#define KHDAYS_ARM7_FAST_H

#ifdef __cplusplus
extern "C" {
#endif

/* The lever's running count of the command lists (snd7_command.c's, read once a second by
 * events.c's `arm7:' line): each accepted list, and where it ran. */
typedef struct KhdaysArm7Fast {
    unsigned lists; /* the lists queued (an accepted word of 0x02000000 or more) */
    unsigned now;   /* run at once (the lever on) */
    unsigned tick;  /* left for the periodic tick, as before */
} KhdaysArm7Fast;

/* The resolved lever (0: off) for the lists the game sends now: the host (events.c) sets it at
 * every VBlank from settings.ini's arm7_fast_reply and the ab turn; never set: off, as before. */
extern int khdays_arm7_fast_setting;

/* arm7_fast_reply's way this turn: 0 off, 1 on, 2 ab (`turn`'s bit 0) */
static inline int khdays_arm7_fast_wants(int setting, unsigned turn)
{
    return setting == 1 || (setting == 2 && (turn & 1u) != 0);
}

/* 1 when this FIFO word is a queued command list the driver may run at once (`fast': the resolved
 * lever). The wake word 0 and the words under 0x02000000 keep their own paths whatever the lever. */
static inline int khdays_arm7_fast_routes(int fast, unsigned data)
{
#ifdef ARM7_FAST_SABOTAGE
    (void)fast;
    return data >= 0x02000000u; /* the lever ignored: lists run at once even off -- not byte for byte */
#else
    return fast && data >= 0x02000000u;
#endif
}

/* One accepted list queued, counted and named by where it will run (the words that are not lists
 * count nothing). */
static inline void khdays_arm7_fast_seen(KhdaysArm7Fast *s, int fast, unsigned data)
{
    if (data >= 0x02000000u) {
        ++s->lists;
        if (khdays_arm7_fast_routes(fast, data)) {
            ++s->now;
        } else {
            ++s->tick;
        }
    }
}

/* snd7_command.c: that second's counts, taken and reset (the `arm7:' line). */
void khdays_arm7_fast_stats_take(KhdaysArm7Fast *out);

#ifdef __cplusplus
}
#endif

#endif
