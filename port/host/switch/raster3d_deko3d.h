/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The 3D on the Switch's GPU (raster3d_deko3d.c): raster3d.hlsl through deko3d, in place of
 * gpu/gpu3d.c's CPU rasterizer for the one-screen pass. */
#ifndef KHDAYS_RASTER3D_DEKO3D_H
#define KHDAYS_RASTER3D_DEKO3D_H

#include <deko3d.h>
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
/* CUT3D (gpu3d_trim): 1: this frame's 3D pass was skipped, its kept pixels are the frame's (the
 * picture pass's guard reads it: a kept 3D leaves the picture's sampled images unchanged) */
int khdays_raster3d_nx_kept(void);

/* 1 after the GPU's 3D was given up (the CPU's draws no mod's model). */
/* The draw in two halves, so the CPU works while the GPU draws: the list submitted (one at a time), then
 * its picture waited for and read into `out` (NULL: waited for and dropped). Both 0 when they cannot. */
int khdays_raster3d_nx_submit(const KhdaysFramePackage *p, const KhdaysG3dList *list, int columns, int origin,
                              int scale);

/* The largest N the 3D is asked to draw at (`scale` of submit: each DS pixel N x N, only unfinished): its
 * targets are made for it at the first submit, so it is said before (later, it is kept as it was). */
void khdays_raster3d_nx_largest(int scale);

int khdays_raster3d_nx_collect(uint32_t *out);

int khdays_raster3d_nx_given_up(void);
/* The scale to draw `list` at, N (`scale`) asked for: 1 while N is too slow for the GPU, never for a menu's (slow3d.h). */
int khdays_raster3d_nx_scale(const KhdaysG3dList *list, int scale);
void khdays_raster3d_nx_fsr3d(int draw_scale, int light);          /* FSR3D: the 3D's draw N for the next submit */
void khdays_raster3d_nx_fsr3d_take(double *easu_ms, unsigned counts[4]); /* FSR3D: the window's tally, cleared */

/* 1: the lists submitted from now on stop at raster3d's own targets, unfinished (no finish3d, nothing to
 * read back: collect's `out` must be NULL), for onescreen_deko3d.c's pass, which finishes them itself. */
void khdays_raster3d_nx_unfinished(int on);
/* The next submit's 3D waits on the GPU for `fence` first (NULL: none). */
void khdays_raster3d_nx_after(DkFence *fence);

/* raster3d's targets (`attr` 0: the colour, 1: the attributes; R32_Uint, at least 768 x 192, the frame's
 * columns x N from 0), for onescreen_deko3d.c to read once collect has returned 1 (NULL before they are set up). */
const DkImage *khdays_raster3d_nx_image(int attr);
/* The fence the 3D in flight signals (NULL: none): another queue waits on it, the CPU not. */
DkFence *khdays_raster3d_nx_fence(void);

/* The 3D waited last's GPU start and end (its stamps, 614.4 MHz ticks; 0: not drawn), for
 * onescreen_switch.c's timeline once khdays_raster3d_nx_collect has returned 1. */
void khdays_raster3d_nx_stamp(uint64_t *start, uint64_t *end);

/* dyn_res (dynres.h): one frame's GPU span (its first pass's start to its picture's end, onescreen_switch.c's
 * timeline) for the controller, with the last collected 3D's draws; logs `dyn_res:` every 5 s. Nothing without
 * dyn_res. */
void khdays_raster3d_nx_dyn_step(double span_ms);

#ifdef __cplusplus
}
#endif

#endif
