/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gl2d_switch — the Switch side of the gl2d backend: what compose2d_deko3d.c calls to compose one
 * engine's 2D by the raster path (docs/SWITCHGL_MIGRATION.md, Step 5's wiring, the lever hd_2d_gl).
 * deko3d types live here and in gl2d_switch.c only -- never in a gl2d/ header. */
#ifndef KHDAYS_GL2D_SWITCH_H
#define KHDAYS_GL2D_SWITCH_H

#include <deko3d.h>

#include <stdint.h>

#include "../../gfx/frame.h" /* the desc's own words: the coverage rule's layer kinds */
#include "gl2d/render2d.h"

/* The GPU buffers the gl2d shaders read: the compose's OWN uploads (the same bytes the compute path
 * reads), so the emitter never copies a texel itself. `palette' is the desc's own palette half, at
 * its KHDAYS_DESC_WORDS offset. */
typedef struct KhdaysGl2dGpu {
    DkGpuAddr desc;      /* the desc + palettes (the compose's desc room, quads included) */
    uint32_t desc_bytes;
    DkGpuAddr layer3d;   /* the 3D layer's image, 256 x 192 words (engine A) */
    uint32_t layer3d_bytes;
    DkGpuAddr vram;      /* the bank a display-2 screen shows */
    uint32_t vram_bytes;
    DkGpuAddr bg;        /* the engine's layers area: pages first, then its HD map words */
    uint32_t bg_bytes;
    DkGpuAddr bgext;     /* the extended layer palettes' area */
    uint32_t bgext_bytes;
    DkGpuAddr obj;       /* the engine's sprites area: pages first, then its HD map words */
    uint32_t obj_bytes;
    DkGpuAddr objext;
    uint32_t objext_bytes;
    DkGpuAddr hd;        /* the HD tiles and the elements' images (the compose's own hd binding) */
    uint32_t hd_bytes;
    DkGpuAddr palette;   /* the desc's palette words, both engines' halves */
} KhdaysGl2dGpu;

/* Whether the gl2d shaders can take this engine's frame: no elements (they compose on the compute
 * path since 3 Dec 20:43 -- gl2d_switch.c's can() has the evidence; their folds are the stack's
 * reads), every layer's kind one the programs draw (NONE, TEXT, the affine and bitmap ones, the
 * 3D), and the 2D at 4x or less (the targets' memory). */
int khdays_gl2d_can(const uint32_t *desc, uint32_t elements, uint32_t scale);

/* Compose one engine's 2D by the raster path into `out` (the compose's own out image), the commands
 * recorded into the compose's own command buffer mid-list (the same queue). `cpu' is what the
 * shadow reads (the desc words and the staging copies the caller built for the shadow's texture
 * bindings), `gpu' what the shaders bind. 0: the frame is not one the path can take. */
int khdays_gl2d_compose(DkCmdBuf cmdbuf, DkDevice device, const gl2d_render2d_inputs *cpu,
                        uint32_t source3d, const KhdaysGl2dGpu *gpu, DkImage *out, uint32_t scale);

/* The raster path's own target images, for hd_2d_dump's readback of a frame the raster composed:
 * 0-3 the BG layers', 4-5 the sprites' two, 6 the elements' fold atlas. NULL when the backend has
 * not made its targets (or the index is past the seven). */
const DkImage *khdays_gl2d_target(uint32_t i);

/* The last replayed frame's draws in one line ("the last raster frame: N layer draws, N sprite
 * passes, N element records"), for a fault's summary (compose2d_deko3d.c's queue_died). */
void khdays_gl2d_describe(char *out, unsigned n);

#endif /* KHDAYS_GL2D_SWITCH_H */
