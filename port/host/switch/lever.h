/* lever.h -- the ab levers' ONE truth table (settings.ini `off|on|ab`): the policy every flag's
 * `*_on`/`*_active` and turn counter shares. Plain C, so tools/tests/lever_test.c checks the very
 * policy the Switch build runs (the pic_fast.h pattern).
 *
 * Why one table: each flag grew its own `setting == 2 ? ... : ...` copy and its own turn counter,
 * and the copies drifted -- compose2d_deko3d.c's `++lever_turn` gate listed every ab flag but
 * hd_hw_tex2d and gpu2d_pics, so with `hd_hw_tex2d = ab` alone the shared turn word never advanced
 * and the A/B silently never turned on (a whole play session lost; LEVER_REPORT.md). The policy
 * below is host-tested instead of trusted, and the gate-vs-reads coverage on the real source is
 * tools/tests/accept_lever_test.py's (it parses compose2d_deko3d.c: every lever_turn read's field
 * must be in the ++lever_turn gate, and every decision name in the window's log -- so a NEW lever
 * cannot be forgotten either; that test is the gate's one source of truth).
 *
 * The contract every lever keeps (settings.ini, each flag's own line):
 *   off: 0 -- the pre-flag path, byte-identical;
 *   on:  1 -- the flag's path every frame/picture/draw;
 *   ab:  2 -- the two in turn, one window each, so the log's beats compare the pairs.
 * A value above 2 is a flag's own extra mode (hd_2d_gl's bisect ladder): it passes through as
 * itself, always on -- the ladder cycles by itself, it is not an ab.
 *
 * Log truth (the 9 Dec gpu2d_quads lesson): a lever's log line must say the state the lever RAN
 * at -- what its draws actually took -- not the lever's knob position at some other time and not
 * a count of work prepared for a path that never drew. khdays_lever_ran_note and
 * khdays_lever_quads_counted below are that rule's shared pieces.
 *
 * Build and run (the host's cc; no game data, no GPU), from the repository root:
 *   mkdir -p build/tests && cc -std=c11 -O2 -Wall -Wextra -I port/host/switch \
 *      -o build/tests/lever_test tools/tests/lever_test.c && build/tests/lever_test
 * Sabotage (must print FAIL and exit 1): the same with -DLEVER_SABOTAGE. The sabotage rebuilds
 * the policy half of the historical bugs: ab ignores its turn (collapses to on -- an A/B that
 * never measures the off half), the turn never flips, and the log note blames the lever for a
 * turn that never moved. The gate half (a flag missing from the ++lever_turn condition, a wrong
 * bit) is tools/tests/accept_lever_test.py --sabotage's to catch on the real source. */
#ifndef KHDAYS_LEVER_H
#define KHDAYS_LEVER_H

#include <stdint.h>

#define KHDAYS_LEVER_TURN 300 /* an ab turn's frames/composes/pictures/draws (the beats' window) */

/* The off|on|ab truth table every lever shares: 0 off, 1 on, 2 ab (`turn` this turn's: 1 on),
 * anything above 2 passed through as itself (a flag's own extra mode, always on). */
static inline int khdays_lever_active(int setting, int turn)
{
#ifdef LEVER_SABOTAGE
    /* sabotage: ab ignores its turn (collapses to on -- an A/B that never measures the off half) */
    (void)turn;
    return setting == 2 ? 1 : setting;
#else
    return setting == 2 ? turn : setting;
#endif
}

/* The turn after `frames` frames of this one: it flips every `period` (KHDAYS_LEVER_TURN unless a
 * flag's own window says otherwise). The caller zeroes its count when it flips. */
static inline int khdays_lever_next_turn(int turn, uint32_t frames, uint32_t period)
{
#ifdef LEVER_SABOTAGE
    (void)frames;
    (void)period;
    return turn; /* sabotage: never flips -- every ab window runs the same way */
#else
    return frames == period ? turn ^ 1 : turn;
#endif
}

/* Log truth: the state a window's tally says a form RAN at (its count of composes that actually
 * took the form), and the note for a lever that was asked on but ran nothing -- so "off" never
 * hides a failed ask behind the lever's own knob. */
static inline int khdays_lever_ran(uint32_t window_took)
{
    return window_took != 0u;
}

static inline const char *khdays_lever_ran_note(int asked, uint32_t window_took)
{
#ifdef LEVER_SABOTAGE
    (void)asked;
    (void)window_took;
    return ""; /* sabotage: the pre-fix note -- a lever on whose form never ran claims nothing */
#else
    if (window_took != 0u) {
        return "";
    }
    return asked ? "; the lever was on but no compose ran its form" : "; the lever off or ab's off turn all window";
#endif
}

/* Log truth for the `hd_2d_quads:` line: a frame's quad-stream numbers count as drawn only when
 * the raster path composed it. The stream is BUILT every frame (write_desc's counts) but drawn
 * only in the quads' windows -- counting every built frame read as "quads drew" in the compute
 * windows (the 9 Dec gpu2d_quads failure's lie: the summary said off while the line said quads). */
static inline int khdays_lever_quads_counted(int stream_built, int raster_drew)
{
#ifdef LEVER_SABOTAGE
    (void)raster_drew;
    return stream_built; /* sabotage: every built stream counted as drawn */
#else
    return stream_built && raster_drew;
#endif
}

#endif /* KHDAYS_LEVER_H */
