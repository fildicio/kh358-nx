/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* pic_fold and pic_buckets (port/host/switch/pic_buckets.h): the fold takes an animated picture's tiles into
 * the buckets (a tile any piece can reach stays the generated shader's), the buckets' way as settings.ini
 * says (off, on, ab in turns of 300 pictures), the split's fate classified as the draw's own condition
 * pieces say, the bins' piece slice read as the shaders read it, and the pic: line's tag saying the state
 * the fold RAN at, not the ab knob's.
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
        CHECK(!khdays_pic_fold_active(0, turn));
        CHECK(khdays_pic_fold_active(1, turn));
        CHECK(khdays_pic_fold_active(2, turn) == turn);
    }
}

static void test_why(void)
{
    /* first failure wins: off > no lean > no lists > animated */
    CHECK(khdays_pic_split_why(1, 1, 1, 0) == KHDAYS_PIC_WHY_SPLIT);
    CHECK(khdays_pic_split_why(1, 1, 1, 1) == KHDAYS_PIC_WHY_ANIMATED);
    CHECK(khdays_pic_split_why(0, 1, 1, 0) == KHDAYS_PIC_WHY_NO_LEAN);
    CHECK(khdays_pic_split_why(1, 0, 1, 0) == KHDAYS_PIC_WHY_NO_LISTS);
    CHECK(khdays_pic_split_why(1, 1, 0, 0) == KHDAYS_PIC_WHY_OFF);
    CHECK(khdays_pic_split_why(0, 0, 0, 1) == KHDAYS_PIC_WHY_OFF);
}

static void test_placed(void)
{
    /* bin_tiles' bins: tiles 4, shape starts then piece starts, then the entries */
    static const uint32_t bins[] = {
        10, 12, 12, 15, 17, /* the shape lists: 2, 0, 3, 2 shapes */
        17, 17, 19, 20, 20  /* the piece lists: 0, 2, 1, 0 pieces */
    };
    const uint32_t placed[4] = {0, 2, 1, 0};
    for (uint32_t t = 0; t < 4; ++t) {
        CHECK(khdays_pic_placed(bins, 4, t) == placed[t]);
    }
}

static void test_bucket(void)
{
    /* a tile any piece can reach is the generated shader's whatever its shapes are (only it walks pieces);
     * without pieces the shapes' class decides */
    for (int plain = 0; plain < 2; ++plain) {
        for (int walks = 0; walks < 2; ++walks) {
            CHECK(khdays_pic_bucket(0u, plain, walks) ==
                  (plain ? KHDAYS_PIC_BUCKET_LEAN : (walks ? KHDAYS_PIC_BUCKET_WALK : KHDAYS_PIC_BUCKET_REST)));
            CHECK(khdays_pic_bucket(1u, plain, walks) == KHDAYS_PIC_BUCKET_REST);
            CHECK(khdays_pic_bucket(9u, plain, walks) == KHDAYS_PIC_BUCKET_REST);
        }
    }
}

static void test_fold_says(void)
{
    /* the tag is the state the pictures RAN at: an on turn that folded nothing says so, not "off" */
    CHECK(strcmp(khdays_pic_fold_says(0, 0, 0), "off") == 0);
    CHECK(strcmp(khdays_pic_fold_says(0, 1, 0), "off") == 0);
    CHECK(strcmp(khdays_pic_fold_says(1, 0, 0), "on") == 0);
    CHECK(strcmp(khdays_pic_fold_says(1, 1, 7), "on") == 0);
    CHECK(strcmp(khdays_pic_fold_says(2, 0, 0), "ab: off") == 0);
    CHECK(strcmp(khdays_pic_fold_says(2, 1, 7), "ab: on") == 0);
    CHECK(strcmp(khdays_pic_fold_says(2, 1, 0), "ab: on (nothing to fold)") == 0);
}

int main(void)
{
    test_active();
    test_why();
    test_placed();
    test_bucket();
    test_fold_says();
    if (failures != 0) {
        fprintf(stderr, "FAIL: %d checks\n", failures);
        return 1;
    }
    printf("PASS: pic_fold's gate, the piece-aware buckets, the split's fate and the fold's log truth\n");
    return 0;
}
