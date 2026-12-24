/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gpu2d_shown (ONESCREEN, after sonofskywalker3/khdays-358-android 07ffe1f5, MIT): on one screen the picture
 * reads the DS screens only through its shapes (port/gfx/onescreen.h), so an engine's 2D need compose only
 * the 8 x 8 dot tiles those shapes' source rectangles touch. This is that set as pure C (no GPU):
 * tools/tests/shown2d_test.c checks it covers every dot the pass reads, and that sabotages fail it. */
#ifndef KHDAYS_SHOWN2D_H
#define KHDAYS_SHOWN2D_H

#include <stdint.h>

#include "gpu2d_dirty.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SHOWN2D_TX (GPU2D_DIRTY_DW / 8)
#define SHOWN2D_TY (GPU2D_DIRTY_DH / 8)

typedef struct KhdaysShown2dTiles {
    uint8_t t[SHOWN2D_TY][SHOWN2D_TX];
} KhdaysShown2dTiles;

/* The tiles of engine `engine`'s screen the shapes (`count` of KO_WORDS words, onescreen.h) read when engine A
 * is the picture's upper screen (`upper` 0) or the lower (1): each shape that is not the 3D or an image reads the
 * engine `(KOF_LOWER ? !upper : upper)`, its source rectangle widened for a repeat or a destination longer than
 * its source (the sampling continues past the rectangle; a mirror reads before its start too), a dot more each
 * side for the sampling's footprint, clamped to the screen (source_at reads the edge past it). Returns the
 * number of shapes that read the engine, or -1 when a number is not usable (the caller composes whole). */
int khdays_shown2d_tiles(const uint32_t *shapes, int count, int upper, int engine, KhdaysShown2dTiles *out);

int khdays_shown2d_count(const KhdaysShown2dTiles *t);
/* 1 when every tile of `a` is in `b` */
int khdays_shown2d_subset(const KhdaysShown2dTiles *a, const KhdaysShown2dTiles *b);
/* the tiles the rects (multiples of 8) cover */
void khdays_shown2d_from_rects(const KhdaysGpu2dDirtyRect *rects, uint32_t n, KhdaysShown2dTiles *out);
/* The tiles as non-overlapping rects: each row's runs, joined to the run above when it spans the same columns.
 * Returns 0 with *n rects (all on the tiles' grid), or 1 when over `max` rects: a single rect, the tiles'
 * bounding box, is given instead (*n 1; a superset, still bounded). Empty tiles: *n 0. */
int khdays_shown2d_rects(const KhdaysShown2dTiles *t, KhdaysGpu2dDirtyRect *rects, uint32_t max, uint32_t *n);

#ifdef __cplusplus
}
#endif

#endif
