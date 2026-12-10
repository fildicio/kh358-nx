/* capture_fast (display.c's capture_3d): the capture slice's fast paths, as settings.ini says
 * (off | on | ab in turns of 300 game frames). The same picture bit for bit: the levers only
 * answer the same questions with less walking, never a different answer.
 *
 * Lever 1: the frame package's sequence programs (the reticles', hearts', prizes', pictures' and the
 * reaction mark's `*_commands`) each asked "does the list draw my canvas's polygon?" by walking
 * every polygon of the 3D list once per canvas -- on a 21k-polygon list that is ~50 walks
 * (~46 MB of polygon streaming a frame, the `step:` line's c3 marks, ~4.5 ms of the 14.4 ms
 * capture slice). With the flag on, capture_3d builds ONE set -- the pltt values the list's
 * KHDAYS_G3D_SEQUENCE polygons carry -- in one walk, and the programs ask the set instead
 * (khdays_capture_tokens_has). The question and its tie-breaks are the same:
 * "a canvas's token the list draws" == "the token is in the set", by construction (the set is
 * exactly those pltt values). Which canvas wins when several match is each program's own rule
 * (first or last in canvas order) and is kept as it was -- see tools/tests/capture_tokens_test.c,
 * which runs both rules old-scan against new-set over random lists.
 *
 * Lever 2: describe_wide's coverage scan (compose_cpu.c, the `step:` line's c2 wide) walks up to
 * 64 pixels of every screen cell per layer whose cached coverage just went stale, to learn which
 * cells the layer covers. A layer whose BG is off (the old loop's own per-pixel gate) or whose
 * kind draws nothing (KDK_NONE: kd_layer answers 0 before it reads anything, as
 * tools/tests/capture_wide_test.c proves over the real kd_layer) can never mark a cell, so the
 * flag on skips those scans (khdays_capture_wide_scan): their cells stay all zero, which is what
 * the old walk left them. The cache's key and its validity are kept either way.
 *
 * Plain C, so tools/tests/capture_tokens_test.c runs the very policy and the very set the Switch
 * build does. The setting's way (settings.ini [graphics] capture_fast): 0 off, 1 on, 2 ab (`turn`
 * this turn's: 1 on). The ab's turn flips every KHDAYS_CAPTURE_TURN game frames, so `step:`/`phases:`
 * beats compare 300-frame windows of one path against the other, as wake_first's turns.
 *
 * Build and run (the host's cc; no game data, no GPU), from the repository root:
 *   mkdir -p build/tests && cc -std=c11 -O2 -Wall -Wextra -I port/host/switch \
 *      -o build/tests/capture_tokens_test tools/tests/capture_tokens_test.c && build/tests/capture_tokens_test
 * Sabotage (must print FAIL and exit 1): the same with -DCAPTURE_FAST_SABOTAGE.
 */
#ifndef KHDAYS_CAPTURE_FAST_H
#define KHDAYS_CAPTURE_FAST_H

#include <stdint.h>
#include <stdlib.h>

#include "lever.h" /* the ab levers' one turn helper: the off|on|ab truth table and turns */

#ifdef __cplusplus
extern "C" {
#endif
#include "../../gfx/g3d.h"
#ifdef __cplusplus
}
#endif

#define KHDAYS_CAPTURE_TURN 300 /* an ab turn's game frames (the beats' window) */

/* capture_fast's way this frame: 0 off, 1 on, 2 ab (`turn` this turn's: 1 on). */
static inline int khdays_capture_fast_active(int setting, int turn)
{
#ifdef CAPTURE_FAST_SABOTAGE
    (void)turn;
    return setting != 0;
#else
    return khdays_lever_active(setting, turn);
#endif
}

/* The turn after `frames` frames of this one: it flips every KHDAYS_CAPTURE_TURN (the caller
 * zeroes its frame count when it flips, as window_switch.c's wake_first does). */
static inline int khdays_capture_fast_next_turn(int turn, uint32_t frames)
{
#ifdef CAPTURE_FAST_SABOTAGE
    (void)frames;
    return turn; /* never flips: every ab turn would run the new path */
#else
    return khdays_lever_next_turn(turn, frames, KHDAYS_CAPTURE_TURN);
#endif
}

/* The setting a value names (settings.ini's, or the KHDAYS_CAPTURE_FAST environment's):
 * "on" 1, "ab" 2, anything else 0. */
static inline int khdays_capture_fast_setting(const char *value)
{
    if (value == 0) {
        return 0;
    }
    if (value[0] == 'o' && value[1] == 'n' && value[2] == '\0') {
        return 1;
    }
    if (value[0] == 'a' && value[1] == 'b' && value[2] == '\0') {
        return 2;
    }
    return 0;
}

/* This frame's way, kept in one place for the code that runs no turn state of its own
 * (compose_cpu.c's describe_wide): display.c's capture keeps the state and writes the answer here
 * once a frame. 0 at the start, and while the flag is off: the old walks. */
#ifdef __cplusplus
extern "C" {
#endif
extern int khdays_capture_fast_way;
#ifdef __cplusplus
}
#endif

/* Whether describe_wide runs a layer's coverage scan (compose_cpu.c): with capture_fast off
 * (`way` 0), always -- as before. With it on, only when the scan can set a cell at all: the
 * layer's BG on (the old loop's own per-pixel gate reads it) and a kind kd_layer draws for (every
 * kind but KDK_NONE, which answers 0 before reading anything). Without either the scan's cells
 * stay all zero -- exactly what the old walk left -- so skipping it changes nothing. */
static inline int khdays_capture_wide_scan(int way, int bg_on, int kind_can_draw)
{
#ifdef CAPTURE_FAST_SABOTAGE
    return way ? bg_on && !kind_can_draw : 1; /* skips what draws, scans what cannot */
#else
    return !way || (bg_on && kind_can_draw);
#endif
}

/* The pltt values a 3D list's KHDAYS_G3D_SEQUENCE polygons carry (sorted, unique): the set the
 * `*_commands` programs ask instead of walking the list per question. `khdays_capture_tokens_build`
 * grows its buffer as the list needs and keeps it between calls; `khdays_capture_tokens_free`
 * releases it. `count` is -1 when the buffer could not grow: the caller then keeps the old
 * per-question walks (pass NULL to the programs), never a wrong answer. */
typedef struct KhdaysCaptureTokens {
    uint32_t *values;
    int count, room;
} KhdaysCaptureTokens;

static inline void khdays_capture_tokens_free(KhdaysCaptureTokens *tokens)
{
    free(tokens->values);
    tokens->values = 0;
    tokens->count = tokens->room = 0;
}

static inline int khdays_capture_tokens_cmp(const void *a, const void *b)
{
    const uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y ? 1 : 0;
}

/* One walk of the list's polygons: every pltt its SEQUENCE polygons carry, sorted and unique. */
static inline void khdays_capture_tokens_build(KhdaysCaptureTokens *tokens, const KhdaysG3dList *list)
{
    int n = 0;
    tokens->count = -1;
    if (tokens->room < list->npolys) {
        const int room = list->npolys < 16 ? 16 : list->npolys;
        uint32_t *grown = (uint32_t *)realloc(tokens->values, (size_t)room * sizeof(*grown));
        if (grown == 0) {
            return; /* count stays -1: the caller keeps the old walks */
        }
        tokens->values = grown;
        tokens->room = room;
    }
    for (int32_t i = 0; i < list->npolys; ++i) {
        if ((list->polys[i].flags & KHDAYS_G3D_SEQUENCE) != 0) {
            tokens->values[n++] = list->polys[i].pltt;
        }
    }
    if (n > 1) {
        qsort(tokens->values, (size_t)n, sizeof(*tokens->values), khdays_capture_tokens_cmp);
    }
    {
        int unique = n > 0 ? 1 : 0; /* unique in place */
        for (int i = 1; i < n; ++i) {
            if (tokens->values[i] != tokens->values[unique - 1]) {
                tokens->values[unique++] = tokens->values[i];
            }
        }
        tokens->count = unique;
    }
}

/* The old walk (the flag's off path): whether any SEQUENCE polygon of the list carries `token`.
 * What the programs did per question before the set -- kept here so the host test compares the
 * set's answer against the very predicate it replaces. */
static inline int khdays_capture_tokens_scan(const KhdaysG3dList *list, uint32_t token)
{
    for (int32_t i = 0; i < list->npolys; ++i) {
        if ((list->polys[i].flags & KHDAYS_G3D_SEQUENCE) != 0 && list->polys[i].pltt == token) {
            return 1;
        }
    }
    return 0;
}

/* Whether any SEQUENCE polygon of the list carries `token`: what a walk of every polygon
 * (flags & KHDAYS_G3D_SEQUENCE, pltt == token) answers. Precondition: a built set
 * (count >= 0); the caller keeps the old walks when the build failed. */
static inline int khdays_capture_tokens_has(const KhdaysCaptureTokens *tokens, uint32_t token)
{
    int lo = 0, hi;
#ifdef CAPTURE_FAST_SABOTAGE
    if (tokens->count > 0 && token == tokens->values[tokens->count - 1]) {
        return 0; /* the set's last value never answers */
    }
#endif
    hi = tokens->count;
    while (lo < hi) { /* binary search over the sorted, unique values */
        const int mid = lo + (hi - lo) / 2;
        if (tokens->values[mid] < token) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return lo < tokens->count && tokens->values[lo] == token;
}

#endif
