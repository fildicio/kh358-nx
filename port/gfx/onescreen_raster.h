/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* pic_raster's quad records (settings.ini pic_raster, docs/ai-tasks/pic-raster-design.md): the picture pass
 * drawn as rasterised quads -- record 0's quad is the ground over the whole picture, each later record one
 * plain shape's quad -- instead of the per-texel shape-list walk (onescreen.h's ko_pixel_at). Plain C, only
 * #defines, so tools/tests/pic_raster_test.c checks the records and the path's pixels on the host and
 * onescreen_deko3d.c builds the same records for the GPU (picquad.vert/frag.glsl draw them).
 *
 * The quad path's semantics, what the host test pins bit for bit: the ground quad writes every texel; a
 * shape's quad writes its source texel where its shape shows and discards where it does not (outside its
 * destination, or the source texel's alpha zero), so what a quad wrote earlier stands. The records run the
 * shape list BACKWARDS (highest index first): "replace or discard, later records standing" is then exactly
 * ko_pixel_at's "the first shape shown gives the texel" (its break) -- the list's first shown shape is the
 * last replace standing. Records only ever hold the class the quads take (split_tiles' plain: no flag but
 * KOF_LOWER, no colour keys, not shrunk, over2d 0); every other tile stays today's compute pass. */
#ifndef KHDAYS_GFX_ONESCREEN_RASTER_H
#define KHDAYS_GFX_ONESCREEN_RASTER_H

#include <stdint.h>

#define KHDAYS_RASTER_GROUND 0xffffffffu /* record 0: the ground quad (the 3D where it shows, else the backdrop) */

/* The picture's quad records in `out`: the ground, then each plain shape a lean tile's list holds, once
 * (a shape over several tiles is one quad over them all), highest shape index first (the draw order above).
 * `lean`/`lean_n`: the lean tiles as split_tiles' x | y << 16 words; `bins`: hd_cull cpu's tile lists (the
 * shape ranges at bins[t] .. bins[t+1] for tile t = y * tiles_x + x, shape ids in the list itself, the
 * pieces' own ranges past the tiles -- a lean tile holds none, so its one id is a shape's). `scratch`:
 * shape_count words of the caller's scratch (cleared here). Returns the record count (never 0: the ground),
 * or 0 if `cap` words are not room enough. */
static uint32_t khdays_onescreen_raster_records(const uint32_t *bins, uint32_t tiles_x, const uint32_t *lean,
                                                uint32_t lean_n, uint32_t shape_count, uint32_t *scratch,
                                                uint32_t *out, uint32_t cap)
{
    uint32_t n = 0, i, k;
    if (cap < 1u) {
        return 0;
    }
    for (i = 0u; i < shape_count; ++i) {
        scratch[i] = 0u;
    }
    for (k = 0u; k < lean_n; ++k) {
        const uint32_t t = ((lean[k] >> 16u) * tiles_x) + (lean[k] & 0xffffu);
        if (bins[t + 1u] - bins[t] == 1u) {
            const uint32_t id = bins[bins[t]]; /* the tile's one shape id (the pieces: another range) */
            if (id < shape_count) {
                scratch[id] = 1u;
            }
        }
    }
    out[n++] = KHDAYS_RASTER_GROUND;
#ifdef PIC_RASTER_SABOTAGE
    for (i = 0u; i < shape_count; ++i) { /* the sabotage: the list forwards -- an overlap's wrong shape wins */
#else
    for (i = shape_count; i-- > 0u;) { /* the shape list backwards: the draw order the semantics need */
#endif
        if (scratch[i] != 0u) {
            if (n >= cap) {
                return 0;
            }
            out[n++] = i;
        }
    }
    return n;
}

/* The quad path's output texel as a CPU model, for the host test against ko_pixel_at (PLAN step 2): what
 * picquad.frag.glsl computes -- the ground's value first, then each record in draw order replacing it where
 * its shape shows. Needs onescreen.h's macro environment first (KO_SHAPE, KO_SOURCE, ko_float, ko_over3d,
 * ko_rule ...: tools/tests/pic_raster_test.c includes the two in that order), so it compiles only there. */
#ifdef KO_SOURCE
KO_FN uint ko_raster_pixel_at(float px, float py, uint at_x, uint at_y, const uint *records, uint count,
                              uint rule, uint masters, float half, uint a_upper, uint x3d0, uint backdrop0,
                              uint given)
{
    uint x3d = x3d0, under_backdrop = backdrop0;
    uint have_x3d = given, have_backdrop = given;
    uint k;
    uint result;
    int from = -1;
    /* the ground's value (ko_pixel_at's KO_ENSURE_UNDER): the 3D where its word shows it, else the backdrop */
    if (have_x3d == 0u) {
        x3d = KO_X3D(at_x, at_y);
        have_x3d = 1u;
    }
    if (have_backdrop == 0u) {
        under_backdrop = KO_BACKDROP(at_x, at_y);
        have_backdrop = 1u;
    }
    result = ((x3d >> 24u) & 1u) != 0u ? x3d & 0xffffffu : under_backdrop;
    result = ko_rule(result, from, rule, masters, px, half);
    for (k = 1u; k < count; ++k) { /* record 0's ground quad stands under every later one */
        const uint s = records[k];
        const uint flags = KO_SHAPE(s, KO_FLAGS);
        const float x1 = ko_float(s, KO_DST_X1), y1 = ko_float(s, KO_DST_Y1);
        const float x2 = ko_float(s, KO_DST_X2), y2 = ko_float(s, KO_DST_Y2);
        const float sx = ko_float(s, KO_SCALE_X), sy = ko_float(s, KO_SCALE_Y);
        uint lower, got, c;
        if (s == KHDAYS_RASTER_GROUND) {
            continue;
        }
        if (!(px >= x1 && px <= x2 && py >= y1 && py <= y2)) {
            continue; /* the quad discards outside its destination: what is under it stands */
        }
        lower = (flags & KOF_LOWER) != 0u ? 1u : 0u;
        got = KO_SOURCE(lower, ko_float(s, KO_SRC_X) + (px - x1) / sx, ko_float(s, KO_SRC_Y) + (py - y1) / sy);
        if ((got >> 24u) == 0u) {
#ifdef PIC_RASTER_SABOTAGE
            result = ko_rule(got & 0xffffffu, lower != 0u ? 1 : 0, rule, masters, px, half); /* the sabotage:
                an invisible texel drawn: what is under the shape lost (the walk goes on) */
            continue;
#else
            continue; /* not shown over the 3D: the quad discards (ko_pixel_at's walk goes on) */
#endif
        }
        if ((lower != 0u) == (a_upper == 0u) && (got >> 24u) > 1u) {
            if (have_x3d == 0u) {
                x3d = KO_X3D(at_x, at_y);
                have_x3d = 1u;
            }
            c = ko_over3d(got, x3d);
        } else {
            c = got & 0xffffffu;
        }
        from = lower != 0u ? 1 : 0;
        result = ko_rule(c, from, rule, masters, px, half); /* the replace standing */
    }
    return result;
}
#endif /* KO_SOURCE */

#endif /* KHDAYS_GFX_ONESCREEN_RASTER_H */
