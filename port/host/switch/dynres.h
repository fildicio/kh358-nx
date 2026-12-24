/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* dyn_res (settings.ini, default off): the 3D's hardware draws (native3d_deko3d.c) at fewer pixels while the GPU's
 * frame runs long, back at the full hd_scale where it is calm. Only the native draws shrink: native3d_pack_dyn
 * grows them back into raster3d's full-size targets, so the rest of the 3D (raster3d's resume, finish3d) and
 * all the 2D (compose2d, gl2d, the picture pass) stay at hd_scale and read the 3D as today.
 *
 * Plain C (no libnx): the Switch build and the host test (tools/tests/dynres_test.c) compile the same file. */
#ifndef KHDAYS_DYNRES_H
#define KHDAYS_DYNRES_H

#include <stdint.h>

/* The levels: the 3D's scale is hd_scale * KHDAYS_DYNRES_TWELFTHS[level] / 12 (3, 2.75, 2.5, 2.25, 2 at hd_scale
 * 3), and never under dyn_res_min the DS's (settings.ini, khdays_dynres_size's floor): the user's hard minimum.
 * Levels past dyn_res_min's are not stepped to (khdays_dynres_min_level) and their sizes clamp up to its floor. */
#define KHDAYS_DYNRES_LEVELS 5
extern const int KHDAYS_DYNRES_TWELFTHS[KHDAYS_DYNRES_LEVELS];
/* dyn_res_min's setting value, in quarter DS pixels: KHDAYS_DYNRES_MIN_QUARTERS is the default floor 2.5x (as
 * before the setting), the allowed ones 8 (2.0x), 9 (2.25x) and 10 (2.5x) */
#define KHDAYS_DYNRES_MIN_QUARTERS 10

/* The controller's timing, in measured frames (~30 a second) */
#define KHDAYS_DYNRES_SETTLE 3      /* frames after a change not judged: drawn at the old level, in flight */
#define KHDAYS_DYNRES_HOLD 15       /* at most one change every half second */
#define KHDAYS_DYNRES_DROP 4        /* frames over the target in a row before a step down */
#define KHDAYS_DYNRES_RAISE 30      /* frames comfortably under before a step up (one second) */
#define KHDAYS_DYNRES_RAISE_MAX 450 /* ... doubled each time a step up is undone within REVERT, up to this */
#define KHDAYS_DYNRES_REVERT 90     /* a step down this soon after a step up: the step up was wrong */
#define KHDAYS_DYNRES_CALM 900      /* this many frames without a change: the raise wait back to RAISE */
#define KHDAYS_DYNRES_MARGIN 2.0    /* ms under the target the next level up must be predicted at */
#define KHDAYS_DYNRES_GAIN 1.0      /* ms a step down must be predicted to save (else the 3D is not the cost) */

typedef struct KhdaysDynRes {
    double target_ms; /* the GPU frame span aimed under */
    int level;        /* 0: full scale */
    int min_level;    /* the deepest level dyn_res_min allows at the scale init was given (khdays_dynres_min_level) */
    int over, under;  /* consecutive frames over the target, comfortably under it */
    int since;        /* measured frames since the last change */
    int raise_need;   /* frames under needed for a step up (grows when steps up are undone) */
    int since_raise;  /* measured frames since the last step up (-1: none) */
    unsigned changes; /* level changes so far */
} KhdaysDynRes;

/* The deepest level whose scale is still at least dyn_res_min's `min_quarters` quarter DS pixels at hd_scale
 * `scale` (level 0, always allowed, when the full scale is under the floor: nothing may shrink), and at most
 * the last level. */
int khdays_dynres_min_level(int scale, int min_quarters);

void khdays_dynres_init(KhdaysDynRes *d, double target_ms, int scale, int min_quarters);

/* One measured frame: its GPU span (the first pass's start to the picture's end), its native 3D draws' GPU ms and
 * the level they were drawn at (-1: not shrinkable -- edge marking, a wireframe, the clear image -- or no native
 * draws). Returns the level for the next frames: never under dyn_res_min's floor (min_level), one level a step. */
int khdays_dynres_step(KhdaysDynRes *d, double span_ms, double draws_ms, int drawn_level);

/* The pixels the draws cover at `level` for a side of `full` = `units` DS pixels x `scale` (the target's width or
 * height): hd_scale * twelfths / 12, rounded up, never under dyn_res_min (`min_quarters` quarter DS pixels);
 * `full` itself at level 0, or when the scale is already at or under the floor. */
int khdays_dynres_size(int full, int units, int scale, int level, int min_quarters);

/* native3d_pack_dyn.comp.glsl's mapping, the same float sums: target pixel `x` of `full` reads drawn pixel
 * `*nearest` of `drawn` (its attributes), and its colour mixes `*lo` and `*hi` by `*t` (bilinear). */
void khdays_dynres_map(int x, int full, int drawn, int *nearest, int *lo, int *hi, float *t);

/* native3d_pack_dyn_sharp.comp.glsl's sharpen (dyn_res_fsr = sharp), the same float sums
 * (tools/tests/dyn_res_sharp_test.c): the bilinear colour `e` of a block whose four drawn corners are `f` (lo),
 * `g` (lo + right), `j` (lo + down) and `k` (lo + right + down), sharpened toward them -- a 5-tap
 * contrast-adaptive unsharp: the corner centroid's gap, less of it where the block's contrast is high, always
 * inside the corners' own range (bounded; a flat block is the identity). Writes the sharpened colour to `out`. */
void khdays_dynres_sharp(const float f[3], const float g[3], const float j[3], const float k[3], const float e[3],
                         float out[3]);

/* The 3D's scale at `level` for hd_scale `scale`, in hundredths (the log's), never under dyn_res_min's
 * `min_quarters` quarter DS pixels (and never above `scale`) */
int khdays_dynres_scale_x100(int scale, int level, int min_quarters);

#endif
