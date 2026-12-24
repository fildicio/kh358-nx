/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* RASTER2DPROBE's host tests (STUDY-2D-RASTER's steps 0 and 1), the census half:
 * khdays_raster2d_census (port/host/switch/raster2d.c) on synthetic DS register states. Each
 * counter must fire for its own feature and NOTHING ELSE -- one feature added to a clean base
 * state must move exactly the counter it belongs to (and its own increment only), and the base
 * state must move none of them. That is the guarantee the log's `raster2d census:` line rests
 * on: the design's go/no-go numbers are only trustworthy if a count cannot leak from another
 * feature.
 * The second half is the CPU cost: the census runs EVERY engine frame whatever gpu2d_raster is
 * set to, so it may cost at most 0.1 ms a frame before it would need gating behind
 * raster2d_probe (the task's budget). The measured mean over 200k realistic frames is printed
 * and asserted under that budget -- which is why the shipped code needs no gate.
 *     cc -O2 -std=c11 -I port/host/switch/include -o build/tests/raster2d_probe_test \
 *        tools/tests/raster2d_probe_test.c port/host/switch/raster2d.c && ./build/tests/raster2d_probe_test
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../../port/host/switch/raster2d.h"
#include "../../port/gfx/frame.h"
#include "../../port/gfx/elements.h"

static int fails;

static void fail(const char *what, const char *why)
{
    ++fails;
    printf("FAIL %s: %s\n", what, why);
}

typedef struct {
    uint32_t desc[KHDAYS_DESC_WORDS];
    uint32_t records[16 * KE_WORDS];
} State;

/* the clean base: one plain text layer on BG0, nothing else anywhere -- every counter 0 */
static void base(State *s)
{
    memset(s, 0, sizeof(*s));
    s->desc[KD_FLAGS] = 1u | (1u << KDF_BG_ON_SHIFT); /* layers shown, BG0 on */
    s->desc[KD_LAYERS + KDL_KIND] = KDK_TEXT;
}

/* one census run's counters against expectations (0 = must stay 0) */
static void expect(const char *what, State *s, uint32_t affine, uint32_t bitmap, uint32_t m1,
                   uint32_t m2, uint32_t chain, uint32_t blend3d, uint32_t w0, uint32_t w1,
                   uint32_t wobj, uint32_t mosaic, const uint32_t els[8])
{
    KhdaysRaster2dCensus c;
    int bad = 0;
    memset(&c, 0, sizeof(c));
    khdays_raster2d_census(s->desc, s->records, &c);
    if (c.frames != 1u) {
        fail(what, "frames is not 1");
        return;
    }
    if (c.affine != affine) { fail(what, "affine"); bad = 1; }
    if (c.bitmap != bitmap) { fail(what, "bitmap"); bad = 1; }
    if (c.spr_mode1 != m1) { fail(what, "spr_mode1"); bad = 1; }
    if (c.spr_mode2 != m2) { fail(what, "spr_mode2"); bad = 1; }
    if (c.chain != chain) { fail(what, "chain"); bad = 1; }
    if (c.blend3d != blend3d) { fail(what, "blend3d"); bad = 1; }
    if (c.windows[0] != w0 || c.windows[1] != w1 || c.windows[2] != wobj) {
        fail(what, "windows"); bad = 1;
    }
    if (c.mosaic != mosaic) { fail(what, "mosaic"); bad = 1; }
    for (int i = 0; i < 8; ++i) {
        if (c.elements[i] != els[i]) { fail(what, "elements"); bad = 1; }
    }
    if (!bad) {
        printf("ok %s\n", what);
    }
}

static const uint32_t NONE[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };

int main(void)
{
    State s;
    uint32_t els[8];

    /* the base state: no feature anywhere */
    base(&s);
    expect("base: a plain text layer counts nothing", &s, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, NONE);

    /* affine / bitmap layers: shown ones only, one count a layer */
    base(&s);
    s.desc[KD_LAYERS + KDL_KIND] = KDK_AFFINE;
    memcpy(els, NONE, sizeof(els));
    expect("an affine layer counts affine", &s, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, els);
    base(&s);
    s.desc[KD_LAYERS + KDL_KIND] = KDK_AFFINE_EXT;
    expect("affine_ext counts affine too", &s, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, els);
    base(&s);
    s.desc[KD_LAYERS + KDL_KIND] = KDK_AFFINE;
    s.desc[KD_FLAGS] = 1u; /* BG0 off: shows nothing */
    expect("a hidden affine layer counts nothing", &s, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, els);
    base(&s);
    s.desc[KD_LAYERS + KDL_KIND] = KDK_BITMAP256;
    expect("a bitmap256 layer counts bitmap", &s, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, els);
    base(&s);
    s.desc[KD_LAYERS + KDL_KIND] = KDK_BITMAP_DIRECT;
    expect("a bitmap_direct layer counts bitmap", &s, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, els);
    base(&s);
    s.desc[KD_LAYERS + KDL_KIND] = KDK_LARGE_BITMAP;
    expect("a large_bitmap layer counts bitmap", &s, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, els);
    base(&s);
    s.desc[KD_LAYERS + KDL_KIND] = KDK_AFFINE;
    s.desc[KD_LAYERS + KD_LAYER_WORDS + KDL_KIND] = KDK_AFFINE_EXT | (2u << 8);
    s.desc[KD_FLAGS] = 1u | (3u << KDF_BG_ON_SHIFT);
    expect("two affine layers count two", &s, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, els);

    /* the sprite modes: shown sprites, mode 1 or 2 only, each its own counter */
    base(&s);
    s.desc[KD_FLAGS] |= KDF_OBJ_ON;
    s.desc[KD_SPRITES + KDS_SIZE] = KDS_SHOWN | (1u << KDS_MODE_SHIFT);
    memcpy(els, NONE, sizeof(els));
    expect("a mode-1 sprite counts spr_mode1", &s, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, els);
    base(&s);
    s.desc[KD_FLAGS] |= KDF_OBJ_ON;
    s.desc[KD_SPRITES + KDS_SIZE] = KDS_SHOWN | (2u << KDS_MODE_SHIFT);
    expect("a mode-2 sprite counts spr_mode2", &s, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, els);
    base(&s);
    s.desc[KD_FLAGS] |= KDF_OBJ_ON;
    s.desc[KD_SPRITES + KDS_SIZE] = KDS_SHOWN; /* mode 0 */
    expect("a normal sprite counts neither mode", &s, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, els);
    base(&s);
    s.desc[KD_FLAGS] |= KDF_OBJ_ON;
    s.desc[KD_SPRITES + KDS_SIZE] = KDS_SHOWN | (3u << KDS_MODE_SHIFT); /* bitmap mode */
    expect("a bitmap-mode sprite counts neither mode", &s, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, els);
    base(&s);
    s.desc[KD_FLAGS] |= KDF_OBJ_ON;
    s.desc[KD_SPRITES + KDS_SIZE] = 1u << KDS_MODE_SHIFT; /* not shown */
    expect("a hidden mode-1 sprite counts nothing", &s, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, els);
    base(&s);
    s.desc[KD_SPRITES + KDS_SIZE] = KDS_SHOWN | (1u << KDS_MODE_SHIFT); /* OBJ off */
    expect("a sprite with OBJ off counts nothing", &s, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, els);

    /* the 3-deep chain: the effect on AND first/second sets overlapping */
    base(&s);
    s.desc[KD_BLEND] = (1u << 16) | 0x01u | (0x03u << 8); /* blend, first BG0, second BG0+BG1 */
    memcpy(els, NONE, sizeof(els));
    expect("overlapping sets with the effect count chain", &s, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, els);
    base(&s);
    s.desc[KD_BLEND] = (1u << 16) | 0x01u | (0x02u << 8); /* disjoint: BG0 then BG1 */
    expect("disjoint sets count no chain", &s, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, els);
    base(&s);
    s.desc[KD_BLEND] = 0x01u | (0x03u << 8); /* overlap, but the effect off */
    expect("overlap with the effect off counts no chain", &s, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, els);

    /* the 3D-blend frames: the 3D layer (BG0-is-3D) a target of the effect */
    base(&s);
    s.desc[KD_FLAGS] |= KDF_BG0_IS_3D;
    s.desc[KD_BLEND] = (2u << 16) | 0x01u; /* darken, first target BG0 (the 3D) */
    expect("the 3D as a first target counts blend3d", &s, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, els);
    base(&s);
    s.desc[KD_BLEND] = (2u << 16) | 0x01u; /* no BG0_IS_3D */
    expect("the same without BG0-is-3D counts no blend3d", &s, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, els);
    base(&s);
    s.desc[KD_FLAGS] |= KDF_BG0_IS_3D;
    s.desc[KD_BLEND] = (1u << 16) | (0x01u << 8); /* the 3D a second target */
    expect("the 3D as a second target counts blend3d", &s, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, els);

    /* the windows: each bit its own counter */
    base(&s);
    s.desc[KD_FLAGS] |= 1u << KDF_WIN_ON_SHIFT;
    memcpy(els, NONE, sizeof(els));
    expect("WIN0 counts windows[0] only", &s, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, els);
    base(&s);
    s.desc[KD_FLAGS] |= 2u << KDF_WIN_ON_SHIFT;
    expect("WIN1 counts windows[1] only", &s, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, els);
    base(&s);
    s.desc[KD_FLAGS] |= 4u << KDF_WIN_ON_SHIFT;
    expect("the sprite window counts windows[2] only", &s, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0, els);

    /* the mosaic: the register set AND a shown layer asking for it */
    base(&s);
    s.desc[KD_LAYERS + KDL_KIND] |= KDL_MOSAIC;
    s.desc[KD_MOSAIC] = 0x00010001u;
    memcpy(els, NONE, sizeof(els));
    expect("register and layer ask count mosaic", &s, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, els);
    base(&s);
    s.desc[KD_MOSAIC] = 0x00010001u; /* register alone */
    expect("the register alone counts no mosaic", &s, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, els);
    base(&s);
    s.desc[KD_LAYERS + KDL_KIND] |= KDL_MOSAIC; /* the layer alone */
    expect("the layer's flag alone counts no mosaic", &s, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, els);
    base(&s);
    s.desc[KD_LAYERS + KDL_KIND] |= KDL_MOSAIC;
    s.desc[KD_MOSAIC] = 0x00010001u;
    s.desc[KD_FLAGS] = 1u; /* the mosaic layer hidden */
    expect("a hidden mosaic layer counts no mosaic", &s, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, els);

    /* the elements by slot: BG 0-3 then the sprites' priorities 0-3 */
    base(&s);
    s.records[0 * KE_WORDS + KE_SLOT] = 0;   /* BG0 */
    s.records[1 * KE_WORDS + KE_SLOT] = 2;   /* BG2 */
    s.records[2 * KE_WORDS + KE_SLOT] = KES_SPRITES | 3; /* sprites' priority 3 */
    s.records[3 * KE_WORDS + KE_SLOT] = KES_SPRITES | 0; /* sprites' priority 0 */
    s.desc[KD_ELEMENTS] = 4;
    memset(els, 0, sizeof(els));
    els[0] = 1; els[2] = 1; els[4] = 1; els[7] = 1;
    expect("the elements land in their slots", &s, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, els);
    base(&s);
    s.desc[KD_ELEMENTS] = 0; /* no elements: the records pointer must not be read */
    expect("no elements land nowhere", &s, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, NONE);

    /* the CPU cost: every engine frame, every frame -- under 0.1 ms a frame or it needs a gate */
    {
        State t;
        KhdaysRaster2dCensus c;
        struct timespec a, b;
        const int frames = 200000;
        double us;
        base(&t);
        t.desc[KD_FLAGS] |= KDF_OBJ_ON | (7u << KDF_WIN_ON_SHIFT) | KDF_BG0_IS_3D;
        t.desc[KD_LAYERS + KDL_KIND] = KDK_AFFINE | KDL_MOSAIC;
        t.desc[KD_BLEND] = (1u << 16) | 0x11u | (0x11u << 8);
        t.desc[KD_MOSAIC] = 0x00010001u;
        for (int i = 0; i < 128; ++i) {
            t.desc[KD_SPRITES + (uint32_t)i * KD_SPRITE_WORDS + KDS_SIZE] = KDS_SHOWN | (1u << KDS_MODE_SHIFT);
        }
        t.desc[KD_ELEMENTS] = 12;
        memset(&c, 0, sizeof(c));
        clock_gettime(CLOCK_MONOTONIC, &a);
        for (int i = 0; i < frames; ++i) {
            khdays_raster2d_census(t.desc, t.records, &c);
        }
        clock_gettime(CLOCK_MONOTONIC, &b);
        us = ((double)(b.tv_sec - a.tv_sec) * 1.0e6 + (double)(b.tv_nsec - a.tv_nsec) / 1.0e3) / (double)frames;
        printf("census cost: %.3f us a frame over %d heavy frames (%.0f elements, 128 sprites) -- "
               "budget 100 us (0.1 ms): %s\n",
               us, frames, (double)c.elements[0], us < 100.0 ? "under, no gate needed" : "OVER");
        if (us >= 100.0) {
            fail("cost", "the census needs gating behind raster2d_probe at over 0.1 ms a frame");
        }
    }

    if (fails != 0) {
        printf("raster2d_probe_test: FAIL (%d)\n", fails);
        return 1;
    }
    printf("raster2d_probe_test: PASS\n");
    return 0;
}
