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
