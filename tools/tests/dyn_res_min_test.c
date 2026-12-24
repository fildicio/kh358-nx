/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* dyn_res_min proved on the host (port/host/switch/dynres.c, the file the Switch builds -- no deko3d, no GPU):
 *
 * 1. the floor: dyn_res_min (2.5, 2.25 or 2.0 the DS's) is kept exactly -- a level's sizes never draw under it,
 *    never over the full target, and the scale the log reports never says under it either; the levels past the
 *    floor are not stepped to (khdays_dynres_min_level) and a scale already at or under the floor never shrinks;
 * 2. the policy: a busy place steps down one level a step (monotonic, never twice within half a second) past
 *    2.5x to 2.25x and 2.0x while dyn_res_min allows them and stops at 2.5x when it does not, climbs back to
 *    hd_scale in a calm place, and a 2D-bound or unshrinkable frame changes nothing;
 * 3. the 2.5 default is today's sequence: with dyn_res_min 2.5 (the old floor) the busy place's steps come at
 *    exactly the frames the start commit's controller chose (baked in below, recorded from fb195110).
 *
 * The sabotage: -DDYN_RES_MIN_SABOTAGE makes dynres.c ignore dyn_res_min and keep the old 2.5x floor -- the
 * floor and policy checks must FAIL.
 *
 * Build and run (host cc):
 *   cc -std=c11 -O2 -Wall -Wextra -I port/host/switch -o build/dyn_res_min_test tools/tests/dyn_res_min_test.c \
 *      port/host/switch/dynres.c -lm && build/dyn_res_min_test
 * The sabotage (must FAIL):
 *   cc -std=c11 -O2 -DDYN_RES_MIN_SABOTAGE -I port/host/switch -o build/dyn_res_min_sabotage \
 *      tools/tests/dyn_res_min_test.c port/host/switch/dynres.c -lm && build/dyn_res_min_sabotage */

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "dynres.h"

static int failures;

#define CHECK(cond, ...)                                                                                               \
    do {                                                                                                               \
        if (!(cond)) {                                                                                                 \
            if (failures++ < 20) {                                                                                     \
                printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                            \
                printf(__VA_ARGS__);                                                                                   \
                printf("\n");                                                                                          \
            }                                                                                                          \
        }                                                                                                              \
    } while (0)

/* dyn_res_min's three settings, in quarter DS pixels */
static const int floors[3] = {10, 9, 8};

static void check_floor(void)
{
    for (int f = 0; f < 3; ++f) {
        const int mq = floors[f];
        for (int scale = 2; scale <= 3; ++scale) {
            for (int units = 192; units <= 458; units += 266) {
                const int full = units * scale;
                const int floor_px = (units * mq + 3) / 4;
                CHECK(khdays_dynres_size(full, units, scale, 0, mq) == full, "level 0 not full");
                for (int level = 1; level <= KHDAYS_DYNRES_LEVELS; ++level) {
                    const int s = khdays_dynres_size(full, units, scale, level, mq);
                    CHECK(s <= full, "level %d larger than full (%d > %d)", level, s, full);
                    CHECK(s >= floor_px || s == full, "dyn_res_min %.2f: level %d drew %d of %d, under the floor",
                          mq / 4.0, level, s, full);
                    CHECK(khdays_dynres_scale_x100(scale, level, mq) >= mq * 25 ||
                              scale * 100 <= mq * 25, /* hd_scale itself at the floor: nothing shrinks */
                          "dyn_res_min %.2f: level %d said %d/100, under the floor", mq / 4.0, level,
                          khdays_dynres_scale_x100(scale, level, mq));
                    CHECK(khdays_dynres_scale_x100(scale, level, mq) <= scale * 100,
                          "level %d over hd_scale %d", level, scale);
                    if (level > 1) {
                        const int was = khdays_dynres_size(full, units, scale, level - 1, mq);
                        CHECK(s <= was, "level %d grew back over level %d (%d > %d)", level, level - 1, s, was);
                    }
                }
            }
        }
    }
    /* hd_scale 3, the 16:9 widened 3D (458 columns) and the DS's 192 rows:2.25x and 2.0x exact */
    CHECK(khdays_dynres_size(458 * 3, 458, 3, 3, 8) == (458 * 27 + 11) / 12, "8 -> 2.25x columns: %d",
          khdays_dynres_size(458 * 3, 458, 3, 3, 8));
    CHECK(khdays_dynres_size(192 * 3, 192, 3, 3, 8) == 432, "8 -> 2.25x rows: %d",
          khdays_dynres_size(192 * 3, 192, 3, 3, 8));
    CHECK(khdays_dynres_size(192 * 3, 192, 3, 4, 8) == 384, "8 -> 2.0x rows: %d",
          khdays_dynres_size(192 * 3, 192, 3, 4, 8));
    CHECK(khdays_dynres_scale_x100(3, 3, 8) == 225, "level 3 at hd_scale 3 is 2.25x");
    CHECK(khdays_dynres_scale_x100(3, 4, 8) == 200, "level 4 at hd_scale 3 is 2.0x");
    /* the old floor clamps the levels past it back to 2.5x (the default's behaviour) */
    CHECK(khdays_dynres_size(192 * 3, 192, 3, 4, 10) == 480, "10 -> level 4 clamped to 2.5x rows: %d",
          khdays_dynres_size(192 * 3, 192, 3, 4, 10));
    CHECK(khdays_dynres_scale_x100(3, 4, 10) == 250, "10 -> level 4 clamped to 2.5x");
    CHECK(khdays_dynres_size(192 * 3, 192, 3, 4, 9) == 432, "9 -> level 4 clamped to 2.25x rows: %d",
          khdays_dynres_size(192 * 3, 192, 3, 4, 9));
}

static void check_min_level(void)
{
    CHECK(khdays_dynres_min_level(3, 10) == 2, "dyn_res_min 2.5 at hd_scale 3: level %d, 2 expected",
          khdays_dynres_min_level(3, 10));
    CHECK(khdays_dynres_min_level(3, 9) == 3, "dyn_res_min 2.25 at hd_scale 3: level %d, 3 expected",
          khdays_dynres_min_level(3, 9));
    CHECK(khdays_dynres_min_level(3, 8) == 4, "dyn_res_min 2.0 at hd_scale 3: level %d, 4 expected",
          khdays_dynres_min_level(3, 8));
    for (int scale = 1; scale <= 4; ++scale) {
        int was = -1;
        for (int f = 0; f < 3; ++f) {
            const int level = khdays_dynres_min_level(scale, floors[f]);
            CHECK(level >= 0 && level < KHDAYS_DYNRES_LEVELS, "min level %d out of range", level);
            CHECK(level >= was, "dyn_res_min opening up raised the floor (%d after %d)", level, was);
            was = level;
            /* the level's scale is at the floor or above it */
            if (level > 0) {
                CHECK(scale * KHDAYS_DYNRES_TWELFTHS[level] >= 3 * floors[f], "min level %d under dyn_res_min",
                      level);
            }
        }
    }
    /* a scale already at or under the floor never shrinks */
    CHECK(khdays_dynres_min_level(2, 10) == 0, "hd_scale 2 under dyn_res_min 2.5 must not shrink");
}

/* the GPU model: the span at a level, `other` the passes that do not scale */
typedef struct Model {
    double other, draws_full, noise;
} Model;

static double frand(void)
{
    return (double)rand() / (double)RAND_MAX * 2.0 - 1.0;
}

static double share(int level)
{
    const double r = (double)KHDAYS_DYNRES_TWELFTHS[level] / 12.0;
    return r * r;
}

typedef struct Run {
    int changes, min_gap, lowest, last_change_at, end_level;
    int change_at[KHDAYS_DYNRES_LEVELS * 2], change_to[KHDAYS_DYNRES_LEVELS * 2]; /* each change, in order */
} Run;

/* `frames` frames of `m` from a fresh init at hd_scale 3; the samples two frames late (the timeline reads the
 * frame before's stamps), as the controller takes them on the Switch */
static void run(const Model *m, int min_quarters, int shrinkable, int frames, Run *r)
{
    KhdaysDynRes d;
    int queue[3];
    double draws_q[3] = {0, 0, 0}, span_q[3] = {0, 0, 0};
    khdays_dynres_init(&d, 31.0, 3, min_quarters);
    queue[0] = queue[1] = queue[2] = d.level;
    r->changes = 0;
    r->min_gap = 1 << 30;
    r->lowest = 0;
    r->last_change_at = -1000;
    for (int f = 0; f < frames; ++f) {
        const int drawn = d.level;
        const double draws = m->draws_full * share(drawn) * (1.0 + 0.05 * frand());
        const double span = m->other + draws + m->noise * frand();
        int level;
        queue[2] = queue[1];
        queue[1] = queue[0];
        queue[0] = drawn;
        draws_q[2] = draws_q[1];
        draws_q[1] = draws_q[0];
        draws_q[0] = draws;
        span_q[2] = span_q[1];
        span_q[1] = span_q[0];
        span_q[0] = span;
        if (f < 2) {
            continue;
        }
        level = khdays_dynres_step(&d, span_q[2], draws_q[2], shrinkable ? queue[2] : -1);
        CHECK(level >= 0 && level < KHDAYS_DYNRES_LEVELS, "level %d out of range", level);
        CHECK(level <= khdays_dynres_min_level(3, min_quarters), "level %d under dyn_res_min %.2f's floor",
              level, min_quarters / 4.0);
        if (level != drawn) {
            CHECK(level == drawn + 1 || level == drawn - 1, "a %d level step (%d -> %d)", level - drawn, drawn,
                  level);
            if (r->changes < KHDAYS_DYNRES_LEVELS * 2) {
                r->change_at[r->changes] = f;
                r->change_to[r->changes] = level;
            }
            ++r->changes;
            if (f - r->last_change_at < r->min_gap) {
                r->min_gap = f - r->last_change_at;
            }
            r->last_change_at = f;
        }
        r->lowest = level > r->lowest ? level : r->lowest;
    }
    r->end_level = d.level;
}

static void check_policy(void)
{
    Run r;
    const Model busy = {20.0, 18.0, 1.0};   /* ~38 ms at 3x: the log's Twilight Town spots */
    const Model heavy = {22.0, 20.0, 1.0};  /* ~42 ms at 3x: enough to want 2.0x */
    const Model flat = {36.0, 1.0, 1.0};    /* over the target, but the draws are not the cost (2D bound) */
    const Model calm = {10.0, 16.0, 1.0};   /* ~26 ms: the 30 fps places */
    srand(1234);

    /* the 2.5 default is today's sequence: the same steps at the same frames the start commit chose
     * (fb195110's dynres.c, recorded with this scenario) */
    run(&busy, 10, 1, 3000, &r);
    CHECK(r.changes == 2, "the default: %d changes, 2 expected", r.changes);
    CHECK(r.changes == 2 && r.change_at[0] == 16 && r.change_to[0] == 1 && r.change_at[1] == 31 &&
              r.change_to[1] == 2,
          "the default: steps ->%d at %d and ->%d at %d, ->1 at 16 and ->2 at 31 expected",
          r.changes > 0 ? r.change_to[0] : -1, r.changes > 0 ? r.change_at[0] : -1,
          r.changes > 1 ? r.change_to[1] : -1, r.changes > 1 ? r.change_at[1] : -1);
    CHECK(r.end_level == 2, "the default: ended at %d, 2.5x's level 2 expected", r.end_level);

    /* dyn_res_min 2.0: the same first steps (the same model, the same random draw), then lower */
    srand(1234);
    run(&busy, 8, 1, 3000, &r);
    CHECK(r.changes >= 2 && r.change_at[0] == 16 && r.change_to[0] == 1 && r.change_at[1] == 31 &&
              r.change_to[1] == 2,
          "dyn_res_min 2.0 moved the first steps (%d ->%d at %d)", r.changes, r.changes ? r.change_to[0] : -1,
          r.changes ? r.change_at[0] : -1);
    CHECK(r.lowest >= 3, "dyn_res_min 2.0: busy stopped at level %d, 2.25x never reached", r.lowest);
    CHECK(r.changes > 2 && r.min_gap >= KHDAYS_DYNRES_HOLD, "dyn_res_min 2.0: %d changes, two %d frames apart",
          r.changes, r.min_gap);

    /* the heavy place goes to 2.0x with dyn_res_min 2.0, and no lower */
    srand(1234);
    run(&heavy, 8, 1, 3000, &r);
    CHECK(r.lowest == 4, "dyn_res_min 2.0: heavy reached level %d, 2.0x's level 4 expected", r.lowest);
    CHECK(r.min_gap >= KHDAYS_DYNRES_HOLD, "heavy: two changes %d frames apart", r.min_gap);
    /* ... stays at 2.25x with dyn_res_min 2.25 ... */
    srand(1234);
    run(&heavy, 9, 1, 3000, &r);
    CHECK(r.lowest == 3, "dyn_res_min 2.25: heavy reached level %d, under the floor", r.lowest);
    CHECK(r.end_level == 3, "dyn_res_min 2.25: heavy ended at %d, its floor held", r.end_level);
    /* ... and at 2.5x with the default (today) */
    srand(1234);
    run(&heavy, 10, 1, 3000, &r);
    CHECK(r.lowest == 2, "the default: heavy reached level %d, under the old floor", r.lowest);

    /* back in a calm place the steps climb home, the hysteresis unchanged */
    srand(1234);
    KhdaysDynRes d;
    khdays_dynres_init(&d, 31.0, 3, 8);
    {
        int queue[3] = {0, 0, 0};
        double draws_q[3] = {0, 0, 0}, span_q[3] = {0, 0, 0};
        int went = 0, home_at = -1;
        for (int f = 0; f < 3000; ++f) {
            const int drawn = d.level;
            const Model *m = f < 900 ? &heavy : &calm;
            const double draws = m->draws_full * share(drawn) * (1.0 + 0.05 * frand());
            const double span = m->other + draws + m->noise * frand();
            queue[2] = queue[1]; queue[1] = queue[0]; queue[0] = drawn;
            draws_q[2] = draws_q[1]; draws_q[1] = draws_q[0]; draws_q[0] = draws;
            span_q[2] = span_q[1]; span_q[1] = span_q[0]; span_q[0] = span;
            if (f < 2) {
                continue;
            }
            (void)khdays_dynres_step(&d, span_q[2], draws_q[2], queue[2]);
            went = went || d.level > 0;
            if (went && d.level == 0 && home_at < 0) {
                home_at = f;
            }
        }
        CHECK(home_at >= 0 && home_at <= 900 + 300, "calm again: back to hd_scale at frame %d", home_at);
        CHECK(d.level == 0, "calm again: ended at %d", d.level);
    }

    /* a frame the draws do not dominate (2D bound) or cannot shrink (-1) changes nothing */
    srand(1234);
    run(&flat, 8, 1, 3000, &r);
    CHECK(r.changes == 0, "2D bound: the 3D shrunk for nothing (%d changes)", r.changes);
    srand(1234);
    run(&busy, 8, 0, 3000, &r);
    CHECK(r.changes == 0, "unshrinkable frames changed the level (%d changes)", r.changes);
}

int main(void)
{
    check_floor();
    check_min_level();
    check_policy();
    if (failures != 0) {
        printf("dyn_res_min_test: FAIL (%d)\n", failures);
        return 1;
    }
    printf("dyn_res_min_test: PASS (the floor at 2.5/2.25/2.0, min levels, the policy, the 2.5 default)\n");
    return 0;
}
