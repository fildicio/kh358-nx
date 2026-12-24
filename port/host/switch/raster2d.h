/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* RASTER2D (gpu2d_raster, settings.ini off|on|ab): the 2D's DS text BG layers drawn as GPU quads -- one
 * full-screen textured quad a layer, the map/chars tile lookup in the fragment (raster2d.frag.glsl) --
 * instead of the compute compose's per-dot walk of them, so a FULL 2D redraw is cheap and no skip logic
 * is needed. The rest of the frame (sprites, other layers, elements) still composes as today; a layer
 * only leaves the compose where this header's gate proves the quads' pixels are the compose's own
 * (nothing of the compose shows over the layer), so the result is bit-identical -- tools/tests/
 * raster2d_test.c proves it against port/gfx/compose.h's reference (compose_host.c) and must catch the
 * -DRASTER2D_SABOTAGE build. Design: docs/ai-tasks/2d-raster-design.md.
 * PLAN2's correction (13 Dec) applied: the replaced tiles (HD tile sheets, KD_HD_BG map words) are IN
 * -- the fragment samples the HD replacement exactly as compose.h's kd_hd does -- so the frames the
 * user's modded card actually shows are not refused by hd; the frames the slice still cannot draw
 * (elements, windows, master brightness, blend effects, mosaic, sprites over the layers) are refused
 * AND COUNTED (the gpu2d_raster gate line, compose2d_deko3d.c) even with gpu2d_raster = off, so the
 * first hardware run shows how much of real play the slice covers. */
#ifndef KHDAYS_RASTER2D_H
#define KHDAYS_RASTER2D_H

#include <stdint.h>

/* Why one of the engine's layers keeps the walk this frame (the gate's census: one count a kept
 * layer under its first failing test, in this list's own order). KHR2D_REF_HD is never given: the
 * replaced tiles are sampled (kd_hd), it stays in the log's line at 0 as the proof of that. */
enum KhdaysRaster2dRef {
    KHR2D_REF_ELEMENTS = 0, /* elements or parts left out in the frame: they show with the layers */
    KHR2D_REF_WINDOW,       /* a window changes what shows per dot */
    KHR2D_REF_BRIGHTNESS,   /* the master brightness changes every output dot */
    KHR2D_REF_BLEND,        /* a blend effect has this layer as first or second target */
    KHR2D_REF_MOSAIC,       /* KDL_MOSAIC snaps the sample to the block's corner */
    KHR2D_REF_SPRITE,       /* a sprite at or above the layer's priority wins the tie over it */
    KHR2D_REF_HD,           /* replaced tiles -- NOT a refusal any more (kept at 0 in the log) */
    KHR2D_REF_OTHER,        /* not engine B / not its layers shown / not a plain KDK_TEXT layer */
    KHR2D_REF_KINDS
};

/* Which of the engine's layers draw as quads over the composed picture this frame, in the DS's
 * top-to-bottom order (the draws take them lowest first, so painter's order matches kd_top's).
 * `desc' is the engine's description words (write_desc's). Returns how many, 0 when every layer
 * keeps the walk; `out_layers' gets the taken slots top-to-bottom, `refused' one count a kept
 * layer under its first failing test (taken + the refusals = the layers the engine shows). What
 * takes and what refuses:
 *  - engine B alone with its layers shown (not forced blank, no VRAM display) -- else OTHER,
 *  - no elements and no parts left out in the frame (they show with the layers) -- else ELEMENTS,
 *  - no window and no master brightness (they change every output dot) -- else WINDOW / BRIGHTNESS,
 *  - per layer (top to bottom): everything above it rasterises too, and it is a plain KDK_TEXT
 *    layer with no mosaic, no blend effect on it (first or second target), and no sprite at or
 *    above its priority (the sprite wins the ties with the layers, kd_top's order) -- else BLEND /
 *    MOSAIC / SPRITE / OTHER. What fails and stops the chain keeps the walk for itself and every
 *    layer under it (each kept layer counted under the topmost failure's own reason).
 *  - replaced tiles nowhere refuse: the fragment samples the HD replacement as compose.h's kd_hd
 *    (the HD map word -> replacement id + tile number -> the sheet texel at hd_2d_scale, indexed
 *    sheets through the game's palettes, colour sheets direct).
 * This is quad_kind's own proof (compose2d_deko3d.c) read for a whole layer instead of an element. */
int khdays_raster2d_layers(const uint32_t *desc, int out_layers[4], int refused[KHR2D_REF_KINDS]);

/* RASTER2D step 0's census (STUDY-2D-RASTER section 4's "add a counter first"): what the real
 * frames actually use of the hard features the single-target raster design must cover -- counted
 * per 300-frame window PER ENGINE (the caller keeps one of these each), whatever gpu2d_raster is
 * set to (cheap CPU counting of the description words, no GPU work). One `raster2d census:` log
 * line a window (compose2d_deko3d.c) prints them. Counters:
 *  - affine / bitmap: the shown BG layers of those kinds (KDK_AFFINE[_EXT] / KDK_BITMAP*),
 *  - spr_mode1 / spr_mode2: the SHOWN sprites in the DS's mode 1 (semi-transparent) and mode 2
 *    (the OBJ window's sprites),
 *  - chain: FRAMES whose blend effect (KD_BLEND's mode) has a first-target and a second-target
 *    set that OVERLAP -- the 3-deep-chain case (a blended pixel under a blended layer) the
 *    painter's-order raster cannot express (section 2's fallback 1),
 *  - blend3d: FRAMES where the 3D layer (KDF_BG0_IS_3D) is itself a blend target -- the 3D
 *    under or through a blend (step 0's "3D-blend frames"),
 *  - windows[3]: FRAMES with WIN0, WIN1 or the sprite window enabled (KDF_WIN_ON_SHIFT's bits),
 *  - mosaic: FRAMES with the mosaic register set (KD_MOSAIC) AND a shown layer asking for it
 *    (KDL_MOSAIC) -- the only way a mosaic can show,
 *  - elements[8]: the ELEMENTS by slot (elements.h's KE_SLOT): BG 0-3, then the sprites'
 *    priorities 0-3 (KES_SPRITES).
 * `records' is the engine's element records (KE_WORDS words each, count desc[KD_ELEMENTS], as
 * compose2d_deko3d.c's built + DESC_BYTES); pass any pointer when the count is 0. */
typedef struct KhdaysRaster2dCensus {
    uint32_t frames;
    uint32_t affine;
    uint32_t bitmap;
    uint32_t spr_mode1;
    uint32_t spr_mode2;
    uint32_t chain;
    uint32_t blend3d;
    uint32_t windows[3];
    uint32_t mosaic;
    uint32_t elements[8];
} KhdaysRaster2dCensus;

void khdays_raster2d_census(const uint32_t *desc, const uint32_t *records, KhdaysRaster2dCensus *c);

/* The raster fragment's texel at the engine's DS dot (x, row): compose.h's kd_text algebra without
 * its left-out cell and mosaic branches (khdays_raster2d_layers refuses the frames those can fire
 * in), WITH its kd_hd replaced tile (PLAN2's correction: the fragment samples the HD replacement
 * exactly as compose.h's kd_hd does, both sheet kinds -- the indexed ones through the game's
 * palettes) -- the map's 256x256 blocks, the entry's flips, the 4/8-bit texels and the palettes,
 * word for word what raster2d.frag.glsl computes. `bg' is the engine's layers memory WITH its HD
 * map words past the pages (compose_host.c's layout), `bgext' its extended palettes, `hd' the HD
 * replacements buffer; (fx, fy) is the output pixel's place inside the DS dot at `scale' x `scale'
 * (kd_hd's KD_SUB_X/KD_SUB_Y/KD_PIXEL). Returns KD_OPAQUE | BGR555, KD_HD | RGB888 where a
 * replaced tile's own colour shows, or 0 where the layer shows nothing. */
uint32_t khdays_raster2d_text(const uint32_t *desc, const uint8_t *bg, const uint8_t *bgext,
                              const uint32_t *hd, int b, int x, int row, uint32_t fx, uint32_t fy,
                              uint32_t scale);

#endif /* KHDAYS_RASTER2D_H */
