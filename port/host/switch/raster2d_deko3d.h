/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* RASTER2D's GPU side (raster2d_draw.h): one engine frame drawn into the picture's image as instanced tile quads. */
#ifndef KHDAYS_RASTER2D_DEKO3D_H
#define KHDAYS_RASTER2D_DEKO3D_H

#include <stddef.h>
#include <stdint.h>

#include <deko3d.h>

#include "raster2d_draw.h"

/* Records, into `cmdbuf', the one compute pass that writes every pixel of the engine's picture (`image' is nx.out[engine] at
 * `scale', reached through the compose's image descriptors: its set must be bound), when the gate (khdays_r2d_build) takes
 * the frame: returns 1 (the image is complete, a Full barrier recorded), or 0 with nothing recorded and the fall back counted under its reason.
 * `block' is the compose's whole `fixed' block (bound as ONE storage buffer, slot 0), `areas' where this engine's description, layers',
 * sprites' and extended-palette memories sit in it (khdays_r2d_areas puts their word offsets and sizes in the shader's page);
 * `hd_ext' the HD buffer the elements' images sit in (khdays_hd_nx_buffer, slot 1; 2 is the records and their cell lists).
 * `bg' / `obj' are the CPU mirrors of the layers' / sprites' memory (bg_bytes / obj_bytes long, HD maps included); `hd' the CPU
 * view of hd_ext (hd_ext.size bytes, NULL when none): the gate refuses an element whose image is packed or outside it. */
/* PICDIRTY, raster2d_keep: what the draw takes to sign its cells (NULL: neither): the caller fills in the memories, the draw the records, the
 * lists, the page and the scale, and `sig'. `keep': the cells whose signature is `was''s (NULL: none known) keep the image's pixels. */
typedef struct KhR2dCells {
    KhR2dCellInput in;
    int keep;
    const uint64_t *was;
    uint32_t refresh; /* the row of cells drawn whatever its signatures */
    uint64_t sig[KHR2D_CELLS];
} KhR2dCells;
int khdays_raster2d_draw_engine(DkDevice device, DkCmdBuf cmdbuf, int engine, const uint32_t *desc, DkBufExtents block,
                                const KhR2dAreas *areas, DkBufExtents hd_ext, const uint8_t *bg, size_t bg_bytes,
                                const uint8_t *obj, size_t obj_bytes, const uint32_t *hd, const DkImage *image, uint32_t scale,
                                KhR2dCells *cells, DkGpuAddr step); /* step: 16 bytes for a report, written when it is done */

/* The window's counters (the 300-frame line): engine frames drawn, and those that fell back, per reason. Reset by reading. */
void khdays_raster2d_counts(uint32_t *drawn, uint32_t fell[KHR2D_FB_KINDS]);
/* The "engine" fall backs by cause (a frame counts once under each cause it has). Reset by reading. */
void khdays_raster2d_engine_causes(uint32_t causes[KHR2D_EC_KINDS]);

/* The "elements" / "effect" / "hd" fall backs by what is wrong with their elements (KhR2dElementCause; a frame counts once under
 * each cause it has). Reset by reading. */
void khdays_raster2d_element_causes(uint32_t causes[KHR2D_XC_KINDS]);
/* since the last call: the frames the gather's shader drew (STEP 9), and the refused frames under EVERY reason they have, not the first */
void khdays_raster2d_gather_counts(uint32_t *gathered, uint32_t blockers[KHR2D_FB_KINDS]);

#endif
