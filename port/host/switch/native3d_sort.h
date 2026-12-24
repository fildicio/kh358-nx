/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The native 3D's draw list's own order helpers (native3d_sort.c): the keys a draw's state comes from
 * (native3d_deko3d.c's, gpu_native3d.c's), a draw's record, and gpu_front_to_back's sort of the opaque
 * draws nearest-first. Plain C on purpose: the Switch build and the host's sort test
 * (tools/tests/native3d_sort_test.c) compile the same file, so what the test proves is what runs. */
#ifndef KHDAYS_NATIVE3D_SORT_H
#define KHDAYS_NATIVE3D_SORT_H

#include <stdint.h>

/* gpu_native3d.c's keys, outputs and draws (it says what each is). */
enum { DEPTH_LESS, DEPTH_EQUAL, DEPTH_ALWAYS };
enum {
    STENCIL_OPAQUE,
    STENCIL_SAME_ID,
    STENCIL_ANY_ID,
    STENCIL_MASK,
    STENCIL_SHADOW_PRE,
    STENCIL_SHADOW,
    STENCIL_EFFECT,
    STENCIL_SECOND /* STENCIL_SAME_ID's, a two-pass polygon's translucent draw (hd_3d_early's) */
};
enum { EFFECT_NONE, EFFECT_ALPHA, EFFECT_ADD, EFFECT_SUBTRACT, EFFECT_DARKEN, EFFECT_REPLACE, EFFECT_DEPTH_ONLY };
#define OUT_FIRST 1
#define OUT_FOG 2
#define OUT_IDS 4
#define OUT_DEPTH 8
#define OUTPUTS 16
#define KEY(depth, write, stencil, blending, outputs, z)                                                               \
    ((depth) | (write) << 2 | (stencil) << 3 | (blending) << 6 | (outputs) << 7 | (z) << 11)
#define EFFECT_KEY(key, effect) ((key) | (effect) << 12)
#define KEY_HD (1 << 16)     /* hd_3d_slim: a polygon native3d_hd.hlsl draws as native3d.hlsl would */
#define KEY_SECOND (1 << 17) /* a mod's two-pass polygon's translucent draw (STENCIL_ANY_ID): hd_3d_early's too */
#define KEY_DS (1 << 18)     /* hd_3d_slim_ds: KEY_HD's kind of polygon without a replacement (native3d_ds_slim.hlsl) */
#define KEY_WRAP_REPEAT (1 << 19) /* hd_3d_ds_wrap: a KEY_DS polygon repeating both ways, flipping neither */
#define KEY_WRAP_CLAMP (1 << 20)  /* hd_3d_ds_wrap: a KEY_DS polygon clamped both ways */
#define KEY_LAYER (1 << 21) /* hd_layer_bias: a mod's blend layer, drawn LAYER_UNITS nearer (bind_rasterizer) */
#define KEY_BLENDS (1 << 22) /* a mod polygon whose alpha blends over what lies under it: never sorted */
#define KEY_HW (1 << 23)     /* hd_hw_tex: a KEY_HD polygon whose picture has an image (native3d_hd_hw.frag) */
#define KEY_SOLID (1 << 24)  /* native3d_lean: a two-pass polygon's opaque draw (its shader keeps alpha 31 alone): solid_targets */
#define KEY_WHOLE (1 << 25)  /* hd_3d_whole: an opaque draw with no clear or translucent pixel: tested before shading */
#define CLEAR_MASKS (-1)
#define CLEAR_TRANSLUCENT (-2)
#define REAR (-3) /* the rear plane's triangle (the clear image), this port's own key for it */

/* One recorded draw (native3d_deko3d.c's): its corners in the corners' block, the key its state comes
 * from, and its nearest corner for gpu_front_to_back's sort. */
typedef struct Draw {
    uint32_t first, count; /* corners */
    int key;               /* the polygon state's, or CLEAR_* */
    uint8_t reference;     /* the stencil's */
    uint8_t alone;         /* no other polygon joins it */
    uint8_t skinned;       /* KHDAYS_G3D_SKINNED's polygons: their rows are the skin output's (its arena
                            * bound as the vertices while they draw, record below), not the list's */
    uint8_t mod;           /* gpu3d_probe: its polygons a mod's (KHDAYS_G3D_MOD); only with the probe on does a
                            * change of it start a new draw */
    float zmin;            /* gpu_front_to_back: its polygons' nearest z / w (the GPU's own depth of it);
                            * 1e30f: none read (a clear's, or a skinned draw's -- never sorted) */
} Draw;

/* Whether moving this draw among the draws like it cannot change the picture: its pixels are settled by
 * the depth test alone -- an opaque polygon's draw, the test LESS and the depth written, the plain
 * stencil rule and no effect -- so of two that overlap the nearer always wins whichever is drawn first,
 * and the stencil keeps the nearer one's polygon ID (its depth-fail op is Keep); equal depths keep the
 * list's order (the sort is stable). Everything else keeps its place: a translucent or two-pass second
 * draw's colour depends on what lies under it, a decal's test reads the depth as it stands, a shadow's or
 * a mask's stencil and an effect's blending on their place in the list, a marker draws whatever lies
 * nearer, and a skinned draw's rows the CPU cannot read at prepare time. The sort never moves a draw
 * across one unlike it, so a run's second draw stays after its first, and no opaque draw crosses a
 * shadow, a clear or a translucent draw. */
int khdays_native3d_draw_sortable(const Draw *d);

/* gpu_front_to_back: sorts each stretch of khdays_native3d_draw_sortable draws of `list` (between the
 * draws that are not of the kind, which stay put) by zmin ascending, equal keys keeping their order.
 * Returns how many draws its stretches sorted -- every draw of a stretch of two or more, each now at its
 * nearest-first place (0: no stretch had a draw to sort beside). The picture is the same whatever it
 * does; the point is the order: nearest-first, the GPU's early depth test (Z-cull) then rejects what the
 * nearer draws already cover instead of shading every overlapping room piece. */
int khdays_native3d_sort_front_to_back(Draw *list, int count);

#endif
