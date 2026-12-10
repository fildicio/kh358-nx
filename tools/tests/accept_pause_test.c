/* accept_pause_test.c -- the pause panel's acceptance yardstick (bug 1): the pause menu's element
 * stream on the visible screen, checked against accept_surface.h's four invariants. The stream
 * this test checks by default is TODAY'S layout reconstructed from the hardware screenshots
 * (evidence only, referenced by path -- never committed):
 *   /Volumes/SWITCH SD/emuMMC/RAW1/Nintendo/Album/2026/12/10/2026121010345700-160D6807280F14EAC9A0987E71216903.jpg
 *   /Volumes/SWITCH SD/emuMMC/RAW1/Nintendo/Album/2026/12/09/2026120922450000-160D6807280F14EAC9A0987E71216903.jpg
 * measured in the shots' own 1280 x 720 pixels:
 *   - a gray bar at the top-left (x 0..720, y 55..90): a panel strip at the screen's corner,
 *     outside the centred panel and half the screen wide (the 10 Dec shot; the 9 Dec one has it
 *     at y 55..90 too);
 *   - full-width horizontal white/grey lines through the panel (y ~233, ~290, ~345, ~505 in the
 *     10 Dec shot; ~225, ~290, ~345, ~505 on the 9 Dec): 1280-wide strips where the design's
 *     panel is 430 wide;
 *   - "PAUSE" with its E displaced up and right of the run (the run at y 245..285, the E at
 *     y ~205..243 in the 10 Dec shot) -- one glyph off its run's row;
 *   - the capsules, glove and firefly are CORRECT in both shots: two panel pieces in the stream
 *     that satisfy every invariant, so the checker is not a blanket fail.
 *
 * What must hold (the invariants' pause instantiation):
 *   (a) every rect inside the visible screen, and every panel piece and strip inside the panel
 *       box (425, 215, 430, 300 -- the centred panel both shots agree on);
 *   (b) every strip spans only the panel's horizontal span (425..855), never the screen;
 *   (c) the title's glyphs lie on one row without overlap;
 *   (d) a closed scene's stream is empty (the pause closes: nothing of it may remain).
 *
 * Run (the host's cc; no game data, no GPU), from the repository root:
 *   mkdir -p build/tests && cc -std=c11 -O2 -Wall -Wextra -o build/tests/accept_pause_test \
 *      tools/tests/accept_pause_test.c && build/tests/accept_pause_test
 * Default: checks accept_pause_stream() -- today's reconstructed layout -- and must FAIL with
 * one line per violation (the detection proof; recorded in TESTS_REPORT.md).
 *   build/tests/accept_pause_test --design    # the acceptance shape: must PASS (exit 0)
 *   build/tests/accept_pause_test --selftest  # the yardstick's own soundness: must PASS today
 * Sabotage (must make --selftest FAIL, exit 1): the same with -DACCEPT_SABOTAGE (the shared
 * mapping's origin shifted, so the design's mapped pieces leave the panel).
 *
 * ACCEPTANCE (wip-lower): replace accept_pause_stream()'s body with the FIXED element stream
 * (produced by the fixed path, same ids and units) and the default run must print the PASS line
 * and exit 0 -- that output, not the user's eyes, is the fix's acceptance.
 */
#include "accept_surface.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                               \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

static const AcceptPanel panel = {{425, 215, 430, 300}};

/* Today's layout, measured from the two screenshots (see the header). Scene 1 = the pause. */
static const AcceptElement stream_today[] = {
    {"pause.gray_bar", 1, 0, 0, 0, ACCEPT_STRIP, {0, 55, 720, 35}},
    {"pause.line_title_top", 1, 0, 0, 0, ACCEPT_STRIP, {0, 233, 1280, 2}},
    {"pause.line_title_bottom", 1, 0, 0, 0, ACCEPT_STRIP, {0, 290, 1280, 2}},
    {"pause.line_rows_top", 1, 0, 0, 0, ACCEPT_STRIP, {0, 345, 1280, 2}},
    {"pause.line_rows_bottom", 1, 0, 0, 0, ACCEPT_STRIP, {0, 505, 1280, 2}},
    {"pause.title_run", 1, 1, 0, 0, ACCEPT_GLYPH, {530, 245, 180, 40}},
    {"pause.title_E", 1, 1, 0, 0, ACCEPT_GLYPH, {715, 205, 32, 38}},
    /* the pause's lower-screen piece (the DS lower-screen theory both bugs share): in visible
     * pixels but still lower-space, so the mapping explodes it */
    {"pause.lower_hint", 1, 0, 1, 0, ACCEPT_PIECE, {1075, 300, 150, 75}},
    {"pause.capsule_continue", 1, 0, 0, 0, ACCEPT_PIECE, {505, 378, 270, 42}},
    {"pause.capsule_withdraw", 1, 0, 0, 0, ACCEPT_PIECE, {505, 450, 270, 40}},
};

/* The acceptance shape: the same panel designed inside its box. This is what the fixed path's
 * stream must look like (ids and units unchanged). */
static const AcceptElement stream_design[] = {
    {"pause.gray_bar", 1, 0, 0, 0, ACCEPT_STRIP, {430, 250, 420, 30}},
    {"pause.line_title_top", 1, 0, 0, 0, ACCEPT_STRIP, {430, 233, 420, 2}},
    {"pause.line_title_bottom", 1, 0, 0, 0, ACCEPT_STRIP, {430, 290, 420, 2}},
    {"pause.line_rows_top", 1, 0, 0, 0, ACCEPT_STRIP, {430, 345, 420, 2}},
    {"pause.line_rows_bottom", 1, 0, 0, 0, ACCEPT_STRIP, {430, 505, 420, 2}},
    {"pause.title_run", 1, 1, 0, 0, ACCEPT_GLYPH, {530, 245, 180, 40}},
    {"pause.title_E", 1, 1, 0, 0, ACCEPT_GLYPH, {710, 245, 32, 40}},
    /* true lower-screen coordinates (256 x 192): the mapping lands it inside the panel */
    {"pause.lower_hint", 1, 0, 1, 0, ACCEPT_PIECE, {100, 80, 40, 20}},
    {"pause.capsule_continue", 1, 0, 0, 0, ACCEPT_PIECE, {505, 378, 270, 42}},
    {"pause.capsule_withdraw", 1, 0, 0, 0, ACCEPT_PIECE, {505, 450, 270, 40}},
};

/* THE HOOK: the element stream of the code under test. Today: the evidence reconstruction above.
 * After wip-lower's fix this body must return the fixed path's own stream (same ids, visible-
 * screen pixels) -- then the default run passes and the fix is accepted without hardware. */
static const AcceptElement *accept_pause_stream(int *count)
{
    *count = (int)(sizeof(stream_today) / sizeof(stream_today[0]));
    return stream_today;
}

static int run_stream(const char *label, const AcceptElement *els, int n, const AcceptScenes *scenes)
{
    const int violations = accept_check(els, n, &panel, scenes);
    const int surface_violations = accept_surface(els, n, &panel);
    printf("%s: %d invariant violations, %d surface violations\n", label, violations, surface_violations);
    return violations + surface_violations;
}

static void selftest(void)
{
    /* the yardstick is sound: the design passes clean, and a corrupted copy is caught */
    AcceptScenes none = {0u};
    int v = accept_check(stream_design, (int)(sizeof(stream_design) / sizeof(stream_design[0])), &panel, &none);
    CHECK(v == 0);
    CHECK(accept_surface(stream_design, (int)(sizeof(stream_design) / sizeof(stream_design[0])), &panel) == 0);
    /* a closed scene keeps nothing: a stale element is caught */
    AcceptScenes closed = {1u << 1};
    v = accept_check(stream_design, (int)(sizeof(stream_design) / sizeof(stream_design[0])), &panel, &closed);
    CHECK(v == (int)(sizeof(stream_design) / sizeof(stream_design[0])));
    /* the today stream must be caught (the detector detects) */
    v = accept_check(stream_today, (int)(sizeof(stream_today) / sizeof(stream_today[0])), &panel, &none);
    CHECK(v > 0);
    printf("selftest: %s\n", failures == 0 ? "PASS (the yardstick detects today's layout and passes the design)" : "FAIL");
}

int main(int argc, char **argv)
{
    const int design = argc > 1 && strcmp(argv[1], "--design") == 0;
    const int self = argc > 1 && strcmp(argv[1], "--selftest") == 0;
    if (self) {
        selftest();
        return failures == 0 ? 0 : 1;
    }
    if (design) {
        AcceptScenes none = {0u};
        run_stream("design", stream_design, (int)(sizeof(stream_design) / sizeof(stream_design[0])), &none);
        return 0;
    }
    int count = 0;
    const AcceptElement *els = accept_pause_stream(&count);
    AcceptScenes none = {0u};
    const int violations = run_stream("pause panel (the code under test)", els, count, &none);
    if (violations == 0) {
        printf("PASS: the pause panel's element stream satisfies (a) bounds, (b) strips, (c) runs, (d) stale\n");
        return 0;
    }
    printf("FAIL: the pause panel's element stream violates %d invariants (the 10 Dec defect classes)\n", violations);
    return 1;
}
