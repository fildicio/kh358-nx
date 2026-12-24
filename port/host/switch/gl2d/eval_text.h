/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* eval_text — the offline model of the text program's fragment shader (Step 1's gates).
 *
 * What the .dksh will compute on deko3d, written once here so the offline gates can replay
 * a text layer's quad into pixels with no GPU: it reads ONLY what the renderer bound (the
 * program's uniform page and the texture units, straight out of the gl2d shadow), so a gate
 * diff convicts the renderer's encoding as much as this algebra. The HD tile sampling is
 * the shared kernel (compose.h's kd_hd family -- the same code the GPU's own compose
 * shader runs, and what the text .dksh ports verbatim); the layer algebra around it (the
 * map's 256x256 blocks, the scroll's wrap, the flips, the 4/8-bit texels, the palettes,
 * the cells left out, the mosaic) is this file's own, written against the draw's contract.
 *
 * Build with the other gl2d sources; no GPU, no game code. */

#ifndef KHDAYS_GL2D_EVAL_TEXT_H
#define KHDAYS_GL2D_EVAL_TEXT_H

#include "gl2d.h"
#include "render2d.h"

#include <stdint.h>

typedef struct gl2d_text_bindings {
    uint32_t u[GL2D_TU_WORDS]; /* the program's uniform page (render2d.h's contract) */
    const uint8_t *bg;         /* unit 0: the layers memory + the HD map words */
    const uint8_t *bgext;      /* unit 1 */
    const uint8_t *palette;    /* unit 2: 0x400 bytes */
    const uint8_t *hd;         /* unit 3: the HD tiles, or NULL (never read then) */
    const uint8_t *left;       /* unit 4: the left-out words */
} gl2d_text_bindings;

/* Read the bindings the renderer last made out of the shadow (the bound textures' own
 * copies and the program's uniform page). 0: the text program is not bound. */
int gl2d_eval_text_bindings(gl2d_ctx *ctx, gl2d_text_bindings *out);

/* The fragment at the output pixel (x, fx) x (row, fy) of the N x N -- fx/fy its place
 * inside the DS dot: the quad's interpolated uv at the pixel's centre is the compose's own
 * (x + (fx + 0.5) / N). The layer's colour as kd_layer gives it: KD_OPAQUE | BGR555,
 * KD_HD | RGB888 for a replaced tile, or 0. */
uint32_t gl2d_eval_text_sample(const gl2d_text_bindings *t, int x, int row, uint32_t fx,
                               uint32_t fy);

#endif /* KHDAYS_GL2D_EVAL_TEXT_H */
