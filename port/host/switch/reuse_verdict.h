/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* reuse_verdict: engine_same's decision (compose2d_deko3d.c) as pure C -- the tests' failed ones, in
 * the order engine_same ran them, become the verdict: not reusable if ANY test failed (the early
 * returns' behaviour, kept honest by this test), `why` the FIRST failure (the order is the returns'
 * order), and hd_only the pictures' test the only one (gpu2d_dirty's rectangle trigger).
 * Pure C, no GPU: tools/tests/reuse_verdict_test.c checks it (and its sabotage must FAIL it).
 *     cc -O2 -std=c11 -o build/tests/reuse_verdict tools/tests/reuse_verdict_test.c
 *     cc -O2 -std=c11 -DREUSE_VERDICT_SABOTAGE -o build/tests/reuse_verdict_sab \
 *        tools/tests/reuse_verdict_test.c                            # FAIL (exit 1)
 * or tools/tests/reuse_verdict_test.sh, which does both and says which it expects. */
#ifndef KHDAYS_REUSE_VERDICT_H
#define KHDAYS_REUSE_VERDICT_H

#include <stdint.h>

/* hd_2d census: why an engine's image could not be reused whole, the first failed test of engine_same */
enum {
    WHY_SAME,
    WHY_STILL,
    WHY_SHAPE,
    WHY_3D,
    WHY_HD,
    WHY_BG_PAGES,
    WHY_OBJ_PAGES,
    WHY_OTHER_PAGES,
    WHY_HD_PAGES,
    WHY_BANDS,
    WHY_DESC_HEAD,
    WHY_DESC_LAYERS,
    WHY_DESC_WINDOWS,
    WHY_DESC_SPRITES,
    WHY_DESC_REST,
    WHYS
};

typedef struct KhdaysReuseVerdict {
    int same;           /* 1: the image is reusable */
    int why;            /* the first failed test (WHY_*), WHY_SAME when none failed */
    int hd_only;        /* WHY_HD the only failed test: only the elements' pictures changed */
    uint32_t fail_mask; /* every failed test's bit (1u << WHY_*): the census's combinations */
} KhdaysReuseVerdict;

/* The tests that failed, each its WHY_* in the order engine_same ran them (no duplicates): the first
 * decides `why`, the set decides the rest. */
static inline KhdaysReuseVerdict khdays_reuse_verdict(const int *fails, int n)
{
    KhdaysReuseVerdict v;
    v.fail_mask = 0u;
    v.why = WHY_SAME;
    for (int k = 0; k < n; ++k) {
        if (v.fail_mask == 0u) {
            v.why = fails[k];
        }
        v.fail_mask |= 1u << fails[k];
    }
#ifdef REUSE_VERDICT_SABOTAGE
    /* the bug this test guards (feedback #2, 12 Dec): engine_same's early returns removed and its
     * tail left as it was -- only the HD, bands and desc failures still refuse the reuse, so a shape,
     * 3D or page-only change falls through to "reused whole" (the game shows a stale 2D picture) */
    v.same = (v.fail_mask & ~((1u << WHY_SHAPE) | (1u << WHY_3D) | (1u << WHY_BG_PAGES) | (1u << WHY_OBJ_PAGES) |
                              (1u << WHY_OTHER_PAGES) | (1u << WHY_HD_PAGES))) == 0u;
#else
    v.same = v.fail_mask == 0u;
#endif
    v.hd_only = !v.same && v.fail_mask == (1u << WHY_HD);
    return v;
}

/* BGPART (gpu2d_bgpart): the trigger as pure C (tools/tests/bgpart2d_test.c's): only the BG pages
 * changed -- fail_mask exactly WHY_BG_PAGES (the shape, the 3D, the pictures, every other page and
 * the description's words all the same: only the BG memory's versions moved) -- in a scene that may
 * take a bounded compose. The tutorial and the movie scenes compose whole whatever changes (their
 * panels and frames are no HUD pieces; 06ce62f7's lesson, kept by this test). `why_not` names the
 * decline: 0 the rectangle may join the dirty union, 1 not a BG-pages-only change, 2 the tutorial,
 * 3 a movie. */
typedef struct KhdaysBgpartVerdict {
    int candidate;
    int why_not;
} KhdaysBgpartVerdict;

static inline KhdaysBgpartVerdict khdays_bgpart_verdict(uint32_t fail_mask, int tutorial, int movie)
{
    KhdaysBgpartVerdict v;
    v.why_not = fail_mask != (1u << WHY_BG_PAGES) ? 1 : tutorial ? 2 : movie ? 3 : 0;
    v.candidate = v.why_not == 0;
    return v;
}

#endif
