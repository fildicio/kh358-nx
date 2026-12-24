/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gpu2d_dirty's rectangle: see gpu2d_dirty.h. The element's place mirrors dirty2d.c's element_box
 * (kd_element_texel: dot x shows it when x + 1 > ex and x < ex + ew, a dot round it) and the rounding
 * its own (the dispatch's groups of 8 dots), so the two agree dot for dot where both speak. */
#include "gpu2d_dirty.h"

#include <math.h>
#include <string.h>

typedef struct Box {
    int x0, y0, x1, y1;
} Box;

static void box_add(Box *b, int x0, int y0, int x1, int y1)
{
    x0 = x0 < 0 ? 0 : x0;
    y0 = y0 < 0 ? 0 : y0;
    x1 = x1 > GPU2D_DIRTY_DW ? GPU2D_DIRTY_DW : x1;
    y1 = y1 > GPU2D_DIRTY_DH ? GPU2D_DIRTY_DH : y1;
    if (x1 <= x0 || y1 <= y0) {
        return;
    }
    if (b->x1 <= b->x0) {
        b->x0 = x0, b->y0 = y0, b->x1 = x1, b->y1 = y1;
        return;
    }
    b->x0 = x0 < b->x0 ? x0 : b->x0;
    b->y0 = y0 < b->y0 ? y0 : b->y0;
    b->x1 = x1 > b->x1 ? x1 : b->x1;
    b->y1 = y1 > b->y1 ? y1 : b->y1;
}

/* an element's place (kd_element_texel: dot x shows it when x + 1 > ex and x < ex + ew), a dot round it */
static int element_box(Box *b, const KhdaysGpu2dDirtyEl *el)
{
    const float ex = el->x, ey = el->y, ew = el->w, eh = el->h;
    if (!isfinite(ex) || !isfinite(ey) || !isfinite(ew) || !isfinite(eh)) {
        return 0;
    }
    if (ew <= 0.0f || eh <= 0.0f) {
        return 1; /* no dot inside it */
    }
    if (ex > 4096.0f || ey > 4096.0f || ex + ew < -4096.0f || ey + eh < -4096.0f) {
        return 1; /* far off the screen */
    }
    box_add(b, (int)floorf(ex) - 1, (int)floorf(ey) - 1, (int)ceilf(ex + ew) + 1, (int)ceilf(ey + eh) + 1);
    return 1;
}

int khdays_gpu2d_dirty_rect(const KhdaysGpu2dDirtyEl *was, uint32_t was_n, const KhdaysGpu2dDirtyEl *now,
                            uint32_t now_n, int mosaic, KhdaysGpu2dDirtyRect *rect)
{
    Box b = {0, 0, 0, 0};
    const uint32_t top = was_n > now_n ? was_n : now_n;
    rect->x0 = rect->y0 = rect->x1 = rect->y1 = 0;
    for (uint32_t k = 0; k < top; ++k) {
        const KhdaysGpu2dDirtyEl *wk = k < was_n ? &was[k] : NULL, *nk = k < now_n ? &now[k] : NULL;
        const int changed =
            wk == NULL || nk == NULL || wk->image != nk->image || wk->fills != nk->fills ||
            memcmp(&wk->x, &nk->x, 4 * sizeof(float)) != 0; /* its picture or its place moved */
        if (!changed) {
            continue;
        }
#ifdef GPU2D_DIRTY_SABOTAGE
        /* the sabotage the test must catch: the old place left out -- a moved or vanished element's
         * dots outside the rectangle keep the compose before's pixels of it (ghosts) */
        if (nk != NULL && !element_box(&b, nk)) {
            return 1;
        }
#else
        if (wk != NULL && !element_box(&b, wk)) {
            return 1;
        }
        if (nk != NULL && !element_box(&b, nk)) {
            return 1;
        }
#endif
    }
    /* the layers' mosaic reads the dot at its block's corner: a change reaches the block's other dots */
    if (b.x1 > b.x0 && mosaic) {
        box_add(&b, b.x0 - 16, b.y0 - 16, b.x1 + 16, b.y1 + 16);
    }
    if (b.x1 > b.x0) {
        rect->x0 = b.x0 & ~7;
        rect->y0 = b.y0 & ~7;
        rect->x1 = (b.x1 + 7) & ~7;
        rect->y1 = (b.y1 + 7) & ~7;
    }
    /* more than 60% of the screen: a partial compose there pays its two passes over most of the
     * screen and keeps little -- the whole screen composed instead */
    if ((int64_t)(rect->x1 - rect->x0) * (rect->y1 - rect->y0) * 5 >
        (int64_t)GPU2D_DIRTY_DW * GPU2D_DIRTY_DH * 3) {
        rect->x0 = rect->y0 = rect->x1 = rect->y1 = 0;
        return 1;
    }
    return 0;
}

/* khdays_gpu2d_dirty_rects: the changed boxes marked into their 8-dot groups, each band's touched
 * runs of groups one rectangle (a run, not the band's whole bounding box: scattered changes stay
 * tight). The quads' rectangles marked like the elements' boxes, a dot round them (the blending
 * reaches the dot the pixel sits in). */
#define GROUPS_X (GPU2D_DIRTY_DW / 8)
#define GROUPS_Y (GPU2D_DIRTY_DH / 8)

static void mark_box(uint8_t *touch, int x0, int y0, int x1, int y1)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > GPU2D_DIRTY_DW) x1 = GPU2D_DIRTY_DW;
    if (y1 > GPU2D_DIRTY_DH) y1 = GPU2D_DIRTY_DH;
    if (x1 <= x0 || y1 <= y0) {
        return;
    }
    for (int gy = y0 / 8; gy <= (y1 - 1) / 8; ++gy) {
        for (int gx = x0 / 8; gx <= (x1 - 1) / 8; ++gx) {
            touch[gy * GROUPS_X + gx] = 1u;
        }
    }
}

/* an element's place marked (element_box's rules, the mosaic's reach included) */
static int element_mark(uint8_t *touch, const KhdaysGpu2dDirtyEl *el, int mosaic)
{
    const float ex = el->x, ey = el->y, ew = el->w, eh = el->h;
    int x0, y0, x1, y1;
    if (!isfinite(ex) || !isfinite(ey) || !isfinite(ew) || !isfinite(eh)) {
        return 0;
    }
    if (ew <= 0.0f || eh <= 0.0f) {
        return 1; /* no dot inside it */
    }
    if (ex > 4096.0f || ey > 4096.0f || ex + ew < -4096.0f || ey + eh < -4096.0f) {
        return 1; /* far off the screen */
    }
    x0 = (int)floorf(ex) - 1, y0 = (int)floorf(ey) - 1;
    x1 = (int)ceilf(ex + ew) + 1, y1 = (int)ceilf(ey + eh) + 1;
    if (mosaic) { /* the layers' mosaic reads the dot at its block's corner: +-16 */
        x0 -= 16, y0 -= 16, x1 += 16, y1 += 16;
    }
    mark_box(touch, x0, y0, x1, y1);
    return 1;
}

int khdays_gpu2d_dirty_rects(const KhdaysGpu2dDirtyEl *was, uint32_t was_n, const KhdaysGpu2dDirtyEl *now,
                             uint32_t now_n, const KhdaysGpu2dDirtyRect *quads, uint32_t quads_n, int mosaic,
                             KhdaysGpu2dDirtyRect *rects, uint32_t rects_max, uint32_t *rects_n)
{
    uint8_t touch[GROUPS_Y * GROUPS_X];
    uint64_t area = 0;
    const uint32_t top = was_n > now_n ? was_n : now_n;
    memset(touch, 0, sizeof(touch));
    *rects_n = 0;
    for (uint32_t k = 0; k < top; ++k) {
        const KhdaysGpu2dDirtyEl *wk = k < was_n ? &was[k] : NULL, *nk = k < now_n ? &now[k] : NULL;
        const int changed =
            wk == NULL || nk == NULL || wk->image != nk->image || wk->fills != nk->fills ||
            memcmp(&wk->x, &nk->x, 4 * sizeof(float)) != 0; /* its picture or its place moved */
        if (!changed) {
            continue;
        }
#ifdef GPU2D_DIRTY_SABOTAGE
        /* the sabotage the test must catch: the old places and the quads' rectangles left out -- a
         * moved or vanished element ghosts, and a kept pixel under a quad keeps the blend the
         * compose before baked in (double-blended, or the old quad's ghost) */
        if (nk != NULL && !element_mark(touch, nk, mosaic)) {
            return 1;
        }
#else
        if (wk != NULL && !element_mark(touch, wk, mosaic)) {
            return 1;
        }
        if (nk != NULL && !element_mark(touch, nk, mosaic)) {
            return 1;
        }
#endif
    }
#ifndef GPU2D_DIRTY_SABOTAGE
    for (uint32_t q = 0; q < quads_n; ++q) {
        mark_box(touch, quads[q].x0 - 1, quads[q].y0 - 1, quads[q].x1 + 1, quads[q].y1 + 1);
    }
#endif
    for (int gy = 0; gy < GROUPS_Y; ++gy) {
        int gx = 0;
        while (gx < GROUPS_X) {
            int g0;
            if (!touch[gy * GROUPS_X + gx]) {
                ++gx;
                continue;
            }
            g0 = gx;
            while (gx < GROUPS_X && touch[gy * GROUPS_X + gx]) {
                ++gx;
            }
            if (*rects_n >= rects_max) {
                *rects_n = 0;
                return 1; /* no room: the whole screen */
            }
            rects[*rects_n].x0 = g0 * 8;
            rects[*rects_n].y0 = gy * 8;
            rects[*rects_n].x1 = gx * 8;
            rects[*rects_n].y1 = gy * 8 + 8;
            area += (uint64_t)(gx - g0) * 8u * 8u;
            ++*rects_n;
        }
    }
    /* more than 60% of the screen: the whole screen composed instead (the same rule as
     * khdays_gpu2d_dirty_rect's, over the runs' own area) */
    if (area * 5u > (uint64_t)GPU2D_DIRTY_DW * GPU2D_DIRTY_DH * 3u) {
        *rects_n = 0;
        return 1;
    }
    return 0;
}

/* a piece's own rect found in a small id map (the pieces' group ids: 0..n-1, sparse) */
#define GPU2D_PIECES_MAX 256

int khdays_gpu2d_pieces_rects(const float *x0, const float *x1, const float *y0, const float *y1,
                              const int *group, int n, KhdaysGpu2dDirtyRect *rects, uint32_t rects_max,
                              uint32_t *rects_n)
{
    int ids[GPU2D_PIECES_MAX];
    uint32_t found = 0;
    *rects_n = 0;
    for (int i = 0; i < n; ++i) {
        float bx0 = x0[i], bx1 = x1[i], by0 = y0[i], by1 = y1[i];
        uint32_t k = 0;
        int g;
        if (!isfinite(bx0) || !isfinite(bx1) || !isfinite(by0) || !isfinite(by1)) {
            return 1;
        }
        g = group[i];
        while (k < found && ids[k] != g) {
            ++k;
        }
        if (k == found) {
            if (found >= rects_max || found >= (uint32_t)GPU2D_PIECES_MAX) {
                return 1;
            }
            ids[found] = g;
            rects[found].x0 = GPU2D_DIRTY_DW;
            rects[found].y0 = GPU2D_DIRTY_DH;
            rects[found].x1 = rects[found].y1 = 0;
            ++found;
        }
        /* the piece's box rounded OUT to the dispatch's groups (rounded in would leave its edge
         * dots uncomposed: stale where the picture shows the piece -- the sabotage's rounding) */
        {
#ifdef GPU2D_DIRTY_SABOTAGE
            int rx0 = ((int)floorf(bx0) + 7) & ~7;
            int ry0 = ((int)floorf(by0) + 7) & ~7;
            int rx1 = (int)ceilf(bx1) & ~7;
            int ry1 = (int)ceilf(by1) & ~7;
#else
            int rx0 = (int)floorf(bx0) & ~7;
            int ry0 = (int)floorf(by0) & ~7;
            int rx1 = ((int)ceilf(bx1) + 7) & ~7;
            int ry1 = ((int)ceilf(by1) + 7) & ~7;
#endif
            if (rx0 < 0) rx0 = 0;
            if (ry0 < 0) ry0 = 0;
            if (rx1 > GPU2D_DIRTY_DW) rx1 = GPU2D_DIRTY_DW;
            if (ry1 > GPU2D_DIRTY_DH) ry1 = GPU2D_DIRTY_DH;
            if (rx1 <= rx0 || ry1 <= ry0) {
                continue; /* no dot inside it */
            }
            if (rx0 < rects[k].x0) rects[k].x0 = rx0;
            if (ry0 < rects[k].y0) rects[k].y0 = ry0;
            if (rx1 > rects[k].x1) rects[k].x1 = rx1;
            if (ry1 > rects[k].y1) rects[k].y1 = ry1;
        }
    }
    for (uint32_t k = 0; k < found; ++k) {
        if (rects[k].x1 > rects[k].x0 && rects[k].y1 > rects[k].y0) {
            rects[*rects_n] = rects[k]; /* the empty pieces leave no rect */
            ++*rects_n;
        }
    }
    return 0;
}

int khdays_gpu2d_dirty_rect3d(const void *was, const void *now, KhdaysGpu2dDirtyRect *rect)
{
    const uint8_t *w = (const uint8_t *)was, *n = (const uint8_t *)now;
    Box b = {0, 0, 0, 0};
    rect->x0 = rect->y0 = rect->x1 = rect->y1 = 0;
    for (int y = 0; y < GPU2D_DIRTY_DH; ++y) {
        for (int x = 0; x < GPU2D_DIRTY_DW; ++x) {
            const size_t at = ((size_t)y * GPU2D_DIRTY_DW + (size_t)x) * 4u;
            if (memcmp(w + at, n + at, 4u) != 0) {
                box_add(&b, x, y, x + 1, y + 1);
            }
        }
    }
    if (b.x1 > b.x0) {
        /* a dot round each changed pixel: the N-scale pixels sample the 3D at their dot's edge too */
        box_add(&b, b.x0 - 1, b.y0 - 1, b.x1 + 1, b.y1 + 1);
    }
#ifdef GPU2D_DIRTY_SABOTAGE
    /* the sabotage the test must catch: the rectangle rounded in, not out -- the changed dots near its
     * right and bottom edge left outside it (ghosts there) */
    if (b.x1 > b.x0) {
        rect->x0 = (b.x0 + 7) & ~7;
        rect->y0 = (b.y0 + 7) & ~7;
        rect->x1 = b.x1 & ~7;
        rect->y1 = b.y1 & ~7;
    }
#else
    if (b.x1 > b.x0) {
        rect->x0 = b.x0 & ~7;
        rect->y0 = b.y0 & ~7;
        rect->x1 = (b.x1 + 7) & ~7;
        rect->y1 = (b.y1 + 7) & ~7;
    }
#endif
    /* the same 60% as khdays_gpu2d_dirty_rect: the passes run whole where a rectangle keeps little */
    if ((int64_t)(rect->x1 - rect->x0) * (rect->y1 - rect->y0) * 5 >
        (int64_t)GPU2D_DIRTY_DW * GPU2D_DIRTY_DH * 3) {
        rect->x0 = rect->y0 = rect->x1 = rect->y1 = 0;
        return 1;
    }
    return 0;
}
