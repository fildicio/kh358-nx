/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* dyn_res proved on the host (port/host/switch/dynres.c, the file the Switch builds -- no deko3d, no GPU):
 *
 * 1. the sizes: level 0 is the full target; a lower level never draws under 2.5x the DS (the user's hard
 *    floor), never more than the full target, and at hd_scale 3 its levels are 2.75x and 2.5x; a scale already
 *    2.5x or less never shrinks;
 * 2. the mapping (native3d_pack_dyn.comp.glsl's sums): every target pixel reads a drawn pixel inside the drawn
 *    area, the nearest one (its centre within half a drawn pixel), in order, every drawn pixel read, the full
 *    size the identity; the bilinear pair adjacent with t in 0..1;
 * 3. the controller, against a GPU model (the span = the other passes + the draws x their pixel share, noise
 *    added, each frame's sample read two frames late as the timeline reads it): calm stays full; a busy place
 *    steps down within a second, to 2.5x at most, and stays; back in calm it returns to full; a noisy place on
 *    the edge changes rarely, never twice within half a second; a frame the draws do not dominate (2D bound) or
 *    cannot shrink (-1) changes nothing; a wrong prediction (each step up undone) backs off instead of
 *    flickering.
 *
 * The sabotage: -DKHDAYS_DYNRES_SABOTAGE gives dynres.c a 2.25x level and no floor -- check 1 must FAIL.
 *
 * Build and run (host cc):
 *   cc -std=c11 -O2 -Wall -Wextra -I port/host/switch -o build/dynres_test tools/tests/dynres_test.c \
 *      port/host/switch/dynres.c -lm && build/dynres_test
 * The sabotage (must FAIL):
 *   cc -std=c11 -O2 -DKHDAYS_DYNRES_SABOTAGE -I port/host/switch -o build/dynres_sabotage \
 *      tools/tests/dynres_test.c port/host/switch/dynres.c -lm && build/dynres_sabotage */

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

static void check_sizes(void)
{
    for (int scale = 1; scale <= 6; ++scale) {
        for (int units = 192; units <= 480; ++units) {
            const int full = units * scale;
            CHECK(khdays_dynres_size(full, units, scale, 0, KHDAYS_DYNRES_MIN_QUARTERS) == full, "level 0 not full");
            for (int level = 1; level <= KHDAYS_DYNRES_LEVELS; ++level) {
                const int s = khdays_dynres_size(full, units, scale, level, KHDAYS_DYNRES_MIN_QUARTERS);
                CHECK(s <= full, "level %d larger than full (%d > %d)", level, s, full);
                CHECK(s * 2 >= units * 5 || s == full, "scale %d units %d level %d: %d pixels, under 2.5x", scale,
                      units, level, s);
                CHECK(khdays_dynres_scale_x100(scale, level, KHDAYS_DYNRES_MIN_QUARTERS) >= 250 || scale * 2 <= 5,
                      "scale %d level %d said %d/100, under 2.5x", scale, level, khdays_dynres_scale_x100(scale, level, KHDAYS_DYNRES_MIN_QUARTERS));
                if (scale * 2 <= 5) {
                    CHECK(s == full, "scale %d already <= 2.5x shrunk", scale);
                }
            }
        }
    }
    /* hd_scale 3, the 16:9 widened 3D (458 columns) and the DS's 192 rows: 2.75x and exactly 2.5x */
    CHECK(khdays_dynres_size(458 * 3, 458, 3, 1, KHDAYS_DYNRES_MIN_QUARTERS) == (458 * 33 + 11) / 12, "3 -> 2.75x");
    CHECK(khdays_dynres_size(458 * 3, 458, 3, 2, KHDAYS_DYNRES_MIN_QUARTERS) == 458 * 5 / 2, "3 -> 2.5x columns: %d",
          khdays_dynres_size(458 * 3, 458, 3, 2, KHDAYS_DYNRES_MIN_QUARTERS));
    CHECK(khdays_dynres_size(192 * 3, 192, 3, 2, KHDAYS_DYNRES_MIN_QUARTERS) == 480, "3 -> 2.5x rows: %d",
          khdays_dynres_size(576, 192, 3, 2, KHDAYS_DYNRES_MIN_QUARTERS));
    CHECK(khdays_dynres_scale_x100(3, 2, KHDAYS_DYNRES_MIN_QUARTERS) == 250, "the floor level at hd_scale 3 is 2.5x");
}

static void check_mapping(void)
{
    const int widths[] = {576, 768, 1374, 1376, 1832, 2748};
    for (unsigned w = 0; w < sizeof(widths) / sizeof(widths[0]); ++w) {
        const int full = widths[w];
        for (int drawn = full * 5 / 6 - 3; drawn <= full; ++drawn) {
            int prev = -1;
            int *seen = calloc((size_t)drawn, sizeof(int));
            const float rx = (float)drawn / (float)full;
            for (int x = 0; x < full; ++x) {
                int n, lo, hi;
                float t;
                khdays_dynres_map(x, full, drawn, &n, &lo, &hi, &t);
                CHECK(n >= 0 && n < drawn && lo >= 0 && hi < drawn, "out of the drawn area: %d of %d", n, drawn);
                CHECK(n >= prev, "not in order at %d", x);
                CHECK(fabsf(((float)n + 0.5f) - ((float)x + 0.5f) * rx) <= 0.5f + 1e-3f, "not the nearest at %d", x);
                CHECK(hi - lo >= 0 && hi - lo <= 1 && t >= 0.0f && t < 1.0f, "bad bilinear pair at %d", x);
                CHECK(n == lo || n == hi, "nearest outside the pair at %d", x);
                if (drawn == full) {
                    CHECK(n == x && lo == x && t == 0.0f, "full size not the identity at %d", x);
                }
                if (n >= 0 && n < drawn) {
                    seen[n] = 1;
                }
                prev = n;
            }
            for (int i = 0; i < drawn; ++i) {
                CHECK(seen[i], "drawn pixel %d of %d never read (full %d)", i, drawn, full);
            }
            free(seen);
        }
    }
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
    int changes, min_gap, lowest, last_change_at, levels_at_end;
    int first_at[KHDAYS_DYNRES_LEVELS]; /* the frame each level was first reached */
} Run;

/* `frames` frames of `m`; the samples two frames late (the timeline reads the frame before's stamps) */
static void run(KhdaysDynRes *d, const Model *m, int frames, int shrinkable, Run *r)
{
    int queue[3] = {d->level, d->level, d->level};
    double draws_q[3] = {0, 0, 0}, span_q[3] = {0, 0, 0};
    r->changes = 0;
    r->min_gap = 1 << 30;
    r->lowest = d->level;
    r->last_change_at = -1000;
    for (int i = 0; i < KHDAYS_DYNRES_LEVELS; ++i) {
        r->first_at[i] = -1;
    }
    for (int f = 0; f < frames; ++f) {
        const int drawn = d->level;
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
        level = khdays_dynres_step(d, span_q[2], draws_q[2], shrinkable ? queue[2] : -1);
        CHECK(level >= 0 && level < KHDAYS_DYNRES_LEVELS, "level %d out of range", level);
        if (level != drawn) {
            ++r->changes;
            if (f - r->last_change_at < r->min_gap) {
                r->min_gap = f - r->last_change_at;
            }
            r->last_change_at = f;
        }
        if (r->first_at[level] < 0) {
            r->first_at[level] = f;
        }
        r->lowest = level > r->lowest ? level : r->lowest;
    }
    r->levels_at_end = d->level;
}

static void check_controller(void)
{
    KhdaysDynRes d;
    Run r;
    const Model calm = {10.0, 16.0, 1.0}; /* ~26 ms: the 30 fps places */
    const Model busy = {20.0, 18.0, 1.0}; /* ~38 ms at 3x: the log's Twilight Town spots */
    const Model edge = {13.5, 18.0, 1.5}; /* ~31.5 ms at 3x, the target 31: on the edge */
    const Model flat = {36.0, 1.0, 1.0};  /* over the target, but the draws are not the cost (2D bound) */
    srand(1234);

    khdays_dynres_init(&d, 31.0, 3, KHDAYS_DYNRES_MIN_QUARTERS);
    run(&d, &calm, 3000, 1, &r);
    CHECK(r.changes == 0 && d.level == 0, "calm left full scale (%d changes)", r.changes);

    run(&d, &busy, 3000, 1, &r);
    CHECK(r.first_at[1] >= 0 && r.first_at[1] <= 30, "busy: no step down within a second (%d)", r.first_at[1]);
    CHECK(r.first_at[2] >= 0 && r.first_at[2] <= 60, "busy: not at 2.5x within two seconds (%d)", r.first_at[2]);
    CHECK(r.lowest <= KHDAYS_DYNRES_LEVELS - 1 && r.levels_at_end == 2, "busy: not held at 2.5x (%d)", r.levels_at_end);
    CHECK(r.changes == 2, "busy: %d changes, 2 expected", r.changes);
    CHECK(r.min_gap >= KHDAYS_DYNRES_HOLD, "busy: two changes %d frames apart", r.min_gap);

    run(&d, &calm, 3000, 1, &r);
    CHECK(d.level == 0 && r.first_at[0] >= 0 && r.first_at[0] <= 150, "calm again: not back to full in 5 s (%d)",
          r.first_at[0]);
    CHECK(r.changes == 2, "calm again: %d changes", r.changes);

    khdays_dynres_init(&d, 31.0, 3, KHDAYS_DYNRES_MIN_QUARTERS);
    run(&d, &edge, 9000, 1, &r);
    CHECK(r.changes <= 6, "the edge: %d changes in 5 minutes (flicker)", r.changes);
    CHECK(r.changes == 0 || r.min_gap >= KHDAYS_DYNRES_HOLD, "the edge: two changes %d frames apart", r.min_gap);

    khdays_dynres_init(&d, 31.0, 3, KHDAYS_DYNRES_MIN_QUARTERS);
    run(&d, &flat, 3000, 1, &r);
    CHECK(r.changes == 0, "2D bound: the 3D shrunk for nothing (%d changes)", r.changes);

    khdays_dynres_init(&d, 31.0, 3, KHDAYS_DYNRES_MIN_QUARTERS);
    run(&d, &busy, 3000, 0, &r);
    CHECK(r.changes == 0, "unshrinkable frames changed the level (%d)", r.changes);

    {
        /* a wrong prediction: the draws say full scale costs ~1.3 ms more than 2.75x, it costs 7 (each step up
         * is undone): the raise wait doubles, so the changes stay few */
        int changes = 0, gap = 1 << 30, last = -1000;
        khdays_dynres_init(&d, 31.0, 3, KHDAYS_DYNRES_MIN_QUARTERS);
        for (int f = 0; f < 9000; ++f) {
            const int was = d.level;
            const double span = (d.level == 0 ? 34.0 : d.level == 1 ? 27.0 : 25.0) + 0.5 * frand();
            const int level = khdays_dynres_step(&d, span, 8.0 * share(d.level), d.level);
            if (level != was) {
                ++changes;
                gap = f - last < gap ? f - last : gap;
                last = f;
            }
        }
        CHECK(changes <= 2 * 9000 / KHDAYS_DYNRES_RAISE_MAX + 8, "wrong prediction: %d changes (flicker)", changes);
        CHECK(gap >= KHDAYS_DYNRES_HOLD, "wrong prediction: two changes %d frames apart", gap);
    }
}

int main(void)
{
    check_sizes();
    check_mapping();
    check_controller();
    if (failures != 0) {
        printf("dynres_test: FAIL (%d)\n", failures);
        return 1;
    }
    printf("dynres_test: PASS (sizes, the 2.5x floor, mapping, controller)\n");
    return 0;
}
