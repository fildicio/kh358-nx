/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gpu2d_shown: see shown2d.h */
#include "shown2d.h"

#include <math.h>
#include <string.h>

#include "../../gfx/onescreen.h"

static int finite_dots(float v)
{
    return isfinite(v) != 0;
}

static float clamp_dots(float v, float hi)
{
    return v < 0.0f ? 0.0f : v > hi ? hi : v;
}

int khdays_shown2d_tiles(const uint32_t *shapes, int count, int upper, int engine, KhdaysShown2dTiles *out)
{
    int readers = 0;
    memset(out, 0, sizeof(*out));
    if (shapes == NULL || count < 0) {
        return -1;
    }
    for (int i = 0; i < count; ++i) {
        const uint32_t *w = shapes + (size_t)i * KO_WORDS;
        float sx, sy, sw, sh, x1, y1, x2, y2, gx, gy;
        if ((w[KO_FLAGS] & (KOF_3D | KOF_IMAGE)) != 0u) {
            continue; /* the 3D, or an image of its own: no screen read */
        }
        if (((w[KO_FLAGS] & KOF_LOWER) != 0u ? !upper : upper) != engine) {
            continue;
        }
        memcpy(&sx, &w[KO_SRC_X], 4);
        memcpy(&sy, &w[KO_SRC_Y], 4);
        memcpy(&sw, &w[KO_SRC_W], 4);
        memcpy(&sh, &w[KO_SRC_H], 4);
        memcpy(&x1, &w[KO_DST_X1], 4);
        memcpy(&y1, &w[KO_DST_Y1], 4);
        memcpy(&x2, &w[KO_DST_X2], 4);
        memcpy(&y2, &w[KO_DST_Y2], 4);
        memcpy(&gx, &w[KO_SCALE_X], 4);
        memcpy(&gy, &w[KO_SCALE_Y], 4);
        ++readers;
        if (!finite_dots(sx) || !finite_dots(sy) || !finite_dots(sw) || !finite_dots(sh) || !finite_dots(x1) ||
            !finite_dots(y1) || !finite_dots(x2) || !finite_dots(y2) || !finite_dots(gx) || !finite_dots(gy) ||
            sw < 0.0f || sh < 0.0f) {
            return -1;
        }
        /* a destination longer than its source (a repeat wraps at it; without one the sampling runs on past the
         * rectangle) reads more source dots; turned over (mirror), the part past it lies before its start: both
         * sides taken. A scale that is not positive says no length: the whole screen */
        if (gx <= 0.0f || gy <= 0.0f) {
            return -1;
        }
        if ((x2 - x1) / gx > sw) {
            const float more = (x2 - x1) / gx - sw;
            sx -= more;
            sw += 2.0f * more;
        }
        if ((y2 - y1) / gy > sh) {
            const float more = (y2 - y1) / gy - sh;
            sy -= more;
            sh += 2.0f * more;
        }
        {
            const float wide = (float)GPU2D_DIRTY_DW - 1.0f, high = (float)GPU2D_DIRTY_DH - 1.0f;
            const int c0 = (int)clamp_dots(floorf(sx) - 1.0f, wide) / 8;
            const int r0 = (int)clamp_dots(floorf(sy) - 1.0f, high) / 8;
            const int c1 = (int)clamp_dots(ceilf(sx + sw) + 1.0f, wide) / 8;
            const int r1 = (int)clamp_dots(ceilf(sy + sh) + 1.0f, high) / 8;
            for (int ty = r0; ty <= r1 && ty < SHOWN2D_TY; ++ty) {
                for (int tx = c0; tx <= c1 && tx < SHOWN2D_TX; ++tx) {
#ifdef SHOWN2D_SABOTAGE
                    if (tx == c0 || tx == c1) {
                        continue; /* the margin's edge tiles left out */
                    }
#endif
                    out->t[ty][tx] = 1;
                }
            }
        }
    }
    return readers;
}

int khdays_shown2d_count(const KhdaysShown2dTiles *t)
{
    int n = 0;
    for (int y = 0; y < SHOWN2D_TY; ++y) {
        for (int x = 0; x < SHOWN2D_TX; ++x) {
            n += t->t[y][x] != 0;
        }
    }
    return n;
}

int khdays_shown2d_subset(const KhdaysShown2dTiles *a, const KhdaysShown2dTiles *b)
{
    for (int y = 0; y < SHOWN2D_TY; ++y) {
        for (int x = 0; x < SHOWN2D_TX; ++x) {
            if (a->t[y][x] && !b->t[y][x]) {
                return 0;
            }
        }
    }
    return 1;
}

void khdays_shown2d_from_rects(const KhdaysGpu2dDirtyRect *rects, uint32_t n, KhdaysShown2dTiles *out)
{
    memset(out, 0, sizeof(*out));
    for (uint32_t k = 0; k < n; ++k) {
        for (int y = rects[k].y0 / 8; y < (rects[k].y1 + 7) / 8 && y < SHOWN2D_TY; ++y) {
            for (int x = rects[k].x0 / 8; x < (rects[k].x1 + 7) / 8 && x < SHOWN2D_TX; ++x) {
                if (x >= 0 && y >= 0) {
                    out->t[y][x] = 1;
                }
            }
        }
    }
}

int khdays_shown2d_rects(const KhdaysShown2dTiles *t, KhdaysGpu2dDirtyRect *rects, uint32_t max, uint32_t *n)
{
    uint32_t count = 0;
    int over = 0;
    for (int ty = 0; ty < SHOWN2D_TY && !over; ++ty) {
        int tx = 0;
        while (tx < SHOWN2D_TX && !over) {
            int end = tx, joined = 0;
            if (!t->t[ty][tx]) {
                ++tx;
                continue;
            }
            while (end < SHOWN2D_TX && t->t[ty][end]) {
                ++end;
            }
            for (uint32_t k = 0; k < count && !joined; ++k) {
                KhdaysGpu2dDirtyRect *r = &rects[k];
                if (r->y1 == ty * 8 && r->x0 == tx * 8 && r->x1 == end * 8) {
                    r->y1 += 8; /* the rect above, as wide, ends where this run starts: grown down */
                    joined = 1;
                }
            }
            if (!joined && count == max) {
                over = 1;
            } else if (!joined) {
                rects[count].x0 = tx * 8;
                rects[count].y0 = ty * 8;
                rects[count].x1 = end * 8;
                rects[count].y1 = (ty + 1) * 8;
                ++count;
            }
            tx = end;
        }
    }
    if (over && max > 0) {
        int x0 = SHOWN2D_TX, y0 = SHOWN2D_TY, x1 = 0, y1 = 0;
        for (int y = 0; y < SHOWN2D_TY; ++y) {
            for (int x = 0; x < SHOWN2D_TX; ++x) {
                if (t->t[y][x]) {
                    x0 = x < x0 ? x : x0;
                    y0 = y < y0 ? y : y0;
                    x1 = x + 1 > x1 ? x + 1 : x1;
                    y1 = y + 1 > y1 ? y + 1 : y1;
                }
            }
        }
        rects[0].x0 = x0 * 8;
        rects[0].y0 = y0 * 8;
        rects[0].x1 = x1 * 8;
        rects[0].y1 = y1 * 8;
        *n = 1;
        return 1;
    }
    *n = over ? 0 : count;
    return over ? 1 : 0;
}
