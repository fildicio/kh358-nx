/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gpu_overlap's proof (port/host/switch/overlap_switch.c): with the next frame's HD sync and submits run while the
 * last picture still draws, nothing the picture reads is written before it ends -- so the pixels are the ones the
 * serial order (wait the picture, then sync and submit) makes -- and the CPU waits only when it must.
 *
 * The model follows hd_frame's order with gpu_overlap on: the HD sync's writes (an entry or texels of an id, now and
 * then forget_all / a new block) each behind khdays_overlap_guard(_all); seq_gpu's pass behind guard_all; the 2D's and
 * the 3D's submits waiting khdays_overlap_fence on their queues; the CPU's wait for the picture (idle, which settles);
 * then the next picture armed with random shapes (KOF_IMAGE ones naming ids, some past KHDAYS_OVERLAP_IDS). The test
 * keeps its own copy of what the picture reads (its own scan of the shapes) and flags a race: a write to a read id, or
 * a whole-block change, or a 2D/3D submit with no fence, while the picture is running.
 *
 *     cc -O2 -std=c11 -I port/host/switch -o build/tests/overlap_test \
 *        tools/tests/overlap_test.c port/host/switch/overlap_switch.c
 *     build/tests/overlap_test         # PASS: no race, no needless wait
 *     for s in 1 2 3 4; do cc -O2 -std=c11 -DKHDAYS_OVERLAP_SABOTAGE=$s -I port/host/switch \
 *        -o build/tests/overlap_sab$s tools/tests/overlap_test.c port/host/switch/overlap_switch.c && \
 *        build/tests/overlap_sab$s; done   # each must FAIL (exit 1) */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "overlap_switch.h"
#include "../../gfx/onescreen.h"

#define FRAMES 20000
#define MAX_SHAPES 12
#define FEW_IDS 48u /* ids drawn from 0..47 so the picture's and the sync's often meet */

static uint32_t seed = 0x2468aceu;
static uint32_t rnd(uint32_t n)
{
    seed = seed * 1664525u + 1013904223u;
    return (seed >> 8) % n;
}

static int running;           /* the picture on the GPU, not waited */
static int fence_token;       /* the picture's fence (its address is what the helper hands back) */
static uint8_t reads[FEW_IDS]; /* the test's own copy of what it reads */
static int reads_every;       /* it names an id past the set */
static unsigned races, needless, waits, fence_wrong;

static int wait_picture(void) /* khdays_onescreen_nx_idle's part: the fence waited, then settled */
{
    ++waits;
    running = 0;
    khdays_overlap_settled();
    return 1;
}

static int reads_id(uint32_t id)
{
    return reads_every || (id < FEW_IDS && reads[id]);
}

static void hd_write(uint32_t id)
{
    const int was = running;
    const unsigned before = waits;
    khdays_overlap_guard(id);
    if (running && reads_id(id)) {
        ++races; /* the picture may read the new entry or texels */
    }
    if (waits != before && was && !reads_id(id)) {
        ++needless;
    }
}

static void hd_whole(void)
{
    khdays_overlap_guard_all();
    if (running) {
        ++races; /* every entry, the white word, or the block itself changed under it */
    }
}

static void submit(void) /* the 2D's or the 3D's queue: it writes images the picture reads */
{
    const void *fence = khdays_overlap_fence();
    if (running && fence == NULL) {
        ++races;
    }
    if (running && fence != &fence_token) {
        fence_wrong += fence != NULL;
    }
}

int main(void)
{
    static uint32_t shapes[MAX_SHAPES * KO_WORDS];
    unsigned guarded = 0;
    /* off: nothing armed, nothing waits */
    if (!khdays_overlap_guard(3) || !khdays_overlap_guard_all() || khdays_overlap_fence() != NULL || waits != 0) {
        printf("FAIL: the rule waited with nothing armed\n");
        return 1;
    }
    for (int frame = 0; frame < FRAMES; ++frame) {
        /* the HD sync: places, refills, entries; now and then the whole block */
        const uint32_t ops = rnd(8);
        for (uint32_t k = 0; k < ops; ++k) {
            const uint32_t pick = rnd(100);
            if (pick < 2) {
                hd_whole();
            } else {
                hd_write(pick < 4 ? FEW_IDS + rnd(1000) : rnd(FEW_IDS)); /* an id no shape names, or a near one */
                ++guarded;
            }
        }
        if (rnd(4) == 0) {
            hd_whole(); /* seq_gpu's pass writes HD places through its own queue */
        }
        if (rnd(3) != 0) {
            submit(); /* the 2D (reuse2d may skip it) */
        }
        if (rnd(5) != 0) {
            submit(); /* the 3D */
        }
        if (running) {
            wait_picture(); /* hd_frame: idle before the picture's own buffers are written */
        }
        /* the next picture: random shapes, some naming images */
        {
            const int n = (int)rnd(MAX_SHAPES + 1);
            memset(shapes, 0, sizeof(shapes));
            memset(reads, 0, sizeof(reads));
            reads_every = 0;
            for (int i = 0; i < n; ++i) {
                uint32_t *s = shapes + (size_t)i * KO_WORDS;
                s[KO_FLAGS] = rnd(3) == 0 ? KOF_IMAGE | rnd(2) : KOF_LOWER * rnd(2);
                s[KO_KEYS] = rnd(50) == 0 ? KHDAYS_OVERLAP_IDS + rnd(100) : rnd(FEW_IDS);
                if (s[KO_FLAGS] & KOF_IMAGE) {
                    if (s[KO_KEYS] >= FEW_IDS) {
                        reads_every = 1;
                    } else {
                        reads[s[KO_KEYS]] = 1;
                    }
                }
            }
            khdays_overlap_arm(shapes, n, &fence_token, wait_picture);
            running = 1;
        }
    }
    printf("%d frames, %u HD writes: %u races, %u needless waits, %u wrong fences, %u CPU waits (%u by the guards)\n",
           FRAMES, guarded, races, needless, fence_wrong, waits, khdays_overlap_waits());
    if (races != 0 || needless != 0 || fence_wrong != 0) {
        printf("FAIL\n");
        return 1;
    }
    printf("PASS\n");
    return 0;
}
