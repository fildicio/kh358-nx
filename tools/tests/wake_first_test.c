/* wake_first (port/host/switch/wake_first.h): a fresh package answered before the loop's
 * housekeeping, as settings.ini says (off, on, ab in turns of 300 composed frames) -- the policy
 * window_switch.c runs exactly.
 *
 * Build and run (the host's cc; no game data, no GPU), from the repository root:
 *   mkdir -p build/tests && cc -std=c11 -O2 -Wall -Wextra -I port/host/switch \
 *      -o build/tests/wake_first_test tools/tests/wake_first_test.c && build/tests/wake_first_test
 * Sabotage (must print FAIL and exit 1): the same with -DWAKE_FIRST_SABOTAGE.
 */
#include <stdio.h>

#include "wake_first.h"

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
    /* off: never; on: always; ab: its turn's */
    for (int turn = 0; turn < 2; ++turn) {
        CHECK(!khdays_wake_first_active(0, turn));
        CHECK(khdays_wake_first_active(1, turn));
        CHECK(khdays_wake_first_active(2, turn) == turn);
    }
}

static void test_turns(void)
{
    /* ab over 1200 composed frames as window_switch.c's compose_fresh counts them: 300 on (turn 1
     * starts), 300 off, 300 on, 300 off -- comparable 300-frame windows either way, the beats' */
    int turn = 1, on = 0, flips = 0;
    uint32_t frames = 0;
    for (int frame = 0; frame < 1200; ++frame) {
        const int active = khdays_wake_first_active(2, turn);
        on += active;
        CHECK(active == (turn != 0));
        if (++frames == KHDAYS_WAKE_TURN) {
            const int next = khdays_wake_next_turn(turn, frames);
            flips += next != turn;
            turn = next;
            frames = 0;
        } else {
            CHECK(khdays_wake_next_turn(turn, frames) == turn);
        }
    }
    CHECK(on == 600 && flips == 4);
}

int main(void)
{
    test_active();
    test_turns();
    if (failures) {
        printf("wake_first_test: %d FAIL\n", failures);
        return 1;
    }
    printf("wake_first_test: OK\n");
    return 0;
}
