/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* eval_element — the offline model of the element program's fragment + the fold (Step 3's
 * gates). The fold that places the elements in the DS's composition -- kd_element_layer's
 * through-weighted accumulation over the layer's own colour, kd_element_sprites' slot rule
 * over the sprite answer -- is written here against the stream's own records and the
 * program's own uniforms, exactly as the .dksh's fragment + the stack assembly will read
 * them. The element's own texel comes from the bound hd buffer (the image's hold, the
 * replacement table's words), as kd_element_texel reads it. */

#ifndef KHDAYS_GL2D_EVAL_ELEMENT_H
#define KHDAYS_GL2D_EVAL_ELEMENT_H

#include "gl2d.h"
#include "render2d.h"

#include <stdint.h>

typedef struct gl2d_element_bindings {
    uint32_t u[GL2D_EU_WORDS]; /* the element program's uniform page (render2d.h's contract) */
    const uint8_t *hd;        /* unit 0: the HD tiles and the elements' images */
    const uint8_t *palette;   /* unit 1: 0x400 bytes */
    const uint8_t *bgext;     /* unit 2: the engine's extended layer palettes */
    const uint32_t *verts;    /* the bound VBO's words: 4 x GL2D_EV_WORDS an element */
    uint32_t elements;        /* how many quads the stream holds */
} gl2d_element_bindings;

/* Read the bindings the renderer last made out of the shadow. 0: not bound. */
int gl2d_eval_element_bindings(gl2d_ctx *ctx, gl2d_element_bindings *out);

/* kd_element_layer's own fold over the stream's records: layer b's colour with the
 * elements that take its slot, `base` the layer's own colour. */
uint32_t gl2d_eval_element_layer(const gl2d_element_bindings *t, int b, int x, int row,
                                 uint32_t fx, uint32_t fy, uint32_t base);

/* kd_element_sprites' own fold over the stream's records: the sprite answer with the
 * elements that take the sprites' slots, base[0..3] the sprite's colour/prio/mode/window.
 * out[0..3] the folded answer. */
void gl2d_eval_element_sprites(const gl2d_element_bindings *t, int x, int row, uint32_t fx,
                                uint32_t fy, const uint32_t base[4], uint32_t out[4]);

#endif /* KHDAYS_GL2D_EVAL_ELEMENT_H */
