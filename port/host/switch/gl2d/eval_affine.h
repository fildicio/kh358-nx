/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* eval_affine — the offline model of the affine program's fragment shader (Step 1's
 * half-step: the affine, affine-ext, bitmap-256, bitmap-direct and large-bitmap layers,
 * kd_affine's own paths). As eval_text: it reads ONLY what the renderer bound, so a gate
 * diff can convict the renderer's encoding as much as this algebra; the HD sampling is the
 * shared compose.h kernel (kd_hd, kd_hd_bitmap -- what the .dksh ports verbatim). */

#ifndef KHDAYS_GL2D_EVAL_AFFINE_H
#define KHDAYS_GL2D_EVAL_AFFINE_H

#include "gl2d.h"
#include "render2d.h"

#include <stdint.h>

typedef struct gl2d_affine_bindings {
    uint32_t u[GL2D_AU_WORDS]; /* the affine program's uniform page (render2d.h's contract) */
    const uint8_t *bg;         /* unit 0: the layers memory + the HD map words */
    const uint8_t *bgext;      /* unit 1 */
    const uint8_t *palette;    /* unit 2: 0x400 bytes */
    const uint8_t *hd;         /* unit 3: the HD tiles, or NULL (never read then) */
} gl2d_affine_bindings;

/* Read the bindings the renderer last made out of the shadow. 0: the affine program is not
 * bound with its textures. */
int gl2d_eval_affine_bindings(gl2d_ctx *ctx, gl2d_affine_bindings *out);

/* The fragment at the output pixel (x, fx) x (row, fy) of the N x N, the affine layer's
 * colour as kd_layer gives it: KD_OPAQUE | BGR555, KD_HD | RGB888, or 0. */
uint32_t gl2d_eval_affine_sample(const gl2d_affine_bindings *t, int x, int row, uint32_t fx,
                                 uint32_t fy);

#endif /* KHDAYS_GL2D_EVAL_AFFINE_H */
