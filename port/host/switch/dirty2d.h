/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* hd_2d_dirty: the DS dots an engine's 2D compose can change between two composes.
 *
 * compose2d_deko3d.c keeps, per engine, the description it last composed (write_desc's `built`: the
 * description, its palettes, the element records, the parts left out, the row lists) and that compose's
 * 2D memory. Given the next one, this finds the rectangle of DS dots whose composed colour can differ:
 * every dot outside it reads only inputs that are byte-for-byte the same (compose.h's reads, followed
 * input by input). What it cannot place (the head's registers, the layers', the BG palette, the
 * extended palettes, an affine or bitmap layer over a changed BG byte, ...) asks for a whole compose.
 * Pure C, no GPU: tools/tests/dirty2d_test.c checks it against compose_host.c's own compose. */
#ifndef KHDAYS_DIRTY2D_H
#define KHDAYS_DIRTY2D_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Why the whole screen must compose (khdays_dirty2d_rect's answer); DIRTY2D_PART: the rectangle does */
enum {
    DIRTY2D_PART,
    DIRTY2D_SHAPE,      /* not the same layout (length, element count, the parts left out on or off) */
    DIRTY2D_HEAD,       /* the registers, the layers or the windows (KD_FLAGS..KD_SPRITES) */
    DIRTY2D_TAIL,       /* KD_WIDE / KD_SIDES */
    DIRTY2D_BG_PALETTE, /* the layers' palette */
    DIRTY2D_OTHER,      /* the caller's: extended palettes, VRAM, the HD tiles' layout */
    DIRTY2D_BG_KIND,    /* a changed BG byte under a layer that is not a text one, or a display not of layers */
    DIRTY2D_FLOAT,      /* an element's place not a number */
    DIRTY2D_WHYS
};

typedef struct KhdaysDirty2dInput {
    const uint32_t *was, *now; /* the two built descriptions, `words` long each */
    uint32_t words;
    /* each kept element record's image fills (khdays_hd_nx_fills of its KE_IMAGE), was[KD_ELEMENTS] long;
     * NULL: the records' own words alone */
    const uint32_t *was_fills, *now_fills;
    /* the engine's layer memory and its HD tiles' map (a word per 32 bytes), as composed and now; the
     * bytes the engine's mask (KDF_ENGINE_B: 128 KB, else 512 KB) */
    const uint8_t *bg_was, *bg_now;
    const uint32_t *bg_hd_was, *bg_hd_now;
    uint32_t bg_pages_changed; /* a bit per 16 KB page that may differ (the rest are not read) */
    const uint8_t *obj_was, *obj_now; /* the sprites' (128 KB B, 256 KB A) */
    const uint32_t *obj_hd_was, *obj_hd_now;
    uint32_t obj_pages_changed;
    int other_changed; /* any input not above changed: a whole compose */
    /* gpu2d_follow: also bounded, where they asked for a whole compose: a layer scrolled, re-based, turned on or off
     * (the dots it shows something at, before and after) and another count of elements (`was_words` the older
     * description's own length then, 0: `words`; was_fills as many as its elements) */
    int follow;
    uint32_t was_words;
} KhdaysDirty2dInput;

/* DS dots, x1/y1 one past; empty when x1 <= x0 or y1 <= y0. Multiples of 8 (the dispatch's groups). */
typedef struct KhdaysDirty2dRect {
    int x0, y0, x1, y1;
} KhdaysDirty2dRect;

/* DIRTY2D_PART with *rect the dots that can change (possibly empty), or the reason the whole screen must */
int khdays_dirty2d_rect(const KhdaysDirty2dInput *in, KhdaysDirty2dRect *rect);

/* BGPART (gpu2d_bgpart): the changed BG dots' rects of a BG-pages-only change (the two built
 * descriptions byte-identical: only the BG memory's bytes or their HD tile words differ) -- one rect
 * per run of changed 8-dot groups per band, tighter than khdays_dirty2d_rect's one box. `groups` and
 * `box` are always written (step 0's census: how much of the BG changes). Returns DIRTY2D_PART with
 * runs_n (0 = no dot changes), or a refusal code keeping the compose whole (too many runs: the same). */
int khdays_dirty2d_bg_runs(const KhdaysDirty2dInput *in, KhdaysDirty2dRect *runs, uint32_t runs_max,
                           uint32_t *runs_n, uint32_t *groups, KhdaysDirty2dRect *box);

/* hd_2d_reuse and hd_2d_dirty both keep the compose before's pixels; each KHDAYS_DIRTY2D_FULL_EVERY'th
 * compose of an engine composes every dot again (khdays_dirty2d_step's true whole compose). hd_2d_reuse's kept dots are compared at their first
 * place only, so that whole compose is what bounds a wrongly kept pixel: it must not be done in part. */
#define KHDAYS_DIRTY2D_FULL_EVERY 8u

/* FULL_EVERY (gpu2d_full_every): the true-whole interval as a setting -- the default above (byte for
 * byte today), a longer one spiking less often at the price of a wrongly kept pixel standing longer
 * (that whole compose is what bounds it). The Switch sets it from settings.ini (profile_switch.c);
 * the host tests set it too. Clamped to at least 1 (0 would keep pixels forever). */
extern uint32_t khdays_dirty2d_full_every;
void khdays_dirty2d_set_full_every(uint32_t n);

/* One engine's run of composes (zeroed: nothing kept yet) */
typedef struct KhdaysDirty2dRun {
    int reuse_ok, reuse_scale; /* pre and out hold one compose's verdicts and pixels at reuse_scale */
    uint32_t reuse_age;        /* composes in a row whose dots pass compared with the compose before */
    int part_ok, part_scale;   /* the same for hd_2d_dirty, and the shader and pass bits it was made with */
    uint32_t part_sig, part_age; /* composes in a row done in part */
    int owed;          /* a compose since the last true whole one kept pixels (reuse's flag, or in part) */
    uint32_t owed_age; /* composes since it began to be owed */
    uint32_t still;    /* frames in a row with nothing changed (khdays_dirty2d_idle) */
    uint32_t owed_for; /* frames it has been owed, drawn or not */
} KhdaysDirty2dRun;

typedef struct KhdaysDirty2dStep {
    int clean;     /* out written by this compose alone (no quads drawn into it, not the raster path's) */
    int reuse;     /* hd_2d_reuse on */
    int dirty;     /* hd_2d_dirty on */
    int bands;     /* the bands' atlas used: no compose in part */
    int scale;
    uint32_t sig;  /* the shader and pass bits */
    int why;       /* khdays_dirty2d_rect's answer */
    int keep3d;    /* the 3D-only form asked for (engine A's 2D unchanged, part bit 27) */
    int idle;      /* nothing changed: composed only because a true whole compose is owed */
} KhdaysDirty2dStep;

/* This compose's plan, the run brought up to it: the reuse flag (the dots pass's nx_flags bit 0), in
 * *part whether only the rectangle composes, in *keep3d whether the 3D-only form (bit 27) may keep dots.
 * Kept pixels are owed a true whole compose (every dot composed, nothing kept, not even by bit 27): it
 * comes at the latest KHDAYS_DIRTY2D_FULL_EVERY composes on, and at once when the picture goes still
 * (idle). Bit 27 alone keeps only what its 2D and 3D say is unchanged: it neither owes nor repays. */
uint32_t khdays_dirty2d_step(KhdaysDirty2dRun *run, const KhdaysDirty2dStep *s, int *part, int *keep3d);

/* Whether the next step must be a true whole compose (the kept pixels' owed one: due by age, or at
 * once when the picture goes still). The caller's own gate as well: a part compose must sit that
 * frame out (compose2d_deko3d.c's gpu2d_scroll's shift, which would move the wrongly kept pixel on) */
static inline int khdays_dirty2d_refresh_due(const KhdaysDirty2dRun *run, int idle)
{
    return run->owed && (idle || run->owed_age + 1u >= khdays_dirty2d_full_every);
}

/* Whether the engine's image is owed a true whole compose: then a compose that would be skipped (its
 * inputs the same) runs anyway, as step's idle */
int khdays_dirty2d_owed(const KhdaysDirty2dRun *run);

/* gpu2d_settle: that owed compose at a still picture runs only once nothing has changed for this many frames in a row.
 * 1: the first still frame (as it was). A blinking cursor made the Moogle shop's picture "go still" between its every
 * two changes: a third of its composes were this one, whole (~30 ms each, 28 Dec's log). A picture that never settles
 * has it at its first still frame once it has been owed for twice as long, so a wrongly kept pixel stays bounded. */
extern uint32_t khdays_dirty2d_settle;
void khdays_dirty2d_set_settle(uint32_t n);

/* Asked once a frame, `same` whether nothing of the engine's inputs changed: whether the owed compose runs now. */
int khdays_dirty2d_idle(KhdaysDirty2dRun *run, int same);

#ifdef __cplusplus
}
#endif

#endif
