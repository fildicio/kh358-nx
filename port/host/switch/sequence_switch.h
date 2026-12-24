/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The KH2 HUD's native sequence images on the Switch (sequence_switch.c): host/render/kh2_sequence_gpu.c's
 * pass, on the CPU, into the output pictures' own texels (the one-screen pass and compose_cpu.c read
 * those; the change moves their version, so hd_deko3d.c puts them on the GPU again). */
#ifndef KHDAYS_SEQUENCE_SWITCH_H
#define KHDAYS_SEQUENCE_SWITCH_H

#include "../../runtime/display/frame_package.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Draws package `p`'s 2D sequence images (gfx_render.c's order); an image drawn already, the same, is
 * not drawn again. Call it before khdays_hd_nx_sync. */
void khdays_sequence_nx_draw(const KhdaysFramePackage *p);

/* seq_3d: 3D sequence program `program` (package's sequence3d_images) as one picture drawn on the CPU, its
 * width, height and its visible texels' box (x0, y0, x1, y1; empty when x1 <= x0), or NULL (not drawn yet, or
 * off): a changed program is handed to the worker, the last finished picture returned meanwhile. The window
 * thread's, after khdays_sequence_nx_draw. */
const uint32_t *khdays_sequence_nx_3d(const KhdaysSequenceImage *image, uint32_t program, int *width, int *height,
                                      int box[4]);

/* seq_gpu on and its pass not given up: khdays_sequence_nx_gpu draws them instead (the HD path's frames) */
int khdays_sequence_nx_gpu_on(void);
/* The images drawn on the GPU into the HD buffer's places, waited for. Call it after khdays_hd_nx_sync; an
 * image the GPU cannot take (its pictures not on it) drawn by the CPU, on the GPU from the next sync. */
void khdays_sequence_nx_gpu(const KhdaysFramePackage *p);

#ifdef __cplusplus
}
#endif

#endif
