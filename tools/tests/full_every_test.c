/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* FULL_EVERY (gpu2d_full_every) proof: khdays_dirty2d_step's true whole compose comes exactly
 * khdays_dirty2d_full_every composes apart in a kept-pixel run -- the interval that bounds how long
 * a wrongly kept pixel can stand. The default (8) must match KHDAYS_DIRTY2D_FULL_EVERY's behaviour,
 * a set interval must move the repay, and the clamp must keep 0 from keeping pixels forever.
 *
 *     cc -O2 -std=c11 -I port -I port/host/switch/gl2d -o full_every_test \
 *        tools/tests/full_every_test.c port/host/switch/dirty2d.c -lm
 *     ./full_every_test            # PASS
 *     cc ... -DFULL_EVERY_SABOTAGE # the setting ignored (the constant's interval wins): the test
 *                                  # must FAIL that build -- full_every_test.sh builds both
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../port/host/switch/dirty2d.h"

static int fails;

static void check(int ok, const char *what)
{
    if (!ok) {
        printf("full_every_test: FAIL -- %s\n", what);
        ++fails;
    }
}

/* one clean keep-able compose (hd_2d_reuse on: the dots pass may keep the compose before's) */
static uint32_t reuse_step(KhdaysDirty2dRun *run)
{
    int part = 0, keep3d = 0;
    const KhdaysDirty2dStep s = {1, 1, 0, 0, 2, 1u, DIRTY2D_PART, 0, 0};
    return khdays_dirty2d_step(run, &s, &part, &keep3d);
}

/* one clean partial-able compose (hd_2d_dirty on: only the rectangle composes) */
static int part_step(KhdaysDirty2dRun *run)
{
    int part = 0, keep3d = 0;
    const KhdaysDirty2dStep s = {1, 0, 1, 0, 2, 1u, DIRTY2D_PART, 0, 0};
    khdays_dirty2d_step(run, &s, &part, &keep3d);
    return part;
}

/* The whole composes (reuse's flag off) in a steady reuse run come exactly `want` composes apart,
 * and a kept pixel stands at most `want - 1` composes between them. */
static void reuse_interval(uint32_t n, uint32_t want, const char *what)
{
    KhdaysDirty2dRun run;
    uint32_t at = 0, last_whole = 0, gap = 0;
    int seen = 0;
    memset(&run, 0, sizeof(run));
    khdays_dirty2d_set_full_every(n);
    for (uint32_t i = 1; i <= 12u * want + 4u; ++i) {
        if (reuse_step(&run) == 0u) {
            at = i; /* a true whole compose: every dot composed, nothing kept */
            if (seen) {
                gap = at - last_whole;
            }
            if (seen && gap != want) {
                printf("full_every_test: FAIL -- %s: whole composes %u apart, wanted %u\n", what, gap, want);
                ++fails;
                return;
            }
            seen = 1;
            last_whole = at;
        }
    }
    if (!seen) {
        printf("full_every_test: FAIL -- %s: no whole compose in the run (kept pixels forever)\n", what);
        ++fails;
    }
}

/* the partial composes' repay comes at the same interval (part_age is owed the same whole) */
static void part_interval(uint32_t n, const char *what)
{
    KhdaysDirty2dRun run;
    uint32_t first = 0, second = 0;
    memset(&run, 0, sizeof(run));
    khdays_dirty2d_set_full_every(n);
    for (uint32_t i = 1; i <= 8u * n + 4u; ++i) {
        if (part_step(&run) == 0) { /* the compose refused the part: the true whole */
            if (first == 0u) {
                first = i;
            } else if (second == 0u) {
                second = i;
                break;
            }
        }
    }
    if (first == 0u || second == 0u || second - first != n) {
        printf("full_every_test: FAIL -- %s: part's whole composes %u and %u, wanted %u apart\n", what, first,
               second, n);
        ++fails;
    }
}

int main(void)
{
    /* the default is the constant's interval: 8 composes apart, exactly as before the setting */
    check(khdays_dirty2d_full_every == KHDAYS_DIRTY2D_FULL_EVERY, "the default is not KHDAYS_DIRTY2D_FULL_EVERY");
    reuse_interval(KHDAYS_DIRTY2D_FULL_EVERY, KHDAYS_DIRTY2D_FULL_EVERY, "the default's interval");
    reuse_interval(8u, 8u, "N = 8");
    reuse_interval(3u, 3u, "N = 3");
    reuse_interval(2u, 2u, "N = 2");
    reuse_interval(16u, 16u, "N = 16");
    part_interval(3u, "part, N = 3");
    part_interval(8u, "part, N = 8");
    { /* N = 1: every compose is the true whole (nothing is ever kept) */
        KhdaysDirty2dRun run;
        memset(&run, 0, sizeof(run));
        khdays_dirty2d_set_full_every(1u);
        for (uint32_t i = 1; i <= 8u; ++i) {
            check(reuse_step(&run) == 0u, "N = 1 kept a pixel");
        }
    }
    { /* 0 clamps to 1: a wrong setting must not keep pixels forever */
        KhdaysDirty2dRun run;
        memset(&run, 0, sizeof(run));
        khdays_dirty2d_set_full_every(0u);
        check(khdays_dirty2d_full_every == 1u, "0 did not clamp to 1");
        for (uint32_t i = 1; i <= 8u; ++i) {
            check(reuse_step(&run) == 0u, "N = 0 kept a pixel");
        }
    }
    { /* a still picture repays at once (idle: the owed whole does not wait out the interval) */
        KhdaysDirty2dRun run;
        int part = 0, keep3d = 0;
        const KhdaysDirty2dStep keep = {1, 1, 0, 0, 2, 1u, DIRTY2D_PART, 0, 0};
        const KhdaysDirty2dStep still = {1, 1, 0, 0, 2, 1u, DIRTY2D_PART, 0, 1};
        memset(&run, 0, sizeof(run));
        khdays_dirty2d_set_full_every(256u);
        check(reuse_step(&run) == 0u, "the reset's first compose was not the true whole");
        check(khdays_dirty2d_step(&run, &keep, &part, &keep3d) != 0u, "the first keep did not keep");
        check(khdays_dirty2d_step(&run, &keep, &part, &keep3d) != 0u, "the second keep did not keep");
        check(khdays_dirty2d_step(&run, &still, &part, &keep3d) == 0u, "a still picture waited out the interval");
    }
    khdays_dirty2d_set_full_every(KHDAYS_DIRTY2D_FULL_EVERY);
    if (fails == 0) {
        printf("full_every_test: PASS\n");
    }
    return fails == 0 ? 0 : 1;
}
