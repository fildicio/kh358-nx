/* raster3d's resumed dispatch (seq_tiles): the 8x8 thread groups that cover every tile with work.
 *
 * raster3d.comp.glsl places each thread at its gl_GlobalInvocationID: de9dc3dc's hand edit (adding the box's
 * first pixel, Params unused0/unused1) was lost when 886b1feb regenerated the shader. A dispatch that starts
 * at the box's first group but the shader drawing from pixel 0 cut everything below (and right of) the box's
 * size: the lock-on reticle stopped at a tile row. So the dispatch always starts at group 0 and ends past the
 * last tile with work; the gain stays for work high on the screen or to the left (the examine mark).
 * Host-tested by tools/tests/raster3d_work_test.c. */
#ifndef KHDAYS_RASTER3D_WORK_H
#define KHDAYS_RASTER3D_WORK_H

#include <stdint.h>

typedef struct {
    uint32_t gx0, gy0; /* the first group (the shader's pixel 0 is group 0's: always 0) */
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
#ifdef KHDAYS_WORK_SABOTAGE
    w.gx0 = (uint32_t)(x0 * tile * scale) / 8u; /* de9dc3dc's first group, which the shader no longer adds */
    w.gy0 = (uint32_t)(y0 * tile * scale) / 8u;
#else
    (void)x0;
    (void)y0;
#endif
    {
        const uint32_t gx1 = x1 == tiles_x - 1 ? groups_x : (uint32_t)((x1 + 1) * tile * scale) / 8u;
        const uint32_t gy1 = y1 == tiles_y - 1 ? groups_y : (uint32_t)((y1 + 1) * tile * scale) / 8u;
        w.gx = (gx1 < groups_x ? gx1 : groups_x) - w.gx0;
        w.gy = (gy1 < groups_y ? gy1 : groups_y) - w.gy0;
    }
    return w;
}

#endif
