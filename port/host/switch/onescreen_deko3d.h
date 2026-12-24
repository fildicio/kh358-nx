/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The one-screen picture on the Switch's GPU (onescreen_deko3d.c): the PC's onescreen.hlsl through deko3d, in
 * place of onescreen_switch.c's CPU pass, at N times the DS's size -- the display's own 720p or 1080p. */
#ifndef KHDAYS_ONESCREEN_DEKO3D_H
#define KHDAYS_ONESCREEN_DEKO3D_H

#include <deko3d.h>
#include <stddef.h>
#include <stdint.h>

#include "../render/gfx_render.h"

#ifdef __cplusplus
extern "C" {
#endif

/* onescreen.hlsl's constant buffer, register for register (gfx_render.c's OneScreenParams); `scale2d` is the
 * Switch's own (Params.unused2, scripts/gen-switch-compute.py's scale2d: the 2D's N, 0 the picture's). */
typedef struct KhdaysOneScreenNxParams {
    uint32_t scale, width, height, has3d, disp3dcnt, swap_params, clear_color, clear_depth;
    uint32_t fog_color, fog_offset, fine, shape_count;
    uint32_t edge_colors[4];
    uint32_t fog_table[8];
    uint32_t frame, rule, masters, backdrop;
    uint32_t a_upper, backdrop_w, backdrop_h, hide3d;
    float backdrop_scale, backdrop_x, backdrop_y;
    uint32_t piece_count;
    uint32_t animated, scale2d, cull, lists; /* lists: set by khdays_onescreen_nx_draw when cull is 2 */
    uint32_t scale3d, width3d, height3d, smooth3d;
    uint32_t hud3d, list_tiles_x, over2d; /* over2d: 1 a polygon drawn over all the 2D
                                           * (KHDAYS_G3D_OVER_2D): the lean pass off */
    uint32_t shape_cache; /* 1 (shape_cache): the tile's shape words read once for its texels
                           * (onescreen.hlsl's shape_words); the same picture. Before `text`, as in the cbuffer */
    uint32_t piece_cache; /* 1 (piece_cache): the piece walk's rectangles read once for the tile
                           * (onescreen.hlsl's piece_walk/piece_rect); the same picture */
    uint32_t key_cache;   /* 1 (key_cache): the tile's shapes' colour keys read once (key_words); same picture */
    uint32_t fast;        /* 1 (hd_pic_fast): ko_pixel_fast's lazy ground (gfx/onescreen.h): the 3D's texel and
                           * the backdrop read where the walk needs them, not before it; the same picture */
    uint32_t text; /* Params.unused7, set by khdays_onescreen_nx_draw: hd_2d_text's overlays,
                    * bit 1 the upper's, bit 2 the lower's */
    uint32_t split_lean, split_full; /* hd_pic_split (set by khdays_onescreen_nx_draw): the plain tiles' list and
                                      * the rest's, word offsets in the shapes' buffer; split_full 0: no split */
    uint32_t walk; /* hd_pic_walk (set by khdays_onescreen_nx_draw): the walked tiles' list, a word offset in the
                    * shapes' buffer, 0 none (onescreen_walk.comp.glsl's ko_pixel_walk); onescreen.comp's and
                    * onescreen_lean.comp's Params end at split_full and ignore it */
} KhdaysOneScreenNxParams;

#ifdef __cplusplus
#define KHDAYS_STATIC_ASSERT(cond, msg) static_assert(cond, msg) /* the header is extern "C", may be C++ */
#else
#define KHDAYS_STATIC_ASSERT(cond, msg) _Static_assert(cond, msg)
#endif

/* The struct is the cbuffer word for word: it is uploaded as 55 uint32s and the shader reads its own
 * order. A field reordered or inserted here silently corrupts another's value (shape_cache once sat
 * after `text` and turned the cache on from hd_2d_text's bits). So every field is pinned to its
 * cbuffer word: any drift fails the build instead. Update the numbers only together with the
 * cbuffer in onescreen.hlsl (mirrored by the generated onescreen.comp.glsl and the hand-written
 * onescreen_lean.comp.glsl -- their Params must grow in the same place). */
#define KHDAYS_PARAM_WORD(field, word) \
    KHDAYS_STATIC_ASSERT(offsetof(KhdaysOneScreenNxParams, field) == (word) * 4u, \
                         #field " must be the cbuffer's word " #word)
KHDAYS_PARAM_WORD(scale, 0);        KHDAYS_PARAM_WORD(width, 1);
KHDAYS_PARAM_WORD(height, 2);       KHDAYS_PARAM_WORD(has3d, 3);
KHDAYS_PARAM_WORD(disp3dcnt, 4);    KHDAYS_PARAM_WORD(swap_params, 5);
KHDAYS_PARAM_WORD(clear_color, 6);  KHDAYS_PARAM_WORD(clear_depth, 7);
KHDAYS_PARAM_WORD(fog_color, 8);    KHDAYS_PARAM_WORD(fog_offset, 9);
KHDAYS_PARAM_WORD(fine, 10);        KHDAYS_PARAM_WORD(shape_count, 11);
KHDAYS_PARAM_WORD(edge_colors, 12); KHDAYS_PARAM_WORD(fog_table, 16);
KHDAYS_PARAM_WORD(frame, 24);       KHDAYS_PARAM_WORD(rule, 25);
KHDAYS_PARAM_WORD(masters, 26);     KHDAYS_PARAM_WORD(backdrop, 27);
KHDAYS_PARAM_WORD(a_upper, 28);     KHDAYS_PARAM_WORD(backdrop_w, 29);
KHDAYS_PARAM_WORD(backdrop_h, 30);  KHDAYS_PARAM_WORD(hide3d, 31);
KHDAYS_PARAM_WORD(backdrop_scale, 32); KHDAYS_PARAM_WORD(backdrop_x, 33);
KHDAYS_PARAM_WORD(backdrop_y, 34);  KHDAYS_PARAM_WORD(piece_count, 35);
KHDAYS_PARAM_WORD(animated, 36);    KHDAYS_PARAM_WORD(scale2d, 37);
KHDAYS_PARAM_WORD(cull, 38);        KHDAYS_PARAM_WORD(lists, 39);
KHDAYS_PARAM_WORD(scale3d, 40);     KHDAYS_PARAM_WORD(width3d, 41);
KHDAYS_PARAM_WORD(height3d, 42);    KHDAYS_PARAM_WORD(smooth3d, 43);
KHDAYS_PARAM_WORD(hud3d, 44);       KHDAYS_PARAM_WORD(list_tiles_x, 45);
KHDAYS_PARAM_WORD(over2d, 46);      KHDAYS_PARAM_WORD(shape_cache, 47);
KHDAYS_PARAM_WORD(piece_cache, 48); KHDAYS_PARAM_WORD(key_cache, 49);
KHDAYS_PARAM_WORD(fast, 50);        KHDAYS_PARAM_WORD(text, 51);
KHDAYS_PARAM_WORD(split_lean, 52);  KHDAYS_PARAM_WORD(split_full, 53);
KHDAYS_PARAM_WORD(walk, 54);
_Static_assert(sizeof(KhdaysOneScreenNxParams) == 55 * 4u, "the cbuffer is 55 words");
#undef KHDAYS_PARAM_WORD

/* What a made picture is: its image (RGBA8, params->width x params->height of it), the descriptor slot the
 * present views it through, the fence signalled when it is made and the one the present signals when it has
 * read it (khdays_present_one_gpu's `ready` and `done`). */
typedef struct KhdaysOneScreenNxPicture {
    const DkImage *image;
    int width, height; /* the image's texels (the picture made is its top-left part) */
    int slot;
    DkFence *ready, *done;
} KhdaysOneScreenNxPicture;

/* Waits until the last picture handed is made: its sources (the 2D's and the 3D's images, the HD buffer) may
 * then be written again. 0: the GPU did not finish (given up: the CPU's pass from now on). */
int khdays_onescreen_nx_idle(void);
void khdays_onescreen_nx_fsr3d_window(int on);                    /* FSR3D: the window the next picture is drawn in */
void khdays_onescreen_nx_fsr3d_take(double *ms_on, double *ms_off); /* FSR3D: the window's picture GPU ms, cleared */

/* The picture waited last's GPU start and end (its stamps, 614.4 MHz ticks), for onescreen_switch.c's
 * timeline of the frame's three passes. 0: no picture waited since one was drawn. */
int khdays_onescreen_nx_stamp(uint64_t *start, uint64_t *end);
int khdays_onescreen_nx_picture_marks(void); /* FSRMASK: the picture just drawn carries the marks (every path writes them) */

/* Hands the GPU the picture `params` says from `one`'s shapes, keys, pieces and backdrop, the 2D images
 * `upper2d` and `lower2d` (compose2d's, at params->scale2d) and the 3D's unfinished targets `color3d` and
 * `attr3d` (raster3d's; NULL: none), hd_2d_text's overlays `upper_text` and `lower_text` (compose2d's text at
 * params->scale; NULL: none), and returns at once with what `out` says. `largest` is the scale the
 * images are made for at the first call (the largest asked from then on). 0: not handed (the CPU's pass). */
int khdays_onescreen_nx_draw(const KhdaysOneScreenNxParams *params, const KhdaysOneScreenDraw *one,
                             const DkImage *upper2d, const DkImage *lower2d, const DkImage *color3d,
                             const DkImage *attr3d, const DkImage *upper_text, const DkImage *lower_text,
                             DkFence *after2d, DkFence *after3d, int largest, KhdaysOneScreenNxPicture *out);

/* The present took picture `slot` and will signal its `done` (a GPU wait on a fence never signalled would
 * never end: only a signalled one is waited for). */
void khdays_onescreen_nx_shown(int slot);

/* 1 once a failure gave the GPU's picture up for the run. */
int khdays_onescreen_nx_given_up(void);

#ifdef __cplusplus
}
#endif

#endif
