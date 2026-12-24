/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* eval_stack — the offline model of the whole-frame stack (Step 4's gates): kd_pixel's own
 * assembly, replayed over the per-thing draws' own samples with the frame's effect words.
 *
 * The per-thing samples come from the PROVEN models (Steps 1-3: eval_text/eval_affine for
 * the layers, eval_sprite for the sprites, eval_element for the element folds); the
 * assembly itself -- kd_mask (the windows), kd_top (the priorities, sprites winning ties),
 * kd_through (the see-through with/without mix), kd_compose (the BLDCNT blend/brighten/
 * darken), kd_split (the one-screen source form), the master brightness, the 3D's alpha
 * and fine colour -- is compose.h's own code, instantiated here against the emitted stack
 * state: the desc words, the 3D layer's image and the VRAM bank the stack pass binds.
 *
 * The gate (tools/tests/stack_diff.c) diffs this against the emulator's kd_pixel whole: a
 * pass proves the GL path's samples + effect state == the emulator's per-pixel compose,
 * which is everything the hardware's scissor/blend/brightness state must reproduce. */

#ifndef KHDAYS_GL2D_EVAL_STACK_H
#define KHDAYS_GL2D_EVAL_STACK_H

#include "eval_affine.h"
#include "eval_element.h"
#include "eval_sprite.h"
#include "eval_text.h"
#include "gl2d.h"
#include "render2d.h"

#include <stdint.h>

/* One frame's snapshots, taken as the renderer emits each draw (the shadow only holds the
 * last bindings, so the gate copies each program's bindings out as it goes). */
typedef struct gl2d_stack_frame {
    /* the per-thing bindings, one per program, as emitted */
    gl2d_text_bindings text[4];    /* layer b's, valid when kind_texts[b] */
    gl2d_affine_bindings affine[4]; /* layer b's, valid when kind_affines[b] */
    gl2d_sprite_bindings sprites; /* valid when has_sprites */
    gl2d_element_bindings elements; /* valid when has_elements */
    int kind_texts[4], kind_affines[4];
    int has_sprites, has_elements;
    /* the stack pass's own bindings: the desc's words, the 3D image, the VRAM bank */
    const uint32_t *desc;
    const uint32_t *layer3d; /* or NULL: the frame reads no 3D */
    const uint8_t *vram;     /* or NULL: not the display-2 form */
    uint32_t scale;
    uint32_t source3d;
    /* the sprite answer's fields as the evaluator hands them (colour/prio/mode/window) */
} gl2d_stack_frame;

/* The whole pixel at the dot (x, row) with the output pixel's place (fx, fy) inside it:
 * kd_pixel's own answer, assembled from the frame's snapshots. The display forms the
 * emulator itself refuses never reach here (the gate refuses them first). */
uint32_t gl2d_eval_stack_pixel(const gl2d_stack_frame *f, int x, int row, uint32_t fx,
                               uint32_t fy);

#endif /* KHDAYS_GL2D_EVAL_STACK_H */
