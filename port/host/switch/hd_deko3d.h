/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The replacement graphics on the Switch's GPU (hd_deko3d.c): host/render/gpu_hd.c's buffer for deko3d,
 * which raster3d.comp (a polygon's replacement) and compose2d.comp (an element's image) read. */
#ifndef KHDAYS_HD_DEKO3D_H
#define KHDAYS_HD_DEKO3D_H

#include <deko3d.h>
#include <stdint.h>

#include "../../runtime/display/frame_package.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Puts on the GPU what package `p` draws: the replacements kept there, the 3D's pictures its polygons
 * draw (KHDAYS_REPLACEMENT_ON_DEMAND), its elements' images, and the pictures that changed. Call it
 * while the GPU reads nothing of it (before the frame's passes are handed). 0: no buffer. */
int khdays_hd_nx_sync(const KhdaysFramePackage *p);

/* The buffer for the shaders' hd binding ({0, 0} before a sync made it). */
DkBufExtents khdays_hd_nx_buffer(void);

/* The block holding the table and the texels (NULL: none yet); it changes when khdays_hd_nx_changes() does. */
DkMemBlock khdays_hd_nx_block(void);

/* Counts every change to the buffer's pictures (placed, refilled, moved): equal counts, the same texels. */
uint32_t khdays_hd_nx_changes(void);
/* Counts only pictures placed or moved, not refilled in place: equal counts and equal khdays_hd_nx_fills for
 * the pictures an image reads, the same texels (the refilled ones are the changeable UI pictures). */
uint32_t khdays_hd_nx_layout(void);
/* Bytes of pictures written to the GPU since the last call (the log's upload size). */
uint64_t khdays_hd_nx_filled_bytes(void);

/* How many replacements the buffer's table has entries for (a polygon's replacement past it: drawn
 * without, -1). */
uint32_t khdays_hd_nx_entries(void);

/* Whether replacement `id` is on the GPU with at least `width` x `height` texels (an element's image
 * that is not: drawn transparent, as compose_cpu.c's with no texels, not reading another picture). */
int khdays_hd_nx_holds(uint32_t id, uint32_t width, uint32_t height);

/* Replacement `id`'s first texel's word in the buffer (the table's own entry word, 0: not on the GPU).
 * hd_rgb16: a packed picture's entry holds its first texel's SLOTS (word * 2), the format in bits
 * 28-29; the shaders' nx_texel reads it either way. */
uint32_t khdays_hd_nx_first(uint32_t id);

/* hd_rgb16: one RGBA8 texel packed to RGB565 (Bayer's 4x4 dither by the texel's own (x, y)) -- the
 * packer's own step, the diagnostics compare a packed copy in 565 space with it. */
uint32_t khdays_hd_nx_565(uint32_t rgba, uint32_t x, uint32_t y);

/* How often replacement `id`'s place was filled from its CPU texels: a picture the GPU drew there
 * (sequence_switch.c) is gone when this moves. */
uint32_t khdays_hd_nx_fills(uint32_t id);
/* Replacement `id` as the 2D reads it: its entry (where its texels are, their size and kind) and its fills in one word;
 * equal, its texels read the same. 0: no entry yet. Window's thread. */
uint32_t khdays_hd_nx_sig(uint32_t id);
/* gpu2d_empty: the word of the buffer where the pictures' summaries are named, one a picture (hd_empty.h); 0 when there are none */
uint32_t khdays_hd_nx_empty_sums(void);

/* gpu3d_probe: replacement `id`'s format as placed (1 RGBA8, 2 RGB565, 8 BC1, 9 BC3, 3-7 RGBA8 kept; 0 not on
 * the GPU), its bytes there (every level's) and its largest level's size. */
int khdays_hd_nx_footprint(uint32_t id, uint32_t *bytes, uint32_t *width, uint32_t *height);

/* probe_flat_tex: a table like the buffer's whose every entry reads one white texel (the texel at the same
 * word as the buffer's own white one), made the first call; {0, 0} when it cannot be. */
DkBufExtents khdays_hd_nx_flat(void);

/* hd_hw_tex: the replacements as deko3d images the texture unit reads (hd_image_plan.h has the layout).
 * The 3D's GPU idle (before its frame is recorded), in this order: khdays_hd_nx_images_frame once a frame
 * (0: no images, off), khdays_hd_nx_image for each picture the frame draws, then khdays_hd_nx_images_record
 * into the frame's command buffer before the draws. Usable by the 2D as well (an element's picture). */
int khdays_hd_nx_images_frame(void);
/* Replacement `id`'s image this frame: 1 and its texture handle in the images' descriptor set (0: the WHITE
 * texel, a picture not on the GPU), or 0 when there is none (the software read must draw it). */
int khdays_hd_nx_image(uint32_t id, DkResHandle *handle);
/* A uint per replacement, its handle (the vertex shader's binding); {0, 0} when off. */
DkBufExtents khdays_hd_nx_image_handles(void);
/* Records the frame's copies into the images, then binds the images' descriptor set -- `count` (at most 16)
 * descriptors of the caller's set copied to its first slots, so the caller's handles stay valid -- and a
 * sampler set (sampler 0: dkSamplerDefaults). The caller binds its own sets again after its draws. */
void khdays_hd_nx_images_record(DkCmdBuf cmd, const void *descriptors, uint32_t count);
/* The log: the HD polygons drawn by the texture unit and by the software shader. */
void khdays_hd_nx_images_drawn(uint32_t hw_polys, uint32_t soft_polys);
void khdays_hd_nx_images_log(void); /* once every 300 frames */

#ifdef __cplusplus
}
#endif

/* Replacement `id`'s texel (x, y) as the 2D's shaders read it (nx_texel), from the buffer itself; 0: not on the GPU,
 * outside it, or a kind they do not read (BC blocks) */
int khdays_hd_nx_texel(uint32_t id, uint32_t x, uint32_t y, uint32_t *rgba);

#endif
