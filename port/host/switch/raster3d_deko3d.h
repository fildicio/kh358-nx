/* The 3D on the Switch's GPU (raster3d_deko3d.c): raster3d.hlsl through deko3d, in place of
 * gpu/gpu3d.c's CPU rasterizer for the one-screen pass. */
#ifndef KHDAYS_RASTER3D_DEKO3D_H
#define KHDAYS_RASTER3D_DEKO3D_H

#include <stdint.h>

#include "../../gfx/g3d.h"
#include "../../runtime/display/frame_package.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Draws `list` (its vertices in the target's columns, shifted right by `origin` from the DS's) at
 * `columns` x 192 and writes it, edge-marked and fogged, into `out` as gpu3d.c's khdays_gpu3d_draw
 * does (a word a pixel, `columns` a row). 0: not drawn (the CPU should); after a failure that
 * cannot pass (no GPU set-up, a GPU that did not finish) it always returns 0. */
int khdays_raster3d_nx_draw(const KhdaysFramePackage *p, const KhdaysG3dList *list, int columns, int origin,
                            uint32_t *out);

/* 1 after the GPU's 3D was given up (the CPU's draws no mod's model). */
/* The draw in two halves, so the CPU works while the GPU draws: the list submitted (one at a time), then
 * its picture waited for and read into `out` (NULL: waited for and dropped). Both 0 when they cannot. */
int khdays_raster3d_nx_submit(const KhdaysFramePackage *p, const KhdaysG3dList *list, int columns, int origin);

int khdays_raster3d_nx_collect(uint32_t *out);

int khdays_raster3d_nx_given_up(void);

#ifdef __cplusplus
}
#endif

#endif
