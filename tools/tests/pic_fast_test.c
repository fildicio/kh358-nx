/* pic_fast (port/host/switch/pic_fast.h): the flag's way as settings.ini says (off, on, ab in turns of 300
 * pictures), the turn cadence (frame bit 0: flips at KHDAYS_PIC_TURN, never elsewhere), and the piece
 * guard -- the slim rest shader never draws a picture whose pieces can reach a tile (the 9 Dec bug class:
 * a dropped piece shows the atlas's stale region where the piece belongs).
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
    /* the piece guard: a picture whose pieces can reach a tile is never the slim shader's, whatever the
     * flag says; a piece-free picture follows the flag */
    for (int active = 0; active < 2; ++active) {
        CHECK(khdays_pic_fast_slim(active, 0) == active);
        CHECK(khdays_pic_fast_slim(active, 1) == 0);
        CHECK(khdays_pic_fast_slim(active, 7) == 0);
    }
}

static void test_rest_full(void)
{
    /* the routing fact (split_tiles' sub-buckets): a tile a piece can reach is the generated shader's, never
     * the slim's; and the two rules agree -- what routing sends the slim is what the guard lets it draw */
    CHECK(khdays_pic_rest_full(0) == 0);
    CHECK(khdays_pic_rest_full(1) == 1);
    CHECK(khdays_pic_rest_full(7) == 1);
    for (uint32_t placed = 0; placed < 3u; ++placed) {
        CHECK(khdays_pic_fast_slim(1, khdays_pic_rest_full(placed)) == (placed == 0u));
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
    test_next_turn();
    if (failures != 0) {
        fprintf(stderr, "FAIL: %d checks\n", failures);
        return 1;
    }
    printf("PASS: pic_fast's way, the piece guard and the turn cadence\n");
    return 0;
}
