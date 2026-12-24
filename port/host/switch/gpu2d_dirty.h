/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gpu2d_dirty: the rectangle of an engine's screen its 2D compose must write again when the only thing
 * that changed since the last compose is some of its elements' HD pictures (compose2d_deko3d.c's
 * WHY_HD with everything else the same). Every element whose picture or place changed is covered at
 * both its old and its new place (a moved or vanished element ghosts otherwise), the union rounded out
 * to the dispatch's groups (the shaders' part origin is in groups of 8 dots: port/switch/shaders/
 * compose2d*.comp.glsl's Params.part), and the rest of the screen keeps the compose before's pixels.
 * Pure C, no GPU: tools/tests/gpu2d_dirty_test.c checks the rectangle (and its sabotages fail it). */
#ifndef KHDAYS_GPU2D_DIRTY_H
#define KHDAYS_GPU2D_DIRTY_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GPU2D_DIRTY_DW 256 /* the DS's dots (the composes' W and H) */
#define GPU2D_DIRTY_DH 192

/* An element's place and picture (compose2d_deko3d.c's KE_X..KE_H and KE_IMAGE words) */
typedef struct KhdaysGpu2dDirtyEl {
    uint32_t image, fills; /* its picture and khdays_hd_nx_fills of it (the pictures' refills) */
    float x, y, w, h;      /* its place in DS dots (floats, as the records hold them) */
} KhdaysGpu2dDirtyEl;

/* DS dots, x1/y1 one past; empty when x1 <= x0 or y1 <= y0. Multiples of 8 (the dispatch's groups). */
typedef struct KhdaysGpu2dDirtyRect {
    int x0, y0, x1, y1;
} KhdaysGpu2dDirtyRect;

/* The dots a compose must write again: every element whose picture or place changed (by index: the
 * records' own order), at its old and its new place, unioned. Returns 0 with *rect (possibly empty:
 * nothing can change) or 1: compose the whole screen (a place not a number, or the rectangle covers
 * more than 60% of the screen -- a partial compose there pays for two passes over most of it).
 * `mosaic`: a layer has KDL_MOSAIC (a change reaches its mosaic block's dots: +-16). */
int khdays_gpu2d_dirty_rect(const KhdaysGpu2dDirtyEl *was, uint32_t was_n, const KhdaysGpu2dDirtyEl *now,
                            uint32_t now_n, int mosaic, KhdaysGpu2dDirtyRect *rect);

/* The dots a compose must write again as one rectangle per run of touched 8-dot groups (the group's
 * row: y0/y1 one group's 8 dots, x0/x1 the run's tiles) -- the same elements as
 * khdays_gpu2d_dirty_rect's (old and new places) AND every quad's screen rectangle: the quads blend
 * over the pixels under them (quads2d.frag.glsl), so a kept pixel would keep a blend the compose
 * before baked in -- double-blended where the quad is now, ghosting where it was (the quads' current
 * and the compose before's rectangles both: `quads` holds both frames'). One rect per run keeps each
 * rectangle tight where the changes are scattered (the pictures' HUD), the dispatch cost per rect
 * small (a run's dots, not the bounding box's). Returns 0 with *rects_n rects (possibly 0: nothing
 * can change) or 1: compose the whole screen (a place not a number, too many runs for the caller's
 * room, or the runs together covering more than 60% of the screen). `mosaic` as above. */
int khdays_gpu2d_dirty_rects(const KhdaysGpu2dDirtyEl *was, uint32_t was_n, const KhdaysGpu2dDirtyEl *now,
                             uint32_t now_n, const KhdaysGpu2dDirtyRect *quads, uint32_t quads_n, int mosaic,
                             KhdaysGpu2dDirtyRect *rects, uint32_t rects_max, uint32_t *rects_n);

/* The rects an engine's HUD pieces cover (onescreen_switch.c's hud_pieces: one rect a piece -- the
 * piece's polygons' boxes' bounding box, rounded out to the dispatch's groups of 8 dots; each piece
 * (the polygons' group) attributed to its own rect). The engine's one-screen mode composes only
 * these: the picture shows its screen nowhere else, so its pixels outside stay as they are (stale
 * is invisible there). Returns 0 with *rects_n rects or 1: a box not a number or no room (the
 * caller composes whole). *rects_n 0 with n > 0 means no piece has a visible box -- the caller must
 * NOT treat that as "compose nothing". No 60% rule: these are the engine's whole visible window,
 * not a change's area -- the whole screen would compose more, never less. */
int khdays_gpu2d_pieces_rects(const float *x0, const float *x1, const float *y0, const float *y1,
                              const int *group, int n, KhdaysGpu2dDirtyRect *rects, uint32_t rects_max,
                              uint32_t *rects_n);

/* The dots a partial compose's 3D-only passes must cover when the engine's 3D layer changed too
 * (gpu2d_dirty3d): two W x H RGBA8 layers, the bounding box of their differing pixels, a dot round each
 * changed pixel (the N-scale pixels read the 3D at their dot's edge too), rounded out to the dispatch's
 * groups of 8 dots. Returns 0 with *rect (possibly empty: the layers are the same) or 1: the change
 * covers more than 60% of the screen -- the passes run whole as before (the camera's move changes nearly
 * every pixel; a rectangle there keeps nothing). */
int khdays_gpu2d_dirty_rect3d(const void *was, const void *now, KhdaysGpu2dDirtyRect *rect);

#ifdef __cplusplus
}
#endif

#endif
