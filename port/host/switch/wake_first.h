/* wake_first (window_switch.c's loop): a fresh package's frame answered before the loop's own
 * housekeeping (the beat's log lines, the input polls), so the GPU's idle gap before the 2D (the
 * `gaps:` line's wake part) does not wait on them. Plain C, so tools/tests/wake_first_test.c runs
 * the very policy the Switch build does.
 *
 * The setting's way (settings.ini): 0 off, 1 on, 2 ab (`turn` this turn's: 1 on). The ab's turn
 * flips every KHDAYS_WAKE_TURN composed frames, so the `gaps:` beats compare 300-frame windows of
 * one order against the other, as pic_fast's turns.
 *
 * Build and run (the host's cc; no game data, no GPU), from the repository root:
 *   mkdir -p build/tests && cc -std=c11 -O2 -Wall -Wextra -I port/host/switch \
 *      -o build/tests/wake_first_test tools/tests/wake_first_test.c && build/tests/wake_first_test
 * Sabotage (must print FAIL and exit 1): the same with -DWAKE_FIRST_SABOTAGE.
 */
#ifndef KHDAYS_WAKE_FIRST_H
#define KHDAYS_WAKE_FIRST_H

#include <stdint.h>

#include "lever.h" /* the ab levers' one turn helper: the off|on|ab truth table and turns */

#define KHDAYS_WAKE_TURN 300 /* an ab turn's composed frames (the beats' window) */

/* wake_first's way for this frame: 0 off, 1 on, 2 ab (`turn` this turn's: 1 on). */
static inline int khdays_wake_first_active(int setting, int turn)
{
#ifdef WAKE_FIRST_SABOTAGE
    (void)turn;
    return setting != 0;
#else
    return khdays_lever_active(setting, turn);
#endif
}

/* The turn after `frames` frames of this one: it flips every KHDAYS_WAKE_TURN. */
static inline int khdays_wake_next_turn(int turn, uint32_t frames)
{
    return khdays_lever_next_turn(turn, frames, KHDAYS_WAKE_TURN);
}

#endif
