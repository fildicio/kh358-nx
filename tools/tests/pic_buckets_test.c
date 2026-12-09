/* pic_fold and pic_buckets (port/host/switch/pic_buckets.h): the fold only where pic_fast's slim shader draws
 * the rest, the buckets' way as settings.ini says (off, on, ab in turns of 300 pictures), the split's fate
 * classified as the draw's own condition pieces say, and the probe's parts read as each dispatch's us a tile.
 *
 * Build and run (the host's cc; no game data, no GPU), from the repository root:
 *   mkdir -p build/tests && cc -std=c11 -O2 -Wall -Wextra -I port/host/switch \
 *      -o build/tests/pic_buckets_test tools/tests/pic_buckets_test.c && build/tests/pic_buckets_test
 * Sabotage (must print FAIL and exit 1): the same with -DPIC_BUCKETS_SABOTAGE.
 */
#include <stdio.h>
#include <string.h>

#include "pic_buckets.h"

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
        CHECK(!khdays_pic_buckets_active(0, turn));
        CHECK(khdays_pic_buckets_active(1, turn));
        CHECK(khdays_pic_buckets_active(2, turn) == turn);
    }
}

static void test_fold(void)
{
    /* the fold never without pic_fast's slim shader this picture, whatever the setting */
    for (int turn = 0; turn < 2; ++turn) {
        for (int fast = 0; fast < 2; ++fast) {
            CHECK(!khdays_pic_fold_active(0, turn, fast));
            CHECK(khdays_pic_fold_active(1, turn, fast) == fast);
            CHECK(khdays_pic_fold_active(2, turn, fast) == (turn && fast));
        }
    }
}

static void test_why(void)
{
    /* first failure wins: the setting's off turn, the shader that would not load, the lists, the animation */
    CHECK(khdays_pic_split_why(1, 1, 1, 0) == KHDAYS_PIC_WHY_SPLIT);
    CHECK(khdays_pic_split_why(1, 1, 1, 1) == KHDAYS_PIC_WHY_ANIMATED);
    CHECK(khdays_pic_split_why(1, 0, 1, 1) == KHDAYS_PIC_WHY_NO_LISTS);
    CHECK(khdays_pic_split_why(0, 0, 1, 1) == KHDAYS_PIC_WHY_NO_LEAN);
    CHECK(khdays_pic_split_why(0, 0, 0, 0) == KHDAYS_PIC_WHY_OFF);
    CHECK(khdays_pic_split_why(1, 1, 0, 1) == KHDAYS_PIC_WHY_OFF);
    CHECK(KHDAYS_PIC_WHY_COUNT == 5);
}

static void test_rates(void)
{
    /* the stamps' order: part 0 the lean dispatch, 1 the walk, 2 the rest; 614.4 ticks a us; an empty
     * bucket not counted (a folded picture: walk 0 tiles, its walked tiles in the rest's count) */
    const uint64_t parts[4] = {614400, 1843200, 2457600, 6144};
    uint64_t tiles[3] = {300, 200, 100};
    double rates[3];
    CHECK(khdays_pic_bucket_rates(parts, tiles, rates) == 3);
    CHECK(rates[0] > 3.32 && rates[0] < 3.35);  /* 1 000 000 ticks / 300 tiles */
    CHECK(rates[1] > 14.9 && rates[1] < 15.1);  /* 3 000 000 / 200 */
    CHECK(rates[2] > 39.8 && rates[2] < 40.2);  /* 4 000 000 / 100 */
    tiles[1] = 0;                               /* folded: no walk dispatch */
    CHECK(khdays_pic_bucket_rates(parts, tiles, rates) == 2 && rates[1] == 0.0 && rates[2] > 39.8);
    tiles[0] = 0;
    tiles[1] = 0;
    tiles[2] = 0;
    CHECK(khdays_pic_bucket_rates(parts, tiles, rates) == 0);
}

int main(void)
{
    test_active();
    test_fold();
    test_why();
    test_rates();
    if (failures != 0) {
        fprintf(stderr, "FAIL: %d checks\n", failures);
        return 1;
    }
    printf("PASS: pic_fold's gate and pic_buckets' way\n");
    return 0;
}
