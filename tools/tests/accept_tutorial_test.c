/* accept_tutorial_test.c -- the tutorial's acceptance yardstick (bug 2): the tutorial's text runs,
 * menu rows and popups on the visible screen, checked against accept_surface.h's four invariants.
 * The stream this test checks by default is TODAY'S layout reconstructed from the hardware
 * screenshot (evidence only, referenced by path -- never committed):
 *   /Volumes/SWITCH SD/emuMMC/RAW1/Nintendo/Album/2026/12/09/2026120922460200-160D6807280F14EAC9A0987E71216903.jpg
 * (the garbled tutorial menu), with the play-session symptoms from the shots beside it
 * (2026120922461200 and 2026120922444000: popups missing during play, stuck once opened),
 * measured in the shot's own 1280 x 720 pixels:
 *   - "Select from the menu." (x 788..1095, y 20..45) drawn over "Page 1/1" (x 925..1035,
 *     y 30..55): two text runs covering common pixels (the garbled pair at the top right);
 *   - the menu rows ("The Backpack" x 262..437, y 505..532; "Standard Attacks" x 262..512,
 *     y 618..645) with the popup lines over them ("Are you ready to go?" x 185..475,
 *     y 488..518; "Review the tutorials on how to play." x 480..925, y 582..610; "Approach
 *     someone and press triangle to talk to them." x 222..865, y 638..668): runs over runs;
 *   - tutorial pieces authored in the DS lower screen's space (the 256 x 192 the DS showed on
 *     its lower screen) appearing where NO mapping put them: the DS lower-screen theory. A
 *     piece that is already in visible pixels but still marked lower-space explodes when the
 *     mapping is applied -- the shape of a piece the one-screen integration placed twice or
 *     never;
 *   - popups still in the stream after the tutorial closed (the stuck class): (d).
 *
 * What must hold:
 *   (a) every rect inside the visible screen, and every popup piece inside the tutorial panel
 *       box (160, 0, 960, 720 -- the letterboxed 4:3 area the lower screen maps onto);
 *   (b) strips (the popup panel's bands) span only the panel's horizontal span;
 *   (c) text runs never overlap (the garbled pair is the canonical violation);
 *   (d) a closed tutorial leaves no element of its own in the stream.
 *   plus the mapping contract: a lower-space piece (lower = 1) is mapped by accept_map_lower
 *   and must land inside the tutorial panel -- the test asserts elements are MAPPED to the
 *   visible surface, not drawn at lower-screen coordinates.
 *
 * Run (the host's cc; no game data, no GPU), from the repository root:
 *   mkdir -p build/tests && cc -std=c11 -O2 -Wall -Wextra -o build/tests/accept_tutorial_test \
 *      tools/tests/accept_tutorial_test.c && build/tests/accept_tutorial_test
 * Default: checks accept_tutorial_stream() -- today's reconstructed layout -- and must FAIL
 * with one line per violation (the detection proof; recorded in TESTS_REPORT.md).
 *   build/tests/accept_tutorial_test --design    # the acceptance shape: must PASS (exit 0)
 *   build/tests/accept_tutorial_test --selftest  # the yardstick's own soundness: must PASS
 * Sabotage (must make --selftest FAIL, exit 1): the same with -DACCEPT_SABOTAGE.
 *
 * ACCEPTANCE (wip-lower): replace accept_tutorial_stream()'s body with the FIXED element stream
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

#define SCENE_TUTORIAL 1
#define SCENE_AFTER_CLOSE 2

static const AcceptPanel panel = {{160, 0, 960, 720}};

/* Today's layout, measured from the 22460200 screenshot (see the header). Scene 1: the open
 * tutorial. Scene 2: the popups that stayed after the tutorial closed (the stuck class). */
static const AcceptElement stream_today[] = {
    /* the garbled pair at the top right (c) */
    {"tutorial.hint_select", SCENE_TUTORIAL, 0, 0, 0, ACCEPT_RUN, {788, 20, 307, 25}},
    {"tutorial.page", SCENE_TUTORIAL, 0, 0, 0, ACCEPT_RUN, {925, 30, 110, 25}},
    /* the menu rows and the popup lines over them (c) */
    {"tutorial.row_backpack", SCENE_TUTORIAL, 0, 0, 0, ACCEPT_RUN, {262, 505, 175, 27}},
    {"tutorial.popup_ready", SCENE_TUTORIAL, 0, 0, 0, ACCEPT_RUN, {185, 488, 290, 30}},
    {"tutorial.row_attacks", SCENE_TUTORIAL, 0, 0, 0, ACCEPT_RUN, {262, 618, 250, 27}},
    {"tutorial.popup_talk", SCENE_TUTORIAL, 0, 0, 0, ACCEPT_RUN, {222, 638, 643, 30}},
    /* a tutorial piece in visible pixels but still lower-space: the mapping explodes it (a) --
     * the DS lower-screen theory: placed in lower-screen space, never mapped to the visible
     * surface (or mapped twice) */
    {"tutorial.popup_ok", SCENE_TUTORIAL, 0, 1, 0, ACCEPT_PIECE, {262, 562, 50, 28}},
    /* the popups the closed tutorial left behind (d) */
    {"tutorial.popup_stuck_panel", SCENE_AFTER_CLOSE, 0, 0, 1, ACCEPT_STRIP, {165, 452, 950, 235}},
    {"tutorial.popup_stuck_text", SCENE_AFTER_CLOSE, 0, 0, 0, ACCEPT_RUN, {185, 488, 290, 30}},
};

/* The acceptance shape: the same tutorial designed on the visible screen. The lower-space piece
 * is given true lower-screen coordinates (256 x 192) and maps inside the tutorial panel. */
static const AcceptElement stream_design[] = {
    {"tutorial.hint_select", SCENE_TUTORIAL, 0, 0, 0, ACCEPT_RUN, {788, 20, 307, 25}},
    {"tutorial.page", SCENE_TUTORIAL, 0, 0, 0, ACCEPT_RUN, {1100, 20, 110, 25}},
    {"tutorial.row_backpack", SCENE_TUTORIAL, 0, 0, 0, ACCEPT_RUN, {262, 505, 175, 27}},
    {"tutorial.popup_ready", SCENE_TUTORIAL, 0, 0, 0, ACCEPT_RUN, {185, 552, 290, 30}},
    {"tutorial.row_attacks", SCENE_TUTORIAL, 0, 0, 0, ACCEPT_RUN, {262, 618, 250, 27}},
    {"tutorial.popup_talk", SCENE_TUTORIAL, 0, 0, 0, ACCEPT_RUN, {222, 665, 643, 30}},
    {"tutorial.popup_ok", SCENE_TUTORIAL, 0, 1, 0, ACCEPT_PIECE, {70, 148, 44, 26}},
};

/* THE HOOK: the element stream of the code under test. Today: the evidence reconstruction above.
 * After wip-lower's fix this body must return the fixed path's own stream (same ids, visible-
 * screen pixels or true lower-screen ones with lower set) -- then the default run passes. */
static const AcceptElement *accept_tutorial_stream(int *count)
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
    AcceptScenes none = {0u};
    int v = accept_check(stream_design, (int)(sizeof(stream_design) / sizeof(stream_design[0])), &panel, &none);
    CHECK(v == 0);
    CHECK(accept_surface(stream_design, (int)(sizeof(stream_design) / sizeof(stream_design[0])), &panel) == 0);
    /* closing the tutorial must remove its elements: the design's stream after close is empty */
    AcceptScenes closed = {1u << SCENE_TUTORIAL | 1u << SCENE_AFTER_CLOSE};
    v = accept_check(stream_design, (int)(sizeof(stream_design) / sizeof(stream_design[0])), &panel, &closed);
    CHECK(v == (int)(sizeof(stream_design) / sizeof(stream_design[0])));
    /* the today stream must be caught (the detector detects) */
    v = accept_check(stream_today, (int)(sizeof(stream_today) / sizeof(stream_today[0])), &panel, &none);
    CHECK(v > 0);
    printf("selftest: %s\n",
           failures == 0 ? "PASS (the yardstick detects today's layout and passes the design)" : "FAIL");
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
    const AcceptElement *els = accept_tutorial_stream(&count);
    /* the tutorial is closed in this frame: its popups must be gone (the stuck class) */
    AcceptScenes closed = {1u << SCENE_AFTER_CLOSE};
    const int violations = run_stream("tutorial (the code under test)", els, count, &closed);
    if (violations == 0) {
        printf("PASS: the tutorial's element stream satisfies (a) bounds, (b) strips, (c) runs, (d) stale\n");
        return 0;
    }
    printf("FAIL: the tutorial's element stream violates %d invariants (the 9 Dec defect classes)\n", violations);
    return 1;
}
