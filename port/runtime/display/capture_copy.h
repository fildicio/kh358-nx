/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* A display capture's source A drawn from a copy of all it reads (capture_copy.c): later on the game's thread, or on
 * a thread of its own beside the game. The pixels are display.c capture_source_a's. */
#ifndef KHDAYS_CAPTURE_COPY_H
#define KHDAYS_CAPTURE_COPY_H

#include "../../gfx/g3d.h"
#include "../../gpu/gpu2d.h"
#include "../../gpu/gpu3d.h"

#include <stdint.h>

#define KHDAYS_CAPTURE_PIXELS (KHDAYS_SCREEN_W * KHDAYS_SCREEN_H)

/* Zeroed before its first use. Its memory is kept from one copy to the next. */
typedef struct KhdaysCaptureCopy {
    int valid;
    uint32_t cnt; /* DISPCAPCNT */
    KhdaysGpu2dState window;
    KhdaysG3dList list; /* the polygons the software 3D draws, and their vertices alone */
    uint8_t io[0x400], palette[0x800], oam[0x800];
    uint8_t left_out[4 * 4096 / 8];
    int has_left_out;
    KhdaysVramPages pages; /* into `vram` */
    uint8_t *vram;
    uint32_t vram_pages, bytes; /* the pages there is room for; what the last copy took */
} KhdaysCaptureCopy;

/* Copies what a capture of `list` with DISPCAPCNT `cnt` reads now: 0 when there is no memory for it (not valid). */
int khdays_capture_copy_take(KhdaysCaptureCopy *c, uint32_t cnt, const KhdaysGpuInput *in, const KhdaysG3dList *list,
                             const KhdaysGpu2dState *window);
/* Source A of the capture `c` was taken for: BGR555 with its alpha bit. `layer`: room for the 3D. */
void khdays_capture_copy_draw(const KhdaysCaptureCopy *c, KhdaysGpu3d *gpu, uint32_t *layer, uint16_t *out);
void khdays_capture_copy_free(KhdaysCaptureCopy *c);

/* The thread, started at the first call: one copy at a time. All called from the game's thread; none waits. */
int khdays_copy_thread_ready(void);          /* 0: it would not start (the caller draws itself) */
int khdays_copy_thread_state(void);          /* dual_copy.h KHDAYS_COPY_* */
KhdaysCaptureCopy *khdays_copy_thread_job(void); /* to take a copy into; only while the state is IDLE */
void khdays_copy_thread_begin(uint32_t sequence);
/* The finished picture and what it was begun for; only while the state is DONE. */
const uint16_t *khdays_copy_thread_result(uint32_t *cnt, uint32_t *sequence, double *ms);
void khdays_copy_thread_done_with(void); /* DONE to IDLE */

#endif
