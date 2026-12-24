/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* picture_fast (settings.ini): the tiles of the one-screen picture a shape or a piece can reach, and the class
 * "ground only" -- plain C so tools/tests/picture_fast_test.c checks it on the host.
 *
 * onescreen_deko3d.c's bin_tiles lists, per 8 x 8 DS-dot tile, every shape (and piece) whose destination box
 * (plus 1/64 dot) touches it; a texel is drawn from a shape only inside that shape's box (or any column/row of
 * it when the shape repeats), so a tile no box touches shows the ground (the 3D, else the backdrop) and
 * nothing else. The boxes moved here from bin_tiles unchanged (the same floats, the same floor) so the one
 * truth is tested. */
#ifndef KHDAYS_PIC_TILEBOX_H
#define KHDAYS_PIC_TILEBOX_H

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "../../gfx/onescreen.h"

#define KHDAYS_PIC_BIN 8 /* DS dots a tile's side */

/* the tiles (a..b) a [lo, hi] span of DS dots touches, clamped to 0..limit-1 */
static inline void khdays_pic_bin_range(float lo, float hi, int limit, int *a, int *b)
{
    float fa = floorf(lo / KHDAYS_PIC_BIN), fb = floorf(hi / KHDAYS_PIC_BIN);
    fa = fa < 0.0f ? 0.0f : fa;
    fb = fb > (float)(limit - 1) ? (float)(limit - 1) : fb;
#ifdef PIC_TILEBOX_SABOTAGE
    fb -= 1.0f; /* the last tile of every box left out */
#endif
    *a = (int)fa;
    *b = (int)fb;
}

/* a shape's tile box (words `s`, KO_WORDS of them): x0..x1, y0..y1; empty when x1 < x0 or y1 < y0 */
static inline void khdays_pic_shape_box(const uint32_t *s, int tiles_x, int rows, float margin, int *x0, int *x1,
                                        int *y0, int *y1)
{
    float d[4];
    memcpy(d, s + KO_DST_X1, sizeof(d));
    if (s[KO_FLAGS] & KOF_REPEAT_X) {
        *x0 = 0;
        *x1 = tiles_x - 1;
    } else {
        khdays_pic_bin_range(d[0] - margin, d[2] + margin, tiles_x, x0, x1);
    }
    if (s[KO_FLAGS] & KOF_REPEAT_Y) {
        *y0 = 0;
        *y1 = rows - 1;
    } else {
        khdays_pic_bin_range(d[1] - margin, d[3] + margin, rows, y0, y1);
    }
}

/* a piece's tile box from its rectangle r[4] in the backdrop's dots (the texel is a dot x n there) */
static inline void khdays_pic_piece_box(const float *r, float backdrop_scale, float backdrop_x, float backdrop_y,
                                        float n, int tiles_x, int rows, float margin, int *x0, int *x1, int *y0,
                                        int *y1)
{
    khdays_pic_bin_range((r[0] * backdrop_scale + backdrop_x) / n - margin,
                         (r[2] * backdrop_scale + backdrop_x) / n + margin, tiles_x, x0, x1);
    khdays_pic_bin_range((r[1] * backdrop_scale + backdrop_y) / n - margin,
                         (r[3] * backdrop_scale + backdrop_y) / n + margin, rows, y0, y1);
}

/* 1: the tile shows the ground alone -- no shape and no piece is listed for it. `count` the shapes binned to
 * the tile (bins[t + 1] - bins[t]), `placed` the pieces (pic_buckets.h's khdays_pic_placed). */
static inline int khdays_pic_ground_only(uint32_t count, uint32_t placed)
{
#ifdef PIC_TILEBOX_SABOTAGE
    return count <= 1u && placed == 0u; /* a tile with one shape taken for ground only */
#else
    return count == 0u && placed == 0u;
#endif
}

#endif /* KHDAYS_PIC_TILEBOX_H */
