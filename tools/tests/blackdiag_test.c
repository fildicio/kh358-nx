/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* blackdiag.h: the 15 Dec black signature (a list of only the mods' polygons, or a dark game's list) opens one
 * episode after BLACKDIAG_ENTER pictures, repeats at most BLACKDIAG_REPEATS times, ends once, and is capped for
 * the run; a normal list never speaks; the entry line's "before the black" is the last good picture's.
 * -DBLACKDIAG_SABOTAGE_NEVER (the rule never fires) must FAIL. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blackdiag.h"

static int failures;
#define CHECK(c)                                                                            \
    do {                                                                                    \
        if (!(c)) {                                                                         \
            if (failures < 20) fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            ++failures;                                                                     \
        }                                                                                   \
    } while (0)

/* a list of `mods` mod polygons (12 of them skinned) and `ds` game polygons coloured `rgb` */
static void make(KhdaysG3dList *l, int mods, int ds, float rgb, int *poly_mem)
{
    KhdaysG3dPolygon *p = calloc((size_t)(mods + ds), sizeof(*p));
    KhdaysG3dVertex *v = calloc((size_t)(mods + ds), sizeof(*v));
    (void)poly_mem;
    memset(l, 0, sizeof(*l));
    for (int i = 0; i < mods + ds; ++i) {
        const int mod = i < mods;
        p[i].first = i;
        p[i].count = 1;
        p[i].flags = mod ? (i < 12 ? KHDAYS_G3D_MOD | KHDAYS_G3D_SKINNED : KHDAYS_G3D_MOD) : 0;
        p[i].replacement = mod ? 5 : -1;
        p[i].tex = 7u << 26;
        v[i].r = v[i].g = v[i].b = mod ? 30.0f : rgb;
        v[i].a = 1.0f;
        v[i].x = 100.0f + (float)(i % 50);
        v[i].y = 50.0f;
        v[i].z = 0.5f;
    }
    l->npolys = mods + ds;
    l->nverts = mods + ds;
    l->polys = p;
    l->verts = v;
}

static int feed(KhdaysBlackDiag *d, int mods, int ds, float rgb, KhdaysBlackSummary *out)
{
    KhdaysG3dList l;
    KhdaysBlackSummary s;
    int say;
    make(&l, mods, ds, rgb, NULL);
    khdays_blackdiag_summarise(&l, &s);
    say = khdays_blackdiag_step(d, &s);
    if (out) *out = s;
    free(l.polys);
    free(l.verts);
    return say;
}

int main(void)
{
    KhdaysBlackDiag d;
    KhdaysBlackSummary s;
    unsigned said = 0, again = 0, i;
    {
        /* 15 Dec crash (a skipped cutscene): a list with no vertex array, and one whose polygons point past
         * its vertices, are summarised without reading them */
        KhdaysG3dList l;
        make(&l, 100, 50, 40.0f, NULL);
        KhdaysG3dVertex *keep = l.verts;
        l.verts = NULL;
        khdays_blackdiag_summarise(&l, &s);
        l.verts = keep;
        l.nverts = 10; /* polygons 10.. point past it */
        khdays_blackdiag_summarise(&l, &s);
        khdays_blackdiag_summarise(NULL, &s);
        free(l.polys);
        free(l.verts);
    }
    memset(&d, 0, sizeof(d));
    /* a normal battle list (3860 mods + 450 game's polygons, lit): silent, and remembered as the good one */
    for (i = 0; i < 500; ++i) CHECK(feed(&d, 3860, 450, 40.0f, &s) == BLACKDIAG_SAY_NO);
    CHECK(s.reason == BLACKDIAG_NONE && s.ds == 450 && s.mods == 3860 && s.skinned == 12);
    /* the placement: all inside; one off the screen and one behind the far plane are not */
    CHECK(s.mods_inside == 3848 /* the 12 GPU-skinned have no CPU rows: not read */ && s.box[0] == 100.0f && s.box[2] == 149.0f && s.zrange[1] == 0.5f);
    {
        KhdaysBlackSummary t = {0};
        khdays_blackdiag_place(&t, -5.0f, 10.0f, 0.0f);
        khdays_blackdiag_place(&t, 400.0f, 10.0f, 0.0f);
        khdays_blackdiag_place(&t, 10.0f, 10.0f, 1.5f);
        khdays_blackdiag_place(&t, 10.0f, 10.0f, 0.0f);
        CHECK(t.mods_inside == 1);
    }
    CHECK(d.have_good && d.last_good.ds == 450);
    /* the run84/run83 signature: only the mods' polygons. Two pictures: a blip; the third opens the episode */
    CHECK(feed(&d, 3872, 0, 0.0f, &s) == BLACKDIAG_SAY_NO);
    CHECK(s.reason == BLACKDIAG_EMPTY);
    CHECK(feed(&d, 3872, 0, 0.0f, &s) == BLACKDIAG_SAY_NO);
    CHECK(feed(&d, 3872, 0, 0.0f, &s) == BLACKDIAG_SAY_ENTER);
    CHECK(d.last_good.ds == 450); /* what vanished */
    /* 2000 pictures later: at most BLACKDIAG_REPEATS repeats */
    for (i = 0; i < 2000; ++i) {
        const int say = feed(&d, 3872, 0, 0.0f, &s);
        CHECK(say == BLACKDIAG_SAY_NO || say == BLACKDIAG_SAY_AGAIN);
        again += say == BLACKDIAG_SAY_AGAIN;
    }
    CHECK(again == BLACKDIAG_REPEATS);
    /* it ends once, after BLACKDIAG_ENTER good pictures; a single good one in the black does not end it */
    CHECK(feed(&d, 3860, 450, 40.0f, &s) == BLACKDIAG_SAY_NO);
    CHECK(feed(&d, 3872, 0, 0.0f, &s) == BLACKDIAG_SAY_NO);
    CHECK(d.in_episode);
    for (i = 0; i < BLACKDIAG_ENTER; ++i) said += feed(&d, 3860, 450, 40.0f, &s) == BLACKDIAG_SAY_LEFT;
    CHECK(said == 1 && !d.in_episode);
    /* a dark game's list (a fade to black: 300 polygons at 1 of 63) is the other reason; a lit small list is not */
    memset(&d, 0, sizeof(d));
    for (i = 0; i < 2; ++i) CHECK(feed(&d, 100, 300, 1.0f, &s) == BLACKDIAG_SAY_NO);
    CHECK(s.reason == BLACKDIAG_DARK);
    CHECK(feed(&d, 100, 300, 1.0f, &s) == BLACKDIAG_SAY_ENTER);
    memset(&d, 0, sizeof(d));
    for (i = 0; i < 50; ++i) CHECK(feed(&d, 100, 300, 30.0f, &s) == BLACKDIAG_SAY_NO);
    for (i = 0; i < 50; ++i) CHECK(feed(&d, 10, 0, 0.0f, &s) == BLACKDIAG_SAY_NO); /* a loading list: few mods, not the world */
    /* the run's cap: many episodes say no more than BLACKDIAG_LINES lines */
    memset(&d, 0, sizeof(d));
    said = 0;
    for (unsigned e = 0; e < 100; ++e) {
        for (i = 0; i < 4; ++i) said += feed(&d, 3872, 0, 0.0f, &s) != BLACKDIAG_SAY_NO;
        for (i = 0; i < 4; ++i) said += feed(&d, 3860, 450, 40.0f, &s) != BLACKDIAG_SAY_NO;
    }
    CHECK(said == BLACKDIAG_LINES);
    if (failures) {
        fprintf(stderr, "blackdiag_test: %d FAILED\n", failures);
        return 1;
    }
    printf("blackdiag_test: PASS\n");
    return 0;
}
