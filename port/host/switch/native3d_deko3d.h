/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The 3D list drawn by the Switch GPU's own rasterizer (native3d_deko3d.c, host/render/gpu_native3d.c's
 * port): the polygons up to the first it cannot draw, into raster3d_deko3d.c's two targets, which
 * raster3d.comp then resumes from for the rest. raster3d_deko3d.c's thread only. */
#ifndef KHDAYS_NATIVE3D_DEKO3D_H
#define KHDAYS_NATIVE3D_DEKO3D_H

#include <deko3d.h>
#include <stdint.h>

#include "../../gfx/g3d.h"

/* A 3D list this small is a menu's (the camp's panel grid, the load menu's 1), the field's has hundreds: the
 * experimental speed levers (hd_3d_once/early/slim/slim_ds/ds_decode/cutout/cache) are left out for it and the
 * proven path draws it -- no speed to win there, and the panel grid's icons drew nothing with them on. */
#define KHDAYS_NX_LEVER_POLYS 64

/* What a picture is drawn with (gpu_native3d.h's KhdaysNative3dFrame). */
typedef struct KhdaysNative3dNxFrame {
    int scale;    /* N: each DS pixel N x N of the targets' */
    int width;    /* the targets' pixels drawn, columns x N */
    int height;   /* 192 x N */
    int origin_x; /* the DS column of the targets' first */
    uint32_t disp3dcnt, swap_params, alpha_ref, clear_color, clear_depth, smooth, fine;
    uint32_t toon[16];
    /* hd_texcache: the replacements' buffer texture's descriptor + 1 in the bound set (sampler 0 bound too); 0: the
     * fragment shader reads them as a storage buffer */
    uint32_t hd_texels;
    uint32_t slim;        /* hd_3d_slim: the commonest polygons by native3d_hd.hlsl */
    uint32_t slim_ds;     /* hd_3d_slim_ds: and those without a replacement by native3d_ds_slim.hlsl (with slim) */
    uint32_t cutout;      /* hd_3d_cutout: cut-out replacements' polygons drawn once (with hd_3d_once) */
    uint32_t once_skin;   /* hd_3d_once_skin: GPU-skinned polygons drawn once too (native3d_once.h's gate) */
    uint32_t early;       /* hd_3d_early: the translucent draws' tests before their shading */
    uint32_t split;       /* hd_3d_split: 1 HD plain, 2 DS slim plain, 3 the rest plain, 4 no second draws, 5 all plain */
    uint32_t probe;       /* hd_3d_probe: 1 plain (native3d_floor.hlsl), 2 no textures, 3 the DS's textures */
    /* hd_3d_ds_decode: the decoded DS textures' buffer texture descriptor + 1 (khdays_native3d_nx_ds_texels's
     * words), set before prepare; 0: each pixel decodes its texel */
    uint32_t ds_texels;
    uint32_t ds_probe; /* hd_3d_ds_probe: 0 real, 1 one texel, 2 no texel read, 3 opaque (native3d_hd.hlsl) */
    uint32_t ds_rgba;  /* the same words' RGBA8 buffer texture descriptor + 1 (native3d_ds_lean.hlsl's) */
    uint32_t ds_lean;  /* hd_3d_ds_lean: the DS polygons by native3d_ds_lean.hlsl when all their textures are decoded */
    uint32_t ds_wrap;  /* hd_3d_ds_wrap: those repeating or clamping both ways by its wrap variants (with ds_lean) */
    uint32_t ds_cache; /* hd_3d_ds_cache: decoded textures kept while their VRAM pages are unchanged */
    /* the texture (0-31) then palette (32-37) 16 KB pages' change serials, and the serial now (hd_3d_ds_cache);
     * NULL: no decode */
    const uint32_t *vram_serial;
    uint32_t vram_serial_now;
    uint32_t vram_texels; /* hd_3d_cache: the texture slots' buffer texture descriptor + 1 (native3d_fast.hlsl), 0: none */
    const uint8_t *tex; /* the texture slots (512 KB), for hd_3d_once's look at the DS's texels; NULL: not looked at */
    /* dyn_res (dynres.h): the draws' pixels, fewer than width x height (the pack grows them back, by FSR EASU with
     * dyn_fsr); 0: the whole target, as without dyn_res */
    int dyn_width, dyn_height;
    uint32_t dyn_fsr;
    /* hd_hw_tex: the HD polygons whose picture has an image (hd_deko3d.c's khdays_hd_nx_image) by native3d_hd_hw.frag,
     * set before prepare; the caller records khdays_hd_nx_images_record before the draws and binds its own
     * descriptor sets again after them */
    uint32_t hw_tex;
    /* native3d_lean, set before prepare: solid draws without blending, the stencil wipes as clears, and (`marks_only`:
     * what raster3d.comp draws after is HUD sequences alone, which read the depth and no ID) no ID or depth target */
    uint32_t lean, marks_only;
    uint32_t frag_lean; /* with lean: the lean HD pixel shaders (0: the old ones, the same picture: tt_test's turns) */
} KhdaysNative3dNxFrame;

/* native3d_lean: the depth buffer's own descriptor, this many after the six targets' first */
#define KHDAYS_NATIVE3D_NX_DEPTH_AT 10

/* Loads the shaders and makes the targets (`max_width` x `max_height` pixels) on `device`, and writes the six
 * targets' image descriptors at `descriptors`, one after another. 0: it cannot (raster3d.comp draws everything). */
int khdays_native3d_nx_open(DkDevice device, int max_width, int max_height, DkImageDescriptor *descriptors);

/* How many of `list`'s polygons it draws (gpu_native3d.h's khdays_native3d_count). With `late`, polygons with
 * a `late` flag do not stop it: prepare leaves them out (in `hidden`) and raster3d.comp draws them after. */
int khdays_native3d_nx_count(const KhdaysG3dList *list, int32_t hidden, int32_t late);

/* Gets the first `count` polygons of `list` ready to draw, those with a `hidden` flag left out. `rest`: raster3d.comp
 * draws more after it (it keeps the IDs and depth). 0: it cannot this time (no memory, too many draws for the
 * command memory): raster3d.comp draws the frame. */
int khdays_native3d_nx_prepare(const KhdaysG3dList *list, int count, int32_t hidden, int rest,
                               const KhdaysNative3dNxFrame *frame);

/* Records the prepared draws into `cmd` from `buffers` (the polygons, the vertices in the DS's columns, the
 * texture and palette pages, the HD pictures), then the pack into the images `out_color` and `out_attr`.
 * The handles are the bound descriptor set's; `targets` the first of the six open's descriptors. */
void khdays_native3d_nx_record(DkCmdBuf cmd, const KhdaysNative3dNxFrame *frame, const DkBufExtents buffers[4],
                               uint32_t targets, uint32_t out_color, uint32_t out_attr);

/* dyn_res: whether the recorded picture's draws were shrunk; whether the prepared picture's must cover the whole
 * target (edge marking, a wireframe or the clear image: their shaders read the pixel's place at N) */
int khdays_native3d_nx_dyn_drawn(void);
int khdays_native3d_nx_full_only(void);
/* gpu3d_probe: the recorded picture's group times and counts read back (call once its GPU work is done, with
 * the pass's other spans in ms); every 5 s the log's `gpu3d_probe:` lines. Nothing when the probe is off. */
void khdays_native3d_nx_probe_collect(double skin_ms, double raster_ms, double finish_ms);
/* occl_probe (occl_probe.h): the probe frame's query reports, read once its picture is finished; no-op otherwise */
void khdays_native3d_nx_occl_collect(void);

/* The prepared picture's draws (said in raster3d_deko3d.c's timing line). */
int khdays_native3d_nx_draws(void);

/* The prepared picture's polygons drawn once, their texture all opaque (hd_3d_once; the timing line). */
extern int khdays_native3d_nx_skin_once; /* of the last picture's skinned two-pass polygons (hd_3d_once_skin), the ones drawn once */
extern int khdays_native3d_nx_skin_runs; /* and all of them, once or twice */
extern int khdays_native3d_nx_faint;     /* and those without their opaque draw, no pixel of theirs being whole */
extern int khdays_native3d_nx_whole; /* the last picture's polygons drawn by hd_3d_whole */
extern int khdays_native3d_nx_once;
/* ... and its draws gpu_front_to_back sorted to a nearer place (the timing line: how many the sort moved). */
extern int khdays_native3d_nx_sorted;
/* ... and its polygons drawn in two passes (opaque, then translucent pixels) before hd_3d_once. */
extern int khdays_native3d_nx_runs;
/* hd_layer_bias: the mod blend layers drawn nearer (KEY_LAYER), counted until raster3d_deko3d.c logs and clears them */
extern unsigned khdays_native3d_nx_layers;
extern int khdays_native3d_nx_fail_line; /* the line in native3d_deko3d.c of the last failed prepare */
/* hd_3d_once: why two-pass polygons were drawn twice, counted until raster3d_deko3d.c logs and clears them */
enum { NX_WHY_MOD_ALPHA, NX_WHY_SKIN_TRANSLUCENT, NX_WHY_REPLACEMENT, NX_WHY_DS_ALPHA, NX_WHY_DS_BIG, NX_WHY_DS_FULL, NX_WHY_COUNT };
extern unsigned khdays_native3d_nx_why[NX_WHY_COUNT];
/* hd_3d_slim: the polygons native3d_hd.hlsl draws, and why the others with a replacement are not (raster3d_deko3d.c logs) */
enum { NX_SLIM_HD, NX_SLIM_DS, NX_SLIM_W, NX_SLIM_DECAL, NX_SLIM_TOON, NX_SLIM_SHADOW, NX_SLIM_WIRE,
       NX_SLIM_UNTEXTURED, NX_SLIM_EDGES, NX_SLIM_OTHER, NX_SLIM_COUNT };
extern unsigned khdays_native3d_nx_slim[NX_SLIM_COUNT];
extern uint32_t khdays_native3d_nx_why_tex;

/* hd_3d_ds_decode: the block (NULL: none) and where in it the decoded texels are, for their buffer texture */
/* hd_3d_ds_decode: where to report the GPU's timestamp once the decode is done (0: not) */
extern DkGpuAddr khdays_native3d_nx_decode_stamp;
DkMemBlock khdays_native3d_nx_ds_texels(uint32_t *offset, uint32_t *words);
/* hd_3d_ds_decode's counts (raster3d_deko3d.c logs and clears them): the polygons whose texture was decoded and
 * those each pixel decodes (the block or the table full), the jobs and their texels */
enum { NX_DS_DECODED, NX_DS_PIXELS, NX_DS_FULL, NX_DS_JOBS, NX_DS_TEXELS, NX_DS_COUNT };
extern unsigned khdays_native3d_nx_ds[NX_DS_COUNT];

/* Whether the native 3D runs with Z-cull (hd_zcull with hd_depth24): its queue must allow it. */
int khdays_native3d_nx_zcull(void);

/* Where the GPU reports the time its draws end, before the pack (0: not reported); raster3d_deko3d.c's. */
extern DkGpuAddr khdays_native3d_nx_stamp;

#endif
