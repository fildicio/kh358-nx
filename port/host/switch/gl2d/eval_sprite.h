/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* eval_sprite — the offline model of the sprite program's fragment shader (Step 2's
 * gates). As the layer models: it reads ONLY what the renderer bound (the program's
 * uniform page, the texture units, and the vertex stream of per-sprite records the draw
 * carries), so a gate diff can convict the renderer's encoding as much as this algebra.
 * The HD tile sampling is the shared compose.h kernel (kd_hd, kd_hd_bitmap); everything
 * around it -- the box, the affine transform, the plain flips, the tile mapping's 1D/2D
 * and bitmap forms, the palette banks, the mode-2 window sprites, the priority rule with
 * its OAM-order ties -- is kd_sprites' own algebra written against the stream. */

#ifndef KHDAYS_GL2D_EVAL_SPRITE_H
#define KHDAYS_GL2D_EVAL_SPRITE_H

#include "gl2d.h"
#include "render2d.h"

#include <stdint.h>

typedef struct gl2d_sprite_bindings {
    uint32_t u[GL2D_SU_WORDS]; /* the sprite program's uniform page (render2d.h's contract) */
    const uint8_t *obj;        /* unit 0: the sprites memory + the HD map words */
    const uint8_t *objext;     /* unit 1 */
    const uint8_t *palette;    /* unit 2: 0x400 bytes (the sprites' own at 256 up) */
    const uint8_t *hd;         /* unit 3: the HD tiles, or NULL (never read then) */
    const uint32_t *verts;     /* the bound VBO's words: 4 x GL2D_SV_WORDS a sprite */
    uint32_t sprites;          /* how many quads the stream holds */
} gl2d_sprite_bindings;

/* Read the bindings the renderer last made out of the shadow. 0: the sprite program is not
 * bound with its stream. */
int gl2d_eval_sprite_bindings(gl2d_ctx *ctx, gl2d_sprite_bindings *out);

/* The sprites at the DS dot (x, row) with the output pixel's place (fx, fy) inside it,
 * kd_sprites' own answer over the drawn quads: out[0] the topmost sprite's colour, out[1]
 * its priority, out[2] its mode, out[3] the window bit. */
void gl2d_eval_sprite_sample(const gl2d_sprite_bindings *t, int x, int row, uint32_t fx,
                             uint32_t fy, uint32_t out[4]);

/* Gate 4b: the same sprites as the raster draws them -- one quad a sprite in the stream's (OAM) order, the clear
 * texels discarded, a D24 depth target cleared to 1.0 with LESS and depth = gl2d_sprite_depth(prio, OAM place),
 * the mode-2 window sprites into a target of their own without depth. `out` as gl2d_eval_sprite_sample's;
 * `unshown` (may be NULL) counts colours that are nonzero but not kd_shown, the one case the depth rule cannot
 * take (the walk lets any later sprite replace them). */
void gl2d_eval_sprite_raster(const gl2d_sprite_bindings *t, int x, int row, uint32_t fx, uint32_t fy,
                             uint32_t out[4], uint32_t *unshown);

/* The depth a sprite's quad is drawn at: prio 0-3 and the OAM place 0-127 make one order, the lowest first. */
#define GL2D_SPRITE_DEPTH_SLOTS 128u
static inline float gl2d_sprite_depth(uint32_t prio, uint32_t oam)
{
    return (float)(prio * GL2D_SPRITE_DEPTH_SLOTS + oam) / (float)(4u * GL2D_SPRITE_DEPTH_SLOTS);
}

#endif /* KHDAYS_GL2D_EVAL_SPRITE_H */
