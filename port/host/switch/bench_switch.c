/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* hd_bench: bench_switch.h */
#include "bench_switch.h"

#include <switch.h>

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "switch_sys.h"

void log_present(const char *format, ...);

#define SLICE 30 /* a control's or a test's slice: its frames, ~1 s at 30 fps (a pair's two: the same scene) */
#define SETTLE 5 /* a slice's first frames not timed: the slice before's still in flight, its caches made again */
#define PAIRS 6 /* a step: so many control/test slice pairs (~12 s) */

/* the tests: the 3D's slim DS pixels (decode on unless said), its other parts, the 2D's parts; each against its base's
 * slices beside it (a step with another base than "old" has those beside it too); base -1: a control, never a test */
static const KhdaysBenchStep steps[] = {
    /* name                  base decode probe split 2d  lean cache cutout quads */
    {"old (no lean/cache)",  -1, 1, 0, 0, 0, 0, 0, 0, 0},
    {"lean",                  0, 1, 0, 0, 0, 1, 0, 0, 0},
    {"cache",                 0, 1, 0, 0, 0, 0, 1, 0, 0},
    {"cutout",                0, 1, 0, 0, 0, 0, 0, 1, 0},
    {"lean+cache+cutout",     0, 1, 0, 0, 0, 1, 1, 1, 0},
    {"no HD texel reads",     4, 1, 2, 0, 2, 1, 1, 1, 0},
    {"decode off",            4, 0, 0, 0, 0, 0, 0, 1, 0},
    {"DS slim plain",         4, 1, 0, 2, 0, 1, 1, 1, 0},
    {"no second draws",       4, 1, 0, 4, 0, 1, 1, 1, 0},
    {"3D all plain",          4, 1, 0, 5, 0, 1, 1, 1, 0},
    {"2D no elements",        4, 1, 0, 0, 1, 1, 1, 1, 0},
    {"2D no sprites",         4, 1, 0, 0, 3, 1, 1, 1, 0},
    {"2D quads",              4, 1, 0, 0, 0, 1, 1, 1, 1},
};
#define STEPS (int)(sizeof(steps) / sizeof(steps[0]))
#define CONTROL 0 /* a pair's two sides */
#define TEST 1

static const char *const marker_name[BENCH_MARKERS] = {"polys",        "native", "rest",   "tiles",
                                                       "seqs",   "elems",  "sprites"};

static int cursor = 2; /* the slice now: a test's row * 2 + its side (a control slice gives its base's row); row 1 is the
                        * first test, row 0 its base */
static int frame_in_slice, pairs_done, cycles;
static uint64_t last_tick;
/* the pair being timed, in one of two sets (alternating: the 3D thread's count never lands in a set being cleared) */
static double pair_sum[2][2][BENCH_METRICS];
static unsigned pair_count[2][2][BENCH_METRICS];
static double pair_scene[2][2][BENCH_MARKERS];
static unsigned pair_scenes[2][2][BENCH_MARKERS];
/* every kept pair: a test's own side and the control slices beside them */
static double sum[STEPS][2][BENCH_METRICS];
static unsigned count[STEPS][2][BENCH_METRICS];
static double scene[STEPS][2][BENCH_MARKERS];
static unsigned scenes[STEPS][2][BENCH_MARKERS];
static unsigned kept[STEPS], dropped[STEPS], dropped_by[STEPS][BENCH_MARKERS];

const KhdaysBenchStep *khdays_bench_step(void)
{
    if (!khdays_switch_settings()->hd_bench) {
        return NULL;
    }
    const int c = cursor; /* the row and its side read as one */
    return &steps[(c & 1) != 0 ? c >> 1 : steps[c >> 1].base];
}

void khdays_bench_add(int metric, double ms)
{
    if (!khdays_switch_settings()->hd_bench || frame_in_slice < SETTLE || metric < 0 || metric >= BENCH_METRICS) {
        return;
    }
    const int p = pairs_done & 1, side = cursor & 1;
    pair_sum[p][side][metric] += ms;
    ++pair_count[p][side][metric];
}

void khdays_bench_scene(int marker, double per_frame)
{
    if (!khdays_switch_settings()->hd_bench || frame_in_slice < SETTLE || marker < 0 || marker >= BENCH_MARKERS) {
        return;
    }
    const int p = pairs_done & 1, side = cursor & 1;
    pair_scene[p][side][marker] += per_frame;
    ++pair_scenes[p][side][marker];
}

static double mean(int s, int side, int m)
{
    return count[s][side][m] != 0u ? sum[s][side][m] / (double)count[s][side][m] : 0.0;
}

static double scene_mean(int s, int side, int m)
{
    return scenes[s][side][m] != 0u ? scene[s][side][m] / (double)scenes[s][side][m] : 0.0;
}

static double pair_mean(int p, int side, int m)
{
    return pair_scenes[p][side][m] != 0u ? pair_scene[p][side][m] / (double)pair_scenes[p][side][m] : 0.0;
}

/* a pair's two slices show the same scene: no count a frame further apart than a tenth (2: the small counts) */
static int same_scene(int p, int s)
{
    int same = 1;
    for (int m = 0; m < BENCH_MARKERS; ++m) {
        const double a = pair_mean(p, CONTROL, m), b = pair_mean(p, TEST, m);
        const double most = a > b ? a : b;
        if (fabs(a - b) > 0.1 * (most > 0.0 ? most : 0.0) + 2.0) {
            ++dropped_by[s][m];
            same = 0;
        }
    }
    return same;
}

/* the step's dropped pairs by what differed, for its line (nothing: none dropped) */
static void drop_reasons(int s, char *out, size_t room)
{
    size_t n = 0;
    out[0] = '\0';
    for (int m = 0; m < BENCH_MARKERS && room > n; ++m) {
        if (dropped_by[s][m] != 0u) {
            const int w = snprintf(out + n, room - n, "%s%s %u", n != 0u ? ", " : " (dropped: ", marker_name[m],
                                   dropped_by[s][m]);
            if (w < 0) {
                break;
            }
            n += (size_t)w;
        }
    }
    if (n != 0u && room > n) {
        snprintf(out + n, room - n, ")");
    }
    out[room - 1] = '\0';
}

static void log_step(int s)
{
    const int b = steps[s].base;
    char why[96];
    drop_reasons(s, why, sizeof(why));
    if (kept[s] == 0u) {
        log_present("bench: %-17s no pair kept: the scene changed between each pair's slices, or a side ran no "
                    "frame%s",
                    steps[s].name, why);
        return;
    }
    const double frame = mean(s, TEST, BENCH_FRAME);
    /* three lines: the card's log cuts a line at 239 signs (present_deko3d.cpp's kLogBytes), and one line with
     * all of a step came to 300: its end -- the savings and the pairs kept -- never reached the card (27 Nov) */
    log_present("bench: %-17s frame %5.2f (%4.1f fps) | GPU 2D %5.2f 3D %5.2f pic %5.2f span %5.2f draws %5.2f "
                "decode %4.2f",
                steps[s].name, frame, frame > 0.0 ? 1000.0 / frame : 0.0, mean(s, TEST, BENCH_2D),
                mean(s, TEST, BENCH_3D), mean(s, TEST, BENCH_PIC), mean(s, TEST, BENCH_SPAN),
                mean(s, TEST, BENCH_DRAWS), mean(s, TEST, BENCH_DECODE));
    log_present("bench:   %-17s vs %s: base frame %5.2f 3D %5.2f, saves frame %+5.2f 2D %+5.2f 3D %+5.2f draws %+5.2f",
                steps[s].name, steps[b].name, mean(s, CONTROL, BENCH_FRAME), mean(s, CONTROL, BENCH_3D),
                mean(s, CONTROL, BENCH_FRAME) - frame, mean(s, CONTROL, BENCH_2D) - mean(s, TEST, BENCH_2D),
                mean(s, CONTROL, BENCH_3D) - mean(s, TEST, BENCH_3D),
                mean(s, CONTROL, BENCH_DRAWS) - mean(s, TEST, BENCH_DRAWS));
    log_present("bench:   %-17s scene polys %.0f native %.0f rest %.0f tiles %.0f seq %.0f elems %.0f sprites %.0f | "
                "%u/%u pairs kept, %u frames%s",
                steps[s].name, scene_mean(s, TEST, BENCH_POLYS), scene_mean(s, TEST, BENCH_NATIVE),
                scene_mean(s, TEST, BENCH_REST), scene_mean(s, TEST, BENCH_TILES), scene_mean(s, TEST, BENCH_SEQS),
                scene_mean(s, TEST, BENCH_ELEMS), scene_mean(s, TEST, BENCH_SPRITES), kept[s], kept[s] + dropped[s],
                count[s][TEST][BENCH_FRAME], why);
}

/* a pair's test slice ended: keep it or not, then the step's end moves to the next test's control slices */
static void pair_done(int s)
{
    const int p = pairs_done & 1;
    ++pairs_done;
    if (pair_count[p][CONTROL][BENCH_FRAME] == 0u || pair_count[p][TEST][BENCH_FRAME] == 0u || !same_scene(p, s)) {
        ++dropped[s];
    } else {
        ++kept[s];
        for (int side = 0; side < 2; ++side) {
            for (int m = 0; m < BENCH_METRICS; ++m) {
                sum[s][side][m] += pair_sum[p][side][m];
                count[s][side][m] += pair_count[p][side][m];
            }
            for (int m = 0; m < BENCH_MARKERS; ++m) {
                scene[s][side][m] += pair_scene[p][side][m];
                scenes[s][side][m] += pair_scenes[p][side][m];
            }
        }
    }
    memset(pair_sum[p], 0, sizeof(pair_sum[p]));
    memset(pair_count[p], 0, sizeof(pair_count[p]));
    memset(pair_scene[p], 0, sizeof(pair_scene[p]));
    memset(pair_scenes[p], 0, sizeof(pair_scenes[p]));
    if (pairs_done < PAIRS) {
        return;
    }
    pairs_done = 0;
    log_step(s);
    int next = s + 1;
    while (next < STEPS && steps[next].base < 0) {
        ++next;
    }
    if (next == STEPS) {
        next = 0;
        while (steps[next].base < 0) {
            ++next;
        }
        ++cycles;
        log_present("bench: ---- cycle %d done: every cycle so far averaged (ms each; each test against its base's "
                    "slices beside it) ----",
                    cycles);
        for (int t = 0; t < STEPS; ++t) {
            if (steps[t].base >= 0) {
                log_step(t);
            }
        }
    }
    cursor = next * 2;
}

void khdays_bench_frame(void)
{
    const uint64_t now = armGetSystemTick();
    if (!khdays_switch_settings()->hd_bench) {
        return;
    }
    if (last_tick != 0u && now - last_tick < 19200000u / 5u) { /* a pause (a load, a menu) left out */
        khdays_bench_add(BENCH_FRAME, (double)(now - last_tick) * 1000.0 / 19200000.0);
    }
    last_tick = now;
    if (++frame_in_slice < SLICE) {
        return;
    }
    frame_in_slice = 0;
    if ((cursor & 1) == 0) {
        ++cursor; /* the control's slice done: the test's */
        return;
    }
    --cursor; /* the pair done: the next pair's control slice (the next test's when this one's pairs are done) */
    pair_done(cursor >> 1);
}
