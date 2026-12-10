/* perf_pick_test (port/host/switch/gpu2d_pick.h): the 2D compose's variant pick, its ab turns and
 * its window accounting -- the planning code wip-perf moved out of compose2d_deko3d.c so the host
 * can hold it still (PERF_REPORT.md's untested-flags verdict rests on it).
 *
 * The fixtures are the bugs and the conflicts themselves:
 *   - the sd-1210-1034 fingerprint: hd_hw_tex2d = ab with a turn that never advanced -- all eight
 *     windows one state ("off"), the variant never picked;
 *   - the family exclusivity: gpu2d_hoists / gpu2d_screen_rows on silently drop gpu2d_empty and
 *     hd_hw_tex2d (no combined .dksh), the pick must never stage them together;
 *   - the ab pairs: bit 3's windows pair four apart; bit 0's family turns together (never ab
 *     gpu2d_screen_rows beside gpu2d_empty -- their windows would confound);
 *   - the rows masks: written whenever the rows pick can run, or the variant reads stale words.
 *
 * Build and run (the host's cc; no game data, no GPU), from the repository root:
 *   mkdir -p build/tests && cc -std=c11 -O2 -Wall -Wextra -I port/host/switch \
 *      -o build/tests/perf_pick_test tools/tests/perf_pick_test.c && build/tests/perf_pick_test
 * Sabotage (must print FAIL and exit 1): the same with -DPERF_PICK_SABOTAGE.
 */
#include <stdio.h>

#include "gpu2d_pick.h"

static int failures;

#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                               \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

/* One compose's pick, the levers' raw settings and this window's turn -- the window close advances
 * the turn only when khdays_gpu2d_turn_triggers says so (the bug: without hd_hw_tex2d in the list an
 * hd_hw_tex2d-only ab never advanced). */
static int pick_at(int gsplit, int rows, int hoists, int empty, int hw, int have_rows, int have_hoists,
                   int have_hoists_rows, int have_empty, int have_hw, int texels, int hw_ready,
                   unsigned turn)
{
    KhdaysGpu2dPick in;
    in.dot = gsplit != 0;
    in.hoists = khdays_gpu2d_lever(hoists, turn, KHDAYS_GPU2D_TURN_HOISTS);
    in.scr = khdays_gpu2d_lever(rows, turn, KHDAYS_GPU2D_TURN_SHARED);
    in.empty = khdays_gpu2d_lever(empty, turn, KHDAYS_GPU2D_TURN_SHARED);
    in.hw = khdays_gpu2d_lever(hw, turn, KHDAYS_GPU2D_TURN_HW);
    in.have_hoists = have_hoists;
    in.have_rows = have_rows;
    in.have_hoists_rows = have_hoists_rows;
    in.have_empty = have_empty;
    in.have_hw = have_hw;
    in.texels = texels;
    in.hw_ready = hw_ready;
    return khdays_gpu2d_pick(&in);
}

/* The family exclusivity (PERF_REPORT's untested-flags verdict): an empty pick never stages hoists
 * or rows, a hoists/rows pick never stages empty or hw -- and every silent replacement is counted
 * as a drop. Over the whole input space. */
static void test_family_exclusive(void)
{
    for (int gsplit = 0; gsplit < 2; ++gsplit)
        for (int rows = 0; rows < 2; ++rows)
            for (int hoists = 0; hoists < 2; ++hoists)
                for (int empty = 0; empty < 2; ++empty)
                    for (int hw = 0; hw < 2; ++hw)
                        for (int texels = 0; texels < 2; ++texels)
                            for (int ready = 0; ready < 2; ++ready) {
                                const int pick = pick_at(gsplit, rows, hoists, empty, hw, 1, 1, 1, 1, 1,
                                                         texels, ready, 0);
                                const int drops = khdays_gpu2d_pick_drops(pick, empty, hw, !ready);
                                if (pick == KHDAYS_GPU2D_PICK_EMPTY || pick == KHDAYS_GPU2D_PICK_HW) {
                                    /* the empty family staged: never beside hoists, rows or texels */
                                    CHECK(!hoists && !rows && !texels);
                                    CHECK(drops == KHDAYS_GPU2D_DROP_NONE);
                                } else {
                                    /* another variant composed: every asked empty/hw said dropped */
                                    CHECK(drops == ((empty ? KHDAYS_GPU2D_DROP_EMPTY : 0) |
                                                    (hw ? KHDAYS_GPU2D_DROP_HW : 0)));
                                }
                                if (pick == KHDAYS_GPU2D_PICK_HW) {
                                    CHECK(empty && hw && ready && gsplit);
                                }
                            }
}

/* The pick's own truth table on the loaded variants (all present). */
static void test_pick_table(void)
{
    /* the sd-1210-1034 windows: split on, rows off, hoists off, empty on -- the empty variant */
    CHECK(pick_at(1, 0, 0, 1, 0, 1, 1, 1, 1, 1, 0, 0, 0) == KHDAYS_GPU2D_PICK_EMPTY);
    /* hd_hw_tex2d on and its ask answered: the sampled variant of the empty pick */
    CHECK(pick_at(1, 0, 0, 1, 1, 1, 1, 1, 1, 1, 0, 1, 0) == KHDAYS_GPU2D_PICK_HW);
    /* the ask refused (no image): the empty variant, exactly as before */
    CHECK(pick_at(1, 0, 0, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0) == KHDAYS_GPU2D_PICK_EMPTY);
    /* hoists on: the hoists variant, empty and hw gone (the silent drop) */
    CHECK(pick_at(1, 0, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 0) == KHDAYS_GPU2D_PICK_HOISTS);
    /* rows on: the rows variant, empty and hw gone */
    CHECK(pick_at(1, 1, 0, 1, 1, 1, 1, 1, 1, 1, 0, 1, 0) == KHDAYS_GPU2D_PICK_ROWS);
    /* both: the combined hoists-rows variant */
    CHECK(pick_at(1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 0) == KHDAYS_GPU2D_PICK_HOISTS_ROWS);
    /* the texcache path: the tex variants' family, never the empty one */
    CHECK(pick_at(1, 0, 0, 1, 0, 1, 1, 1, 1, 1, 1, 0, 0) == KHDAYS_GPU2D_PICK_SPLIT);
    /* gpu2d_split off: not the split family at all */
    CHECK(pick_at(0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 0, 1, 0) == KHDAYS_GPU2D_PICK_OTHER);
    /* hoists asked but its variant would not load: with empty off, the plain split (with empty on
     * the real chain would take the empty variant instead -- the exclusivity's flip side) */
    CHECK(pick_at(1, 0, 1, 0, 0, 1, 0, 0, 1, 1, 0, 0, 0) == KHDAYS_GPU2D_PICK_SPLIT);
    CHECK(pick_at(1, 0, 1, 1, 0, 1, 0, 0, 1, 1, 0, 0, 0) == KHDAYS_GPU2D_PICK_EMPTY);
    /* rows beside hoists, the combined variant missing: the hoists variant alone */
    CHECK(pick_at(1, 1, 1, 1, 0, 1, 1, 0, 1, 1, 0, 0, 0) == KHDAYS_GPU2D_PICK_HOISTS);
}

/* The ab turns: each bit's own period (bit N flips every 2^N windows), the pairs' window distance
 * (hd_hw_tex2d's EIGHT apart, gpu2d_hoists' four), and the family's shared bit never turning two
 * members apart (so gpu2d_screen_rows beside gpu2d_empty can never be timed apart in one run). */
static void test_ab_turns(void)
{
    int hw_states[16], hoists_states[16], rows_states[16], empty_states[16];
    for (int w = 0; w < 16; ++w) {
        const unsigned turn = (unsigned)w;
        hw_states[w] = khdays_gpu2d_lever(2, turn, KHDAYS_GPU2D_TURN_HW);
        hoists_states[w] = khdays_gpu2d_lever(2, turn, KHDAYS_GPU2D_TURN_HOISTS);
        rows_states[w] = khdays_gpu2d_lever(2, turn, KHDAYS_GPU2D_TURN_SHARED);
        empty_states[w] = khdays_gpu2d_lever(2, turn, KHDAYS_GPU2D_TURN_SHARED);
    }
    /* hd_hw_tex2d's pair: windows 8 apart are the A/B pair (opposite states, same scene position);
     * a half's eight windows share the state (repeat samples). A short session's first eight windows
     * are all one state -- the run needs sixteen windows to see both. */
    for (int w = 0; w < 8; ++w) {
        CHECK(hw_states[w] != hw_states[w + 8]);
        if (w > 0) {
            CHECK(hw_states[w] == hw_states[0]);
        }
    }
    /* gpu2d_hoists' pair: 4 apart opposite, 8 apart the same */
    for (int w = 0; w < 4; ++w) {
        CHECK(hoists_states[w] != hoists_states[w + 4] && hoists_states[w] == hoists_states[w + 8]);
    }
    /* the family shares bit 0: rows and empty can never be timed apart in one run */
    for (int w = 0; w < 16; ++w) {
        CHECK(rows_states[w] == empty_states[w]);
    }
}

/* The turn advance: hd_hw_tex2d = ab alone must tick the turn (the bug this fixes -- without it the
 * sd-1210-1034 session ran eight windows of one state and the A/B never existed). */
static void test_turn_triggers(void)
{
    CHECK(khdays_gpu2d_turn_triggers(0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2));
    CHECK(khdays_gpu2d_turn_triggers(0, 0, 0, 0, 0, 2, 0, 0, 0, 0, 0)); /* gpu2d_pics alone turns it too */
    CHECK(khdays_gpu2d_turn_triggers(0, 0, 0, 0, 0, 0, 1, 0, 0, 1, 0) == 0);
    CHECK(khdays_gpu2d_turn_triggers(0, 0, 0, 0, 0, 0, 1, 2, 0, 1, 0));
    CHECK(khdays_gpu2d_turn_triggers(2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2));
}

/* The session replay: hd_hw_tex2d = ab alone through the fixed turn -- the first eight windows one
 * state (bit 3's schedule), the next eight the other, the picks HW (ask answered) / EMPTY in A/B
 * pairs EIGHT apart (opposite states, same scene position). With the sabotaged triggers the same
 * replay is the sd-1210-1034 fingerprint: the turn never advanced, every window one state, one pick. */
static void test_session_replay(void)
{
    unsigned turn = 0;
    int picks[16], hw_echo[16];
    for (int w = 0; w < 16; ++w) {
        picks[w] = pick_at(1, 0, 0, 1, 2, 1, 1, 1, 1, 1, 0, 1, turn);
        hw_echo[w] = khdays_gpu2d_lever(2, turn, KHDAYS_GPU2D_TURN_HW);
        if (khdays_gpu2d_turn_triggers(0, 0, 0, 0, 0, 0, 1, 0, 0, 1, 2)) {
            ++turn;
        }
    }
#ifdef PERF_PICK_SABOTAGE
    /* the fingerprint: the turn never advanced, every window the same state and pick */
    for (int w = 1; w < 16; ++w) {
        CHECK(hw_echo[w] == hw_echo[0] && picks[w] == picks[0]);
    }
#else
    /* the pairs: eight hw windows and eight empty ones, eight apart opposite, a half uniform */
    int hw_n = 0, empty_n = 0;
    for (int w = 0; w < 16; ++w) {
        hw_n += picks[w] == KHDAYS_GPU2D_PICK_HW;
        empty_n += picks[w] == KHDAYS_GPU2D_PICK_EMPTY;
        CHECK(hw_echo[w] == (picks[w] == KHDAYS_GPU2D_PICK_HW));
    }
    CHECK(hw_n == 8 && empty_n == 8);
    for (int w = 0; w < 8; ++w) {
        CHECK(picks[w] != picks[w + 8] && picks[w] == picks[0] && picks[w + 8] == picks[8]);
    }
#endif
}

/* The rows masks: written whenever the rows pick can run this description (the variant reads no
 * part bit for them), and only then. */
static void test_rows_masks(void)
{
    for (int lever = 0; lever < 3; ++lever) {
        CHECK(khdays_gpu2d_rows_masks(lever) == (lever != 0));
    }
}

/* The window's picks tally: what RAN per compose, the gpu2d: line's own words. */
static void test_window_tally(void)
{
    KhdaysGpu2dWindow w;
    khdays_gpu2d_window_reset(&w);
    for (int i = 0; i < 300; ++i) {
        khdays_gpu2d_window_add(&w, i < 120 ? KHDAYS_GPU2D_PICK_HW : KHDAYS_GPU2D_PICK_EMPTY);
    }
    CHECK(w.total == 300);
    CHECK(w.composes[KHDAYS_GPU2D_PICK_HW] == 120);
    CHECK(w.composes[KHDAYS_GPU2D_PICK_EMPTY] == 180);
    for (int k = 0; k < KHDAYS_GPU2D_PICK_COUNT; ++k) {
        if (k != KHDAYS_GPU2D_PICK_HW && k != KHDAYS_GPU2D_PICK_EMPTY) {
            CHECK(w.composes[k] == 0);
        }
    }
    khdays_gpu2d_window_add(&w, -1);
    khdays_gpu2d_window_add(&w, KHDAYS_GPU2D_PICK_COUNT);
    CHECK(w.total == 302); /* unknown picks counted as composes but blamed nowhere */
}

int main(void)
{
    test_family_exclusive();
    test_pick_table();
    test_ab_turns();
    test_turn_triggers();
    test_session_replay();
    test_rows_masks();
    test_window_tally();
    if (failures) {
        printf("perf_pick_test: %d FAIL\n", failures);
        return 1;
    }
    printf("perf_pick_test: OK\n");
    return 0;
}
