/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gpu2d_slice (evidence/PLAN.md's lever A): a whole 2D compose spread over N horizontal bands on
 * consecutive frames -- one ~23 ms whole-compose spike becomes N smaller dispatches. The picture is
 * held until the last band lands (never a half-updated picture: the previous complete image stays
 * displayed), and if the engine's inputs drift between the bands the slice is abandoned and a fresh
 * whole compose remakes the image (a band composed from newer inputs than the one before it would
 * seam the picture -- the ghost lesson's half-updated frame).
 *
 * The bands compose every dot of their rows again (no keep, no bounded form under them), so a
 * completed slice is bit for bit the whole compose's image: each dot's compose is its own (the
 * shader's bounded dispatch is the same pass over an origin, compose2d_deko3d.c's `part` bits).
 * Pure C here, host-tested by tools/tests/slice2d_test.c; the Switch's dispatch, hold and lever
 * glue lives in compose2d_deko3d.c and onescreen_switch.c. */
#ifndef KHDAYS_GPU2D_SLICE_H
#define KHDAYS_GPU2D_SLICE_H

#include <stdint.h>

enum {
    KHDAYS_GPU2D_SLICE_NONE = 0,    /* no slice's business: today's plan stands */
    KHDAYS_GPU2D_SLICE_BAND0 = 1,   /* this frame: the first band only; the picture is held */
    KHDAYS_GPU2D_SLICE_BAND = 2,    /* this frame: the in-flight band; the last one shows the picture */
    KHDAYS_GPU2D_SLICE_ABANDON = 3, /* the inputs drifted: a fresh whole compose remakes the image */
};

/* The band `band`'s rows [y0, y1) of a w x h DS-dot screen, in whole 8-dot groups: the bands' rows
 * cover every row exactly once (no seam left uncomposed, none composed twice). w is the screen's
 * width (the bands span it whole). */
void khdays_gpu2d_slice_band(int band, int bands, int w, int h, int *y0, int *y1);

/* The band's dispatch origin (compose2d's `part` bits 0-23: x0/8 | y0/8 << 12) and the dispatch's
 * shape in 8-dot groups (as the bounded forms' rects: the counts the pass multiplies by the scale) */
uint32_t khdays_gpu2d_slice_origin(int x0, int y0);
void khdays_gpu2d_slice_groups(int x0, int y0, int x1, int y1, uint32_t *gw, uint32_t *gh);

/* This frame's action for one engine's image, and the band it composes in *band (BAND0/BAND's rows,
 * or the whole screen when abandoning).
 *
 * `flight`: the engine's image is half composed (its band 0 landed the frame before) -- it must
 * complete this frame whatever the frame planned. `compose`: the frame composes this engine (the
 * caller forces it when flight: a half image is never left for a skip to reuse). `whole`: the
 * compose is today's full-screen one (no bounded form took it). `same`: the image could have been
 * reused -- its inputs did not change since its last compose (reuse2d's own verdict). `eligible`:
 * the slice's gates pass (the caller's: no quads, bands, text, raster path, dump or probe, no
 * tutorial or movie scene, no true whole compose owed). `bands` is N (2 or more).
 *
 * The contract the caller can rely on: an in-flight image always completes this frame -- band by
 * band while its inputs hold (the picture shows it at the last), else a fresh whole compose
 * (ABANDON) -- so never a skip, never two bands one frame, never a slice over a slice. */
int khdays_gpu2d_slice_step(int *flight, int bands, int *band, int compose, int whole, int same,
                            int eligible);

#endif
