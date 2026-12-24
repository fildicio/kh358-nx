/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gpu2d_dirty's rectangle (port/host/switch/gpu2d_dirty.c, gpu2d_dirty.h): the dots a compose must
 * write again when only some elements' HD pictures changed. Checked here against the place test
 * itself (kd_element_texel: dot x shows it when x + 1 > ex and x < ex + ew): every changed element's
 * old and new dots must be inside the rectangle (a moved or vanished one ghosts otherwise), the
 * rectangle must be 8-aligned and no bigger than the union needs, and one over 60% of the screen must
 * fall back to a whole compose. Then -DGPU2D_DIRTY_SABOTAGE (the old place left out) must FAIL it:
 *     cc -O2 -std=c11 -o build/tests/gpu2d_dirty tools/tests/gpu2d_dirty_test.c \
 *        port/host/switch/gpu2d_dirty.c -lm && ./build/tests/gpu2d_dirty          # PASS
 *     cc -O2 -std=c11 -DGPU2D_DIRTY_SABOTAGE -o build/tests/gpu2d_dirty_sab \
 *        tools/tests/gpu2d_dirty_test.c port/host/switch/gpu2d_dirty.c -lm && \
 *        ./build/tests/gpu2d_dirty_sab                                            # FAIL (exit 1)
 * or tools/tests/gpu2d_dirty_test.sh, which does both and says which it expects. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../port/host/switch/gpu2d_dirty.h"

static int fails;

static void fail(const char *what, const char *why)
{
    ++fails;
    printf("FAIL %s: %s\n", what, why);
}

/* the expected rectangle, from the rules alone (a second reading of gpu2d_dirty.h's contract) */
static int expect_rect(const KhdaysGpu2dDirtyEl *was, uint32_t was_n, const KhdaysGpu2dDirtyEl *now,
                       uint32_t now_n, int mosaic, KhdaysGpu2dDirtyRect *rect)
{
    int x0 = GPU2D_DIRTY_DW, y0 = GPU2D_DIRTY_DH, x1 = 0, y1 = 0, any = 0;
    const uint32_t top = was_n > now_n ? was_n : now_n;
    rect->x0 = rect->y0 = rect->x1 = rect->y1 = 0;
    for (uint32_t k = 0; k < top; ++k) {
        const KhdaysGpu2dDirtyEl *side[2] = {k < was_n ? &was[k] : NULL, k < now_n ? &now[k] : NULL};
        int changed = side[0] == NULL || side[1] == NULL;
        if (!changed) {
            changed = side[0]->image != side[1]->image || side[0]->fills != side[1]->fills ||
                      memcmp(&side[0]->x, &side[1]->x, 4 * sizeof(float)) != 0;
        }
        for (int s = 0; s < 2 && changed; ++s) {
            const KhdaysGpu2dDirtyEl *el = side[s];
            float ex, ey, ew, eh;
            int ax0, ay0, ax1, ay1;
            if (el == NULL) {
                continue;
            }
            ex = el->x, ey = el->y, ew = el->w, eh = el->h;
            if (!isfinite(ex) || !isfinite(ey) || !isfinite(ew) || !isfinite(eh)) {
                return 1;
            }
            if (ew <= 0.0f || eh <= 0.0f || ex > 4096.0f || ey > 4096.0f || ex + ew < -4096.0f ||
                ey + eh < -4096.0f) {
                continue;
            }
            ax0 = (int)floorf(ex) - 1, ay0 = (int)floorf(ey) - 1;
            ax1 = (int)ceilf(ex + ew) + 1, ay1 = (int)ceilf(ey + eh) + 1;
            if (ax0 < 0) ax0 = 0;
            if (ay0 < 0) ay0 = 0;
            if (ax1 > GPU2D_DIRTY_DW) ax1 = GPU2D_DIRTY_DW;
            if (ay1 > GPU2D_DIRTY_DH) ay1 = GPU2D_DIRTY_DH;
            if (ax1 <= ax0 || ay1 <= ay0) {
                continue;
            }
            if (!any || ax0 < x0) x0 = ax0;
            if (!any || ay0 < y0) y0 = ay0;
            if (!any || ax1 > x1) x1 = ax1;
            if (!any || ay1 > y1) y1 = ay1;
            any = 1;
        }
    }
    if (any && mosaic) {
        x0 -= 16, y0 -= 16, x1 += 16, y1 += 16;
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > GPU2D_DIRTY_DW) x1 = GPU2D_DIRTY_DW;
        if (y1 > GPU2D_DIRTY_DH) y1 = GPU2D_DIRTY_DH;
    }
    if (any) {
        rect->x0 = x0 & ~7, rect->y0 = y0 & ~7;
        rect->x1 = (x1 + 7) & ~7, rect->y1 = (y1 + 7) & ~7;
    }
    if ((int64_t)(rect->x1 - rect->x0) * (rect->y1 - rect->y0) * 5 >
        (int64_t)GPU2D_DIRTY_DW * GPU2D_DIRTY_DH * 3) {
        rect->x0 = rect->y0 = rect->x1 = rect->y1 = 0;
        return 1;
    }
    return 0;
}

/* the place test itself: the dots el can show on */
static void covers_el(const char *what, const KhdaysGpu2dDirtyEl *el, const KhdaysGpu2dDirtyRect *r,
                      const char *side)
{
    if (!isfinite(el->x) || !isfinite(el->y) || !isfinite(el->w) || !isfinite(el->h) || el->w <= 0.0f ||
        el->h <= 0.0f) {
        return;
    }
    for (int y = -1; y <= GPU2D_DIRTY_DH; ++y) {
        for (int x = -1; x <= GPU2D_DIRTY_DW; ++x) {
            if ((float)x + 1.0f > el->x && (float)x < el->x + el->w && (float)y + 1.0f > el->y &&
                (float)y < el->y + el->h) {
                if (x < r->x0 || x >= r->x1 || y < r->y0 || y >= r->y1) {
                    char why[120];
                    snprintf(why, sizeof(why), "%s place's dot (%d, %d) outside [%d, %d) x [%d, %d)", side,
                             x, y, r->x0, r->x1, r->y0, r->y1);
                    fail(what, why);
                    return;
                }
            }
        }
    }
}

static void check(const char *what, const KhdaysGpu2dDirtyEl *was, uint32_t was_n,
                  const KhdaysGpu2dDirtyEl *now, uint32_t now_n, int mosaic)
{
    KhdaysGpu2dDirtyRect r, want;
    char why[120];
    const int was_fails = fails;
    const int whole = khdays_gpu2d_dirty_rect(was, was_n, now, now_n, mosaic, &r);
    const int want_whole = expect_rect(was, was_n, now, now_n, mosaic, &want);
    if (whole != want_whole) {
        snprintf(why, sizeof(why), "returned %s, expected %s", whole ? "whole" : "a rectangle",
                 want_whole ? "whole" : "a rectangle");
        fail(what, why);
        return;
    }
    if (whole) {
        printf("ok   %s: whole screen\n", what);
        return;
    }
    if (r.x0 != want.x0 || r.y0 != want.y0 || r.x1 != want.x1 || r.y1 != want.y1) {
        snprintf(why, sizeof(why), "rect [%d, %d) x [%d, %d), expected [%d, %d) x [%d, %d)", r.x0, r.x1,
                 r.y0, r.y1, want.x0, want.x1, want.y0, want.y1);
        fail(what, why);
    }
    if ((r.x0 | r.y0 | r.x1 | r.y1) & 7) {
        fail(what, "corners not multiples of 8");
    }
    if (r.x0 < 0 || r.y0 < 0 || r.x1 > GPU2D_DIRTY_DW || r.y1 > GPU2D_DIRTY_DH) {
        fail(what, "rectangle outside the screen");
    }
    for (uint32_t k = 0; k < (was_n > now_n ? was_n : now_n); ++k) {
        const KhdaysGpu2dDirtyEl *wk = k < was_n ? &was[k] : NULL, *nk = k < now_n ? &now[k] : NULL;
        int changed = wk == NULL || nk == NULL;
        if (!changed) {
            changed = wk->image != nk->image || wk->fills != nk->fills ||
                      memcmp(&wk->x, &nk->x, 4 * sizeof(float)) != 0;
        }
        if (!changed) {
            continue;
        }
        if (wk != NULL) {
            covers_el(what, wk, &r, "old");
        }
        if (nk != NULL) {
            covers_el(what, nk, &r, "new");
        }
    }
    if (fails == was_fails) {
        printf("ok   %s: [%d, %d) x [%d, %d)\n", what, r.x0, r.x1, r.y0, r.y1);
    }
}

/* the 3D's changed rectangle (gpu2d_dirty3d's, gpu2d_dirty.h's contract a second reading): the
 * differing pixels' bounding box, a dot round it, rounded out to 8, or whole over 60% */
static int expect_rect3d(const uint8_t *was, const uint8_t *now, KhdaysGpu2dDirtyRect *rect)
{
    int x0 = GPU2D_DIRTY_DW, y0 = GPU2D_DIRTY_DH, x1 = 0, y1 = 0, any = 0;
    rect->x0 = rect->y0 = rect->x1 = rect->y1 = 0;
    for (int y = 0; y < GPU2D_DIRTY_DH; ++y) {
        for (int x = 0; x < GPU2D_DIRTY_DW; ++x) {
            const size_t at = ((size_t)y * GPU2D_DIRTY_DW + (size_t)x) * 4u;
            if (memcmp(was + at, now + at, 4u) != 0) {
                if (!any || x < x0) x0 = x;
                if (!any || y < y0) y0 = y;
                if (!any || x + 1 > x1) x1 = x + 1;
                if (!any || y + 1 > y1) y1 = y + 1;
                any = 1;
            }
        }
    }
    if (any) {
        x0 -= 1, y0 -= 1, x1 += 1, y1 += 1;
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 > GPU2D_DIRTY_DW) x1 = GPU2D_DIRTY_DW;
        if (y1 > GPU2D_DIRTY_DH) y1 = GPU2D_DIRTY_DH;
        rect->x0 = x0 & ~7, rect->y0 = y0 & ~7;
        rect->x1 = (x1 + 7) & ~7, rect->y1 = (y1 + 7) & ~7;
    }
    if ((int64_t)(rect->x1 - rect->x0) * (rect->y1 - rect->y0) * 5 >
        (int64_t)GPU2D_DIRTY_DW * GPU2D_DIRTY_DH * 3) {
        rect->x0 = rect->y0 = rect->x1 = rect->y1 = 0;
        return 1;
    }
    return 0;
}

static void check3d(const char *what, const uint8_t *was, const uint8_t *now)
{
    KhdaysGpu2dDirtyRect r, want;
    char why[120];
    const int was_fails = fails;
    const int whole = khdays_gpu2d_dirty_rect3d(was, now, &r);
    const int want_whole = expect_rect3d(was, now, &want);
    if (whole != want_whole) {
        snprintf(why, sizeof(why), "returned %s, expected %s", whole ? "whole" : "a rectangle",
                 want_whole ? "whole" : "a rectangle");
        fail(what, why);
        return;
    }
    if (whole) {
        printf("ok   %s: whole screen\n", what);
        return;
    }
    if (r.x0 != want.x0 || r.y0 != want.y0 || r.x1 != want.x1 || r.y1 != want.y1) {
        snprintf(why, sizeof(why), "rect [%d, %d) x [%d, %d), expected [%d, %d) x [%d, %d)", r.x0, r.x1,
                 r.y0, r.y1, want.x0, want.x1, want.y0, want.y1);
        fail(what, why);
    }
    if ((r.x0 | r.y0 | r.x1 | r.y1) & 7) {
        fail(what, "corners not multiples of 8");
    }
    if (r.x0 < 0 || r.y0 < 0 || r.x1 > GPU2D_DIRTY_DW || r.y1 > GPU2D_DIRTY_DH) {
        fail(what, "rectangle outside the screen");
    }
    for (int y = 0; y < GPU2D_DIRTY_DH; ++y) {
        for (int x = 0; x < GPU2D_DIRTY_DW; ++x) {
            const size_t at = ((size_t)y * GPU2D_DIRTY_DW + (size_t)x) * 4u;
            if (memcmp(was + at, now + at, 4u) != 0 && (x < r.x0 || x >= r.x1 || y < r.y0 || y >= r.y1)) {
                snprintf(why, sizeof(why), "changed pixel (%d, %d) outside [%d, %d) x [%d, %d)", x, y,
                         r.x0, r.x1, r.y0, r.y1);
                fail(what, why);
                return;
            }
        }
    }
    if (fails == was_fails) {
        printf("ok   %s: [%d, %d) x [%d, %d)\n", what, r.x0, r.x1, r.y0, r.y1);
    }
}

/* the rect list's own check: the boxes' tiles marked by the rules read again (a dot round the
 * elements' places, a dot round the quads' rectangles, the mosaic +-16), then every touched tile
 * inside some rect AND every tile of every rect touched (the runs tight: no untouched dot carried),
 * every rect 8-aligned and in the screen */
static void mark_tiles(uint8_t *t, int x0, int y0, int x1, int y1)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > GPU2D_DIRTY_DW) x1 = GPU2D_DIRTY_DW;
    if (y1 > GPU2D_DIRTY_DH) y1 = GPU2D_DIRTY_DH;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            t[(y / 8) * (GPU2D_DIRTY_DW / 8) + x / 8] = 1u;
        }
    }
}

static void rects_exact(const char *what, const KhdaysGpu2dDirtyEl *was, uint32_t was_n,
                        const KhdaysGpu2dDirtyEl *now, uint32_t now_n, const KhdaysGpu2dDirtyRect *quads,
                        uint32_t quads_n, int mosaic, const KhdaysGpu2dDirtyRect *r, uint32_t n)
{
    uint8_t want[(GPU2D_DIRTY_DH / 8) * (GPU2D_DIRTY_DW / 8)], got[(GPU2D_DIRTY_DH / 8) * (GPU2D_DIRTY_DW / 8)];
    const uint32_t top = was_n > now_n ? was_n : now_n;
    memset(want, 0, sizeof(want));
    memset(got, 0, sizeof(got));
    for (uint32_t k = 0; k < top; ++k) {
        const KhdaysGpu2dDirtyEl *side[2] = {k < was_n ? &was[k] : NULL, k < now_n ? &now[k] : NULL};
        int changed = side[0] == NULL || side[1] == NULL;
        if (!changed) {
            changed = side[0]->image != side[1]->image || side[0]->fills != side[1]->fills ||
                      memcmp(&side[0]->x, &side[1]->x, 4 * sizeof(float)) != 0;
        }
        for (int s = 0; s < 2 && changed; ++s) {
            const KhdaysGpu2dDirtyEl *el = side[s];
            int x0, y0, x1, y1;
            if (el == NULL || !isfinite(el->x) || !isfinite(el->y) || !isfinite(el->w) ||
                !isfinite(el->h) || el->w <= 0.0f || el->h <= 0.0f ||
                el->x > 4096.0f || el->y > 4096.0f || el->x + el->w < -4096.0f || el->y + el->h < -4096.0f) {
                continue;
            }
            x0 = (int)floorf(el->x) - 1, y0 = (int)floorf(el->y) - 1;
            x1 = (int)ceilf(el->x + el->w) + 1, y1 = (int)ceilf(el->y + el->h) + 1;
            if (mosaic) {
                x0 -= 16, y0 -= 16, x1 += 16, y1 += 16;
            }
            mark_tiles(want, x0, y0, x1, y1);
        }
    }
    for (uint32_t q = 0; q < quads_n; ++q) {
        mark_tiles(want, quads[q].x0 - 1, quads[q].y0 - 1, quads[q].x1 + 1, quads[q].y1 + 1);
    }
    for (uint32_t k = 0; k < n; ++k) {
        if ((r[k].x0 & 7) != 0 || (r[k].y0 & 7) != 0 || (r[k].x1 & 7) != 0 || (r[k].y1 & 7) != 0 ||
            r[k].x0 < 0 || r[k].y0 < 0 || r[k].x1 > GPU2D_DIRTY_DW || r[k].y1 > GPU2D_DIRTY_DH ||
            r[k].x1 <= r[k].x0 || r[k].y1 <= r[k].y0) {
            fail(what, "a rect not 8-aligned, empty or outside the screen");
            return;
        }
        mark_tiles(got, r[k].x0, r[k].y0, r[k].x1, r[k].y1);
    }
    for (int i = 0; i < (int)sizeof(want); ++i) {
        if (want[i] && !got[i]) {
            fail(what, "a touched 8-dot group outside every rect (its dots ghost)");
            return;
        }
        if (got[i] && !want[i]) {
            fail(what, "an untouched 8-dot group in a rect (not tight)");
            return;
        }
    }
    printf("ok   %s\n", what);
}

#define EL(image_, fills_, x_, y_, w_, h_)                                                                     \
    {                                                                                                          \
        (image_), (fills_), (x_), (y_), (w_), (h_)                                                             \
    }

/* one pixel of a W x H RGBA8 3D layer, flipped against the cleared layers below */
static void px3d(uint8_t *buf, int x, int y)
{
    buf[((size_t)y * GPU2D_DIRTY_DW + (size_t)x) * 4u] ^= 1u;
}

int main(void)
{
    /* 1. one picture refilled: only its element's place (the lever's own case) */
    {
        KhdaysGpu2dDirtyEl was[] = {EL(1, 1, 8.0f, 8.0f, 24.0f, 16.0f), EL(2, 1, 100.0f, 80.0f, 16.0f, 16.0f)};
        KhdaysGpu2dDirtyEl now[] = {EL(1, 1, 8.0f, 8.0f, 24.0f, 16.0f), EL(2, 2, 100.0f, 80.0f, 16.0f, 16.0f)};
        check("one refill", was, 2, now, 2, 0);
    }
    /* 2. two refilled pictures far apart: the union's gap is composed too, not two rectangles */
    {
        KhdaysGpu2dDirtyEl was[] = {EL(1, 1, 0.0f, 0.0f, 16.0f, 16.0f), EL(2, 1, 200.0f, 24.0f, 16.0f, 16.0f)};
        KhdaysGpu2dDirtyEl now[] = {EL(1, 2, 0.0f, 0.0f, 16.0f, 16.0f), EL(2, 2, 200.0f, 24.0f, 16.0f, 16.0f)};
        check("union of two", was, 2, now, 2, 0);
    }
    /* 3. fractional places: the rectangle rounds out to the dispatch's groups */
    {
        KhdaysGpu2dDirtyEl was[] = {EL(1, 1, 3.5f, 3.5f, 10.25f, 10.25f)};
        KhdaysGpu2dDirtyEl now[] = {EL(1, 7, 3.5f, 3.5f, 10.25f, 10.25f)};
        check("aligned to 8", was, 1, now, 1, 0);
    }
    /* 4. an element MOVED (its place changed with its picture): both places, or the old one ghosts */
    {
        KhdaysGpu2dDirtyEl was[] = {EL(1, 1, 16.0f, 16.0f, 24.0f, 24.0f)};
        KhdaysGpu2dDirtyEl now[] = {EL(1, 2, 160.0f, 120.0f, 24.0f, 24.0f)};
        check("moved element", was, 1, now, 1, 0);
    }
    /* 5. an element GONE (its picture left the list): its old place must redraw */
    {
        KhdaysGpu2dDirtyEl was[] = {EL(1, 1, 40.0f, 40.0f, 32.0f, 32.0f), EL(2, 1, 200.0f, 8.0f, 8.0f, 8.0f)};
        KhdaysGpu2dDirtyEl now[] = {EL(2, 1, 200.0f, 8.0f, 8.0f, 8.0f)};
        check("vanished element", was, 2, now, 1, 0);
    }
    /* 6. a new element (its picture appeared) */
    {
        KhdaysGpu2dDirtyEl was[] = {EL(2, 1, 200.0f, 8.0f, 8.0f, 8.0f)};
        KhdaysGpu2dDirtyEl now[] = {EL(2, 1, 200.0f, 8.0f, 8.0f, 8.0f), EL(1, 1, 64.0f, 64.0f, 20.0f, 20.0f)};
        check("new element", was, 1, now, 2, 0);
    }
    /* 7. the mosaic: a change reaches its block's dots (the +-16 of dirty2d.c) */
    {
        KhdaysGpu2dDirtyEl was[] = {EL(1, 1, 100.0f, 100.0f, 8.0f, 8.0f)};
        KhdaysGpu2dDirtyEl now[] = {EL(1, 3, 100.0f, 100.0f, 8.0f, 8.0f)};
        check("mosaic spread", was, 1, now, 1, 1);
    }
    /* 8. a place not a number: the whole screen */
    {
        KhdaysGpu2dDirtyEl was[] = {EL(1, 1, 8.0f, 8.0f, 8.0f, 8.0f)};
        KhdaysGpu2dDirtyEl now[] = {EL(1, 2, NAN, 8.0f, 8.0f, 8.0f)};
        check("place not a number", was, 1, now, 1, 0);
    }
    /* 9. over 60% of the screen: the whole screen (a partial compose there keeps little) */
    {
        KhdaysGpu2dDirtyEl was[] = {EL(1, 1, 0.0f, 0.0f, 256.0f, 160.0f)};
        KhdaysGpu2dDirtyEl now[] = {EL(1, 2, 0.0f, 0.0f, 256.0f, 160.0f)};
        check("over 60% falls back", was, 1, now, 1, 0);
    }
    /* 10. just under 60%: still a rectangle (the fallback must not fire early) */
    {
        KhdaysGpu2dDirtyEl was[] = {EL(1, 1, 0.0f, 0.0f, 256.0f, 104.0f)};
        KhdaysGpu2dDirtyEl now[] = {EL(1, 2, 0.0f, 0.0f, 256.0f, 104.0f)};
        check("under 60% stays partial", was, 1, now, 1, 0);
    }
    /* 11. nothing changed: an empty rectangle (the compose writes nothing) */
    {
        KhdaysGpu2dDirtyEl was[] = {EL(1, 1, 8.0f, 8.0f, 8.0f, 8.0f), EL(2, 4, 40.0f, 40.0f, 8.0f, 8.0f)};
        KhdaysGpu2dDirtyEl now[] = {EL(1, 1, 8.0f, 8.0f, 8.0f, 8.0f), EL(2, 4, 40.0f, 40.0f, 8.0f, 8.0f)};
        KhdaysGpu2dDirtyRect r;
        if (khdays_gpu2d_dirty_rect(was, 2, now, 2, 0, &r) != 0 || r.x1 > r.x0) {
            fail("nothing changed", "expected an empty rectangle");
        } else {
            printf("ok   nothing changed: empty\n");
        }
    }
    /* 12. a changed element that draws nothing: no rectangle */
    {
        KhdaysGpu2dDirtyEl was[] = {EL(1, 1, 8.0f, 8.0f, 0.0f, 8.0f)};
        KhdaysGpu2dDirtyEl now[] = {EL(1, 2, 8.0f, 8.0f, 0.0f, 8.0f)};
        KhdaysGpu2dDirtyRect r;
        if (khdays_gpu2d_dirty_rect(was, 1, now, 1, 0, &r) != 0 || r.x1 > r.x0) {
            fail("zero-size element", "expected an empty rectangle");
        } else {
            printf("ok   zero-size element: empty\n");
        }
    }
    /* 13-19. gpu2d_dirty3d's rectangle: two 3D layers' changed pixels (W x H RGBA8) */
    {
        static uint8_t la[GPU2D_DIRTY_DW * GPU2D_DIRTY_DH * 4], lb[GPU2D_DIRTY_DW * GPU2D_DIRTY_DH * 4];
        KhdaysGpu2dDirtyRect r;
        memset(la, 0, sizeof(la));
        memset(lb, 0, sizeof(lb));
        /* 13. the layers the same: an empty rectangle */
        if (khdays_gpu2d_dirty_rect3d(la, lb, &r) != 0 || r.x1 > r.x0) {
            fail("3d same layers", "expected an empty rectangle");
        } else {
            printf("ok   3d same layers: empty\n");
        }
        /* 14. one changed pixel: just its dot's group, a dot round it */
        px3d(lb, 12, 12);
        check3d("3d one pixel", la, lb);
        /* 15. the corners: the rectangle must reach the screen's edges */
        memset(lb, 0, sizeof(lb));
        px3d(lb, 0, 0);
        check3d("3d top-left pixel", la, lb);
        memset(lb, 0, sizeof(lb));
        px3d(lb, GPU2D_DIRTY_DW - 1, GPU2D_DIRTY_DH - 1);
        check3d("3d bottom-right pixel", la, lb);
        /* 16. a changed pixel on a group's edge: the dot round it reaches the group before */
        memset(lb, 0, sizeof(lb));
        px3d(lb, 8, 8);
        check3d("3d group edge", la, lb);
        /* 17. two changes far apart: their bounding box, not two rectangles */
        memset(lb, 0, sizeof(lb));
        px3d(lb, 3, 3);
        px3d(lb, 200, 100);
        check3d("3d scattered", la, lb);
        /* 18. over 60% of the screen: the passes run whole */
        memset(lb, 0, sizeof(lb));
        for (int y = 0; y < 120; ++y) {
            for (int x = 0; x < GPU2D_DIRTY_DW; ++x) {
                px3d(lb, x, y);
            }
        }
        check3d("3d over 60% falls back", la, lb);
        /* 19. just under 60%: still a rectangle (the fallback must not fire early) */
        memset(lb, 0, sizeof(lb));
        for (int y = 0; y < 110; ++y) {
            for (int x = 0; x < GPU2D_DIRTY_DW; ++x) {
                px3d(lb, x, y);
            }
        }
        check3d("3d under 60% stays partial", la, lb);
    }
    /* 20-27. the rect list (khdays_gpu2d_dirty_rects): the changed elements' runs of 8-dot groups
     * and the quads' rectangles (this frame's and the compose before's), each run tight */
    {
        KhdaysGpu2dDirtyRect r[64], q[4];
        uint32_t n;
        /* 20. one changed element: its runs (its place a dot round, two rows' worth) */
        {
            KhdaysGpu2dDirtyEl was[] = {EL(1, 1, 8.0f, 8.0f, 16.0f, 8.0f)};
            KhdaysGpu2dDirtyEl now[] = {EL(1, 2, 8.0f, 8.0f, 16.0f, 8.0f)};
            if (khdays_gpu2d_dirty_rects(was, 1, now, 1, NULL, 0, 0, r, 64, &n) != 0) {
                fail("rects one element", "expected a rect list");
            } else {
                rects_exact("rects one element", was, 1, now, 1, NULL, 0, 0, r, n);
            }
        }
        /* 21. scattered changes: one run each, never the bounding box across the gap */
        {
            KhdaysGpu2dDirtyEl was[] = {EL(1, 1, 8.0f, 40.0f, 12.0f, 8.0f), EL(1, 1, 200.0f, 40.0f, 12.0f, 8.0f)};
            KhdaysGpu2dDirtyEl now[] = {EL(1, 2, 8.0f, 40.0f, 12.0f, 8.0f), EL(1, 2, 200.0f, 40.0f, 12.0f, 8.0f)};
            if (khdays_gpu2d_dirty_rects(was, 2, now, 2, NULL, 0, 0, r, 64, &n) != 0) {
                fail("rects scattered", "expected a rect list");
            } else if (n < 2u) {
                fail("rects scattered", "expected a run per change, not one bounding box");
            } else {
                rects_exact("rects scattered", was, 2, now, 2, NULL, 0, 0, r, n);
            }
        }
        /* 22. quads alone (nothing of the elements changed): their rectangles are the union */
        {
            q[0].x0 = 4, q[0].y0 = 4, q[0].x1 = 36, q[0].y1 = 20;
            q[1].x0 = 100, q[1].y0 = 100, q[1].x1 = 132, q[1].y1 = 116;
            if (khdays_gpu2d_dirty_rects(NULL, 0, NULL, 0, q, 2, 0, r, 64, &n) != 0) {
                fail("rects quads only", "expected a rect list");
            } else {
                rects_exact("rects quads only", NULL, 0, NULL, 0, q, 2, 0, r, n);
            }
        }
        /* 23. a quad over a changed element: one run where their groups meet */
        {
            KhdaysGpu2dDirtyEl now[] = {EL(1, 2, 12.0f, 12.0f, 12.0f, 8.0f)};
            q[0].x0 = 4, q[0].y0 = 4, q[0].x1 = 36, q[0].y1 = 20;
            if (khdays_gpu2d_dirty_rects(NULL, 0, now, 1, q, 1, 0, r, 64, &n) != 0) {
                fail("rects quad and element", "expected a rect list");
            } else {
                rects_exact("rects quad and element", NULL, 0, now, 1, q, 1, 0, r, n);
            }
        }
        /* 24. a moved element: its old place too (the ghost's guard) */
        {
            KhdaysGpu2dDirtyEl was[] = {EL(1, 1, 8.0f, 8.0f, 12.0f, 8.0f)};
            KhdaysGpu2dDirtyEl now[] = {EL(1, 1, 120.0f, 8.0f, 12.0f, 8.0f)};
            if (khdays_gpu2d_dirty_rects(was, 1, now, 1, NULL, 0, 0, r, 64, &n) != 0) {
                fail("rects moved element", "expected a rect list");
            } else {
                rects_exact("rects moved element", was, 1, now, 1, NULL, 0, 0, r, n);
            }
        }
        /* 25. the mosaic's reach +-16 */
        {
            KhdaysGpu2dDirtyEl was[] = {EL(1, 1, 64.0f, 64.0f, 12.0f, 8.0f)};
            KhdaysGpu2dDirtyEl now[] = {EL(1, 2, 64.0f, 64.0f, 12.0f, 8.0f)};
            if (khdays_gpu2d_dirty_rects(was, 1, now, 1, NULL, 0, 1, r, 64, &n) != 0) {
                fail("rects mosaic", "expected a rect list");
            } else {
                rects_exact("rects mosaic", was, 1, now, 1, NULL, 0, 1, r, n);
            }
        }
        /* 26. nothing changed: no rects */
        {
            KhdaysGpu2dDirtyEl was[] = {EL(1, 1, 8.0f, 8.0f, 12.0f, 8.0f)};
            if (khdays_gpu2d_dirty_rects(was, 1, was, 1, NULL, 0, 0, r, 64, &n) != 0 || n != 0u) {
                fail("rects no change", "expected an empty list");
            } else {
                printf("ok   rects no change: empty\n");
            }
        }
        /* 27. over 60% of the screen together: the whole screen */
        {
            KhdaysGpu2dDirtyEl was[32], now[32];
            for (int k = 0; k < 32; ++k) {
                was[k].image = now[k].image = 1u;
                was[k].fills = 1u;
                now[k].fills = 2u;
                was[k].x = now[k].x = (float)(k % 4) * 64.0f + 2.0f;
                was[k].y = now[k].y = (float)(k / 4) * 24.0f + 2.0f;
                was[k].w = now[k].w = 56.0f;
                was[k].h = now[k].h = 16.0f;
            }
            if (khdays_gpu2d_dirty_rects(was, 32, now, 32, NULL, 0, 0, r, 64, &n) != 1) {
                fail("rects over 60% falls back", "expected the whole screen");
            } else {
                printf("ok   rects over 60%% falls back: whole\n");
            }
        }
        /* 28. a place not a number: the whole screen */
        {
            KhdaysGpu2dDirtyEl was[] = {EL(1, 1, 8.0f, 8.0f, 12.0f, 8.0f)};
            KhdaysGpu2dDirtyEl now[] = {EL(1, 2, NAN, 8.0f, 12.0f, 8.0f)};
            if (khdays_gpu2d_dirty_rects(was, 1, now, 1, NULL, 0, 0, r, 64, &n) != 1) {
                fail("rects not a number", "expected the whole screen");
            } else {
                printf("ok   rects not a number: whole\n");
            }
        }
    }
    /* 29-34. the HUD pieces' rects (khdays_gpu2d_pieces_rects): one rect a piece, its polygons'
     * boxes' bounding box rounded OUT to the dispatch's groups */
    {
        KhdaysGpu2dDirtyRect r[64];
        uint32_t n;
        float x0[4], x1[4], y0[4], y1[4];
        int g[4];
        /* 29. two pieces: two rects, each its own piece's box rounded out */
        x0[0] = 3, x1[0] = 21, y0[0] = 5, y1[0] = 13, g[0] = 0;
        x0[1] = 100, x1[1] = 132, y0[1] = 80, y1[1] = 96, g[1] = 1;
        if (khdays_gpu2d_pieces_rects(x0, x1, y0, y1, g, 2, r, 64, &n) != 0 || n != 2u) {
            fail("pieces two groups", "expected two rects");
        } else if (r[0].x0 != 0 || r[0].y0 != 0 || r[0].x1 != 24 || r[0].y1 != 16 || r[1].x0 != 96 ||
                   r[1].y0 != 80 || r[1].x1 != 136 || r[1].y1 != 96) {
            fail("pieces two groups", "wrong rects (rounded out to 8)");
        } else {
            printf("ok   pieces two groups: one rect a piece\n");
        }
        /* 30. one piece of two polygons: their bounding box's one rect */
        x0[0] = 8, x1[0] = 16, y0[0] = 8, y1[0] = 16, g[0] = 0;
        x0[1] = 24, x1[1] = 40, y0[1] = 8, y1[1] = 16, g[1] = 0;
        if (khdays_gpu2d_pieces_rects(x0, x1, y0, y1, g, 2, r, 64, &n) != 0 || n != 1u) {
            fail("pieces one group", "expected one rect");
        } else if (r[0].x0 != 8 || r[0].y0 != 8 || r[0].x1 != 40 || r[0].y1 != 16) {
            fail("pieces one group", "wrong rect");
        } else {
            printf("ok   pieces one group: the polygons' bounding box\n");
        }
        /* 31. sparse group ids: the pieces they name, not their count */
        x0[0] = 0, x1[0] = 16, y0[0] = 0, y1[0] = 16, g[0] = 2;
        x0[1] = 200, x1[1] = 216, y0[1] = 160, y1[1] = 176, g[1] = 7;
        if (khdays_gpu2d_pieces_rects(x0, x1, y0, y1, g, 2, r, 64, &n) != 0 || n != 2u) {
            fail("pieces sparse ids", "expected two rects");
        } else {
            printf("ok   pieces sparse ids: two rects\n");
        }
        /* 32. a box not a number: the whole screen's compose (1) */
        x0[0] = NAN, x1[0] = 16, y0[0] = 0, y1[0] = 16, g[0] = 0;
        if (khdays_gpu2d_pieces_rects(x0, x1, y0, y1, g, 1, r, 64, &n) != 1) {
            fail("pieces not a number", "expected the whole screen");
        } else {
            printf("ok   pieces not a number: whole\n");
        }
        /* 33. a piece with no visible box: no rect for it */
        x0[0] = 8, x1[0] = 8, y0[0] = 8, y1[0] = 16, g[0] = 0;
        x0[1] = 24, x1[1] = 40, y0[1] = 8, y1[1] = 16, g[1] = 1;
        if (khdays_gpu2d_pieces_rects(x0, x1, y0, y1, g, 2, r, 64, &n) != 0 || n != 1u ||
            r[0].x0 != 24 || r[0].x1 != 40) {
            fail("pieces empty box", "expected the visible piece's rect alone");
        } else {
            printf("ok   pieces empty box: the visible piece alone\n");
        }
    }
    if (fails != 0) {
        printf("gpu2d_dirty_test: %d FAILED\n", fails);
        return 1;
    }
    printf("gpu2d_dirty_test: PASS\n");
    return 0;
}
