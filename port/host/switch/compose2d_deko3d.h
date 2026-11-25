/* The two engines' 2D on the Switch's GPU (compose2d_deko3d.c): compose2d.hlsl through deko3d, in
 * place of compose_cpu.c's khdays_gfx_compose_cpu_split for the one-screen pass's sources. */
#ifndef KHDAYS_COMPOSE2D_DEKO3D_H
#define KHDAYS_COMPOSE2D_DEKO3D_H

#include <stdint.h>

#include "../../runtime/display/frame_package.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Hands the GPU both engines' split composition of `p` (KDF_SPLIT | KDF_FINE, as onescreen_switch.c's
 * compose_engine asks the CPU) and returns at once. 0: not handed (the CPU should compose); after a
 * failure that cannot pass it always returns 0. */
int khdays_compose2d_nx_submit(const KhdaysFramePackage *p);

/* Waits for what khdays_compose2d_nx_submit handed and writes engine A's screen into `out_a` and B's
 * into `out_b` (256 x 192 words each, compose_cpu.c's split form). 0: the GPU did not finish (the CPU
 * should compose, and does from now on). */
int khdays_compose2d_nx_wait(uint32_t *out_a, uint32_t *out_b);

#ifdef __cplusplus
}
#endif

#endif
