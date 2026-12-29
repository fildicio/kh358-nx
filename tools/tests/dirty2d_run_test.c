/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* hd_2d_dirty with hd_2d_reuse (compose2d_deko3d.c's wiring, khdays_dirty2d_step's plan): a CPU model of
 * one engine's `pre` (each DS dot's verdict, 3D bits, kept bit and first place's colour) and `out` (its
 * scale x scale places) through the compose's passes as the Switch dispatches them:
 *   - the whole dots pass, hd_2d_reuse's flag on: a PRE_EACH dot whose verdict, 3D bits and FIRST place's
 *     colour match the compose before's is kept (bit 2), its other places not compared;
 *   - hd_2d_dirty: the 3D-only dots pass over the screen (the 3D changed), then the rectangle's dots pass
 *     (reuse off), then the pixels pass over the rectangle (or the screen, after the 3D-only pass).
 *   - engine A's 2D unchanged: the 3D-only form (part bit 27) over the screen, then the pixels pass;
 *   - nothing changed: no compose at all (engine_same), unless a true whole compose is owed.
 * Busy stretches change the 2D in a small rectangle (a dialogue's text and fades), some a place other than
 * the first (reuse's blind spot), some the 3D's bits too; still stretches (the player standing) change only
 * the 3D's bits, or nothing. The claim: a pixel left wrong is right again within
 * KHDAYS_DIRTY2D_FULL_EVERY composes -- hd_2d_reuse's bound -- and at the latest the frame after the
 * picture goes still.
 *
 *     cc -O2 -std=c11 -I port/host/switch -o dirty2d_run_test tools/tests/dirty2d_run_test.c \
 *        port/host/switch/dirty2d.c -lm
 *     ./dirty2d_run_test            # PASS
 *     ./dirty2d_run_test sabotage   # reuse's whole compose done in part (the runs apart): caught
 *     ./dirty2d_run_test sabotage2  # bit 27 kept through the whole compose, a still picture skipped: caught
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dirty2d.h"

#define DW 64
#define DH 48
#define N 2
#define PLACES (N * N)
enum { PRE_EACH = 0, PRE_SAME = 1 };

static uint32_t rnd_state = 1u;
static uint32_t rn(uint32_t n)
{
    rnd_state = rnd_state * 1664525u + 1013904223u;
    return (rnd_state >> 8) % n;
}

/* the truth: what a whole compose makes of this frame */
static uint32_t t_verdict[DH][DW], t_bits[DH][DW], t_place[DH][DW][PLACES];
/* the GPU's images */
static uint32_t pre_v[DH][DW], pre_c6[DH][DW], out[DH][DW][PLACES];
static int wrong_for[DH][DW];

/* the first plan, compose2d_deko3d.c as it was: the two runs apart */
static uint32_t old_step(KhdaysDirty2dRun *run, const KhdaysDirty2dStep *s, int *part, int *keep3d)
{
    *keep3d = s->keep3d;
    run->owed = 0;
    const uint32_t flags = s->clean && s->reuse && run->reuse_ok && run->reuse_scale == s->scale &&
                                   run->reuse_age + 1u < KHDAYS_DIRTY2D_FULL_EVERY
                               ? 1u
                               : 0u;
    run->reuse_ok = s->clean;
    run->reuse_scale = s->scale;
    run->reuse_age = flags ? run->reuse_age + 1u : 0u;
    *part = s->clean && s->dirty && !s->bands && run->part_ok && run->part_scale == s->scale &&
            run->part_sig == s->sig && run->part_age + 1u < KHDAYS_DIRTY2D_FULL_EVERY && s->why == DIRTY2D_PART;
    run->part_ok = s->clean;
    run->part_scale = s->scale;
    run->part_sig = s->sig;
    run->part_age = *part ? run->part_age + 1u : 0u;
    return flags;
}

/* the second (e197940d): reuse's whole compose never in part, but bit 27 left on and a still picture skipped */
static uint32_t old_step2(KhdaysDirty2dRun *run, const KhdaysDirty2dStep *s, int *part, int *keep3d)
{
    const uint32_t flags = s->clean && s->reuse && run->reuse_ok && run->reuse_scale == s->scale &&
                                   run->reuse_age + 1u < KHDAYS_DIRTY2D_FULL_EVERY
                               ? 1u
                               : 0u;
    *part = s->clean && s->dirty && !s->bands && !(s->reuse && !flags) && run->part_ok &&
            run->part_scale == s->scale && run->part_sig == s->sig &&
            run->part_age + 1u < KHDAYS_DIRTY2D_FULL_EVERY && s->why == DIRTY2D_PART;
    *keep3d = s->keep3d;
    run->owed = 0;
    run->reuse_ok = s->clean;
    run->reuse_scale = s->scale;
    run->reuse_age = flags ? run->reuse_age + 1u : 0u;
    run->part_ok = s->clean;
    run->part_scale = s->scale;
    run->part_sig = s->sig;
    run->part_age = *part ? run->part_age + 1u : 0u;
    return flags;
}

static void dot_pass(int x, int y, uint32_t flags)
{
    const uint32_t v = t_verdict[y][x] | t_bits[y][x] << 8, c6 = t_place[y][x][0];
    uint32_t w = v;
    if (flags && t_verdict[y][x] == PRE_EACH && (pre_v[y][x] & ~4u) == v && pre_c6[y][x] == c6) {
        w |= 4u;
    }
    pre_v[y][x] = w;
    pre_c6[y][x] = c6;
}

static void dot_pass_3d_only(int x, int y)
{
    if (((pre_v[y][x] >> 8) & 0x3fu) == t_bits[y][x]) {
        pre_v[y][x] |= 4u;
        return;
    }
    dot_pass(x, y, 0u);
}

static void pixel_pass(int x, int y)
{
    if (pre_v[y][x] & 4u) {
        return;
    }
    for (int k = 0; k < PLACES; ++k) {
        out[y][x][k] = (pre_v[y][x] & 3u) == PRE_SAME ? pre_c6[y][x] : t_place[y][x][k];
    }
}

/* gpu2d_settle: 80 frames of a cursor blinking every BLINK frames and nothing else (the Moogle shop), then the frames
 * above; `composes' counts the owed ones at a still picture */
enum { BLINK = 5 };
static int blink_scene, idle_composes;
static int run(int sabotage, int frames, int verbose)
{
    KhdaysDirty2dRun r;
    int worst = 0, parts = 0, wholes = 0, still3d = 0, skipped = 0;
    memset(&r, 0, sizeof(r));
    rnd_state = 7u;
    for (int y = 0; y < DH; ++y) {
        for (int x = 0; x < DW; ++x) {
            t_verdict[y][x] = rn(4) == 0 ? PRE_SAME : PRE_EACH;
            t_bits[y][x] = rn(64);
            for (int k = 0; k < PLACES; ++k) {
                t_place[y][x][k] = t_verdict[y][x] == PRE_SAME && k ? t_place[y][x][0] : 1u + rn(1000);
            }
            pre_v[y][x] = 0xdeadu;
            pre_c6[y][x] = 0;
            memset(out[y][x], 0, sizeof(out[y][x]));
            wrong_for[y][x] = 0;
        }
    }
    for (int f = 0; f < frames; ++f) {
        /* 40 frames busy, then 40 still: of those, the first half the 3D moving, the rest nothing */
        const int phase = f % 80, still = blink_scene ? f % BLINK != 0 : phase >= 40,
                  only3d = !blink_scene && still && phase < 60;
        /* the 2D changes in a rectangle: some dots' first place, some only another place */
        const int x0 = (int)rn(DW / 8) * 8, y0 = (int)rn(DH / 8) * 8, wide = 8 + (int)rn(2) * 8;
        const int x1 = x0 + wide > DW ? DW : x0 + wide;
        const int y1 = y0 + 8;
        for (int c = 0; c < (still ? 0 : 6); ++c) {
            const int x = x0 + (int)rn((uint32_t)(x1 - x0)), y = y0 + (int)rn((uint32_t)(y1 - y0));
            if (t_verdict[y][x] == PRE_EACH) {
                t_place[y][x][rn(2) ? 0 : 1 + rn(PLACES - 1)] = 1u + rn(1000);
            } else {
                const uint32_t c = t_place[y][x][0] + 1u;
                for (int k = 0; k < PLACES; ++k) {
                    t_place[y][x][k] = c;
                }
            }
        }
        /* now and then the 3D's bits move under some dots too */
        const int moved3d = only3d || (!still && rn(4) == 0);
        if (moved3d) {
            for (int c = 0; c < 20; ++c) {
                t_bits[rn(DH)][rn(DW)] = rn(64);
            }
        }
        /* nothing changed: engine_same skips the compose, unless one is owed (compose2d_deko3d.c's idle) */
        const int idle = still && !only3d;
        const int due = khdays_dirty2d_idle(&r, idle);
        idle_composes += due;
        if (idle && (sabotage || !due)) {
            ++skipped;
        } else {
        const KhdaysDirty2dStep s = {1, 1, 1, 0, N, 0x40u, rn(10) == 0 ? DIRTY2D_HEAD : DIRTY2D_PART,
                                     still, idle};
        int part, keep3d;
        const uint32_t flags = sabotage == 1   ? old_step(&r, &s, &part, &keep3d)
                               : sabotage == 2 ? old_step2(&r, &s, &part, &keep3d)
                                               : khdays_dirty2d_step(&r, &s, &part, &keep3d);
        if (part) {
            ++parts;
            for (int y = 0; y < DH; ++y) {
                for (int x = 0; x < DW; ++x) {
                    if (moved3d) {
                        dot_pass_3d_only(x, y);
                    }
                }
            }
            for (int y = y0; y < y1; ++y) {
                for (int x = x0; x < x1; ++x) {
                    dot_pass(x, y, 0u);
                }
            }
            for (int y = moved3d ? 0 : y0; y < (moved3d ? DH : y1); ++y) {
                for (int x = moved3d ? 0 : x0; x < (moved3d ? DW : x1); ++x) {
                    pixel_pass(x, y);
                }
            }
        } else {
            ++wholes;
            still3d += keep3d;
            for (int y = 0; y < DH; ++y) {
                for (int x = 0; x < DW; ++x) {
                    if (keep3d) {
                        dot_pass_3d_only(x, y); /* the 2D the compose before's: bit 27 */
                    } else {
                        dot_pass(x, y, flags);
                    }
                }
            }
            for (int y = 0; y < DH; ++y) {
                for (int x = 0; x < DW; ++x) {
                    pixel_pass(x, y);
                }
            }
        }
        }
        for (int y = 0; y < DH; ++y) {
            for (int x = 0; x < DW; ++x) {
                const int wrong = memcmp(out[y][x], t_place[y][x], sizeof(out[y][x])) != 0;
                wrong_for[y][x] = wrong ? wrong_for[y][x] + 1 : 0;
                if (wrong_for[y][x] > worst) {
                    worst = wrong_for[y][x];
                }
            }
        }
    }
    if (verbose) {
        printf("%s: %d frames (%d in part, %d whole of which %d by bit 27, %d skipped): a pixel wrong for "
               "at most %d frames in a row (bound %u)\n",
               sabotage == 1 ? "the first plan" : sabotage == 2 ? "e197940d's plan" : "khdays_dirty2d_step",
               frames, parts, wholes, still3d, skipped, worst, KHDAYS_DIRTY2D_FULL_EVERY);
    }
    /* settle 1: as it was; else the still frames it waits more, or twice them where nothing settles */
    return worst > (int)(KHDAYS_DIRTY2D_FULL_EVERY + (khdays_dirty2d_settle > 1u ? 2u * khdays_dirty2d_settle : 0u));
}

int main(int argc, char **argv)
{
    if (argc > 1 && (strcmp(argv[1], "sabotage") == 0 || strcmp(argv[1], "sabotage2") == 0)) {
        const int failed = run(strcmp(argv[1], "sabotage") == 0 ? 1 : 2, 2000, 1);
        printf("%s\n", failed ? "SABOTAGE CAUGHT" : "SABOTAGE MISSED");
        return failed ? 0 : 1;
    }
    int failed = 0;
    int composes[2];
    for (int k = 0; k < 2; ++k) {
        khdays_dirty2d_set_settle(k ? 12u : 1u);
        blink_scene = 0;
        failed |= run(0, 4000, 1);
        blink_scene = 1;
        idle_composes = 0;
        failed |= run(0, 4000, 1);
        composes[k] = idle_composes;
    }
    printf("a blinking cursor, 4000 frames: %d whole composes at a still picture, %d with gpu2d_settle 12\n", composes[0], composes[1]);
    failed |= composes[1] * 3 > composes[0];
    printf("%s\n", failed ? "FAIL" : "PASS");
    return failed;
}
