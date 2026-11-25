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

#ifdef __cplusplus
}
#endif

#endif
