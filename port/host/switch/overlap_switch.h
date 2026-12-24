/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gpu_overlap (settings.ini): the next frame's 2D and 3D sent to the GPU while the last picture (onescreen.comp)
 * still draws, so the GPU has their work queued the moment the picture ends -- without it the window thread waits
 * for the picture on the CPU first, then spends ~4 ms on the HD sync and the two submits while the GPU sits idle.
 *
 * What the picture in flight reads, and how each writer of it is kept behind it (the same pixels as before):
 *   - compose2d's images and raster3d's images: their queues wait the picture's fence on the GPU before their
 *     next commands (khdays_overlap_fence), the CPU goes on;
 *   - the HD buffer (hd_deko3d.c): only the table entries and texels of the replacement images its shapes name
 *     (KOF_IMAGE, the id in KO_KEYS). Writing one of those ids, or the whole block (forget_all, make_block), waits
 *     the picture on the CPU first (khdays_overlap_guard, khdays_overlap_guard_all); other ids are written at once;
 *   - its own buffers: written only after khdays_onescreen_nx_idle, as always.
 * Pure C, no libnx: tools/tests/overlap_test.c proves the rule. */
#ifndef KHDAYS_OVERLAP_SWITCH_H
#define KHDAYS_OVERLAP_SWITCH_H

#include <stdint.h>

/* the replacement ids a set tracks one by one (hd_deko3d.c's TABLE); a picture naming any id past them makes every
 * HD write wait */
#define KHDAYS_OVERLAP_IDS 32768u

typedef int (*KhdaysOverlapWait)(void); /* waits the picture in flight on the CPU (khdays_onescreen_nx_idle); 0: hung */

/* A picture was just submitted reading these shapes (KO_WORDS each); its fence. Until it is settled every writer of
 * what it reads goes through the calls below. */
void khdays_overlap_arm(const uint32_t *shapes, int shape_count, void *fence, KhdaysOverlapWait wait);
/* The picture waited (on the CPU): nothing in flight to guard. */
void khdays_overlap_settled(void);
int khdays_overlap_armed(void);
/* The fence a queue that writes the picture's 2D or 3D images must wait first; NULL: nothing in flight. */
void *khdays_overlap_fence(void);
/* Before the HD buffer's entry or texels of replacement `id` are written: waits the picture when it reads them.
 * 0: the wait failed (the GPU hung). */
int khdays_overlap_guard(uint32_t id);
/* Before the HD buffer changes as a whole (every entry, the white word, a new block): waits any picture in flight. */
int khdays_overlap_guard_all(void);
/* The CPU waits the guards made since the last call, then zeroed (the log's count). */
unsigned khdays_overlap_waits(void);

#endif
