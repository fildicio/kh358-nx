/* lever_test -- the ab levers' one turn helper (port/host/switch/lever.h): the off|on|ab truth
 * table, the turn cadence, and the log-truth rules. This is the host reproduction of the
 * hd_hw_tex2d failure (LEVER_REPORT.md): the 10 Dec card ran `hd_hw_tex2d = ab` and every one of
 * eight gpu2d windows logged `hd_hw_tex2d off` -- the A/B never turned on. The replay below runs
 * the card's exact settings through the window word (the very shapes compose2d_deko3d.c's *_on()
 * bodies and advance gate have) and asserts the variant's halves appear every 300 composes.
 *
 * Division of labour with tools/tests/accept_lever_test.py: this test owns the semantics (what ab
 * must do -- alternate, at the documented rates, and log what ran), that one owns the SOURCE (it
 * parses compose2d_deko3d.c's real lever_turn reads and the ++lever_turn gate and cross-checks
 * every flag is in both -- the class of bug this test's replay models cannot hide there).
 *
 * Build and run (the host's cc; no game data, no GPU), from the repository root:
 *   mkdir -p build/tests && cc -std=c11 -O2 -Wall -Wextra -I port/host/switch \
 *      -o build/tests/lever_test tools/tests/lever_test.c && build/tests/lever_test
 * Sabotage (must print FAIL and exit 1): the same with -DLEVER_SABOTAGE. The sabotage rebuilds
 * the policy half of the historical bugs (ab that ignores its turn, a turn that never flips, a log
 * note that blames the lever for a turn that never moved); the gate half (a flag missing from the
 * ++lever_turn condition, a wrong bit) is accept_lever_test.py --sabotage's to catch on the real
 * source. Both must FAIL.
 */
#include <stdio.h>
#include <string.h>

#include "lever.h"

static int failures;

#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                               \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

/* The truth table: 0 off, 1 on, 2 ab (the turn's own), 3..9 a flag's own extra mode passed
 * through as itself (hd_2d_gl's bisect ladder -- always on, it is not an ab). */
static void test_active(void)
{
    for (int turn = 0; turn < 2; ++turn) {
        CHECK(khdays_lever_active(0, turn) == 0);
        CHECK(khdays_lever_active(1, turn) == 1);
        CHECK(khdays_lever_active(2, turn) == turn);
        for (int mode = 3; mode <= 9; ++mode) {
            CHECK(khdays_lever_active(mode, turn) == mode);
        }
    }
}

/* The turn flips every period, and only then. */
static void test_next_turn(void)
{
    int turn = 0, flips = 0;
    uint32_t frames = 0;
    for (uint32_t f = 0; f < 1200u; ++f) {
        ++frames;
        {
            const int before = turn;
            turn = khdays_lever_next_turn(turn, frames, KHDAYS_LEVER_TURN);
            if (turn != before) {
                ++flips;
            }
        }
        if (frames == KHDAYS_LEVER_TURN) {
            frames = 0;
        }
    }
    CHECK(flips == 4); /* 1200 frames / 300: four flips, on and off in turn */
    CHECK(turn == 0);  /* an even number of flips brings the start's way back */
}

/* The window word's model -- the very shapes compose2d_deko3d.c's *_on() bodies and advance gate
 * have (their literal lever_turn bit reads and the gate's settings terms). The SOURCE is kept
 * honest by tools/tests/accept_lever_test.py (it parses those reads and that gate); this model
 * owns what they must mean. Bit 0 flips every 300-compose window ("on and off in turn every 300
 * frames" as every bit-0 flag's settings.ini line promises), bit 1 is hd_2d_texcache's ("turns
 * 2-3 of every 4"), bit 2 gpu2d_hoists' ("four on, four off"). */
enum { M_FAST, M_TEXCACHE, M_SPLIT, M_GL, M_QUADS, M_PICS, M_DOTS, M_ROWS, M_HOISTS, M_EMPTY, M_HWTEX, M_COUNT };
static const int model_bit[M_COUNT] = {0, 1, 0, 0, 0, 0, 0, 0, 2, 0, 0};

static int model_on(const int setting[M_COUNT], unsigned turn, int which)
{
    return khdays_lever_active(setting[which], (int)((turn >> model_bit[which]) & 1u));
}

/* The gate: the word advances when ANY flag that reads it is ab -- every flag, one list, built
 * here the way the source's is: a flag missing from the list froze the word under it (the 10 Dec
 * hd_hw_tex2d failure). accept_lever_test.py enforces this property on the real gate. */
static int model_any_ab(const int setting[M_COUNT])
{
    for (int i = 0; i < M_COUNT; ++i) {
        if (setting[i] == 2) {
            return 1;
        }
    }
    return 0;
}

static void zero(int setting[M_COUNT])
{
    memset(setting, 0, sizeof(int) * (size_t)M_COUNT);
}

/* Every flag alone in ab mode moves the word's gate, and reads the rate ITS settings.ini line
 * promises -- asserted from the docs here (bit 0 every window, hd_2d_texcache 2-3 of every 4,
 * gpu2d_hoists four on and four off), never derived from model_bit (a wrong bit must not rewrite
 * its own expectations). off is off and on is on at every window. */
static void test_every_flag_turns(void)
{
    int setting[M_COUNT];
    static const int odd[8] = {0, 1, 0, 1, 0, 1, 0, 1};      /* every 300-compose window */
    static const int quarters[8] = {0, 0, 1, 1, 0, 0, 1, 1}; /* hd_2d_texcache's doc */
    static const int fours[8] = {0, 0, 0, 0, 1, 1, 1, 1};    /* gpu2d_hoists' doc */
    for (int which = 0; which < M_COUNT; ++which) {
        const int *want = which == M_TEXCACHE ? quarters : which == M_HOISTS ? fours : odd;
        zero(setting);
        setting[which] = 2;
        CHECK(model_any_ab(setting));
        for (unsigned turn = 0; turn < 8u; ++turn) {
            CHECK(model_on(setting, turn, which) == want[turn]);
        }
        setting[which] = 0;
        CHECK(!model_any_ab(setting));
        for (unsigned turn = 0; turn < 8u; ++turn) {
            CHECK(model_on(setting, turn, which) == 0);
        }
        setting[which] = 1;
        for (unsigned turn = 0; turn < 8u; ++turn) {
            CHECK(model_on(setting, turn, which) == 1);
        }
    }
}

/* The 10 Dec failure's replay (logs/sd-1210-1034.log): the card's exact compose2d settings --
 * gpu2d_split = on, gpu2d_empty = on, every other window flag off/on, hd_hw_tex2d = ab -- run
 * over the session's eight windows. The word must advance (the gate saw the ab), and the variant's
 * halves must alternate every 300 composes so the gpu2d: lines pair off/on. The pre-fix code
 * froze the word (the gate had no hd_hw_tex2d) AND read bit 3 (an eight-window period): either
 * one alone left the whole session "off". The gate half of that is accept_lever_test.py's to
 * catch on the source; this replay owns the semantics the fix must deliver. */
static void test_sd1210_hwtex2d_replay(void)
{
    int setting[M_COUNT];
    zero(setting);
    setting[M_DOTS] = 1;  /* gpu2d_split = on */
    setting[M_EMPTY] = 1; /* gpu2d_empty = on */
    setting[M_HWTEX] = 2; /* hd_hw_tex2d = ab -- the measurement */
    CHECK(model_any_ab(setting)); /* the gate must see it: the word advances every window */

    unsigned turn = 0;
    int last = -1, flips = 0, on_windows = 0;
    for (int window = 0; window < 8; ++window) { /* the session's eight gpu2d windows */
        const int on = model_on(setting, turn, M_HWTEX);
        if (last >= 0 && on != last) {
            ++flips;
        }
        last = on;
        on_windows += on;
        turn += model_any_ab(setting) ? 1u : 0u; /* the boundary: the word moves after the log */
    }
    CHECK(flips == 7);      /* every boundary flipped: off/on pairs all session */
    CHECK(on_windows == 4); /* half of the eight windows on, half off */
}

/* The 9 Dec gpu2d_quads lesson (logs/sd-1209-2245.log): the `hd_2d_quads:` line counted every
 * frame that BUILT the quad stream, so "quads ... a frame" printed in windows whose summary said
 * `gpu2d_quads off`. Only raster-drawn frames count as drawn. */
static void test_quads_counted(void)
{
    CHECK(khdays_lever_quads_counted(1, 1));
    CHECK(!khdays_lever_quads_counted(1, 0)); /* the lie: built but never drawn */
    CHECK(!khdays_lever_quads_counted(0, 1));
    CHECK(!khdays_lever_quads_counted(0, 0));
}

/* Log truth: the state a window's tally says a form ran at, and the note that never blames the
 * wrong thing -- "the lever off or ab's off turn" only when it really was off/ab-off. */
static void test_ran_note(void)
{
    CHECK(khdays_lever_ran(1u));
    CHECK(khdays_lever_ran(300u));
    CHECK(!khdays_lever_ran(0u));
    CHECK(strcmp(khdays_lever_ran_note(1, 250u), "") == 0);
    CHECK(strcmp(khdays_lever_ran_note(0, 250u), "") == 0);
    CHECK(strcmp(khdays_lever_ran_note(0, 0u), "; the lever off or ab's off turn all window") == 0);
    /* the 10 Dec log's own lie: the lever was ab-on all window and the note said "the lever off" */
    CHECK(strcmp(khdays_lever_ran_note(1, 0u), "; the lever was on but no compose ran its form") == 0);
}

int main(void)
{
    test_active();
    test_next_turn();
    test_every_flag_turns();
    test_sd1210_hwtex2d_replay();
    test_quads_counted();
    test_ran_note();
    if (failures != 0) {
        fprintf(stderr, "lever_test: %d FAIL\n", failures);
        return 1;
    }
    printf("lever_test: PASS (truth table, turn words, the sd-1210 hd_hw_tex2d replay, log truth)\n");
    return 0;
}
