/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* frame_gen (settings.ini, off by default; built only with KHDAYS_FRAME_GEN): one frame generated
 * between two real ones by the vendored lsfg-deko3d flow (third_party/lsfg-deko3d, GPL; VENDOR.md).
 *
 * The flow's compiled shader cache is the player's own and comes from the SD card -- the same rule as
 * the ROM, never committed or shipped with the build. The user prepares it from their Lossless.dll
 * with the host tools of the lsfg-deko3d project and puts it here, the files directly in the folder:
 *
 *     sdmc:/switch/khdays/lsfg/Cache/manifest.bin
 *     sdmc:/switch/khdays/lsfg/Cache/00.dksh, 01.dksh, ...   (as many as the manifest names)
 *
 * Without it nothing is created and the game runs exactly as with frame_gen off (one log line says
 * so). The cache must hold one generated frame per gap at high or low precision; the flow's passes
 * must fit the present queue's scratch (2 KB a warp) or generation is declined with the number in
 * the log.
 *
 * The picture between two real ones (khdays_present_again's gap slot): on the VBlank a new picture
 * arrives it is fed into the flow's history pair and -- when the display had a gap since the last
 * real (the game is slower than 60) -- one frame is generated in the same list and presented in the
 * gap's place; the real one is presented at the next gap, so the screen shows
 * [generated(N-1, N), real N, generated(N, N+1), real N+1, ...]: each generated frame lies between
 * two real ones in time. Generation is timed with {value, timestamp} counter reports like the
 * picture tally: every 60 generations, median/p95/mean in the log.
 *
 * Off (the default) costs nothing: no memory, no GPU work, one flag read. Built without
 * KHDAYS_FRAME_GEN the calls below are stubs. */
#ifndef KHDAYS_FRAME_GEN_SWITCH_H
#define KHDAYS_FRAME_GEN_SWITCH_H

#include <deko3d.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Loads the cache, its shaders and constants. The size-dependent flow (plan, images, descriptors) is
 * made by khdays_frame_gen_real at the picture's content size (columns x scale by 192 x scale) and
 * remade when that size holds for 30 pictures. 1: loaded. Logs and returns 0 when the cache is missing. */
int khdays_frame_gen_start(DkDevice device, DkQueue queue);

/* 1: the cache is loaded (generation runs once a flow is made at the content size). */
int khdays_frame_gen_active(void);

/* A real picture arrived (khdays_present_again's pending slot); width x height is its content (from
 * its top-left), which the flow and the generated frame are sized to. Its first read is a feed into the
 * flow's history pair, waiting `ready` on the queue (onescreen then keeps the slot safe with `done`
 * as ever -- the feed is ahead of that present on the queue). With `generate` (a gap to fill) the
 * generation runs in the same list and the generated image comes back to present in the gap's
 * place (its own present slot: it is not the picture's image). NULL: no generation this time
 * (warm-up, the previous one still running, or the picture's size changed): show the real one. */
const DkImage *khdays_frame_gen_real(const DkImage *picture, int width, int height, DkFence *ready,
                                     int generate);

/* The generations' GPU times in: every 60, median/p95/mean in the log (the picture tally's shape).
 * Reads the stamps whose lists are done; call once a VBlank. */
void khdays_frame_gen_tally(void);

#ifdef __cplusplus
}
#endif

#endif
