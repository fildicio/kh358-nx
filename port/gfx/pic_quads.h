/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* pic_quads' frame decision and quad records (DESIGN.md, settings.ini pic_quads): when a frame's whole
 * shape list maps to quads the picture draws as rasterised quads (picquads.vert/frag.glsl), when
 * anything does not the frame keeps today's compute pass whole (the reason counted in the log's
 * pic_quads line). Plain C, only #defines, so tools/tests/pic_quads_test.c checks it on the host and
 * onescreen_deko3d.c uses the same words for the GPU. The includer has port/gfx/onescreen.h's KOF_ and
 * KO_ words first and defines KOQ_WORD(i, w) / KOQ_FLOAT(i, w) (the shape i's w-th word, as its bits / as a
 * float -- KO_WORDS words a shape) before this file's qualify part.
 *
 * The records: 0xffffffff (picquad.vert's own ground sentinel) the ground quad over the whole picture,
 * then every shape's index, the list BACKWARDS (highest first) -- "replace or discard, later records
 * standing" is ko_pixel_at's break (port/gfx/onescreen.h), and the image shapes' quads premultiply-
 * blend at their place in the same list (DESIGN.md 3: the walk's image stack is earliest-listed on
 * top, and the winner's replace erases the images listed after it).
 *
 * The qualification is deliberately conservative: it falls a frame back on anything the quad algebra
 * (port/switch/shaders/picquads_math.glsl) cannot express or the run-fold cannot fold exactly, and it
 * NEVER guesses -- "when unsure, the proven shader draws it" (pic_fast.h's rule (3)). */
#ifndef KHDAYS_GFX_PIC_QUADS_H
#define KHDAYS_GFX_PIC_QUADS_H

#include <stdint.h>

#define KHDAYS_QUADS_GROUND 0xffffffffu /* record 0: the ground quad (the 3D where its word shows it) */

/* Why a frame keeps today's compute pass (the log's `fallbacks by reason ...`); 0 = it runs by quads */
#define KHDAYS_QUADS_OK 0
#define KHDAYS_QUADS_OVER2D 1     /* the 3D over all the 2D (x3d bits 25-30) is the walk's own mix */
#define KHDAYS_QUADS_PIECES 2     /* an animated picture's piece placement is its own walk per tile */
#define KHDAYS_QUADS_FLAGS 3      /* a flag bit with no named semantics: the proven shader draws it */
#define KHDAYS_QUADS_NATIVE_FADE 4 /* a native-fade run of more than one image at opacity < 1 */
#define KHDAYS_QUADS_OWN_RULE 5   /* KOB_OWN with image shapes: the final pass cannot know `from` */
#define KHDAYS_QUADS_NO_SCENE 6   /* the tutorial's or the movies' scene (one->no_quads, pic_raster's guard) */
#define KHDAYS_QUADS_UNREADABLE 7 /* the shape words are not there to classify */
#define KHDAYS_QUADS_NO_MEMORY 8  /* the records do not fit in the lists' buffer */
#define KHDAYS_QUADS_NO_SHADERS 9 /* picquads' shaders would not load */
#define KHDAYS_QUADS_OVERLAY 10   /* pic_overlay's replay measured faster than the quads: it keeps the frame */

static const char *khdays_pic_quads_reason_name(int reason)
{
    switch (reason) {
        case KHDAYS_QUADS_OK:
            return "";
        case KHDAYS_QUADS_OVER2D:
            return "over2d";
        case KHDAYS_QUADS_PIECES:
            return "pieces";
        case KHDAYS_QUADS_FLAGS:
            return "flags";
        case KHDAYS_QUADS_NATIVE_FADE:
            return "native fade";
        case KHDAYS_QUADS_OWN_RULE:
            return "own rule";
        case KHDAYS_QUADS_NO_SCENE:
            return "no scene";
        case KHDAYS_QUADS_UNREADABLE:
            return "unreadable";
        case KHDAYS_QUADS_NO_MEMORY:
            return "no memory";
        case KHDAYS_QUADS_NO_SHADERS:
            return "shaders";
        case KHDAYS_QUADS_OVERLAY:
            return "overlay faster";
        default:
            return "other";
    }
}

/* The picture's quad records in `out`: the ground, then every shape's index, highest first (the draw
 * order above). Returns the record count (never 0: the ground), or 0 if `cap` words are not room enough. */
static uint32_t khdays_pic_quads_records(uint32_t shape_count, uint32_t *out, uint32_t cap)
{
    uint32_t n = 0, i;
    if (cap < 1u) {
        return 0;
    }
    out[n++] = KHDAYS_QUADS_GROUND;
#ifdef PIC_QUADS_SABOTAGE
    for (i = 0u; i < shape_count; ++i) { /* the sabotage: the list forwards -- an overlap's wrong shape wins */
#else
    for (i = shape_count; i-- > 0u;) { /* the shape list backwards: the draw order the semantics need */
#endif
        if (n >= cap) {
            return 0;
        }
        out[n++] = i;
    }
    return n;
}

#ifdef KOQ_WORD
/* Can the whole frame's shapes draw as quads (DESIGN.md 2/4)? Returns KHDAYS_QUADS_OK or the reason.
 * `rule`: ko_pixel's brightness rule (KOB_*), `over2d` its 3D-over-2D flag, `piece_count`/`animated`:
 * the picture's pieces (pic_fast.h's rule (1) -- the piece walk stays on compute). The named flag set
 * is every bit ko_pixel_at gives a semantics to (onescreen.h's KOF_*); anything else falls back. The
 * KOF_NATIVE_FADE runs (koq_group_alpha's state machine, here without the reach split: conservative)
 * must hold one image -- the run's opacity folds into it exactly -- or run at full opacity. */
static int khdays_pic_quads_qualify(uint32_t shape_count, uint32_t rule, uint32_t over2d, uint32_t piece_count,
                                    uint32_t animated)
{
    const uint32_t named = (uint32_t)(KOF_LOWER | KOF_MIRROR_X | KOF_MIRROR_Y | KOF_REPEAT_X | KOF_REPEAT_Y |
                                      KOF_FORCE | KOF_ROUND | KOF_WEIGHT | KOF_SEE_THROUGH | KOF_DIM | KOF_3D |
                                      KOF_IMAGE | KOF_NATIVE_FADE);
    uint32_t group = 0xffffffffu; /* the run state: ko_pixel_at's, ignoring the reach split */
    float group_alpha = 1.0f;
    uint32_t run_images = 0;
    uint32_t i, images = 0;
    if (over2d != 0u) {
        return KHDAYS_QUADS_OVER2D;
    }
    if (piece_count != 0u || animated != 0u) {
        return KHDAYS_QUADS_PIECES; /* the piece walk (or the animated picture's own) stays on compute */
    }
    for (i = 0u; i < shape_count; ++i) {
        const uint32_t flags = KOQ_WORD(i, KO_FLAGS);
        uint32_t next_group;
        if ((flags & (uint32_t)~named) != 0u) {
            return KHDAYS_QUADS_FLAGS;
        }
        if ((flags & KOF_IMAGE) == 0u) {
            continue;
        }
        ++images;
        next_group = (flags & KOF_NATIVE_FADE) != 0u ? KOQ_WORD(i, KO_IMAGE_GROUP) : 0u;
        if (next_group != group) {
            if (run_images > 1u && !(group_alpha == 1.0f)) {
                return KHDAYS_QUADS_NATIVE_FADE; /* the fold needs one image a run, or full opacity */
            }
            group = next_group;
            group_alpha = (flags & KOF_NATIVE_FADE) != 0u ? KOQ_FLOAT(i, KO_IMAGE_ALPHA) : 1.0f;
            run_images = 0u;
        }
        ++run_images;
    }
    if (run_images > 1u && !(group_alpha == 1.0f)) {
        return KHDAYS_QUADS_NATIVE_FADE;
    }
    if (images != 0u && rule == KOB_OWN) {
        return KHDAYS_QUADS_OWN_RULE;
    }
    return KHDAYS_QUADS_OK;
}
#endif /* KOQ_WORD */

#endif /* KHDAYS_GFX_PIC_QUADS_H */
