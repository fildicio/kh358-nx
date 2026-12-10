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
