/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The present on the Switch, on deko3d: the interface window_switch.c drives. One thread only. */
#ifndef KHDAYS_PRESENT_DEKO3D_H
#define KHDAYS_PRESENT_DEKO3D_H

#include <deko3d.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Brings the console's display up: the window's resolution (720p handheld, 1080p docked) is
 * taken as the console gives it. Returns 0 (and says why on stderr) when it cannot. */
int khdays_present_init(void);

/* FSRMASK: the picture draws' GPU ms by the way they grew since the last take (the masked grow's on vs the
 * plain grow's off), each mean's count with it; cleared for the next window (khdays_fsr_mask_window_say). */
void khdays_present_fsr_mask_take(double *on_ms, double *off_ms, unsigned *on_n, unsigned *off_n);

/* Shows a finished frame: both screens, 256x192 each, 0x00RRGGBB rows, copied. Draws the whole
 * picture (the two screens over a black backdrop) and waits for the display's refresh. */
void khdays_present_frame(const void *upper, const void *lower);
/* The same, the two side by side when `side` (the one-screen rule's SIDE_BY_SIDE, as the PC shows it). */
void khdays_present_frame_side(const void *upper, const void *lower, int side);

/* Shows the one-screen picture instead: `columns` x 192 of 0x00RRGGBB rows, kept whole and
 * centred over the backdrop (as wide a fit as the display gives it). One thread only, as
 * khdays_present_frame. */
void khdays_present_one(const void *picture, int columns);

/* present60 (job 8): on a display VBlank no picture was presented for, present the last one-screen picture
 * again (frame doubling, no visual change). 1 when it re-presented. */
int khdays_present_again(void);

/* Shows the GPU's one-screen picture instead (onescreen_deko3d.c): `columns` * `scale` x 192 * `scale` texels
 * of `image` (an RGBA8 image of the same device, viewed through descriptor `slot`, 0 or 1), drawn once
 * `ready` is signalled, kept whole and centred as khdays_present_one's; `done` is signalled when the draw
 * has read it. `clip` (fractions of the picture: x0, y0, x1, y1), or NULL: only that part is drawn. */
int khdays_present_one_gpu(const DkImage *image, int image_w, int image_h, int slot, int columns, int scale,
                           DkFence *ready, DkFence *done, const float clip[4]); /* 1: shown, `done` will be signalled */

/* The display's size, for the input's touch mapping. */
int khdays_present_width(void);
int khdays_present_height(void);

/* The HD video's picture in a movie's place (movie_hd_switch.c's KhdaysHdPicture): NV12's planes at
 * `w` x `h`, the luma rows `pitch` bytes apart (chroma half height, the same pitch), shown letterboxed
 * over black at the display's size, faded by `level` (1 full, 0 black), its subtitles and its pause
 * drawn over it as the PC's window draws them. The picture is uploaded and kept: called with `luma`
 * NULL, the last one is drawn again (its overlays on time). One thread only, as khdays_present_frame. */
int khdays_present_movie(const void *luma, const void *chroma, int w, int h, int pitch,
                         float level, double time, double fps);

/* What khdays_present_movie shows now (screens_deko3d.cpp's overlays draw over it): the picture's
 * time, rate and size and its level. 0 when no video shows. */
int khdays_present_movie_state(double *time, double *fps, int *w, int *h, float *level);

/* Where each screen is on the display, in pixels (top-left of each). */
void khdays_present_screen_rect(int screen, int *x, int *y, int *w, int *h);

/* Waits until the display is done with everything submitted (nothing after, by design). */
void khdays_present_stop(void);

/* Puts present.log's lines on the card (log_present's): the waiting ones go to the file each call,
 * and the card is told of them when `force` is not 0, or at most twice a second otherwise. Returns
 * 1 when the card was told. */
int khdays_present_log_commit(int force);

/* A line of the start-up's, on the card (committed) before its step runs. */
void khdays_boot_step(const char *step);

/* The committer's thread is up (window_switch.c's log_committer): from this on a line of
 * log_present only waits in a ring, and that thread writes it and tells the card -- no thread
 * that runs the game or the screen waits on the card for a line. Before it, and if it never
 * comes, a line writes itself. */
void khdays_present_log_async(int on);

#ifdef __cplusplus
}
#endif

#endif
