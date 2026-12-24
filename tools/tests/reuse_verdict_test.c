/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* engine_same's verdict (port/host/switch/reuse_verdict.h): the reuse decision as the early returns
 * made it -- not reusable if ANY test failed (a shape, 3D or page-only change must NEVER read "reused
 * whole": the game would show a stale 2D picture), `why` the first failed test in the returns' order,
 * and hd_only only when WHY_HD is the sole failure (gpu2d_dirty's rectangle trigger). Then
 * -DREUSE_VERDICT_SABOTAGE (the early-return flow removed, its tail left as it was: feedback #2's
 * bug) must FAIL it:
 *     cc -O2 -std=c11 -o build/tests/reuse_verdict tools/tests/reuse_verdict_test.c && \
 *        ./build/tests/reuse_verdict                                     # PASS
 *     cc -O2 -std=c11 -DREUSE_VERDICT_SABOTAGE -o build/tests/reuse_verdict_sab \
 *        tools/tests/reuse_verdict_test.c && ./build/tests/reuse_verdict_sab     # FAIL (exit 1)
 * or tools/tests/reuse_verdict_test.sh, which does both and says which it expects. */
#include <stdio.h>

#include "../../port/host/switch/reuse_verdict.h"

static int failures;

#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            if (failures < 20) {                                                                                       \
                fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                           \
            }                                                                                                          \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

/* The verdict of the tests `fails` (their WHY_* in the order engine_same ran them) */
static KhdaysReuseVerdict verdict(const int *fails, int n)
{
    return khdays_reuse_verdict(fails, n);
}

static void one(const char *name, int fail, int same, int why, int hd_only)
{
    const KhdaysReuseVerdict v = verdict(&fail, 1);
    if (v.same != same || v.why != why || v.hd_only != hd_only) {
        if (failures < 20) {
            fprintf(stderr, "FAIL %s: same %d (want %d), why %d (want %d), hd_only %d (want %d)\n", name, v.same,
                    same, v.why, why, v.hd_only, hd_only);
        }
        ++failures;
    }
}

int main(void)
{
    /* nothing failed: reused whole */
    {
        const KhdaysReuseVerdict v = verdict(NULL, 0);
        CHECK(v.same == 1);
        CHECK(v.why == WHY_SAME);
        CHECK(v.hd_only == 0);
        CHECK(v.fail_mask == 0u);
    }
    /* each single test's verdict: 0, the test's own why, no hd_only (the page-only cases are the
     * regression: with the early returns removed they fell through to "reused whole") */
    one("shape", WHY_SHAPE, 0, WHY_SHAPE, 0);
    one("3D", WHY_3D, 0, WHY_3D, 0);
    one("BG pages", WHY_BG_PAGES, 0, WHY_BG_PAGES, 0);
    one("OBJ pages", WHY_OBJ_PAGES, 0, WHY_OBJ_PAGES, 0);
    one("ext/VRAM pages", WHY_OTHER_PAGES, 0, WHY_OTHER_PAGES, 0);
    one("HD pages", WHY_HD_PAGES, 0, WHY_HD_PAGES, 0);
    one("bands", WHY_BANDS, 0, WHY_BANDS, 0);
    one("desc head", WHY_DESC_HEAD, 0, WHY_DESC_HEAD, 0);
    one("desc layers", WHY_DESC_LAYERS, 0, WHY_DESC_LAYERS, 0);
    one("desc windows", WHY_DESC_WINDOWS, 0, WHY_DESC_WINDOWS, 0);
    one("desc sprites", WHY_DESC_SPRITES, 0, WHY_DESC_SPRITES, 0);
    one("desc rest", WHY_DESC_REST, 0, WHY_DESC_REST, 0);
    /* HD only: not reusable, its rectangle's trigger */
    {
        const int f[] = {WHY_HD};
        const KhdaysReuseVerdict v = verdict(f, 1);
        CHECK(v.same == 0);
        CHECK(v.why == WHY_HD);
        CHECK(v.hd_only == 1);
        CHECK(v.fail_mask == (1u << WHY_HD));
    }
    /* the first failure decides `why`, the set decides the rest (the returns' order) */
    {
        const int f[] = {WHY_HD, WHY_BG_PAGES};
        const KhdaysReuseVerdict v = verdict(f, 2);
        CHECK(v.same == 0);
        CHECK(v.why == WHY_HD); /* HD ran first */
        CHECK(v.hd_only == 0);
        CHECK(v.fail_mask == ((1u << WHY_HD) | (1u << WHY_BG_PAGES)));
    }
    {
        const int f[] = {WHY_BG_PAGES, WHY_HD};
        const KhdaysReuseVerdict v = verdict(f, 2);
        CHECK(v.same == 0);
        CHECK(v.why == WHY_BG_PAGES); /* the page test ran first */
        CHECK(v.hd_only == 0);
    }
    {
        const int f[] = {WHY_SHAPE, WHY_3D, WHY_HD, WHY_BANDS, WHY_DESC_REST};
        const KhdaysReuseVerdict v = verdict(f, 5);
        CHECK(v.same == 0);
        CHECK(v.why == WHY_SHAPE);
        CHECK(v.hd_only == 0);
        CHECK(v.fail_mask == ((1u << WHY_SHAPE) | (1u << WHY_3D) | (1u << WHY_HD) | (1u << WHY_BANDS) |
                              (1u << WHY_DESC_REST)));
    }
    if (failures != 0) {
        fprintf(stderr, "reuse_verdict_test: %d FAILURES\n", failures);
        return 1;
    }
    printf("reuse_verdict_test: PASS\n");
    return 0;
}
