/* The one-screen picture on the Switch's GPU (onescreen_deko3d.c): the PC's onescreen.hlsl through deko3d, in
 * place of onescreen_switch.c's CPU pass, at N times the DS's size -- the display's own 720p or 1080p. */
#ifndef KHDAYS_ONESCREEN_DEKO3D_H
#define KHDAYS_ONESCREEN_DEKO3D_H

#include <deko3d.h>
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
    uint32_t hud3d, list_tiles_x, over2d, text; /* over2d: 1 a polygon drawn over all the 2D
                                                 * (KHDAYS_G3D_OVER_2D): the lean pass off; text (Params.unused7,
                                                 * set by khdays_onescreen_nx_draw): hd_2d_text's overlays,
                                                 * bit 1 the upper's, bit 2 the lower's */
    uint32_t shape_cache; /* 1 (shape_cache): the tile's shape words read once for its texels
                           * (onescreen.hlsl's shape_words); the same picture */
    uint32_t split_lean, split_full; /* hd_pic_split (set by khdays_onescreen_nx_draw): the plain tiles' list and
                                      * the rest's, word offsets in the shapes' buffer; split_full 0: no split */
} KhdaysOneScreenNxParams;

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

/* The picture waited last's GPU start and end (its stamps, 614.4 MHz ticks), for onescreen_switch.c's
 * timeline of the frame's three passes. 0: no picture waited since one was drawn. */
int khdays_onescreen_nx_stamp(uint64_t *start, uint64_t *end);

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
