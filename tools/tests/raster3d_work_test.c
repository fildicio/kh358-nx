/* raster3d's resumed dispatch (raster3d_work.h) proved on the host: raster3d.comp.glsl draws each thread at
 * its gl_GlobalInvocationID (no first-pixel offset), so every pixel of every tile with work must be a thread of
 * the dispatch. The lock-on reticle (9 Dec): work in tiles y 3..7 dispatched 5 tile rows from row 0, the
 * reticle cut at DS row 48.
 * Build and run (from the repository root):
 *   cc -std=c11 -O2 -Wall -Wextra -I port/host/switch -o build/raster3d_work_test \
 *      tools/tests/raster3d_work_test.c && build/raster3d_work_test
 * The sabotage (must FAIL: de9dc3dc's first group, which the regenerated shader no longer adds):
 *   cc -std=c11 -O2 -DKHDAYS_WORK_SABOTAGE -I port/host/switch -o build/raster3d_work_sabotage \
 *      tools/tests/raster3d_work_test.c && build/raster3d_work_sabotage */
#include "raster3d_work.h"

#include <stdio.h>
#include <string.h>

#define TILE 8
#define TILES_Y 24
#define MAX_X 64

static uint32_t count[MAX_X * TILES_Y];
static int failures;

static void mark(int tiles_x, int x0, int x1, int y0, int y1)
{
    for (int ty = y0; ty <= y1; ++ty) {
        for (int tx = x0; tx <= x1; ++tx) {
            count[ty * tiles_x + tx] += 1;
        }
    }
}

/* every target pixel of a tile with work is drawn by a thread at (x, y) = its invocation ID; returns the
 * dispatch's share of the whole target's groups */
static double check(const char *name, int columns, int scale)
{
    const int tiles_x = (columns + TILE - 1) / TILE;
    const uint32_t groups_x = ((uint32_t)(columns * scale) + 7u) / 8u;
    const uint32_t groups_y = ((uint32_t)(TILES_Y * TILE * scale) + 7u) / 8u;
    const KhdaysRaster3dWork w = khdays_raster3d_work(count, tiles_x, TILES_Y, TILE, scale, groups_x, groups_y);
    int missed = 0, any = 0;
    if (w.gx > groups_x || w.gy > groups_y) {
        printf("FAIL %s (scale %d): %ux%u groups, past the target's %ux%u\n", name, scale, w.gx, w.gy, groups_x,
               groups_y);
        ++failures;
    }
    for (int ty = 0; ty < TILES_Y; ++ty) {
        for (int tx = 0; tx < tiles_x; ++tx) {
            if (count[ty * tiles_x + tx] == 0) {
                continue;
            }
            any = 1;
            for (int y = ty * TILE * scale; y < (ty + 1) * TILE * scale; ++y) {
                for (int x = tx * TILE * scale; x < (tx + 1) * TILE * scale && x < columns * scale; ++x) {
                    missed += (uint32_t)x >= w.gx * 8u || (uint32_t)y >= w.gy * 8u;
                }
            }
        }
    }
    if (missed != 0 || (!any && (w.gx | w.gy) != 0)) {
        printf("FAIL %s (scale %d): %d pixels of tiles with work drawn by no thread (dispatch %ux%u from %u,%u)\n",
               name, scale, missed, w.gx, w.gy, w.gx0, w.gy0);
        ++failures;
    }
    return (double)(w.gx * w.gy) / (double)(groups_x * groups_y);
}

int main(void)
{
    for (int scale = 1; scale <= 4; ++scale) {
        const int widths[] = {256, 342, 260};
        for (int k = 0; k < 3; ++k) {
            const int columns = widths[k], tiles_x = (columns + TILE - 1) / TILE;
            memset(count, 0, sizeof(count));
            mark(tiles_x, 21, 26, 3, 8); /* the lock-on reticle (seqtrace: tiles x 21..26 y 3..8) */
            mark(tiles_x, 0, 5, 3, 4);   /* the HUD's program 5 */
            check("reticle", columns, scale);

            memset(count, 0, sizeof(count));
            mark(tiles_x, 21, 26, 4, 7);
            check("reticle alone", columns, scale);

            memset(count, 0, sizeof(count));
            mark(tiles_x, 8, 18, 9, 13); /* the examine mark */
            const double share = check("examine mark", columns, scale);
            if (share >= 0.75) {
                printf("FAIL examine mark (scale %d): %.0f%% of the groups, the gain lost\n", scale, share * 100.0);
                ++failures;
            }

            memset(count, 0, sizeof(count));
            mark(tiles_x, tiles_x - 1, tiles_x - 1, TILES_Y - 1, TILES_Y - 1); /* the last tile: the rest */
            check("last tile", columns, scale);

            memset(count, 0, sizeof(count));
            check("no work", columns, scale);
        }
    }
    if (failures != 0) {
        printf("raster3d_work_test: %d failures\n", failures);
        return 1;
    }
    printf("raster3d_work_test: PASS\n");
    return 0;
}
