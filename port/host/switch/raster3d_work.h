/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* raster3d's resumed dispatch (seq_tiles): the 8x8 thread groups that cover every tile with work.
 *
 * Only the box of tiles with work is dispatched: raster3d.comp.glsl draws each thread at its
 * gl_GlobalInvocationID plus the box's first pixel (Params unused0/unused1 = gx0 * 8, gy0 * 8, set by
 * raster3d_deko3d.c). de9dc3dc's hand edit of that offset was lost when 886b1feb regenerated the shader (the
 * lock-on reticle then stopped at a tile row, so the box started at group 0); scripts/gen-switch-compute.py's
 * first_pixel_patch now applies it on every regeneration. The gain: a reticle low or right on the screen no
 * longer dispatches every group above and left of it (the 10-20 ms HUD 3D frames).
 * Host-tested by tools/tests/raster3d_work_test.c. */
#ifndef KHDAYS_RASTER3D_WORK_H
#define KHDAYS_RASTER3D_WORK_H

#include <stdint.h>

typedef struct {
    uint32_t gx0, gy0; /* the box's first group (the shader adds gx0 * 8, gy0 * 8 to its invocation ID) */
    uint32_t gx, gy;   /* the groups dispatched across and down; 0: no tile has work */
} KhdaysRaster3dWork;

/* count: tiles_x * tiles_y polygons per tile; `tile` DS pixels a tile, `scale` target pixels a DS pixel;
 * groups_x/groups_y: the whole target's groups (the last tile row or column takes the target's rest) */
static inline KhdaysRaster3dWork khdays_raster3d_work(const uint32_t *count, int tiles_x, int tiles_y, int tile,
                                                      int scale, uint32_t groups_x, uint32_t groups_y)
{
    KhdaysRaster3dWork w = {0, 0, 0, 0};
    int x0 = tiles_x, y0 = tiles_y, x1 = -1, y1 = -1;
    for (int ty = 0; ty < tiles_y; ++ty) {
        for (int tx = 0; tx < tiles_x; ++tx) {
            if (count[ty * tiles_x + tx] != 0) {
                x0 = tx < x0 ? tx : x0;
                x1 = tx > x1 ? tx : x1;
                y0 = ty < y0 ? ty : y0;
                y1 = ty;
            }
        }
    }
    if (x1 < 0) {
        return w;
    }
    w.gx0 = (uint32_t)(x0 * tile * scale) / 8u; /* the group holding the box's first pixel */
    w.gy0 = (uint32_t)(y0 * tile * scale) / 8u;
    {
        const uint32_t gx1 = x1 == tiles_x - 1 ? groups_x : (uint32_t)((x1 + 1) * tile * scale) / 8u;
        const uint32_t gy1 = y1 == tiles_y - 1 ? groups_y : (uint32_t)((y1 + 1) * tile * scale) / 8u;
#ifdef KHDAYS_WORK_SABOTAGE
        w.gx = (gx1 < groups_x ? gx1 : groups_x) - w.gx0 - 1u; /* one group short: the box's last column lost */
#else
        w.gx = (gx1 < groups_x ? gx1 : groups_x) - w.gx0;
#endif
        w.gy = (gy1 < groups_y ? gy1 : groups_y) - w.gy0;
    }
    return w;
}

/* The same work as up to KHDAYS_WORK_BOXES boxes that share no tile, each dispatched alone with its own first pixel:
 * a reaction mark and a reticle far apart no longer dispatch everything between them, nor a ring its middle. A tile
 * is `scale` groups across and down, so no group is in two boxes and none is drawn twice (a mark's blend would show
 * twice). Each row's runs of tiles with work; a run just under the same run of the row before makes its box taller.
 * Returns how many; more than fit: the one box khdays_raster3d_work gives. */
#define KHDAYS_WORK_BOXES 48
static inline int khdays_raster3d_boxes(const uint32_t *count, int tiles_x, int tiles_y, int tile, int scale,
                                        uint32_t groups_x, uint32_t groups_y, KhdaysRaster3dWork *box)
{
    struct { int x0, x1, y0, y1; } b[KHDAYS_WORK_BOXES];
    int n = 0;
    for (int ty = 0; ty < tiles_y; ++ty) {
        for (int tx = 0; tx < tiles_x; ++tx) {
            const int x0 = tx;
            int k;
            if (count[ty * tiles_x + tx] == 0) {
                continue;
            }
            while (tx + 1 < tiles_x && count[ty * tiles_x + tx + 1] != 0) {
                ++tx;
            }
            for (k = 0; k < n && !(b[k].x0 == x0 && b[k].x1 == tx && b[k].y1 == ty - 1); ++k) {
            }
            if (k < n) {
                b[k].y1 = ty;
            } else if (n == KHDAYS_WORK_BOXES || (tile * scale) % 8 != 0) {
                box[0] = khdays_raster3d_work(count, tiles_x, tiles_y, tile, scale, groups_x, groups_y);
                return 1;
            } else {
                b[n].x0 = x0;
                b[n].x1 = tx;
                b[n].y0 = b[n].y1 = ty;
                ++n;
            }
        }
    }
    for (int k = 0; k < n; ++k) {
        const uint32_t per = (uint32_t)(tile * scale) / 8u;
        const uint32_t gx1 = b[k].x1 == tiles_x - 1 ? groups_x : (uint32_t)(b[k].x1 + 1) * per;
        const uint32_t gy1 = b[k].y1 == tiles_y - 1 ? groups_y : (uint32_t)(b[k].y1 + 1) * per;
        box[k].gx0 = (uint32_t)b[k].x0 * per;
        box[k].gy0 = (uint32_t)b[k].y0 * per;
        box[k].gx = (gx1 < groups_x ? gx1 : groups_x) - box[k].gx0;
        box[k].gy = (gy1 < groups_y ? gy1 : groups_y) - box[k].gy0;
#ifdef KHDAYS_BOXES_SABOTAGE
        box[k].gy += box[k].gy0 + box[k].gy < groups_y; /* a row too many: groups drawn by two boxes */
#endif
    }
    return n;
}

#endif
