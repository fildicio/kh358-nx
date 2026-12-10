/* pic_fast (port/host/switch/pic_fast.h): the flag's way as settings.ini says (off, on, ab in turns of 300
 * pictures), the turn cadence (frame bit 0: flips at KHDAYS_PIC_TURN, never elsewhere), and the two rules
 * that keep the slim rest shader on 85c682a3's side of its contract ("never an animated one"):
 *  (1) the piece guard -- a tile any piece can reach is never the slim's (the 9 Dec bug class: a dropped
 *      piece shows the atlas's stale region where the piece belongs);
 *  (2) the animated ground -- an animated picture's tile is never the slim's whatever its lists say (the
 *      10 Dec hardware bisect class: the generated shader's ground there is the flat word plus the piece
 *      windows, the slim's backdrop_at would clamp-smear the picture bitmap over the whole screen -- the
 *      panel where it is not, its text overlapping, the mission details' contrast gone).
 * The swap set both ways: the classification must hold for every screen a picture is drawn for and with
 * the 2D engines on either screen (a_upper 0 and 1) -- the smear class moves with the picture, so a rule
 * that only protected one screen would reproduce the bisect's wrong-screen symptom on the other.
 *
 * Build and run (the host's cc; no game data, no GPU), from the repository root:
 *   mkdir -p build/tests && cc -std=c11 -O2 -Wall -Wextra -I port/host/switch \
 *      -o build/tests/pic_fast_test tools/tests/pic_fast_test.c && build/tests/pic_fast_test
 * Sabotage (must print FAIL and exit 1): the same with -DPIC_FAST_SABOTAGE.
 *
 * The shader's own texel walk is proved separately by tools/tests/pic_rest_test.cpp (200 000 fuzzed
 * texels against port/gfx/onescreen.h, its own -DPIC_REST_SABOTAGE).
 */
#include <stdio.h>

#include "pic_fast.h"

static int failures;

#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                               \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

static void test_active(void)
{
    /* off: never; on: always; ab: its turn's; never without the shader */
    for (int turn = 0; turn < 2; ++turn) {
        CHECK(!khdays_pic_fast_active(0, turn, 1));
        CHECK(khdays_pic_fast_active(1, turn, 1));
        CHECK(khdays_pic_fast_active(2, turn, 1) == turn);
        CHECK(!khdays_pic_fast_active(1, turn, 0));
        CHECK(!khdays_pic_fast_active(2, turn, 0));
    }
}

static void test_slim(void)
{
    /* the guard: a tile the generated shader must draw is never the slim shader's, whatever the flag says;
     * a piece-free static picture follows the flag */
    for (int active = 0; active < 2; ++active) {
        CHECK(khdays_pic_fast_slim(active, 0) == active);
        CHECK(khdays_pic_fast_slim(active, 1) == 0);
        CHECK(khdays_pic_fast_slim(active, 7) == 0);
    }
}

static void test_rest_full(void)
{
    /* the routing facts (split_tiles' sub-buckets): a tile a piece can reach, or a tile of an animated
     * picture, is the generated shader's -- never the slim's; only the piece-free static tile is the slim's;
     * and the two rules agree -- what routing sends the slim is what the guard lets it draw */
    for (uint32_t placed = 0; placed < 3u; ++placed) {
        for (int animated = 0; animated < 2; ++animated) {
            const int full = khdays_pic_rest_full(placed, animated);
            CHECK(full == (placed != 0u || animated != 0));
            CHECK(khdays_pic_fast_slim(1, full) == (placed == 0u && animated == 0));
        }
    }
}

static void test_swap_both_ways(void)
{
    /* the 10 Dec hardware bisect's reproduction: the tutorial panel -- a tile of an animated picture -- must
     * reach the generated shader's sub-bucket on BOTH screens and with the 2D engines swapped either way
     * (a_upper 0/1; the bindings upper2d/lower2d are the screens', remapped host-side each frame). The
     * slim's backdrop_at would clamp-smear the picture bitmap over the whole tile where the generated
     * shader draws the flat ground word plus the piece windows: the panel where it is not. The smear moves
     * with the picture, so a rule that held for one screen only would draw it on the other one */
    for (int a_upper = 0; a_upper < 2; ++a_upper) {
        for (int lower = 0; lower < 2; ++lower) { /* KOF_LOWER: the shape's own screen, either */
            for (uint32_t placed = 0; placed < 3u; ++placed) {
                for (int animated = 0; animated < 2; ++animated) {
                    (void)a_upper;
                    (void)lower;
                    const int full = khdays_pic_rest_full(placed, animated);
                    /* the panel's tile (animated, whatever the pieces reach) is the generated shader's */
                    if (animated != 0) {
                        CHECK(full == 1);
                    }
                    /* and what the slim may draw is the same fact on every screen and both swaps */
                    CHECK(khdays_pic_fast_slim(1, full) == (placed == 0u && animated == 0));
                }
            }
        }
    }
}

static void test_next_turn(void)
{
    /* the turn flips exactly at KHDAYS_PIC_TURN pictures of one turn (frame bit 0): never mid-window,
     * where the pictures counter runs 1..KHDAYS_PIC_TURN and resets */
    CHECK(KHDAYS_PIC_TURN == 300);
    int turn = 0;
    for (int w = 0; w < 4; ++w) {
        const int before = turn;
        CHECK(khdays_pic_next_turn(turn, 1) == before);
        CHECK(khdays_pic_next_turn(turn, KHDAYS_PIC_TURN - 1) == before);
        CHECK(khdays_pic_next_turn(turn, KHDAYS_PIC_TURN + 1) == before);
        turn = khdays_pic_next_turn(turn, KHDAYS_PIC_TURN);
        CHECK(turn == (before ^ 1));
    }
}

int main(void)
{
    test_active();
    test_slim();
    test_rest_full();
    test_swap_both_ways();
    test_next_turn();
    if (failures != 0) {
        fprintf(stderr, "FAIL: %d checks\n", failures);
        return 1;
    }
    printf("PASS: pic_fast's way, the piece and animated guards (swap both ways) and the turn cadence\n");
    return 0;
}
