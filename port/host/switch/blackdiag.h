/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* blackdiag (15 Dec, the Darkside / Heartless cutscenes drawn black): what the 3D list is when a picture goes black.
 * The two logs (run83, run84) both showed one signature in cutdiag: the list held ONLY the mods' polygons (3860 of
 * the arena's world + 12 skinned) and none of the game's own (DS 0, shadows 0, first-vertex colour 0): the game
 * submitted nothing, or all of it was lost before the list. cutdiag samples one picture in 60 and counts the mods
 * out of its colours, so it caught the black once in run84. This watches EVERY picture (a loop over the polygons,
 * about 10 us) and names the black: enter after BLACKDIAG_ENTER pictures in a row, repeat every BLACKDIAG_EVERY, say
 * the end, and at most BLACKDIAG_LINES lines for the run. Pure: no logging, no GPU; the caller says the lines. */
#ifndef KHDAYS_BLACKDIAG_H
#define KHDAYS_BLACKDIAG_H

#include <stdint.h>

#include "../../gfx/g3d.h"

#define BLACKDIAG_ENTER 3u    /* pictures in a row before an episode starts (a blip is not one) */
#define BLACKDIAG_EVERY 120u  /* pictures between the lines of one episode */
#define BLACKDIAG_REPEATS 5u  /* lines of one episode after its first */
#define BLACKDIAG_LINES 48u   /* lines for the run, all episodes */
#define BLACKDIAG_MODS_MIN 500 /* "the world is a mod's": this many mod polygons */
#define BLACKDIAG_DARK_N 50    /* polygons of the game's to judge the colours by */
#define BLACKDIAG_VIEW_W 342.0f /* the widest picture the 3D is clipped to (16:9), DS lines */
#define BLACKDIAG_VIEW_H 192.0f
#define BLACKDIAG_DARK_MAX 4.0 /* of 63: a mean first-vertex colour below this is dark */

enum { BLACKDIAG_NONE = 0, BLACKDIAG_EMPTY = 1, BLACKDIAG_DARK = 2 };
enum { BLACKDIAG_SAY_NO = 0, BLACKDIAG_SAY_ENTER = 1, BLACKDIAG_SAY_AGAIN = 2, BLACKDIAG_SAY_LEFT = 3 };

typedef struct KhdaysBlackSummary {
    int polys, mods, skinned, ds, ds_hd, ds_none, plain, mods_nohd, npre, beyond_ds, flushes;
    double ds_rgb[3], mod_rgb[3], mod_alpha; /* means of the first vertex */
    /* where the mods' polygons fall (their first vertex, screen pixels): the box, the depth range, and how many
     * are inside the view -- none inside is the camera/placement hypothesis, all inside the composition's */
    float box[4], zrange[2];
    int mods_inside;
    int reason;                              /* BLACKDIAG_* */
} KhdaysBlackSummary;

typedef struct KhdaysBlackDiag {
    unsigned black_run, clear_run, in_episode, builds_in, repeats, lines;
    KhdaysBlackSummary last_good; /* the last picture that was not black: what vanished */
    int have_good;
} KhdaysBlackDiag;

static inline int khdays_blackdiag_reason(const KhdaysBlackSummary *s)
{
#ifdef BLACKDIAG_SABOTAGE_NEVER
    (void)s;
    return BLACKDIAG_NONE;
#else
    if (s->ds == 0 && s->mods >= BLACKDIAG_MODS_MIN) {
        return BLACKDIAG_EMPTY;
    }
    if (s->ds >= BLACKDIAG_DARK_N && s->ds_rgb[0] < BLACKDIAG_DARK_MAX && s->ds_rgb[1] < BLACKDIAG_DARK_MAX &&
        s->ds_rgb[2] < BLACKDIAG_DARK_MAX) {
        return BLACKDIAG_DARK;
    }
    return BLACKDIAG_NONE;
#endif
}

/* One mod polygon's first vertex into the placement summary */
static inline void khdays_blackdiag_place(KhdaysBlackSummary *s, float x, float y, float z)
{
    if (x < s->box[0]) s->box[0] = x;
    if (y < s->box[1]) s->box[1] = y;
    if (x > s->box[2]) s->box[2] = x;
    if (y > s->box[3]) s->box[3] = y;
    if (z < s->zrange[0]) s->zrange[0] = z;
    if (z > s->zrange[1]) s->zrange[1] = z;
#ifndef BLACKDIAG_SABOTAGE_INSIDE
    if (x >= 0.0f && x < BLACKDIAG_VIEW_W && y >= 0.0f && y < BLACKDIAG_VIEW_H && z >= -1.0f && z <= 1.0f)
#endif
        ++s->mods_inside;
}

static inline void khdays_blackdiag_summarise(const KhdaysG3dList *list, KhdaysBlackSummary *s)
{
    double mr = 0, mg = 0, mb = 0, ma = 0, dr = 0, dg = 0, db = 0;
    int nm = 0, nd = 0;
    *s = (KhdaysBlackSummary){0};
    s->box[0] = s->box[1] = s->zrange[0] = 1e9f;
    s->box[2] = s->box[3] = s->zrange[1] = -1e9f;
    if (list == 0 || (list->npolys > 0 && list->polys == 0)) {
        return; /* nothing safe to read */
    }
    s->polys = list->npolys;
    s->npre = list->npre;
    s->beyond_ds = list->beyond_ds;
    s->flushes = list->flushes;
    for (int i = 0; i < list->npolys; ++i) {
        const KhdaysG3dPolygon *q = &list->polys[i];
        /* 15 Dec crash (a skipped cutscene): read a vertex only when the list really holds it -- GPU-skinned
         * polygons have no CPU rows, and a list may come with no vertex array at all */
        const KhdaysG3dVertex *v = (list->verts != 0 && !(q->flags & KHDAYS_G3D_SKINNED) && q->count > 0 &&
                                    q->first >= 0 && q->first < list->nverts)
                                       ? &list->verts[q->first]
                                       : 0;
        if (q->flags & (KHDAYS_G3D_MOD | KHDAYS_G3D_SKINNED)) {
            ++s->mods;
            s->skinned += (q->flags & KHDAYS_G3D_SKINNED) != 0;
            s->mods_nohd += q->replacement < 0;
            if (v) {
                mr += v->r, mg += v->g, mb += v->b, ma += v->a, ++nm;
                khdays_blackdiag_place(s, v->x, v->y, v->z);
            }
            continue;
        }
        ++s->ds;
        if (((q->tex >> 26) & 7u) == 0u) {
            ++s->plain;
        } else if (q->replacement >= 0) {
            ++s->ds_hd;
        } else {
            ++s->ds_none;
        }
        if (v) {
            dr += v->r, dg += v->g, db += v->b, ++nd;
        }
    }
    if (nm) {
        s->mod_rgb[0] = mr / nm, s->mod_rgb[1] = mg / nm, s->mod_rgb[2] = mb / nm, s->mod_alpha = ma / nm;
    }
    if (nd) {
        s->ds_rgb[0] = dr / nd, s->ds_rgb[1] = dg / nd, s->ds_rgb[2] = db / nd;
    }
    s->reason = khdays_blackdiag_reason(s);
}

/* One picture: what to say (BLACKDIAG_SAY_*). `s` is the picture's summary; on ENTER/AGAIN/LEFT `d->last_good` is
 * the picture before the black, `d->builds_in` how many pictures the episode has run. */
static inline int khdays_blackdiag_step(KhdaysBlackDiag *d, const KhdaysBlackSummary *s)
{
    if (s->reason != BLACKDIAG_NONE) {
        d->clear_run = 0;
        ++d->black_run;
        if (d->in_episode) {
            ++d->builds_in;
            if (d->builds_in % BLACKDIAG_EVERY == 0 && d->repeats < BLACKDIAG_REPEATS && d->lines < BLACKDIAG_LINES) {
                ++d->repeats;
                ++d->lines;
                return BLACKDIAG_SAY_AGAIN;
            }
            return BLACKDIAG_SAY_NO;
        }
        if (d->black_run >= BLACKDIAG_ENTER && d->lines < BLACKDIAG_LINES) {
            d->in_episode = 1;
            d->builds_in = d->black_run;
            d->repeats = 0;
            ++d->lines;
            return BLACKDIAG_SAY_ENTER;
        }
        return BLACKDIAG_SAY_NO;
    }
    d->black_run = 0;
    if (!d->in_episode) {
        d->last_good = *s;
        d->have_good = 1;
        return BLACKDIAG_SAY_NO;
    }
    if (++d->clear_run >= BLACKDIAG_ENTER) {
        d->in_episode = 0;
        d->clear_run = 0;
        if (d->lines < BLACKDIAG_LINES) {
            ++d->lines;
            return BLACKDIAG_SAY_LEFT;
        }
    }
    return BLACKDIAG_SAY_NO;
}

#endif
