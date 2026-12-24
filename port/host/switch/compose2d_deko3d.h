/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The two engines' 2D on the Switch's GPU (compose2d_deko3d.c): compose2d.hlsl through deko3d, in
 * place of compose_cpu.c's khdays_gfx_compose_cpu_split for the one-screen pass's sources. */
#ifndef KHDAYS_COMPOSE2D_DEKO3D_H
#define KHDAYS_COMPOSE2D_DEKO3D_H

#include <deko3d.h>
#include <stdint.h>

#include "../../runtime/display/frame_package.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Hands the GPU the split composition of `p`'s engines (KDF_SPLIT | KDF_FINE, as onescreen_switch.c's
 * compose_engine asks the CPU) that `want` names (bit 0 engine A, bit 1 B) and that changed since their
 * image was last composed, and returns at once; `current` gets the engines whose image is then this
 * package's (composed now or reused). 0: not handed (the CPU should compose); after a failure that
 * cannot pass it always returns 0. */
int khdays_compose2d_nx_submit(const KhdaysFramePackage *p, unsigned want, unsigned *current, int scale);

/* The largest N the 2D is composed at (`scale` of submit: each DS pixel N x N, then no copy for the CPU, only
 * the images): its images are made for it at the first submit, so it is said before. */
void khdays_compose2d_nx_largest(int scale);

/* The composition shows the lower screen whole with its 3D in it (onescreen.c's camp_cards: lower_whole, the
 * story's Panels page's card): from now on engine A -- when it is the lower screen -- is composed whole, its 3D
 * in it read from the package's layer3d (gfx_render.c's whole_a), not in the split form. Set before each submit
 * from the frame's own composition (onescreen_switch.c, after khdays_onescreen_prepare). */
void khdays_compose2d_nx_whole_a(int on);

/* PARTIAL2D (gpu2d_partial) step 3: engine B's one-screen window -- the composition shows only the
 * HUD pieces' source rects of its image (onescreen_switch.c's hud_pieces: each piece's polygons'
 * boxes in DS dots, one group a piece), so only those rects need composing; the dots outside keep
 * theirs (stale is invisible there). `x0..y1`/`group` are hud_pieces' own arrays, `n` its polygon
 * count; `whole` (lower_whole, the lower screen shown whole -- or no pieces) composes the whole
 * screen as before. One submit's worth: the next submit without a fresh call composes whole. Set
 * before each submit from the frame's own package (onescreen_switch.c). */
void khdays_compose2d_nx_b_pieces(const float *x0, const float *x1, const float *y0, const float *y1,
                                  const int *group, int n, int whole);

/* gpu2d_shown (ONESCREEN): engine B's window from the one-screen pass's own shapes -- `shapes`/`shape_count` the
 * picture's (KhdaysOneScreenDraw's, onescreen.h's KO_WORDS words each), `upper` the package's upper engine. Only
 * the 8 x 8 tiles the shapes read are composed (shown2d.h); no window (the whole screen, as before) when the
 * lever is off, `whole` (the guess path: its composition is not this frame's), `scene_whole` (tutorial, movie),
 * a shape's numbers are not usable, no shape reads engine B, or the tiles cover most of the screen. One
 * submit's worth, set before each submit like khdays_compose2d_nx_b_pieces (which it follows). */
void khdays_compose2d_nx_b_shown(const uint32_t *shapes, int shape_count, int upper, int whole, int scene_whole);

/* Waits for what khdays_compose2d_nx_submit handed and writes engine A's screen into `out_a` and B's
 * into `out_b` (256 x 192 words each, compose_cpu.c's split form). 0: the GPU did not finish (the CPU
 * should compose, and does from now on). */
int khdays_compose2d_nx_wait(uint32_t *out_a, uint32_t *out_b);

/* gpu2d_slice (TAIL2D): a half-composed 2D is in flight after khdays_compose2d_nx_submit -- this
 * frame's picture is held (the last complete one stays shown, never a half-updated one) until the
 * next frame's submit completes the slice. 1: hold (skip the picture's pass and the present). */
int khdays_compose2d_nx_slice_hold(void);

/* Engine `e`'s image (RGBA8, 256 x 192 at the submit's N, the split form's words), for onescreen_deko3d.c to read once
 * khdays_compose2d_nx_wait has returned 1 (NULL before the GPU's 2D is set up). */
const DkImage *khdays_compose2d_nx_image(int e);

/* hd_2d_text: the next submit draws the over-picture quads (the text) apart at N `n`, over a cleared image, when
 * the 2D is coarser (0: into the 2D, as before). Consumed by that submit. */
void khdays_compose2d_nx_text_next(int n);

/* Engine `e`'s text drawn apart at N `n` (RGBA8: the quads' colour, premultiplied, and cover), NULL when its
 * last composition did not draw it so (its text then in its 2D). */
const DkImage *khdays_compose2d_nx_text(int e, int n);

/* The composition waited last's GPU start and end (its stamps, 614.4 MHz ticks; 0: not composed), for
 * onescreen_switch.c's timeline once khdays_compose2d_nx_wait has returned 1. */
void khdays_compose2d_nx_stamp(uint64_t *start, uint64_t *end);
/* hd_2d_drop: the 2D at N too slow for the GPU lately, composed at 1x until the scene is light again */
int khdays_compose2d_nx_slow(void);
uint32_t khdays_compose2d_nx_serial(int e); /* PICOVERLAY: the ring's latest serial (moves at every compose of engine e) */
struct KhdaysOvRing;
const struct KhdaysOvRing *khdays_compose2d_nx_ring(int e); /* PICOVERLAY: what each compose of e wrote (pic_overlay.h) */
int khdays_compose2d_nx_reused(void); /* 1: the last frame skipped a wanted compose (reuse2d reused its image) */
/* The fence the composition in flight signals (NULL: nothing dispatched): another queue waits on it. */
DkFence *khdays_compose2d_nx_fence(void);

#ifdef __cplusplus
}
#endif

#endif
