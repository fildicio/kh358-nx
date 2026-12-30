/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The 3D on the Switch's GPU (Phase 3, M1): the PC's own compute rasterizer (port/shaders/raster3d.hlsl,
 * made GLSL for uam by scripts/gen-switch-compute.py) draws the list at the DS's resolution, then
 * finish3d.comp.glsl edge-marks and fogs it into the CPU rasterizer's format (gpu/gpu3d.c's), so the
 * one-screen pass (onescreen_switch.c) takes it as it takes the CPU's. The upload follows
 * host/render/gpu_raster3d.c's draw_body: the polygons, the vertices, the 8x8 tiles' index of them,
 * the texture and palette pages that changed.
 *
 * The HD replacements and the mods' models (KHDAYS_G3D_MOD) are drawn as on the PC, their pictures
 * in hd_deko3d.c's buffer, and so are the native 3D sequences (the KH2 HUD's reticles, prizes, reaction
 * mark: the package's sequence3d_images, sampling their atlases there). Left out: the enhanced character
 * shadows (their masks are not made: the DS's own shadows stay, as gpu_raster3d.c does when it cannot
 * make them); the shadow_mask buffer is bound to a few zero words.
 *
 * Synchronous: the frame waits for the GPU (a fence, 100 ms at most; past that the GPU route is
 * given up for the rest of the run and the CPU draws). deko3d's own rules are kept: the fence is
 * signalled with a flush; the CPU writes its data uncached, the GPU writes the result uncached, and
 * the CPU's cache is invalidated before it reads it. */
#include "raster3d_deko3d.h"
#include "wait_watch.h"

#include <deko3d.h>
#include <switch.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../gfx/character_shadow.h"
#include "raster3d_comp_dksh.h"
#include "marks3d_comp_dksh.h"
#include "finish3d_comp_dksh.h"
#include "hd_deko3d.h"
#include "overlap_switch.h"
#include "native3d_deko3d.h"
#include "skin_deko3d.h"
#include "gpu3d_trim.h"
#include "switch_sys.h"
#include "bench_switch.h"
#include "dynres.h"
#include "dksh_check.h"
#include "marks3d.h"
#include "raster3d_work.h"
#include "slow3d.h"
#include "../../runtime/menus/camp.h"
#include "sequence_switch.h"

/* CUT3D (gpu3d_trim): the frame whose 3D inputs are byte for byte the kept one's would draw the same
 * pixels again, so its pass is skipped and its last output handed back. The guard (gpu3d_trim.c)
 * compares every input; this file builds its view of them (the skin batch's bytes included) and
 * owns the kept pixels. */
extern int khdays_switch_gpu3d_trim_on(void); /* compose2d_deko3d.c: the lever's way this frame */
#include "tt_test.h"
#include <time.h>
extern int khdays_switch_ab_turn(void);       /* compose2d_deko3d.c: lever_turn's bit 0 (the flip) */

static int trim_kept;         /* this frame's 3D kept (khdays_raster3d_nx_kept): the pixels handed back */
static uint32_t *trim_pixels; /* the last collected output (columns x H), kept for the frames that skip */
static uint32_t trim_room, trim_columns;
static uint8_t *trim_skin; /* the skin batch's bytes scratch (khdays_skin_nx_batch_bytes) */
static uint32_t trim_skin_room;

static void trim_inputs(KhdaysTrim3dInputs *in, const KhdaysFramePackage *p, const KhdaysG3dList *list,
                        int columns, int origin, int scale)
{
    memset(in, 0, sizeof *in);
    in->p = p;
    in->list = list;
    in->columns = columns;
    in->origin = origin;
    in->scale = scale;
    in->window = khdays_switch_ab_turn();
    in->settings = khdays_switch_settings();
    in->settings_len = (uint32_t)sizeof *khdays_switch_settings();
    if (khdays_switch_settings()->gpu_skinning != 0) {
        const uint32_t need = khdays_skin_nx_batch_bytes(p->list3d_serial, NULL, 0);
        if (need > 0 && need <= 8u * 1024u * 1024u) {
            if (need > trim_skin_room) {
                void *grown = realloc(trim_skin, need);
                if (grown != NULL) {
                    trim_skin = grown;
                    trim_skin_room = need;
                }
            }
            if (trim_skin != NULL && need <= trim_skin_room) {
                khdays_skin_nx_batch_bytes(p->list3d_serial, trim_skin, need);
                in->skin = trim_skin;
                in->skin_len = need;
            }
        }
    }
}

/* the kept pixels handed back (1: the frame is drawn from them), or none kept (0: the caller draws) */
static int trim_kept_pixels(uint32_t *out, int columns)
{
    if (!trim_kept || trim_pixels == NULL || trim_columns != columns) {
        return 0;
    }
    if (out != NULL) {
        memcpy(out, trim_pixels, (size_t)columns * KHDAYS_FRAME_H * 4u);
    }
    khdays_gpu3d_trim_note_3d(1);
    return 1;
}

int khdays_raster3d_nx_kept(void)
{
    return trim_kept;
}

DkDevice khdays_present_device(void); /* present_deko3d.cpp's */
void log_present(const char *format, ...);

#define MAX_COLUMNS 768 /* gpu2d.h KHDAYS_GPU2D_MAX_COLUMNS */
#define H KHDAYS_FRAME_H
#define TILE 8
#define TILES_Y (H / TILE)
#define MAX_TILES ((MAX_COLUMNS / TILE) * TILES_Y)
#define TEX_PAGES (KHDAYS_FRAME_TEX_BYTES / KHDAYS_FRAME_VRAM_PAGE)
#define VRAM_PAGES (TEX_PAGES + KHDAYS_FRAME_TEXPAL_BYTES / KHDAYS_FRAME_VRAM_PAGE)
#define VRAM_BYTES (KHDAYS_FRAME_TEX_BYTES + KHDAYS_FRAME_TEXPAL_BYTES)
#define FINISHED_BYTES (MAX_COLUMNS * H * 4u)
#define STAMPS 8 /* the GPU's timestamps after the finished picture, 16 bytes each (the 5th: native draws done, the 6th:
                  * hd_3d_ds_decode's decode done; the 7th and 8th: the skinning kernel's dispatches, skin_deko3d.c) */
#define STAMPS_AT FINISHED_BYTES
#define GPU_TICKS_PER_MS 614400.0 /* the Switch GPU's timer runs at 614.4 MHz */
#define CMD_BYTES 0x100000u /* the native 3D's draws too (native3d_deko3d.c MAX_DRAWS) */
#define DUMMY_BYTES 0x100u
#define WAIT_NS 100000000ll

#define ALIGN(v, a) (((v) + (a) - 1u) & ~((a) - 1u))

/* raster3d.hlsl's cbuffer, register for register (gpu_raster3d.c's RasterParams) */
typedef struct RasterParams {
    uint32_t scale, width, height, disp3dcnt, swap_params, tiles_x, tiles_y, alpha_ref;
    uint32_t clear_color, clear_depth, smooth;
    int32_t origin_x;
    uint32_t fine, npolys, nverts, entries, resume;
    uint32_t unused0, unused1, unused2;
    uint32_t toon[16];
} RasterParams;

/* finish3d.comp.glsl's */
typedef struct FinishParams {
    uint32_t width, height, disp3dcnt, swap_params, clear_color, clear_depth, fog_color, fog_offset;
    uint32_t edge_colors[4];
    uint32_t fog_table[8];
} FinishParams;

/* The fixed pool's pieces, by offset. */
enum {
    AT_RASTER_PARAMS = 0,
    AT_FINISH_PARAMS = AT_RASTER_PARAMS + 0x100,
    AT_DESCRIPTORS = AT_FINISH_PARAMS + 0x100, /* colour, attributes, the native 3D's six targets, HD_TEXELS,
                                                  VRAM_TEXELS, DS_TEXELS, DS_RGBA, the native 3D's depth (all 13) */
    AT_SAMPLERS = AT_DESCRIPTORS + 0x1c0,      /* one, for HD_TEXELS's handle */
    AT_DUMMY = AT_DESCRIPTORS + 0x200,
    AT_CMD = 0x1000,
    AT_VRAM = AT_CMD + CMD_BYTES,
    FIXED_BYTES = AT_VRAM + VRAM_BYTES,
};

static struct {
    int state; /* 0 not tried, 1 ready, -1 given up */
    DkDevice device;
    DkQueue queue;
    DkCmdBuf cmdbuf;
    DkMemBlock code, fixed, images, finished, lists;
    uint32_t lists_bytes;
    DkShader raster, finish, marks;
    int marks_ok; /* seq_marks: marks3d.comp is loaded */
    DkImage color, attr;
    DkFence fence;
    uint32_t vram_version[VRAM_PAGES];
    int vram_valid;
    /* hd_3d_ds_cache: each page's picture number when it last changed (the frame package's version seen then) */
    uint32_t serial_version[VRAM_PAGES], serial[VRAM_PAGES], serial_now;
    int serial_valid;
    int native; /* native3d_deko3d.c is open: the GPU's own triangles draw what they can */
} nx;

#define DESCRIPTORS 13 /* the last: NATIVE_TARGETS + KHDAYS_NATIVE3D_NX_DEPTH_AT */
#define HD_TEXELS 8   /* hd_texcache: the replacements' block as a buffer texture, a word a texel */
#define VRAM_TEXELS 9 /* hd_3d_cache: the texture and palette slots (AT_VRAM) as a buffer texture */
#define DS_TEXELS 10  /* hd_3d_ds_decode: the picture's DS textures decoded (native3d_ds_decode.hlsl), a word a texel */
#define DS_RGBA 11    /* hd_3d_ds_lean: the same words as RGBA8 (native3d_ds_lean.hlsl) */

/* the targets' pixels: the widest picture at 1, or the HD picture's at the largest N asked before they were made */
static int largest = 1, target_w, target_h;

static DkFence *after; /* khdays_raster3d_nx_after's, for the next submit */

void khdays_raster3d_nx_after(DkFence *fence)
{
    after = fence;
}

void khdays_raster3d_nx_largest(int scale)
{
    if (nx.state == 0 && scale > largest) {
        largest = scale;
    }
}
#define NATIVE_TARGETS 2 /* the native 3D's first target descriptor */

static uint32_t count[MAX_TILES], cursor[MAX_TILES];
static uint8_t (*box)[5]; /* tiles x0, x1, y0, y1; [4]: a sequence polygon kept only where its texels show */
static int box_room;
static uint32_t *tile_list, tile_list_room;

/* shader_harden's code blocks: the ones made by khdays_nx_make_code_block (sized with the unusable tail per
 * shader). The loader reserves the tail only in these (a block sized the old way would run out), and
 * khdays_nx_shader_publish invalidates the shader cache once per block, before its first use. */
#define HARD_BLOCKS 24
static struct {
    DkMemBlock block;
    int pending;
} hard[HARD_BLOCKS];
static int hard_n;
static volatile int hard_pending_any; /* read without the lock: set when a loaded shader awaits its publish */
static Mutex hard_lock;

static int hard_find(DkMemBlock code)
{
    for (int i = 0; i < hard_n; ++i) {
        if (hard[i].block == code) {
            return i;
        }
    }
    return -1;
}

/* A .dksh module into `code` at *code_at (moved past it). Shared with the other deko3d files. With
 * shader_harden: the module's sizes are checked (dksh_check.h), the shader is placed on the alignment with the
 * unusable tail after it (blocks from khdays_nx_make_code_block), the made shader must be valid, and `stage`
 * (a DkStage, or -1 for any) must match; a refusal is logged and returns 0. */
int khdays_nx_load_shader_stage(DkMemBlock code, const unsigned char *dksh, unsigned size, DkShader *shader,
                                uint32_t *code_at, int stage)
{
    const int harden = khdays_switch_settings()->shader_harden;
    DkShaderMaker maker;
    KhDkshLayout layout;
    uint32_t at, next;
    void *control;
    int hi, rc;
    if (!harden) {
        /* a .dksh module's own header (SampleFramework/CShader.cpp's) */
        const uint32_t *header = (const uint32_t *)dksh;
        const uint32_t control_size = header[2], code_size = header[3];
        if (size < 24 || code_size == 0 || control_size + code_size > size ||
            *code_at + code_size > dkMemBlockGetSize(code)) {
            return 0;
        }
        control = malloc(control_size);
        if (control == NULL) {
            return 0;
        }
        memcpy(control, dksh, control_size);
        memcpy((uint8_t *)dkMemBlockGetCpuAddr(code) + *code_at, dksh + control_size, code_size);
        dkShaderMakerDefaults(&maker, code, *code_at);
        maker.control = control;
        dkShaderInitialize(shader, &maker);
        free(control);
        *code_at = ALIGN(*code_at + code_size, DK_SHADER_CODE_ALIGNMENT);
        return 1;
    }
    mutexLock(&hard_lock);
    hi = hard_find(code);
    rc = khdays_dksh_layout(dksh, size, &layout);
    if (rc == KH_DKSH_OK) {
        rc = khdays_dksh_place(*code_at, layout.code_sz, (uint32_t)dkMemBlockGetSize(code), hi >= 0, &at, &next);
    }
    if (rc != KH_DKSH_OK) {
        log_present("shader_harden: refused (%d) module of %u bytes at %u in a %u-byte block", rc, size, *code_at,
                    (unsigned)dkMemBlockGetSize(code));
        mutexUnlock(&hard_lock);
        return 0;
    }
    control = malloc(layout.control_sz);
    if (control == NULL) {
        mutexUnlock(&hard_lock);
        return 0;
    }
    memcpy(control, dksh, layout.control_sz);
    memcpy((uint8_t *)dkMemBlockGetCpuAddr(code) + at, dksh + layout.control_sz, layout.code_sz);
    dkShaderMakerDefaults(&maker, code, at);
    maker.control = control;
    dkShaderInitialize(shader, &maker);
    free(control);
    if (!dkShaderIsValid(shader) || (stage >= 0 && (int)dkShaderGetStage(shader) != stage)) {
        log_present("shader_harden: shader at %u is %s (stage %d, wanted %d)", at,
                    dkShaderIsValid(shader) ? "the wrong stage" : "not valid", (int)dkShaderGetStage(shader), stage);
        mutexUnlock(&hard_lock);
        return 0;
    }
    if (hi >= 0) {
        hard[hi].pending = 1;
        hard_pending_any = 1;
    }
    log_present("shader_harden: shader at 0x%x, %u code bytes, block used 0x%x of 0x%x%s", at, layout.code_sz, next,
                (unsigned)dkMemBlockGetSize(code), hi >= 0 ? "" : " (block without the tail)");
    *code_at = next;
    mutexUnlock(&hard_lock);
    return 1;
}

int khdays_nx_load_shader(DkMemBlock code, const unsigned char *dksh, unsigned size, DkShader *shader,
                          uint32_t *code_at)
{
    return khdays_nx_load_shader_stage(code, dksh, size, shader, code_at, -1);
}

/* Records, once per hardened code block and before the first draw/dispatch that uses it, the invalidation of
 * the shader cache (with the descriptors and images, the same set compose2d's frame opens with). */
void khdays_nx_shader_publish(DkCmdBuf cmd, DkMemBlock code)
{
    int due = 0;
    if (!hard_pending_any) {
        return;
    }
    mutexLock(&hard_lock);
    const int hi = hard_find(code);
    if (hi >= 0 && hard[hi].pending) {
        hard[hi].pending = 0;
        due = 1;
    }
    mutexUnlock(&hard_lock);
    if (due) {
        dkCmdBufBarrier(cmd, DkBarrier_None,
                        DkInvalidateFlags_Shader | DkInvalidateFlags_Descriptors | DkInvalidateFlags_Image);
        log_present("shader_harden: shader cache invalidated before the first use of a code block");
    }
}

/* The GPU fault map (17 Dec, the shop's page fault): every block's GPU range when made and when freed, so the
 * address deko3d prints at a fault names its block (or a freed one). The maker is the caller's offset from this
 * function (addr2line it against the ELF's khdays_nx_make_block). */
static unsigned block_lines;

DkMemBlock khdays_nx_make_block(DkDevice device, uint32_t size, uint32_t flags)
{
    DkMemBlockMaker maker;
    DkMemBlock block;
    dkMemBlockMakerDefaults(&maker, device, ALIGN(size, DK_MEMBLOCK_ALIGNMENT));
    maker.flags = flags;
    block = dkMemBlockCreate(&maker);
    if (block != NULL && block_lines < 400u) {
        const unsigned long long at = (unsigned long long)dkMemBlockGetGpuAddr(block);
        ++block_lines;
        log_present("gpu block: made 0x%010llx..0x%010llx (%u KB, flags 0x%x) by make_block%+lld", at,
                    at + dkMemBlockGetSize(block), (unsigned)(dkMemBlockGetSize(block) >> 10), (unsigned)flags,
                    (long long)((intptr_t)__builtin_return_address(0) - (intptr_t)&khdays_nx_make_block));
        if ((flags & DkMemBlockFlags_Image) != 0u) {
            /* an image block's tiled images live at a second GPU mapping (deko3d's m_gpuAddrGeneric), not at
             * the address above: a probe image at offset 0 reads its start (nothing is drawn with it) */
            DkImageLayoutMaker lm;
            DkImageLayout layout;
            DkImage probe;
            dkImageLayoutMakerDefaults(&lm, device);
            lm.format = DkImageFormat_RGBA8_Unorm;
            lm.dimensions[0] = 8;
            lm.dimensions[1] = 8;
            dkImageLayoutInitialize(&layout, &lm);
            dkImageInitialize(&probe, &layout, block, 0);
            {
                const unsigned long long img = (unsigned long long)dkImageGetGpuAddr(&probe);
                log_present("gpu block: image map 0x%010llx..0x%010llx (the tiled images of 0x%010llx)", img,
                            img + dkMemBlockGetSize(block), at);
            }
        }
    }
    return block;
}

void khdays_nx_free_block(DkMemBlock block)
{
    if (block_lines < 400u) {
        const unsigned long long at = (unsigned long long)dkMemBlockGetGpuAddr(block);
        ++block_lines;
        log_present("gpu block: freed 0x%010llx..0x%010llx by make_block%+lld", at, at + dkMemBlockGetSize(block),
                    (long long)((intptr_t)__builtin_return_address(0) - (intptr_t)&khdays_nx_make_block));
    }
    dkMemBlockDestroy(block);
}

/* A code block for up to `shaders` shaders whose modules sum to `bytes` (alignment slack included, as the
 * callers always sized it). With shader_harden it also holds the unusable tail after each, and the loader
 * then places shaders in it with the tail reserved. */
DkMemBlock khdays_nx_make_code_block(DkDevice device, uint32_t bytes, uint32_t shaders, uint32_t flags)
{
    const int harden = khdays_switch_settings()->shader_harden;
    DkMemBlock block = khdays_nx_make_block(
        device, bytes + (harden ? (shaders + 1u) * (uint32_t)(DK_SHADER_CODE_UNUSABLE_SIZE) : 0u), flags);
    if (harden && block != NULL) {
        mutexLock(&hard_lock);
        if (hard_n < HARD_BLOCKS) {
            hard[hard_n].block = block;
            hard[hard_n++].pending = 0;
        } else {
            log_present("shader_harden: more code blocks than the table holds; this one is not hardened");
        }
        mutexUnlock(&hard_lock);
    }
    return block;
}

static int open_nx(void)
{
    DkQueueMaker queue;
    DkCmdBufMaker cmdbuf;
    DkImageLayoutMaker maker;
    DkImageLayout layout;
    uint32_t code_at = 0, image_bytes, align;
    nx.device = khdays_present_device();
    if (nx.device == NULL) {
        return 0;
    }
    dkQueueMakerDefaults(&queue, nx.device);
    /* graphics too: the native 3D's triangles; no zcull while its fragment shaders write the depth (hd_zcull: they
     * do not, the "equal" test by a depth bias instead) */
    queue.flags = DkQueueFlags_Graphics | DkQueueFlags_Compute | DkQueueFlags_MediumPrio |
                  (khdays_native3d_nx_zcull() ? DkQueueFlags_EnableZcull : DkQueueFlags_DisableZcull);
    queue.perWarpScratchMemorySize = 16 * DK_PER_WARP_SCRATCH_MEM_ALIGNMENT; /* raster3d's 5 KB, with room */
    if (khdays_skin_nx_scratch() > queue.perWarpScratchMemorySize) { /* gpu_skinning's kernel runs here too */
        queue.perWarpScratchMemorySize = (khdays_skin_nx_scratch() + DK_PER_WARP_SCRATCH_MEM_ALIGNMENT - 1) &
                                         ~(uint32_t)(DK_PER_WARP_SCRATCH_MEM_ALIGNMENT - 1);
    }
    nx.queue = dkQueueCreate(&queue);
    dkCmdBufMakerDefaults(&cmdbuf, nx.device);
    nx.cmdbuf = dkCmdBufCreate(&cmdbuf);
    nx.code = khdays_nx_make_code_block(nx.device,
                                   raster3d_comp_dksh_size + finish3d_comp_dksh_size + marks3d_comp_dksh_size +
                                       3 * DK_SHADER_CODE_ALIGNMENT, 3,
                                   DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code);
    nx.fixed = khdays_nx_make_block(nx.device, FIXED_BYTES, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    nx.finished = khdays_nx_make_block(nx.device, FINISHED_BYTES + STAMPS * 16u,
                                       DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuUncached);
    if (nx.queue == NULL || nx.cmdbuf == NULL || nx.code == NULL || nx.fixed == NULL || nx.finished == NULL) {
        return 0;
    }
    if (!khdays_nx_load_shader(nx.code, raster3d_comp_dksh, raster3d_comp_dksh_size, &nx.raster, &code_at) ||
        !khdays_nx_load_shader(nx.code, finish3d_comp_dksh, finish3d_comp_dksh_size, &nx.finish, &code_at)) {
        return 0;
    }
    nx.marks_ok = khdays_nx_load_shader(nx.code, marks3d_comp_dksh, marks3d_comp_dksh_size, &nx.marks, &code_at);
    /* the two targets, at the widest picture or the HD one (342 columns, with room): colour and attributes, a
     * word a pixel */
    target_w = MAX_COLUMNS > 344 * largest ? MAX_COLUMNS : 344 * largest;
    target_h = H * largest;
    dkImageLayoutMakerDefaults(&maker, nx.device);
    maker.flags = DkImageFlags_UsageLoadStore;
    maker.format = DkImageFormat_R32_Uint;
    maker.dimensions[0] = (uint32_t)target_w;
    maker.dimensions[1] = (uint32_t)target_h;
    dkImageLayoutInitialize(&layout, &maker);
    align = dkImageLayoutGetAlignment(&layout);
    image_bytes = ALIGN((uint32_t)dkImageLayoutGetSize(&layout), align);
    nx.images = khdays_nx_make_block(nx.device, 2 * image_bytes, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
    if (nx.images == NULL) {
        return 0;
    }
    dkImageInitialize(&nx.color, &layout, nx.images, 0);
    dkImageInitialize(&nx.attr, &layout, nx.images, image_bytes);
    {
        uint8_t *fixed = (uint8_t *)dkMemBlockGetCpuAddr(nx.fixed);
        DkImageView view;
        memset(fixed, 0, AT_CMD);
        dkImageViewDefaults(&view, &nx.color);
        dkImageDescriptorInitialize((DkImageDescriptor *)(fixed + AT_DESCRIPTORS), &view, true, false);
        dkImageViewDefaults(&view, &nx.attr);
        dkImageDescriptorInitialize((DkImageDescriptor *)(fixed + AT_DESCRIPTORS + DK_IMAGE_DESCRIPTOR_ALIGNMENT),
                                    &view, true, false);
        if (khdays_switch_settings()->native3d) {
            nx.native = khdays_native3d_nx_open(
                nx.device, target_w, target_h,
                (DkImageDescriptor *)(fixed + AT_DESCRIPTORS + NATIVE_TARGETS * DK_IMAGE_DESCRIPTOR_ALIGNMENT));
            log_present("gpu3d: native 3D %s", nx.native ? "on (the GPU's own triangles)" : "would not set up");
        }
    }
    return 1;
}

/* The polygons, vertices and tiles' block, grown to hold the list (made again, larger, when not). */
static int lists_room(uint32_t bytes)
{
    if (bytes <= nx.lists_bytes) {
        return 1;
    }
    if (nx.lists != NULL) {
        khdays_nx_free_block(nx.lists);
    }
    nx.lists_bytes = ALIGN(bytes + bytes / 2, DK_MEMBLOCK_ALIGNMENT);
    nx.lists =
        khdays_nx_make_block(nx.device, nx.lists_bytes, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    if (nx.lists == NULL) {
        nx.lists_bytes = 0;
        return 0;
    }
    return 1;
}

/* What raster3d.hlsl must not draw: the shadow masks' sources and the enhanced shadows' receivers (the
 * masks are not made: gpu_raster3d.c's hidden_flags when they are not ready), broken polygons, and the
 * GPU-skinned ones (KHDAYS_G3D_SKINNED: their rows are the skin output's, the native 3D's draws read
 * them there). */
static int left_out(const KhdaysG3dList *list, const KhdaysG3dPolygon *p)
{
    return (p->flags & (KHDAYS_G3D_SHADOW_SOURCE | KHDAYS_G3D_SHADOW_RECEIVER | KHDAYS_G3D_SKINNED)) != 0 ||
           p->count < 1 || p->first < 0 || p->first > list->nverts - p->count;
}

/* seq_3d (seq_tiles): the uv box (0..1, the program's WIDTH x HEIGHT) of each program's picture's visible
 * texels. A sequence polygon (the examine mark's: nearly the whole screen, the mark a small part) is kept only
 * on the tiles whose texels can reach it, so raster3d.comp's per-pixel work is the mark's, not the screen's. */
static float seq_uv[KSI_3D_PROGRAMS][4];
static int seq_uv_on[KSI_3D_PROGRAMS];

/* A flat polygon's s/w, t/w and 1/w are linear in the screen's x and y (a projective map): m[k] = a, b, c of
 * value k = a x + b y + c. 0 when no three vertices make a triangle or a w is not positive. */
static int seq_map(const KhdaysG3dList *list, const KhdaysG3dPolygon *p, double m[3][3])
{
    const KhdaysG3dVertex *v = &list->verts[p->first];
    for (int k = 0; k < p->count; ++k) {
        if (!(v[k].w > 0.0f)) {
            return 0;
        }
    }
    for (int j = 1; j + 1 < p->count; ++j) {
        const double dx1 = v[j].x - v[0].x, dy1 = v[j].y - v[0].y;
        const double dx2 = v[j + 1].x - v[0].x, dy2 = v[j + 1].y - v[0].y;
        const double det = dx1 * dy2 - dx2 * dy1;
        if (fabs(det) < 1e-3) {
            continue;
        }
        const KhdaysG3dVertex *c[3] = {&v[0], &v[j], &v[j + 1]};
        for (int k = 0; k < 3; ++k) {
            double f[3];
            for (int n = 0; n < 3; ++n) {
                const double iw = 1.0 / c[n]->w;
                f[n] = k == 0 ? c[n]->s * iw : k == 1 ? c[n]->t * iw : iw;
            }
            m[k][0] = ((f[1] - f[0]) * dy2 - (f[2] - f[0]) * dy1) / det;
            m[k][1] = ((f[2] - f[0]) * dx1 - (f[1] - f[0]) * dx2) / det;
            m[k][2] = f[0] - m[k][0] * v[0].x - m[k][1] * v[0].y;
        }
        return 1;
    }
    return 0;
}

/* whether tile (tx, ty) can show program `program`'s visible texels: its corners' uv box (a projective map
 * takes the tile's square to the quad of its corners' images) meets the visible box */
static int seq_tile(double m[3][3], uint32_t program, int tx, int ty)
{
    float lo_u = 1e9f, hi_u = -1e9f, lo_v = 1e9f, hi_v = -1e9f;
    for (int c = 0; c < 4; ++c) {
        const double x = (double)(tx + (c & 1)) * TILE + ((c & 1) ? 1.0 : -1.0);
        const double y = (double)(ty + (c >> 1)) * TILE + ((c >> 1) ? 1.0 : -1.0);
        const double iw = m[2][0] * x + m[2][1] * y + m[2][2];
        if (!(iw > 0.0)) {
            return 1; /* the plane's horizon crosses the tile: kept */
        }
        const float u = (float)((m[0][0] * x + m[0][1] * y + m[0][2]) / iw / 128.0);
        const float v = (float)((m[1][0] * x + m[1][1] * y + m[1][2]) / iw / 128.0);
        lo_u = u < lo_u ? u : lo_u;
        hi_u = u > hi_u ? u : hi_u;
        lo_v = v < lo_v ? v : lo_v;
        hi_v = v > hi_v ? v : hi_v;
    }
    const float *b = seq_uv[program];
    return hi_u >= b[0] && lo_u <= b[2] && hi_v >= b[1] && lo_v <= b[3];
}

/* hd_3d_clip_tiles: the tiles a clip volume touches, redrawn whole by raster3d.hlsl (resume 2) */
static uint8_t fresh[MAX_TILES];

/* gpu_raster3d.c's build_tiles, the vertices already in the target's columns: for each 8x8 tile the
 * polygons over it from `first` on (those before it the native 3D's), in order, into tile_list; with
 * `clipped`, every polygon also over the tiles a clip volume touches (fresh). Returns its words (the starts,
 * the end, then the indices); 0: no memory. */
static uint32_t build_tiles(const KhdaysG3dList *list, int tiles_x, int first, int32_t late, int clipped)
{
    const int tile_count = tiles_x * TILES_Y;
    uint32_t total = 0, need, at;
    memset(count, 0, sizeof(count));
    if (clipped) {
        memset(fresh, 0, sizeof(fresh));
    }
    for (int i = 0; i < list->npolys; ++i) {
        const KhdaysG3dPolygon *p = &list->polys[i];
        float xmin = 1e9f, xmax = -1e9f;
        int tx0, tx1, ty0, ty1;
        box[i][0] = 1;
        box[i][1] = 0; /* empty */
        if ((i < first && !(p->flags & late) && !clipped) || left_out(list, p)) {
            continue;
        }
        for (int k = 0; k < p->count; ++k) {
            const float x = list->verts[p->first + k].x;
            xmin = x < xmin ? x : xmin;
            xmax = x > xmax ? x : xmax;
        }
        tx0 = (int)floorf((xmin - 1.0f) / TILE);
        tx1 = (int)floorf((xmax + 1.0f) / TILE);
        ty0 = (int)floorf((p->ymin - 1.0f) / TILE);
        ty1 = (int)floorf((p->ymax + 1.0f) / TILE);
        tx0 = tx0 < 0 ? 0 : tx0;
        ty0 = ty0 < 0 ? 0 : ty0;
        tx1 = tx1 > tiles_x - 1 ? tiles_x - 1 : tx1;
        ty1 = ty1 > TILES_Y - 1 ? TILES_Y - 1 : ty1;
        if (tx1 < tx0 || ty1 < ty0) {
            continue;
        }
        box[i][0] = (uint8_t)tx0;
        box[i][1] = (uint8_t)tx1;
        box[i][2] = (uint8_t)ty0;
        box[i][3] = (uint8_t)ty1;
        /* the clip volumes come first (clip_tiles_fit): their tiles are known before any other polygon's */
        if (clipped && (p->flags & KHDAYS_G3D_CLIP)) {
            for (int ty = ty0; ty <= ty1; ++ty) {
                memset(&fresh[ty * tiles_x + tx0], 1, (size_t)(tx1 - tx0 + 1));
            }
        }
        const int everywhere = i >= first || (p->flags & late);
        const uint32_t program = p->pltt / 4u;
        double m[3][3];
        const int seq = (p->flags & KHDAYS_G3D_SEQUENCE) && program < KSI_3D_PROGRAMS && seq_uv_on[program] &&
                        seq_map(list, p, m);
        box[i][4] = (uint8_t)seq;
        for (int ty = ty0; ty <= ty1; ++ty) {
            for (int tx = tx0; tx <= tx1; ++tx) {
                count[ty * tiles_x + tx] += (everywhere || fresh[ty * tiles_x + tx]) && (!seq || seq_tile(m, program, tx, ty));
            }
        }
    }
    for (int t = 0; t < tile_count; ++t) {
        total += count[t];
    }
    need = (uint32_t)tile_count + 1u + total;
    if (need > tile_list_room) {
        uint32_t *grown = (uint32_t *)realloc(tile_list, (size_t)need * 2u * sizeof(uint32_t));
        if (grown == NULL) {
            return 0;
        }
        tile_list = grown;
        tile_list_room = need * 2u;
    }
    at = (uint32_t)tile_count + 1u;
    for (int t = 0; t < tile_count; ++t) {
        tile_list[t] = at;
        cursor[t] = at;
        at += count[t];
    }
    tile_list[tile_count] = at;
    for (int i = 0; i < list->npolys; ++i) {
        if (box[i][0] > box[i][1]) {
            continue;
        }
        const int everywhere = i >= first || (list->polys[i].flags & late);
        const uint32_t program = list->polys[i].pltt / 4u;
        double m[3][3];
        if (box[i][4]) {
            seq_map(list, &list->polys[i], m);
        }
        for (int ty = box[i][2]; ty <= box[i][3]; ++ty) {
            for (int tx = box[i][0]; tx <= box[i][1]; ++tx) {
                if ((everywhere || (clipped && fresh[ty * tiles_x + tx])) &&
                    (!box[i][4] || seq_tile(m, program, tx, ty))) {
                    tile_list[cursor[ty * tiles_x + tx]++] = (uint32_t)i;
                }
            }
        }
    }
    return need;
}

/* hd_3d_clip_tiles can take this list: it has clip volumes, all before any other polygon (raster3d.hlsl knows a
 * fresh tile by its first polygon), and nothing else only raster3d.hlsl draws (sequences not late, shadow
 * receivers) */
static int clip_tiles_fit(const KhdaysG3dList *list, int32_t hidden, int32_t late)
{
    const int32_t others = (KHDAYS_G3D_SEQUENCE | (KHDAYS_G3D_SHADOW_RECEIVER & ~hidden)) & ~late;
    int clips = 0, past = 0;
    for (int i = 0; i < list->npolys; ++i) {
        const int32_t flags = list->polys[i].flags;
        if (flags & others) {
            return 0;
        }
        if (flags & KHDAYS_G3D_CLIP) {
            if (past) {
                return 0;
            }
            ++clips;
        } else {
            past = 1;
        }
    }
    return clips > 0;
}

static uint32_t io32(const uint8_t *io3d, unsigned offset)
{
    return (uint32_t)io3d[offset] | (uint32_t)io3d[offset + 1] << 8 | (uint32_t)io3d[offset + 2] << 16 |
           (uint32_t)io3d[offset + 3] << 24;
}

static void give_up(const char *why)
{
    nx.state = -1;
    log_present("gpu3d: %s; the CPU draws the 3D from now on", why);
}

/* Where a draw's time goes, said every 300 draws: the CPU's tile binning, the rest of the upload, the
 * CPU's other work between the submit and the collect, the fence wait left after it, and the read back. */
static struct {
    uint64_t tiles, upload, overlap, gpu, back, entries, native_polys, native_draws, late_polys, once_polys, run_polys, whole_polys;
    uint64_t skin_once, skin_runs; /* hd_3d_once_skin: this window's skinned two-pass polygons drawn once, and all */
    uint64_t sorted_draws; /* gpu_front_to_back: the draws the sort moved to a nearer place */
    uint64_t native_ticks, draw_ticks, raster_ticks, finish_ticks, decode_ticks;
    uint64_t skip_frames; /* hd_3d_clip_tiles = skip: frames whose clip volumes were left out */
    uint64_t clip_frames, fresh_tiles, clip_all_tiles; /* hd_3d_clip_tiles' frames, their fresh and all tiles */
    uint64_t clip_timed, clip_ticks;                   /* those collected, their raster3d.comp ticks */
    uint64_t boxes, one_box_groups, faint_polys; /* raster3d.comp's dispatches, their groups were they one; faint_skin's */
    uint64_t marks_frames, marks; /* seq_marks: the frames marks3d.comp drew the sequences of, and how many */
    uint64_t work_groups, all_groups; /* raster3d.comp's groups dispatched, of the whole target's */
    uint64_t seq_frames, seq_ticks, seq_worst, plain_worst; /* raster3d.comp in frames with HUD sequences / not */
    uint32_t draws;
    int polys;
} timing;

static uint64_t ticks_since(uint64_t *at)
{
    const uint64_t now = armGetSystemTick(), d = now - *at;
    *at = now;
    return d;
}

static double ms_each(uint64_t ticks)
{
    return (double)armTicksToNs(ticks) / 1e6 / 300.0;
}

static int unfinished; /* khdays_raster3d_nx_unfinished's */

void khdays_raster3d_nx_unfinished(int on)
{
    unfinished = on;
}

const DkImage *khdays_raster3d_nx_image(int attr)
{
    return nx.state > 0 ? (attr ? &nx.attr : &nx.color) : NULL;
}

/* The submitted list's columns (0: none in flight), and when its submit ended. */
static int inflight_columns, inflight_scale, inflight_native, inflight_rest, inflight_clipped, inflight_sequences;
static struct { /* hd_bench's scene markers: the frame in flight's own counts (submit's, told once collected) */
    int polys, native, late;
    uint32_t entries;
} inflight_scene;
static uint64_t inflight_at;

/* dyn_res (dynres.h): the controller, the level the frame in flight drew at (-1: no shrinkable native draws), the
 * last collected frame's (-2: told to the controller already), its draws' and pack's GPU ms, and the 5 s log's tally */
static KhdaysDynRes dyn;
static int dyn_ready, dyn_scale = 1, inflight_dyn = -1, collected_dyn = -2, inflight_dyn_shrunk;
static double collected_draws_ms, collected_pack_ms;
/* fsr3d (FSR3D): the 3D drawn at fsr_draw (0: off) in targets of the picture's N and grown by the pack (EASU, or
 * bilinear on a light frame); the window's tally: frames, grown ones, the pack's GPU ms, and why a frame was not */
static int fsr_draw, fsr_light, inflight_fsr;
static struct {
    unsigned frames, grown, bilinear, full_only, not_native, pack_n;
    double pack_sum;
} fsr_tally;
#define DYN_SAMPLES 512
static struct {
    uint64_t at;
    unsigned frames, applied, full_only, shrunk, pack_n, changes_at;
    unsigned at_level[KHDAYS_DYNRES_LEVELS]; /* frames at each scale step (the log's) */
    double scale_sum, draws_sum, pack_sum, total_sum, span_sum;
    int scale_min, scale_max;
    unsigned total_n, span_n;
    float total[DYN_SAMPLES], span[DYN_SAMPLES];
} dyn_tally;
/* the 3D at N too slow for the GPU: at 1x until the scene is light again (slow3d.h) */
static KhdaysSlow3d slow3d;
static int inflight_menu;          /* the frame in flight's 3D is a menu's */
static uint64_t inflight_began_ms; /* and when its submit began (load_boost's clock) */
#define GRACE_NS 2000000000ll

/* descriptor `slot`: `words` 32-bit words of `block` from `offset` as a buffer texture of `format` (R32_Uint, or
 * RGBA8_Unorm: a word's bytes as four channels) */
static void describe_format(int slot, DkMemBlock block, uint32_t offset, uint32_t words, DkImageFormat format)
{
    uint8_t *fixed = (uint8_t *)dkMemBlockGetCpuAddr(nx.fixed);
    DkImageLayoutMaker maker;
    DkImageLayout layout;
    DkImage image;
    DkImageView view;
    DkSampler sampler;
    dkImageLayoutMakerDefaults(&maker, nx.device);
    maker.type = DkImageType_Buffer;
    maker.format = format;
    maker.dimensions[0] = words;
    dkImageLayoutInitialize(&layout, &maker);
    dkImageInitialize(&image, &layout, block, offset);
    dkImageViewDefaults(&view, &image);
    dkImageDescriptorInitialize((DkImageDescriptor *)(fixed + AT_DESCRIPTORS + slot * DK_IMAGE_DESCRIPTOR_ALIGNMENT),
                                &view, false, false);
    dkSamplerDefaults(&sampler);
    dkSamplerDescriptorInitialize((DkSamplerDescriptor *)(fixed + AT_SAMPLERS), &sampler);
}

static void describe_words(int slot, DkMemBlock block, uint32_t offset, uint32_t words)
{
    describe_format(slot, block, offset, words, DkImageFormat_R32_Uint);
}

/* hd_texcache: descriptor HD_TEXELS made the replacements' block, again whenever it changes. 0: off, or it cannot (a
 * buffer texture holds at most 2^27 texels): the native 3D reads them as a storage buffer. */
static uint32_t hd_made_for = 0xffffffffu;

static int hd_texels(int wanted)
{
    static int ok, said = -1;
    const DkMemBlock block = khdays_hd_nx_block();
    if (!wanted || block == NULL) {
        return 0;
    }
    if (khdays_hd_nx_changes() != hd_made_for) {
        const uint32_t words = dkMemBlockGetSize(block) / 4u;
        hd_made_for = khdays_hd_nx_changes();
        ok = words > 0u && words <= (1u << 27);
        if (ok) {
            describe_words(HD_TEXELS, block, 0, words);
        }
        if (said != ok) { /* once a change, not every new picture */
            said = ok;
            log_present("gpu3d: hd_texcache: the replacements through the texture cache %s (%u words)",
                        ok ? "on" : "off, too many for a buffer texture", words);
        }
    }
    return ok;
}

/* hd_3d_cache: descriptors VRAM_TEXELS (the texture and palette slots, made once) and HD_TEXELS (the replacements,
 * or the dummy when there are none) for native3d_fast.hlsl. 0: off, or the replacements cannot be one. */
static unsigned cache_turn; /* hd_3d_cache = ab: odd 300-frame turns with it */
static int small_list;      /* this frame's list is a menu's (KHDAYS_NX_LEVER_POLYS): the levers off for it */

static int cache_on(void)
{
    if (small_list) {
        return 0;
    }
    const int setting = khdays_switch_settings()->hd_3d_cache;
    return setting == 2 ? (cache_turn & 1u) != 0u : setting != 0;
}

/* hd_serial this frame (ab: the odd 300-frame turns wait, cache_turn's) */
static int serial_on(void)
{
    const int setting = khdays_switch_settings()->hd_serial;
    if (khdays_switch_settings()->gpu3d_probe) {
        return 1; /* gpu3d_probe: the 3D's timestamps its own time, not the 2D's turns on the GPU too */
    }
    return setting == 2 ? (cache_turn & 1u) != 0u : setting != 0;
}

static int native_failed; /* this 300-frame turn's pictures the native 3D could not prepare */

/* hd_3d_cutout this frame (ab: odd turns, cache_turn's) */
static int cutout_on(void)
{
    if (small_list) {
        return 0;
    }
    const int setting = khdays_switch_settings()->hd_3d_cutout;
    if (khdays_bench_step() != NULL && khdays_bench_step()->cutout >= 0) {
        return khdays_bench_step()->cutout;
    }
    return setting == 2 ? (cache_turn & 1u) != 0u : setting != 0;
}

static int tt_side = 1, inflight_tt_side = 1; /* tt_test: this picture's pixel shaders, and the one the GPU has */
static double tt_seconds(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)now.tv_sec + (double)now.tv_nsec / 1.0e9;
}

/* native3d_lean this frame (ab: lever_turn's bit 0, the shared flip); never with a lever that grows the draws in the pack */
static int native3d_lean_on(void)
{
    const KhdaysSwitchSettings *s = khdays_switch_settings();
    if (small_list || s->dyn_res != 0 || s->fsr3d != 0) {
        return 0;
    }
    return s->native3d_lean == 2 ? khdays_switch_ab_turn() != 0 : s->native3d_lean != 0;
}

/* Whether what is left to raster3d.comp after the native 3D's polygons is HUD sequences alone (plot_sequence reads the
 * depth and no ID): the polygons from `first` on, but those the native 3D draws wherever they are or nothing draws. */
static int marks_only(const KhdaysG3dList *list, int first, int32_t hidden)
{
    for (int i = first; i < list->npolys; ++i) {
        const int32_t flags = list->polys[i].flags;
        if ((flags & (hidden | KHDAYS_G3D_SKINNED)) == 0 &&
            (flags & (KHDAYS_G3D_SEQUENCE | KHDAYS_G3D_EFFECT)) != KHDAYS_G3D_SEQUENCE) {
            return 0;
        }
    }
    return 1;
}

/* seq_marks (marks3d.h): the frame's HUD sequence polygons, each its parameters and its boxes of tiles in one block of
 * bytes (copied into the lists' block), and its dispatches */
#define MARKS_BOXES 256 /* a frame's; past them a polygon's boxes are the one round them all */
static uint8_t *marks_data;
static uint32_t marks_room, marks_bytes;
static struct {
    uint32_t mark_at, mark_bytes, boxes_at;
    int first, boxes, barrier; /* its first in marks_work; barrier: over tiles an earlier one drew on */
} marks[KHDAYS_MARKS_MAX];
static KhdaysRaster3dWork marks_work[MARKS_BOXES + KHDAYS_MARKS_MAX];

/* Whether all that is left to raster3d.comp (the late polygons, and those from `first` on) is marks3d.comp's to draw */
static int marks_fit(const KhdaysG3dList *list, int first, int32_t late, const KhdaysSequenceImage *programs)
{
    int n = 0;
    for (int i = 0; i < list->npolys; ++i) {
        const KhdaysG3dPolygon *p = &list->polys[i];
        if ((i < first && !(p->flags & late)) || left_out(list, p)) {
            continue;
        }
        if ((p->flags & (KHDAYS_G3D_SEQUENCE | KHDAYS_G3D_EFFECT | KHDAYS_G3D_CLIP)) != KHDAYS_G3D_SEQUENCE ||
            !khdays_mark_can(p, programs) || ++n > KHDAYS_MARKS_MAX) {
            return 0;
        }
    }
    return 1;
}

/* Those polygons into marks_data, in the list's order: how many (-1: no memory, raster3d.comp draws them) */
static int marks_pack(const KhdaysG3dList *list, int first, int32_t late, const KhdaysSequenceImage *programs,
                      int origin, int scale, int columns, int tiles_x)
{
    static KhdaysMark m;
    static uint8_t drawn[MAX_TILES]; /* the tiles drawn on since the last barrier */
    const uint32_t groups_x = ((uint32_t)(columns * scale) + 7u) / 8u, groups_y = (H * (uint32_t)scale + 7u) / 8u;
    const uint32_t atlases = khdays_hd_nx_entries();
    const int tiles = tiles_x * TILES_Y;
    int n = 0, boxes = 0;
    marks_bytes = 0;
    memset(drawn, 0, sizeof(drawn));
    for (int i = 0; i < list->npolys; ++i) {
        const KhdaysG3dPolygon *p = &list->polys[i];
        KhdaysRaster3dWork work[KHDAYS_WORK_BOXES];
        if ((i < first && !(p->flags & late)) || left_out(list, p) ||
            !khdays_mark_pack(&m, count, list, p, programs, origin, scale, columns * scale, H * scale, 0, TILE, tiles_x,
                              TILES_Y) ||
            m.atlas >= atlases) { /* its atlas not on the GPU yet: nothing to draw it from */
            continue;
        }
        int k = khdays_raster3d_boxes(count, tiles_x, TILES_Y, TILE, scale, groups_x, groups_y, work);
        if (boxes + k > MARKS_BOXES) {
            work[0] = khdays_raster3d_work(count, tiles_x, TILES_Y, TILE, scale, groups_x, groups_y);
            k = 1;
        }
        const uint32_t bytes = ALIGN(khdays_mark_bytes(&m), 0x100u), need = marks_bytes + bytes + (uint32_t)k * 0x100u;
        if (need > marks_room) {
            uint8_t *grown = (uint8_t *)realloc(marks_data, (size_t)need * 2u);
            if (grown == NULL) {
                return -1;
            }
            marks_data = grown;
            marks_room = need * 2u;
        }
        marks[n].mark_at = marks_bytes;
        marks[n].mark_bytes = bytes;
        marks[n].boxes_at = marks_bytes + bytes;
        marks[n].first = boxes;
        marks[n].boxes = k;
        memset(marks_data + marks_bytes, 0, need - marks_bytes);
        memcpy(marks_data + marks_bytes, &m, khdays_mark_bytes(&m));
        for (int b = 0; b < k; ++b) {
            const uint32_t at[4] = {work[b].gx0 * 8u, work[b].gy0 * 8u, 0u, 0u}; /* the box's first pixel */
            memcpy(marks_data + marks[n].boxes_at + (uint32_t)b * 0x100u, at, sizeof(at));
            marks_work[boxes++] = work[b];
        }
        marks[n].barrier = 0;
        for (int t = 0; t < tiles; ++t) {
            marks[n].barrier |= count[t] != 0u && drawn[t];
        }
        if (marks[n].barrier) {
            memset(drawn, 0, sizeof(drawn));
        }
        for (int t = 0; t < tiles; ++t) {
            drawn[t] |= count[t] != 0u;
        }
        marks_bytes = need;
        ++n;
    }
    return n;
}

/* hd_3d_once_skin this frame (ab: lever_turn's bit 0, the shared flip): skinned polygons' second draws skipped too */
static int once_skin_on(void)
{
    if (small_list) {
        return 0;
    }
    const int setting = khdays_switch_settings()->hd_3d_once_skin;
    return setting == 2 ? khdays_switch_ab_turn() != 0 : setting != 0;
}

/* hd_3d_slim this frame (ab: odd turns, cache_turn's) */
static int slim_on(void)
{
    if (small_list) {
        return 0;
    }
    const int setting = khdays_switch_settings()->hd_3d_slim;
    return setting == 2 ? (cache_turn & 1u) != 0u : setting != 0;
}

/* hd_hw_tex this frame (ab: odd turns, cache_turn's); never with gpu3d_probe (probe_flat_tex swaps the table) */
static int hw_tex_on(void)
{
    /* probe_cycle: the probe times the textures as played (hd_hw_tex on); only flat_tex swaps the table */
    if (small_list || (khdays_switch_settings()->gpu3d_probe && khdays_switch_settings()->probe_flat_tex)) {
        return 0;
    }
    const int setting = khdays_switch_settings()->hd_hw_tex;
    return setting == 2 ? (cache_turn & 1u) != 0u : setting != 0;
}

/* hd_3d_slim_ds this frame (ab: odd turns, cache_turn's) */
static int slim_ds_on(void)
{
    if (small_list) {
        return 0;
    }
    const int setting = khdays_switch_settings()->hd_3d_slim_ds;
    return setting == 2 ? (cache_turn & 1u) != 0u : setting != 0;
}

/* hd_3d_early this frame (ab: odd turns, cache_turn's) */
static int early_on(void)
{
    if (small_list) {
        return 0;
    }
    const int setting = khdays_switch_settings()->hd_3d_early;
    return setting == 2 ? (cache_turn & 1u) != 0u : setting != 0;
}

/* hd_3d_probe: the shaders this frame, 0 the real ones (ab: each in turn, cache_turn's) */
static unsigned probe_kind(void)
{
    const int setting = khdays_switch_settings()->hd_3d_probe;
    return setting == 2 ? cache_turn & 3u : setting != 0 ? 1u : 0u;
}

/* hd_3d_split: this frame's kind, 0 real (ab: real, HD plain, DS slim plain, the rest plain, no second draws,
 * all plain in turn) */
static unsigned split_kind(void)
{
    const int setting = khdays_switch_settings()->hd_3d_split;
    if (khdays_bench_step() != NULL) {
        return (unsigned)khdays_bench_step()->split;
    }
    return setting == 2 ? cache_turn % 6u : setting != 0 ? 5u : 0u;
}

/* hd_3d_ds_decode this frame (ab: odd turns, cache_turn's) */
static int ds_decode_on(void)
{
    if (small_list) {
        return 0;
    }
    const int setting = khdays_switch_settings()->hd_3d_ds_decode;
    if (khdays_bench_step() != NULL) {
        return khdays_bench_step()->ds_decode;
    }
    return setting == 2 ? (cache_turn & 1u) != 0u : setting != 0;
}

/* hd_3d_ds_probe: this frame's kind, 0 real (ab or on: real, one texel, no texel read, opaque in turn) */
static unsigned ds_probe_kind(void)
{
    if (khdays_bench_step() != NULL) {
        return (unsigned)khdays_bench_step()->ds_probe;
    }
    return khdays_switch_settings()->hd_3d_ds_probe != 0 ? cache_turn % 4u : 0u;
}

/* hd_3d_ds_lean this frame */
static int ds_lean_on(void)
{
    if (khdays_bench_step() != NULL && khdays_bench_step()->lean >= 0) {
        return khdays_bench_step()->lean;
    }
    return khdays_switch_settings()->hd_3d_ds_lean != 0;
}

/* hd_3d_clip_tiles this frame (ab: odd turns, cache_turn's) */
static int clip_tiles_on(void)
{
    const int setting = khdays_switch_settings()->hd_3d_clip_tiles;
    return setting == 2 ? (cache_turn & 1u) != 0u : setting == 1;
}

/* hd_3d_clip_tiles = skip: the clip volumes left out, the whole list native (no raster3d.comp redraw: 10-20 ms
 * of GPU a frame with a KH2 coat on screen); the world may then show through the coat's hem */
static int clip_skip(void)
{
    return khdays_switch_settings()->hd_3d_clip_tiles == 3;
}

/* hd_3d_ds_wrap this frame (ab: odd turns, cache_turn's) */
static int ds_wrap_on(void)
{
    const int setting = khdays_switch_settings()->hd_3d_ds_wrap;
    return setting == 2 ? (cache_turn & 1u) != 0u : setting != 0;
}

/* hd_3d_ds_cache this frame */
static int ds_cache_on(void)
{
    if (khdays_bench_step() != NULL && khdays_bench_step()->cache >= 0) {
        return khdays_bench_step()->cache;
    }
    return khdays_switch_settings()->hd_3d_ds_cache != 0;
}

/* hd_3d_ds_decode: descriptor DS_TEXELS + 1 (made once, with DS_RGBA), 0 off or without the native 3D's block */
static uint32_t ds_texels(void)
{
    static int made;
    uint32_t offset, words;
    DkMemBlock block;
    if (!ds_decode_on() || (block = khdays_native3d_nx_ds_texels(&offset, &words)) == NULL) {
        return 0u;
    }
    if (!made) {
        made = 1;
        describe_words(DS_TEXELS, block, offset, words);
        describe_format(DS_RGBA, block, offset, words, DkImageFormat_RGBA8_Unorm);
        log_present("gpu3d: hd_3d_ds_decode: the slim DS polygons' textures decoded on the GPU (%u words)", words);
    }
    return DS_TEXELS + 1u;
}

static int cache_texels(void)
{
    static int vram_made, said;
    if (!cache_on()) {
        return 0;
    }
    if (!vram_made) {
        vram_made = 1;
        describe_words(VRAM_TEXELS, nx.fixed, AT_VRAM, VRAM_BYTES / 4u);
    }
    if (!said) {
        said = 1;
        log_present("gpu3d: hd_3d_cache: the DS's textures through the texture cache (%u words)", VRAM_BYTES / 4u);
    }
    if (khdays_hd_nx_block() == NULL) {
        if (hd_made_for != 0xfffffffeu) {
            hd_made_for = 0xfffffffeu; /* the dummy's: made again when the replacements come */
            describe_words(HD_TEXELS, nx.fixed, AT_DUMMY, DUMMY_BYTES / 4u);
        }
        return 1;
    }
    return hd_texels(1);
}

/* A menu's 3D (slow3d.h): the camp's, whichever page, or a list as small. */
static int menus_3d(const KhdaysG3dList *list)
{
    int story;
    return khdays_slow3d_menu(khdays_camp_screen(&story) != KHDAYS_CAMP_NONE, list->npolys);
}

int khdays_raster3d_nx_submit(const KhdaysFramePackage *p, const KhdaysG3dList *list, int columns, int origin,
                              int scale)
{
    const int tiles_x = (columns + TILE - 1) / TILE;    const uint32_t poly_bytes = (uint32_t)list->npolys * (uint32_t)sizeof(KhdaysG3dPolygon);
    const uint32_t vert_bytes = (uint32_t)list->nverts * (uint32_t)sizeof(KhdaysG3dVertex);
    const uint32_t sequence_bytes = (uint32_t)sizeof(p->sequence3d_images);
    /* what raster3d.hlsl leaves out (left_out): the native 3D leaves it out too */
    const int32_t hidden = KHDAYS_G3D_SHADOW_SOURCE | KHDAYS_G3D_SHADOW_RECEIVER;
    uint32_t entries = 0, verts_at, tiles_at, sequences_at = 0, lists_bytes;
    int sequences = 0, native = 0, drawn_natively = 0, rest, late_polys = 0, clipped = 0, skipped = 0;
    /* seq_late: the native 3D draws past the sequences (the HUD's), raster3d.hlsl only those after it */
    const int32_t late = khdays_switch_settings()->seq_late ? KHDAYS_G3D_SEQUENCE : 0;

    small_list = list->npolys <= KHDAYS_NX_LEVER_POLYS;
    {
        static int said;
        if (small_list && list->npolys > 1 && !said) {
            said = 1;
            log_present("gpu3d: a menu's 3D (%d polys, %d or fewer): the hd_3d speed levers off for it (said once)",
                        list->npolys, KHDAYS_NX_LEVER_POLYS);
        }
    }
    const uint64_t began_ms = armTicksToNs(armGetSystemTick()) / 1000000u;
    KhdaysNative3dNxFrame frame;
    uint8_t *fixed, *lists;
    DkGpuAddr fixed_gpu, lists_gpu, stamps_gpu;
    trim_kept = 0;
    if (nx.state < 0 || inflight_columns != 0 || columns < 1 || columns > MAX_COLUMNS || list->npolys < 0 ||
        list->nverts < 0 || scale < 1 || (scale > 1 && !unfinished)) {
        return 0;
    }
    if (khdays_switch_gpu3d_trim_on()) { /* CUT3D: the same 3D again: skip the pass, keep its pixels */
        KhdaysTrim3dInputs in;
        trim_inputs(&in, p, list, columns, origin, scale);
        if (khdays_gpu3d_trim_3d_same(&in)) {
            trim_kept = 1;
            trim_columns = columns;
            return 0; /* nothing in flight: the caller takes the kept pixels */
        }
        khdays_gpu3d_trim_3d_keep(&in);
    }
    khdays_gpu3d_trim_3d_drew(); /* a 3D draws now: the picture's kept image cannot survive it */
    if (nx.state == 0) {
        if (!open_nx()) {
            give_up("the GPU's 3D would not set up");
            return 0;
        }
        nx.state = 1;
        log_present("gpu3d: the GPU draws the 3D (raster3d.comp, %u + %u bytes of code), targets %dx%d",
                    raster3d_comp_dksh_size, finish3d_comp_dksh_size, target_w, target_h);
    }
    if (dkQueueIsInErrorState(nx.queue)) {
        /* a fault's queue (deko3d's error state): the submit at the end of this function is what aborts
         * the game, as the 2D's did (compose2d_deko3d.c's queue_died); the CPU draws from now on */
        give_up("the GPU's queue is in deko3d's error state (a fault; nothing more is handed to it)");
        return 0;
    }
    if (columns * scale > target_w || H * scale > target_h) {
        return 0; /* larger than the targets made */
    }
    if (list->npolys > box_room) {
        uint8_t(*grown)[5] = (uint8_t(*)[5])realloc(box, (size_t)list->npolys * 2u * sizeof(*box));
        if (grown == NULL) {
            return 0;
        }
        box = grown;
        box_room = list->npolys * 2;
    }

    /* the GPU's own triangles draw the polygons before the first they cannot (native3d_deko3d.h),
     * raster3d.hlsl the rest from what they drew (all of them without the native 3D) */
    memset(&frame, 0, sizeof(frame));
    frame.scale = scale;
    frame.width = columns * scale;
    frame.height = H * scale;
    frame.origin_x = -origin;
    frame.disp3dcnt = p->disp3dcnt;
    frame.swap_params = list->swap_params;
    frame.alpha_ref = p->io3d[0x40];
    frame.clear_color = io32(p->io3d, 0x50);
    frame.clear_depth = io32(p->io3d, 0x54);
    frame.tex = p->tex;
    frame.cutout = cutout_on() ? 1u : 0u;
    frame.once_skin = once_skin_on() ? 1u : 0u;
    frame.split = split_kind();
    frame.ds_texels = nx.native ? ds_texels() : 0u;
    frame.ds_probe = ds_probe_kind();
    if (frame.ds_texels != 0u) {
        frame.ds_rgba = DS_RGBA + 1u;
        frame.ds_lean = ds_lean_on() ? 1u : 0u;
        frame.ds_wrap = frame.ds_lean && ds_wrap_on() ? 1u : 0u;
        frame.ds_cache = ds_cache_on() ? 1u : 0u;
        /* the pages' change serials, before the copy below (hd_3d_ds_cache's decoded textures go stale by them) */
        ++nx.serial_now;
        for (int n = 0; n < VRAM_PAGES; ++n) {
            const uint32_t version = n < TEX_PAGES ? p->tex_version[n] : p->texpal_version[n - TEX_PAGES];
            if (!nx.serial_valid || nx.serial_version[n] != version) {
                nx.serial_version[n] = version;
                nx.serial[n] = nx.serial_now;
            }
        }
        nx.serial_valid = 1;
        frame.vram_serial = nx.serial;
        frame.vram_serial_now = nx.serial_now;
    }
    for (int i = 0; i < 16; ++i) {
        frame.toon[i] = io32(p->io3d, 0x80 + 4u * (unsigned)i);
    }
    uint64_t at = armGetSystemTick();
    if (nx.native) {
        drawn_natively = khdays_native3d_nx_count(list, hidden, late);
        if (drawn_natively < list->npolys && (clip_tiles_on() || clip_skip()) && clip_tiles_fit(list, hidden, late)) {
            /* all drawn natively but the volumes, raster3d.hlsl redrawing the tiles they touch (or, skip, none) */
            clipped = clip_skip() ? 0 : 1;
            skipped = !clipped;
            drawn_natively = list->npolys;
        }
        for (int i = 0; late && i < drawn_natively; ++i) {
            late_polys += (list->polys[i].flags & late) != 0;
        }
        frame.hw_tex = hw_tex_on() ? 1u : 0u;
        /* the late polygons (`late`: sequences by their flag) are drawn after too, and always marks */
        frame.lean = native3d_lean_on() ? 1u : 0u;
        /* tt_test: the lean pixel shaders' side alone turns (the targets and blending as they are) */
        tt_side = khdays_switch_settings()->tt_test ? khdays_tt_lean(tt_seconds(), frame.lean != 0u) : frame.lean != 0u;
        frame.frag_lean = (uint32_t)tt_side;
        frame.marks_only = !clipped && marks_only(list, drawn_natively, hidden) ? 1u : 0u;
        native = khdays_native3d_nx_prepare(list, drawn_natively,
                                            hidden | (late_polys ? late : 0) | (clipped || skipped ? KHDAYS_G3D_CLIP : 0),
                                            drawn_natively < list->npolys || late_polys > 0 || clipped, &frame);
        if (!native) {
            ++native_failed;
            drawn_natively = 0;
            late_polys = 0;
            clipped = 0;
            skipped = 0;
        }
    }
    rest = !native || drawn_natively < list->npolys || late_polys > 0 || clipped;
    khdays_ww_step("3D prepared");

    /* the lists' block: the polygons, the vertices (back in the DS's columns, as raster3d.hlsl takes
     * them with origin_x), the tiles, and the package's native 3D sequences when a polygon draws one */
    for (int i = 0; i < list->npolys && !sequences; ++i) {
        sequences = (list->polys[i].flags & KHDAYS_G3D_SEQUENCE) != 0;
    }
    /* seq_marks: the HUD's sequences by marks3d.comp, all that is left once the native 3D drew the rest */
    int marked = -1;
    if (rest && native && !clipped && sequences && nx.marks_ok &&
        (khdays_switch_settings()->seq_marks == 2 ? (cache_turn & 1u) != 0u : khdays_switch_settings()->seq_marks != 0) &&
        marks_fit(list, drawn_natively, late_polys > 0 ? late : 0, p->sequence3d_images)) {
        marked = marks_pack(list, drawn_natively, late_polys > 0 ? late : 0, p->sequence3d_images, origin, scale, columns,
                            tiles_x);
    }
    const int has_sequences = sequences;
    sequences = sequences && marked < 0; /* raster3d.comp's to read */
    /* seq_3d: each program's picture drawn on the CPU (sequence_switch.c), after the programs; build_tiles
     * keeps a sequence polygon only on the tiles its visible texels reach */
    const uint32_t *seq_pixels[KSI_3D_PROGRAMS] = {0};
    int seq_w[KSI_3D_PROGRAMS] = {0}, seq_h[KSI_3D_PROGRAMS] = {0};
    uint32_t seq_bytes = sequence_bytes;
    memset(seq_uv_on, 0, sizeof(seq_uv_on));
    if (sequences) {
        for (uint32_t i = 0; i < KSI_3D_PROGRAMS; ++i) {
            const KhdaysSequenceImage *image = &p->sequence3d_images[i];
            int box_px[4];
            if (image->words[KSI_OUTPUT] / 4u == i &&
                (seq_pixels[i] = khdays_sequence_nx_3d(image, i, &seq_w[i], &seq_h[i], box_px)) != NULL) {
                seq_bytes += (uint32_t)(seq_w[i] * seq_h[i]) * 4u;
                /* a texel's margin each side: the shader filters between neighbours */
                seq_uv[i][0] = (float)(box_px[0] - 1) / (float)seq_w[i];
                seq_uv[i][1] = (float)(box_px[1] - 1) / (float)seq_h[i];
                seq_uv[i][2] = (float)(box_px[2] + 1) / (float)seq_w[i];
                seq_uv[i][3] = (float)(box_px[3] + 1) / (float)seq_h[i];
                seq_uv_on[i] = khdays_switch_settings()->seq_tiles ? 1 : 0;
            }
        }
    }
    /* resumed (the native 3D drew the rest), raster3d.comp's empty tiles return at once, yet each of their
     * upscaled pixels is a thread (~2 ms at 3x): only the boxes of tiles with work are dispatched, each with its first
     * pixel in its own copy of the parameters (raster3d_work.h) */
    const uint32_t groups_x = ((uint32_t)(columns * scale) + 7u) / 8u;
    const uint32_t groups_y = (H * (uint32_t)scale + 7u) / 8u;
    KhdaysRaster3dWork work[KHDAYS_WORK_BOXES] = {{0u, 0u, groups_x, groups_y}};
    int boxes = 1;
    uint32_t boxes_at, marks_at = 0;
    if (marked >= 0) {
        boxes = 0;
    } else if (rest) {
        entries = build_tiles(list, tiles_x, drawn_natively, late_polys > 0 ? late : 0, clipped);
        if (entries == 0) {
            return 0;
        }
        if (native && khdays_switch_settings()->seq_tiles) {
            boxes = khdays_raster3d_boxes(count, tiles_x, TILES_Y, TILE, scale, groups_x, groups_y, work);
        }
    }
    timing.tiles += ticks_since(&at);
    timing.entries += entries;
    timing.skip_frames += (uint64_t)skipped;
    if (clipped) {
        ++timing.clip_frames;
        for (int t = 0; t < tiles_x * TILES_Y; ++t) {
            timing.fresh_tiles += fresh[t];
        }
        timing.clip_all_tiles += (uint64_t)(tiles_x * TILES_Y);
    }
    timing.native_polys += (uint64_t)(drawn_natively - late_polys);
    timing.late_polys += (uint64_t)late_polys;
    timing.native_draws += native ? (uint64_t)khdays_native3d_nx_draws() : 0u;
    timing.sorted_draws += native ? (uint64_t)khdays_native3d_nx_sorted : 0u;
    timing.once_polys += native ? (uint64_t)khdays_native3d_nx_once : 0u;
    timing.whole_polys += native ? (uint64_t)khdays_native3d_nx_whole : 0u;
    timing.run_polys += native ? (uint64_t)khdays_native3d_nx_runs : 0u;
    timing.skin_once += native ? (uint64_t)khdays_native3d_nx_skin_once : 0u;
    timing.skin_runs += native ? (uint64_t)khdays_native3d_nx_skin_runs : 0u;
    timing.faint_polys += native ? (uint64_t)khdays_native3d_nx_faint : 0u;
    verts_at = ALIGN(poly_bytes, 0x100u);
    tiles_at = ALIGN(verts_at + vert_bytes, 0x100u);
    lists_bytes = tiles_at + (entries > 0 ? entries * 4u : 4u);
    if (sequences) {
        sequences_at = ALIGN(lists_bytes, 0x100u);
        lists_bytes = sequences_at + seq_bytes;
    }
    boxes_at = ALIGN(lists_bytes, 0x100u); /* raster3d.comp's parameters, a copy a box */
    lists_bytes = boxes_at + (uint32_t)(boxes > 0 ? boxes : 1) * 0x100u;
    if (marked > 0) {
        marks_at = lists_bytes;
        lists_bytes = marks_at + marks_bytes;
    }
    if (!lists_room(lists_bytes)) {
        return 0;
    }
    lists = (uint8_t *)dkMemBlockGetCpuAddr(nx.lists);
    lists_gpu = dkMemBlockGetGpuAddr(nx.lists);
    {
        KhdaysG3dPolygon *polys = (KhdaysG3dPolygon *)lists;
        KhdaysG3dVertex *verts = (KhdaysG3dVertex *)(lists + verts_at);
        memcpy(polys, list->polys, poly_bytes);
        const uint32_t entries = khdays_hd_nx_entries();
        for (int i = 0; i < list->npolys; ++i) {
            /* a replacement the GPU's table has no entry for drawn without */
            if (polys[i].replacement >= 0 && (uint32_t)polys[i].replacement >= entries) {
                polys[i].replacement = -1;
            }
        }
        memcpy(verts, list->verts, vert_bytes);
        for (int v = 0; v < list->nverts; ++v) {
            verts[v].x -= (float)origin;
        }
    }
    memcpy(lists + tiles_at, tile_list, entries * 4u);
    if (marked > 0) {
        memcpy(lists + marks_at, marks_data, marks_bytes);
    }
    if (sequences) {
        memcpy(lists + sequences_at, p->sequence3d_images, sequence_bytes);
        uint32_t *words = (uint32_t *)(lists + sequences_at), at = sequence_bytes / 4u;
        for (uint32_t i = 0; i < KSI_3D_PROGRAMS; ++i) {
            uint32_t *header = words + i * KSI_WORDS;
            header[37] = header[38] = header[39] = 0; /* raster3d.comp's seq_3d words: 0 = the quads */
            if (seq_pixels[i] != NULL) {
                memcpy(words + at, seq_pixels[i], (size_t)(seq_w[i] * seq_h[i]) * 4u);
                header[37] = at;
                header[38] = (uint32_t)seq_w[i];
                header[39] = (uint32_t)seq_h[i];
                at += (uint32_t)(seq_w[i] * seq_h[i]);
            }
        }
    }

    /* the texture and palette pages that changed */
    fixed = (uint8_t *)dkMemBlockGetCpuAddr(nx.fixed);
    fixed_gpu = dkMemBlockGetGpuAddr(nx.fixed);
    stamps_gpu = dkMemBlockGetGpuAddr(nx.finished) + STAMPS_AT;
    for (int n = 0; n < VRAM_PAGES; ++n) {
        const uint32_t version = n < TEX_PAGES ? p->tex_version[n] : p->texpal_version[n - TEX_PAGES];
        if (!nx.vram_valid || nx.vram_version[n] != version) {
            const uint8_t *page = n < TEX_PAGES ? p->tex + (size_t)n * KHDAYS_FRAME_VRAM_PAGE
                                                : p->texpal + (size_t)(n - TEX_PAGES) * KHDAYS_FRAME_VRAM_PAGE;
            memcpy(fixed + AT_VRAM + (size_t)n * KHDAYS_FRAME_VRAM_PAGE, page, KHDAYS_FRAME_VRAM_PAGE);
            nx.vram_version[n] = version;
        }
    }
    nx.vram_valid = 1;

    /* the two passes' parameters */
    {
        RasterParams *rp = (RasterParams *)(fixed + AT_RASTER_PARAMS);
        FinishParams *fp = (FinishParams *)(fixed + AT_FINISH_PARAMS);
        RasterParams r;
        FinishParams f;
        memset(&r, 0, sizeof(r));
        r.scale = (uint32_t)scale;
        r.width = (uint32_t)(columns * scale);
        r.height = H * (uint32_t)scale;
        r.disp3dcnt = p->disp3dcnt;
        r.swap_params = list->swap_params;
        r.tiles_x = (uint32_t)tiles_x;
        r.tiles_y = TILES_Y;
        r.alpha_ref = p->io3d[0x40];
        r.clear_color = io32(p->io3d, 0x50);
        r.clear_depth = io32(p->io3d, 0x54);
        r.origin_x = -origin;
        r.npolys = (uint32_t)list->npolys;
        r.nverts = (uint32_t)list->nverts;
        r.entries = entries;
        r.resume = clipped ? 2u : (uint32_t)native;
        for (int i = 0; i < 16; ++i) {
            r.toon[i] = io32(p->io3d, 0x80 + 4u * (unsigned)i);
        }
        memset(&f, 0, sizeof(f));
        f.width = (uint32_t)columns;
        f.height = H;
        f.disp3dcnt = p->disp3dcnt;
        f.swap_params = list->swap_params;
        f.clear_color = r.clear_color;
        f.clear_depth = r.clear_depth;
        f.fog_color = io32(p->io3d, 0x58);
        f.fog_offset = io32(p->io3d, 0x5c);
        for (int i = 0; i < 4; ++i) {
            f.edge_colors[i] = io32(p->io3d, 0x30 + 4u * (unsigned)i);
        }
        for (int i = 0; i < 8; ++i) {
            f.fog_table[i] = io32(p->io3d, 0x60 + 4u * (unsigned)i);
        }
        for (int k = 0; k < boxes; ++k) {
            r.unused0 = work[k].gx0 * 8u; /* the box's first pixel (gen-switch-compute.py's first_pixel_patch) */
            r.unused1 = work[k].gy0 * 8u;
            memcpy(lists + boxes_at + (uint32_t)k * 0x100u, &r, sizeof(r));
        }
        memcpy(rp, &r, sizeof(r));
        memcpy(fp, &f, sizeof(f));
    }

    /* the list: raster3d into the targets, then the finish into the result */
    dkCmdBufClear(nx.cmdbuf);
    dkCmdBufAddMemory(nx.cmdbuf, nx.fixed, AT_CMD, CMD_BYTES);
    {
        const DkShader *raster[] = {&nx.raster}, *finish[] = {&nx.finish};
        const DkResHandle images[2] = {dkMakeImageHandle(0), dkMakeImageHandle(1)};
        const DkBufExtents dummy = {fixed_gpu + AT_DUMMY, DUMMY_BYTES};
        const DkBufExtents hd = khdays_hd_nx_buffer();
        const DkBufExtents inputs[7] = {
            {lists_gpu, poly_bytes > 0 ? poly_bytes : 4u},
            {lists_gpu + verts_at, vert_bytes > 0 ? vert_bytes : 4u},
            {lists_gpu + tiles_at, entries > 0 ? entries * 4u : 4u},
            {fixed_gpu + AT_VRAM, VRAM_BYTES},
            hd.size != 0 ? hd : dummy, /* the replacements (hd_deko3d.c) */
            sequences ? (DkBufExtents){lists_gpu + sequences_at, seq_bytes} : dummy,
            dummy, /* shadow_mask */
        };
        const DkBufExtents finish_params = {fixed_gpu + AT_FINISH_PARAMS, 0x100};
        const DkBufExtents result = {dkMemBlockGetGpuAddr(nx.finished), (uint32_t)columns * H * 4u};
        dkCmdBufBarrier(nx.cmdbuf, DkBarrier_None,
                        DkInvalidateFlags_Shader | DkInvalidateFlags_Descriptors | DkInvalidateFlags_Image |
                            DkInvalidateFlags_L2Cache);
        dkCmdBufBindImageDescriptorSet(nx.cmdbuf, fixed_gpu + AT_DESCRIPTORS, DESCRIPTORS);
        dkCmdBufBindSamplerDescriptorSet(nx.cmdbuf, fixed_gpu + AT_SAMPLERS, 1);
        dkCmdBufReportCounter(nx.cmdbuf, DkCounter_Timestamp, stamps_gpu);
        khdays_native3d_nx_stamp = stamps_gpu + 64u;
        khdays_native3d_nx_decode_stamp = stamps_gpu + 80u;
        /* the mod models' skinning kernel (skin_deko3d.c), before the native 3D's draws read its output */
        khdays_ww_step("3D lists copied");
        if (khdays_switch_settings()->gpu_skinning != 0) {
            khdays_skin_nx_record(nx.cmdbuf, p->list3d_serial, stamps_gpu + 96u);
        }
        khdays_ww_step("3D skinning recorded");
        inflight_dyn = -1;
        inflight_dyn_shrunk = 0;
        inflight_fsr = 0;
        if (!native && fsr_draw > 0 && fsr_draw < scale) {
            ++fsr_tally.frames; /* counted: drawn by raster3d's own pass, no grow */
        }
        if (native) {
            frame.vram_texels = cache_texels() ? VRAM_TEXELS + 1u : 0u;
            frame.probe = probe_kind();
            frame.early = early_on() ? 1u : 0u;
            frame.slim = slim_on() ? 1u : 0u;
            frame.slim_ds = slim_ds_on() ? 1u : 0u;
            frame.hd_texels = frame.vram_texels != 0u                          ? HD_TEXELS + 1u
                              : hd_texels(khdays_switch_settings()->hd_texcache) ? HD_TEXELS + 1u
                                                                               : 0u;
            {
                /* the levers that silently do nothing without their texture reads: said once, so an ab window
                 * is not read as a measurement of a difference that was never drawn */
                static int said_early, said_slim;
                if (frame.early && !frame.vram_texels && !said_early) {
                    said_early = 1;
                    log_present("gpu3d: hd_3d_early does nothing without hd_3d_cache (its shaders read the DS's textures through the texture cache)");
                }
                if (frame.slim && !frame.hd_texels && !said_slim) {
                    said_slim = 1;
                    log_present("gpu3d: hd_3d_slim does nothing without hd_texcache or hd_3d_cache (its shader reads the replacements through the texture cache)");
                }
            }
            /* the polygons, the vertices, the texture and palette pages, the replacements */
            DkBufExtents drawn_from[4] = {inputs[0], inputs[1], inputs[3], inputs[4]};
            if (khdays_switch_settings()->gpu3d_probe && khdays_switch_settings()->probe_flat_tex &&
                hd.size != 0) {
                const DkBufExtents flat = khdays_hd_nx_flat(); /* each replacement one white texel */
                if (flat.size != 0) {
                    drawn_from[3] = flat;
                }
            }
            const int fsr_on = fsr_draw > 0 && fsr_draw < scale && khdays_switch_settings()->hd_3d;
            const int dyn_on = !fsr_on && khdays_switch_settings()->dyn_res != 0 && scale > 1;
            if (dyn_on && !dyn_ready) {
                khdays_dynres_init(&dyn, (double)khdays_switch_settings()->dyn_res_target, scale,
                                   khdays_switch_settings()->dyn_res_min);
                dyn_ready = 1;
            }
            if (dyn_on) {
                dyn_scale = scale;
                frame.dyn_width = khdays_dynres_size(frame.width, columns, scale, dyn.level,
                                                     khdays_switch_settings()->dyn_res_min);
                frame.dyn_height =
                    khdays_dynres_size(frame.height, H, scale, dyn.level, khdays_switch_settings()->dyn_res_min);
                frame.dyn_fsr = (unsigned)khdays_switch_settings()->dyn_res_fsr; /* 0 bilinear, 1 EASU, 2 sharp */
            }
            if (fsr_on) {
                /* fsr3d: a fixed ratio, the draws at fsr_draw's N over the target's corner, grown by EASU (a light
                 * frame: bilinear, counted) -- the dyn pack's own path */
                frame.dyn_width = fsr_draw * columns;
                frame.dyn_height = fsr_draw * H;
                frame.dyn_fsr = fsr_light ? 0u : 1u;
            }
            if (frame.hw_tex) {
                /* hd_hw_tex: the pictures' copies into their images, and their set (ours copied first) bound */
                khdays_hd_nx_images_record(nx.cmdbuf, fixed + AT_DESCRIPTORS, DESCRIPTORS);
            }
            khdays_native3d_nx_record(nx.cmdbuf, &frame, drawn_from, NATIVE_TARGETS, 0, 1);
            if (frame.hw_tex) {
                dkCmdBufBarrier(nx.cmdbuf, DkBarrier_None, DkInvalidateFlags_Descriptors);
                dkCmdBufBindImageDescriptorSet(nx.cmdbuf, fixed_gpu + AT_DESCRIPTORS, DESCRIPTORS);
                dkCmdBufBindSamplerDescriptorSet(nx.cmdbuf, fixed_gpu + AT_SAMPLERS, 1);
            }
            inflight_dyn_shrunk = khdays_native3d_nx_dyn_drawn();
            if (fsr_on) {
                ++fsr_tally.frames;
                if (!inflight_dyn_shrunk) {
                    ++fsr_tally.full_only; /* native3d drew it whole (full_only, or no pack): no grow */
                } else if (fsr_light) {
                    ++fsr_tally.bilinear;
                } else {
                    ++fsr_tally.grown;
                }
                inflight_fsr = inflight_dyn_shrunk != 0;
            }
            if (dyn_on) {
                ++dyn_tally.frames;
                ++dyn_tally.at_level[inflight_dyn_shrunk ? dyn.level : 0];
                dyn_tally.full_only += khdays_native3d_nx_full_only() != 0;
                /* a frame the controller can judge: its draws at the level asked, and a level 1 that shrinks them */
                inflight_dyn = !khdays_native3d_nx_full_only() &&
                                       khdays_dynres_size(frame.width, columns, scale, 1,
                                                          khdays_switch_settings()->dyn_res_min) < frame.width &&
                                       (dyn.level == 0 || inflight_dyn_shrunk)
                                   ? dyn.level
                                   : -1;
                {
                    const int x100 =
                        inflight_dyn_shrunk
                            ? khdays_dynres_scale_x100(scale, dyn.level, khdays_switch_settings()->dyn_res_min)
                            : scale * 100;
                    dyn_tally.scale_sum += x100;
                    dyn_tally.scale_min = dyn_tally.scale_min == 0 || x100 < dyn_tally.scale_min ? x100
                                                                                                  : dyn_tally.scale_min;
                    dyn_tally.scale_max = x100 > dyn_tally.scale_max ? x100 : dyn_tally.scale_max;
                    dyn_tally.applied += inflight_dyn_shrunk != 0;
                }
            }
        }
        dkCmdBufReportCounter(nx.cmdbuf, DkCounter_Timestamp, stamps_gpu + 16u);
        if (marked >= 0) {
            const DkShader *mark[] = {&nx.marks};
            if (marked > 0) {
                dkCmdBufBindShaders(nx.cmdbuf, DkStageFlag_Compute, mark, 1);
                dkCmdBufBindStorageBuffers(nx.cmdbuf, DkStage_Compute, 0, &inputs[4], 1);
                dkCmdBufBindImages(nx.cmdbuf, DkStage_Compute, 0, images, 2);
            }
            for (int i = 0; i < marked; ++i) {
                if (marks[i].barrier) { /* it blends over an earlier one's pixels */
                    dkCmdBufBarrier(nx.cmdbuf, DkBarrier_Full, DkInvalidateFlags_Image);
                }
                for (int k = 0; k < marks[i].boxes; ++k) {
                    const KhdaysRaster3dWork *w = &marks_work[marks[i].first + k];
                    const DkBufExtents blocks[2] = {
                        {lists_gpu + marks_at + marks[i].mark_at, marks[i].mark_bytes},
                        {lists_gpu + marks_at + marks[i].boxes_at + (uint32_t)k * 0x100u, 0x100}};
                    if (w->gx != 0u && w->gy != 0u) {
                        dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Compute, 0, blocks, 2);
                        dkCmdBufDispatchCompute(nx.cmdbuf, w->gx, w->gy, 1);
                        timing.work_groups += (uint64_t)(w->gx * w->gy);
                        ++timing.boxes;
                    }
                }
            }
            ++timing.marks_frames;
            timing.marks += (uint64_t)marked;
            timing.all_groups += (uint64_t)(groups_x * groups_y);
            dkCmdBufBarrier(nx.cmdbuf, DkBarrier_Primitives, DkInvalidateFlags_Image);
        } else if (rest) {
            dkCmdBufBindShaders(nx.cmdbuf, DkStageFlag_Compute, raster, 1);
            dkCmdBufBindStorageBuffers(nx.cmdbuf, DkStage_Compute, 0, inputs, 7);
            dkCmdBufBindImages(nx.cmdbuf, DkStage_Compute, 0, images, 2);
            /* the boxes of tiles with work (raster3d_work.h): no pixel is in two, so no barrier between them */
            for (int k = 0; k < boxes; ++k) {
                const DkBufExtents raster_params = {lists_gpu + boxes_at + (uint32_t)k * 0x100u, 0x100};
                if (work[k].gx != 0u && work[k].gy != 0u) {
                    dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Compute, 0, &raster_params, 1);
                    dkCmdBufDispatchCompute(nx.cmdbuf, work[k].gx, work[k].gy, 1);
                    timing.work_groups += (uint64_t)(work[k].gx * work[k].gy);
                    ++timing.boxes;
                }
            }
            if (native && khdays_switch_settings()->seq_tiles) {
                /* what one box over them all would have dispatched, for the log */
                const KhdaysRaster3dWork whole =
                    khdays_raster3d_work(count, tiles_x, TILES_Y, TILE, scale, groups_x, groups_y);
                timing.one_box_groups += (uint64_t)(whole.gx * whole.gy);
            }
            timing.all_groups += (uint64_t)(groups_x * groups_y);
            dkCmdBufBarrier(nx.cmdbuf, DkBarrier_Primitives, DkInvalidateFlags_Image);
        }
        dkCmdBufReportCounter(nx.cmdbuf, DkCounter_Timestamp, stamps_gpu + 32u);
        if (!unfinished) {
            dkCmdBufBindShaders(nx.cmdbuf, DkStageFlag_Compute, finish, 1);
            dkCmdBufBindStorageBuffers(nx.cmdbuf, DkStage_Compute, 0, &result, 1);
            dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Compute, 0, &finish_params, 1);
            dkCmdBufBindImages(nx.cmdbuf, DkStage_Compute, 0, images, 2);
            dkCmdBufDispatchCompute(nx.cmdbuf, groups_x, groups_y, 1);
        }
        dkCmdBufBarrier(nx.cmdbuf, DkBarrier_Full, DkInvalidateFlags_L2Cache);
        dkCmdBufReportCounter(nx.cmdbuf, DkCounter_Timestamp, stamps_gpu + 48u);
    }
    timing.upload += ticks_since(&at);
    {
        /* the reports zeroed: after a hang, the ones the GPU wrote tell how far it got */
        uint8_t *stamps = (uint8_t *)dkMemBlockGetCpuAddr(nx.finished) + STAMPS_AT;
        memset(stamps, 0, STAMPS * 16u);
        armDCacheFlush(stamps, STAMPS * 16u);
    }
    inflight_native = native;
    inflight_tt_side = tt_side;
    inflight_clipped = clipped;
    inflight_rest = rest;
    inflight_sequences = has_sequences;
    if (after != NULL) {
        if (serial_on()) {
            dkQueueWaitFence(nx.queue, after); /* hd_serial: the GPU's 2D first, the queues not taking turns */
        }
        after = NULL;
    }
    {
        /* gpu_overlap: the last picture, still drawing, reads the images this writes -- the GPU waits it */
        DkFence *const picture = (DkFence *)khdays_overlap_fence();
        if (picture != NULL) {
            dkQueueWaitFence(nx.queue, picture);
        }
    }
    khdays_ww_step("3D draws recorded");
    dkQueueSubmitCommands(nx.queue, dkCmdBufFinishList(nx.cmdbuf));
    dkQueueSignalFence(nx.queue, &nx.fence, true);
    dkQueueFlush(nx.queue);
    khdays_ww_step("3D handed to the GPU");
    inflight_columns = columns;
    inflight_scale = scale;
    inflight_menu = menus_3d(list);
    inflight_began_ms = began_ms;
    inflight_at = at;
    timing.polys = list->npolys;
    inflight_scene.polys = list->npolys;
    inflight_scene.native = drawn_natively;
    inflight_scene.late = late_polys;
    inflight_scene.entries = entries;
    return 1;
}

static int dyn_less(const void *a, const void *b)
{
    const float x = *(const float *)a, y = *(const float *)b;
    return x < y ? -1 : x > y;
}

static double dyn_p95(float *v, unsigned n)
{
    n = n < DYN_SAMPLES ? n : DYN_SAMPLES;
    if (n == 0u) {
        return 0.0;
    }
    qsort(v, n, sizeof(float), dyn_less);
    return v[(n * 95u) / 100u < n ? (n * 95u) / 100u : n - 1u];
}

void khdays_raster3d_nx_dyn_step(double span_ms)
{
    const uint64_t now = armGetSystemTick();
    if (!dyn_ready || !khdays_switch_settings()->dyn_res) {
        return;
    }
    if (dyn_tally.at == 0) {
        dyn_tally.at = now;
    }
    if (span_ms > 0.0) {
        dyn_tally.span_sum += span_ms;
        if (dyn_tally.span_n < DYN_SAMPLES) {
            dyn_tally.span[dyn_tally.span_n] = (float)span_ms;
        }
        ++dyn_tally.span_n;
        /* the last collected 3D is this span's frame's (collected before its picture's stamps are read) */
        khdays_dynres_step(&dyn, span_ms, collected_draws_ms, collected_dyn == -2 ? -1 : collected_dyn);
        collected_dyn = -2;
    }
    if (armTicksToNs(now - dyn_tally.at) >= 5000000000ull && dyn_tally.frames != 0u) {
        const double n = (double)dyn_tally.frames;
        const unsigned tn = dyn_tally.total_n != 0u ? dyn_tally.total_n : 1u, sn = dyn_tally.span_n != 0u ? dyn_tally.span_n : 1u;
        /* the frames at each scale step, up to dyn_res_min's floor ("2.90 12, 2.50 80") */
        char steps[96];
        size_t steps_at = 0;
        steps[0] = '\0';
        for (int l = 0; l <= dyn.min_level && steps_at + 20 < sizeof(steps); ++l) {
            const int x100 = khdays_dynres_scale_x100(dyn_scale, l, khdays_switch_settings()->dyn_res_min);
            steps_at += (size_t)snprintf(steps + steps_at, sizeof(steps) - steps_at, "%s%.2f %u", l ? ", " : "",
                                         x100 / 100.0, dyn_tally.at_level[l]);
        }
        log_present("dyn_res: scale mean %.2f min %.2f max %.2f (now %.2f), %u changes; 3D GPU ms mean %.1f p95 %.1f, "
                    "draws %.1f, pack %.2f%s; span mean %.1f p95 %.1f (target %.0f); shrunk %u of %u frames, "
                    "full-only %u; at %s",
                    dyn_tally.scale_sum / n / 100.0, dyn_tally.scale_min / 100.0, dyn_tally.scale_max / 100.0,
                    khdays_dynres_scale_x100(dyn_scale, dyn.level, khdays_switch_settings()->dyn_res_min) / 100.0,
                    dyn.changes - dyn_tally.changes_at, dyn_tally.total_sum / tn,
                    dyn_p95(dyn_tally.total, dyn_tally.total_n), dyn_tally.draws_sum / tn,
                    dyn_tally.pack_n ? dyn_tally.pack_sum / dyn_tally.pack_n : 0.0,
                    khdays_switch_settings()->dyn_res_fsr == 2
                        ? " (sharp)"
                        : khdays_switch_settings()->dyn_res_fsr ? " (fsr)" : "", dyn_tally.span_sum / sn,
                    dyn_p95(dyn_tally.span, dyn_tally.span_n), dyn.target_ms, dyn_tally.applied, dyn_tally.frames,
                    dyn_tally.full_only, steps);
        const unsigned changes = dyn.changes;
        memset(&dyn_tally, 0, sizeof(dyn_tally));
        dyn_tally.at = now;
        dyn_tally.changes_at = changes;
    }
}

int khdays_raster3d_nx_collect(uint32_t *out)
{
    const int columns = inflight_columns;
    uint64_t at = armGetSystemTick();
    if (columns == 0) {
        return 0;
    }
    inflight_columns = 0;
    timing.overlap += at - inflight_at; /* the CPU's own work while the GPU drew */
    if (!dkQueueIsInErrorState(nx.queue) && dkFenceWait(&nx.fence, WAIT_NS) != DkResult_Success &&
        dkFenceWait(&nx.fence, GRACE_NS) != DkResult_Success) {
        /* slow work ends in the grace; a GPU that hung does not */
        const uint64_t *stamp = (const uint64_t *)((const uint8_t *)dkMemBlockGetCpuAddr(nx.finished) + STAMPS_AT);
        armDCacheFlush((void *)stamp, STAMPS * 16u);
        log_present("gpu3d: hung at %dx, %d polys (native %d, compute %d); reached: start %d, native draws %d, "
                    "native pack %d, compute %d, end %d",
                    inflight_scale, timing.polys, inflight_native, inflight_rest, stamp[1] != 0, stamp[9] != 0,
                    stamp[3] != 0, stamp[5] != 0, stamp[7] != 0);
        give_up("the GPU did not finish the 3D in 2 seconds (hung)");
        return 0;
    }
    if (dkQueueIsInErrorState(nx.queue)) {
        /* a fault's queue: deko3d released this fence itself (Queue::checkError), so the wait said
         * nothing; the next submit on the queue is what aborts the game. The reports say how far the
         * GPU came before the fault. */
        const uint64_t *stamp = (const uint64_t *)((const uint8_t *)dkMemBlockGetCpuAddr(nx.finished) + STAMPS_AT);
        armDCacheFlush((void *)stamp, STAMPS * 16u);
        log_present("gpu3d: its queue failed at %dx, %d polys (native %d, compute %d); reached: start %d, "
                    "native draws %d, native pack %d, compute %d, end %d",
                    inflight_scale, timing.polys, inflight_native, inflight_rest, stamp[1] != 0, stamp[9] != 0,
                    stamp[3] != 0, stamp[5] != 0, stamp[7] != 0);
        give_up("the GPU's queue is in deko3d's error state (a fault; nothing more is handed to it)");
        return 0;
    }
    timing.gpu += ticks_since(&at);
    armDCacheFlush(dkMemBlockGetCpuAddr(nx.finished), FINISHED_BYTES + STAMPS * 16u);
    { /* the bench's scene markers: what this frame held, whatever drew it */
        khdays_bench_scene(BENCH_POLYS, (double)inflight_scene.polys);
        khdays_bench_scene(BENCH_NATIVE, (double)inflight_scene.native);
        khdays_bench_scene(BENCH_REST, (double)(inflight_scene.polys - inflight_scene.native));
        khdays_bench_scene(BENCH_TILES, (double)inflight_scene.entries);
        khdays_bench_scene(BENCH_SEQS, (double)inflight_scene.late);
    }
    {
        /* each report is {value, timestamp}; the spans are the GPU's own time, not the wait */
        const uint64_t *stamp = (const uint64_t *)((const uint8_t *)dkMemBlockGetCpuAddr(nx.finished) + STAMPS_AT);
        const double native_ms = (double)(stamp[3] - stamp[1]) / GPU_TICKS_PER_MS;
        const double compute_ms = (double)(stamp[5] - stamp[3]) / GPU_TICKS_PER_MS;
        const double total_ms = (double)(stamp[7] - stamp[1]) / GPU_TICKS_PER_MS;
        timing.native_ticks += stamp[3] - stamp[1];
        collected_dyn = inflight_native ? inflight_dyn : -1;
        collected_draws_ms = collected_pack_ms = 0.0;
        if (inflight_native && stamp[9] >= stamp[1] && stamp[3] >= stamp[9]) {
            collected_draws_ms = (double)(stamp[9] - stamp[1]) / GPU_TICKS_PER_MS;
            collected_pack_ms = (double)(stamp[3] - stamp[9]) / GPU_TICKS_PER_MS;
            if (khdays_switch_settings()->tt_test)
                khdays_tt_draws(inflight_tt_side, collected_draws_ms);
        } else {
            collected_dyn = -1; /* no draws' time: nothing to judge by */
        }
        if (inflight_fsr && inflight_native && collected_pack_ms > 0.0 && !fsr_light) {
            fsr_tally.pack_sum += collected_pack_ms; /* fsr3d: the EASU's GPU ms */
            ++fsr_tally.pack_n;
        }
        if (dyn_ready && khdays_switch_settings()->dyn_res) {
            dyn_tally.draws_sum += collected_draws_ms;
            if (inflight_dyn_shrunk && !inflight_fsr) {
                dyn_tally.pack_sum += collected_pack_ms; /* the pack growing the draws back (FSR EASU's with dyn_res_fsr) */
                ++dyn_tally.pack_n;
            }
            dyn_tally.total_sum += total_ms;
            if (dyn_tally.total_n < DYN_SAMPLES) {
                dyn_tally.total[dyn_tally.total_n] = (float)total_ms;
            }
            ++dyn_tally.total_n;
        }
        if (inflight_native && stamp[9] >= stamp[1] && stamp[3] >= stamp[9]) {
            timing.draw_ticks += stamp[9] - stamp[1]; /* native's draws; the rest its pack into raster3d's */
            khdays_bench_add(BENCH_DRAWS, (double)(stamp[9] - stamp[1]) / GPU_TICKS_PER_MS);
        }
        if (inflight_native && stamp[11] >= stamp[1] && stamp[9] >= stamp[11]) {
            timing.decode_ticks += stamp[11] - stamp[1]; /* hd_3d_ds_decode's, within the draws */
            khdays_bench_add(BENCH_DECODE, (double)(stamp[11] - stamp[1]) / GPU_TICKS_PER_MS);
        }
        timing.raster_ticks += stamp[5] - stamp[3];
        if (inflight_sequences) {
            ++timing.seq_frames;
            timing.seq_ticks += stamp[5] - stamp[3];
            timing.seq_worst = stamp[5] - stamp[3] > timing.seq_worst ? stamp[5] - stamp[3] : timing.seq_worst;
        } else {
            timing.plain_worst = stamp[5] - stamp[3] > timing.plain_worst ? stamp[5] - stamp[3] : timing.plain_worst;
        }
        if (inflight_clipped) {
            ++timing.clip_timed;
            timing.clip_ticks += stamp[5] - stamp[3];
        }
        timing.finish_ticks += stamp[7] - stamp[5];
        {
            const int low_clock = khdays_switch_sys_load_boost_since(inflight_began_ms);
            const int did = khdays_slow3d_step(&slow3d, total_ms, inflight_scale, inflight_menu, low_clock,
                                               khdays_switch_settings()->hd_3d_keep);
            if (did == SLOW3D_DROP) {
                log_present("gpu3d: the 3D at %dx took %.1f ms on the GPU (native %.1f, compute %.1f, %d polys): "
                            "the 3D at 1x until %d quiet frames (a menu's stays at N)",
                            inflight_scale, total_ms, native_ms, compute_ms, timing.polys,
                            khdays_slow3d_quiet_needed(&slow3d));
            } else if (did == SLOW3D_BACK) {
                log_present("gpu3d: the 3D back at %dx (%dx took %.2f ms, %.1f predicted, %d quiet frames)",
                            slow3d.scale, inflight_scale, total_ms,
                            khdays_slow3d_predicted(&slow3d, total_ms, inflight_scale), slow3d.quiet);
            } else if (did == SLOW3D_LOW_CLOCK) {
                static unsigned said;
                if (said++ < 20u) {
                    log_present("gpu3d: the 3D at %dx took %.1f ms on the GPU (%d polys) with its clock down for "
                                "load_boost: not counted, the 3D stays at %dx", inflight_scale, total_ms, timing.polys,
                                inflight_scale);
                }
            }
        }
        if (inflight_native && khdays_switch_settings()->gpu3d_probe) {
            khdays_native3d_nx_probe_collect(
                stamp[13] != 0 && stamp[15] >= stamp[13] ? (double)(stamp[15] - stamp[13]) / GPU_TICKS_PER_MS : 0.0,
                compute_ms, (double)(stamp[7] - stamp[5]) / GPU_TICKS_PER_MS);
        }
        if (inflight_native && khdays_switch_settings()->occl_probe) {
            khdays_native3d_nx_occl_collect();
        }
        /* the skinning kernel's own span (its 7th and 8th stamps) and its validate (skin_deko3d.c) */
        if (khdays_switch_settings()->gpu_skinning != 0) {
            const double skin_ms = stamp[15] >= stamp[13] ? (double)(stamp[15] - stamp[13]) / GPU_TICKS_PER_MS : 0.0;
            khdays_skin_nx_collect(skin_ms);
        }
    }
    if (out != NULL && !unfinished) {
        memcpy(out, dkMemBlockGetCpuAddr(nx.finished), (size_t)columns * H * 4u);
        if (khdays_switch_gpu3d_trim_on()) { /* CUT3D: this frame's pixels, for the frames that skip */
            const uint32_t bytes = (uint32_t)columns * H * 4u;
            if (bytes > trim_room) {
                void *grown = realloc(trim_pixels, bytes);
                if (grown != NULL) {
                    trim_pixels = grown;
                    trim_room = bytes;
                }
            }
            if (trim_pixels != NULL && bytes <= trim_room) {
                memcpy(trim_pixels, out, bytes);
                trim_columns = columns;
            }
        }
        khdays_gpu3d_trim_note_3d(0);
    }
    timing.back += ticks_since(&at);
    if (++timing.draws == 300) {
        log_present("gpu3d: the GPU's own time%s: native %.2f (draws %.2f, pack %.2f) compute %.2f finish %.2f ms each",
                    khdays_switch_settings()->hd_hw_tex == 2 && !khdays_switch_settings()->gpu3d_probe
                        ? (hw_tex_on() ? " (hd_hw_tex ab: on)" : " (hd_hw_tex ab: off)")
                    : khdays_switch_settings()->native3d_lean == 2 ? (native3d_lean_on() ? " (native3d_lean ab: on)" : " (native3d_lean ab: off)")
                    : khdays_switch_settings()->hd_serial == 2 ? (serial_on() ? " (hd_serial ab: the 3D after the 2D)"
                                                                            : " (hd_serial ab: the 3D beside the 2D)")
                    : khdays_switch_settings()->hd_3d_split == 2 ? (split_kind() == 1u   ? " (hd_3d_split ab: HD plain)"
                                                                  : split_kind() == 2u ? " (hd_3d_split ab: DS slim plain)"
                                                                  : split_kind() == 3u ? " (hd_3d_split ab: the rest plain)"
                                                                  : split_kind() == 4u ? " (hd_3d_split ab: no second draws)"
                                                                  : split_kind() == 5u ? " (hd_3d_split ab: all plain)"
                                                                                       : " (hd_3d_split ab: real)")
                    : khdays_switch_settings()->hd_3d_probe == 2 ? (probe_kind() == 1u   ? " (hd_3d_probe ab: plain)"
                                                                  : probe_kind() == 2u ? " (hd_3d_probe ab: no textures)"
                                                                  : probe_kind() == 3u ? " (hd_3d_probe ab: DS textures)"
                                                                                       : " (hd_3d_probe ab: real)")
                    : khdays_switch_settings()->hd_3d_clip_tiles == 2 ? (clip_tiles_on() ? " (hd_3d_clip_tiles ab: on)" : " (hd_3d_clip_tiles ab: off)")
                    : khdays_switch_settings()->hd_3d_ds_wrap == 2 ? (ds_wrap_on() ? " (hd_3d_ds_wrap ab: on)" : " (hd_3d_ds_wrap ab: off)")
                    : khdays_switch_settings()->hd_3d_cutout == 2 ? (cutout_on() ? " (hd_3d_cutout ab: once)" : " (hd_3d_cutout ab: twice)")
                    : khdays_switch_settings()->hd_3d_once_skin == 2 ? (once_skin_on() ? " (hd_3d_once_skin ab: on)" : " (hd_3d_once_skin ab: off)")
                    : khdays_switch_settings()->hd_3d_ds_probe != 0 ? (ds_probe_kind() == 1u   ? " (hd_3d_ds_probe ab: one texel)"
                                                                     : ds_probe_kind() == 2u ? " (hd_3d_ds_probe ab: no texel read)"
                                                                     : ds_probe_kind() == 3u ? " (hd_3d_ds_probe ab: opaque)"
                                                                                             : " (hd_3d_ds_probe ab: real)")
                    : khdays_switch_settings()->hd_3d_ds_decode == 2 ? (ds_decode_on() ? " (hd_3d_ds_decode ab: on)" : " (hd_3d_ds_decode ab: off)")
                    : khdays_switch_settings()->hd_3d_slim_ds == 2 ? (slim_ds_on() ? " (hd_3d_slim_ds ab: on)" : " (hd_3d_slim_ds ab: off)")
                    : khdays_switch_settings()->hd_3d_slim == 2 ? (slim_on() ? " (hd_3d_slim ab: on)" : " (hd_3d_slim ab: off)")
                    : khdays_switch_settings()->hd_3d_early == 2 ? (early_on() ? " (hd_3d_early ab: on)" : " (hd_3d_early ab: off)")
                    : khdays_switch_settings()->hd_3d_cache == 2 ? (cache_on() ? " (hd_3d_cache ab: on)" : " (hd_3d_cache ab: off)")
                                                                 : "",
                    timing.native_ticks / GPU_TICKS_PER_MS / 300.0, timing.draw_ticks / GPU_TICKS_PER_MS / 300.0,
                    (timing.native_ticks - timing.draw_ticks) / GPU_TICKS_PER_MS / 300.0,
                    timing.raster_ticks / GPU_TICKS_PER_MS / 300.0,
                    timing.finish_ticks / GPU_TICKS_PER_MS / 300.0);
        log_present("gpu3d: tiles %.2f upload %.2f overlap %.2f wait %.2f back %.2f ms each, %d polys (%llu native "
                    "in %llu draws, gpu_front_to_back %llu sorted nearest-first, %llu of %llu two-pass drawn once, "
                    "%llu sequences after it), %llu tile entries",
                    ms_each(timing.tiles), ms_each(timing.upload), ms_each(timing.overlap), ms_each(timing.gpu),
                    ms_each(timing.back), timing.polys, (unsigned long long)(timing.native_polys / 300u),
                    (unsigned long long)(timing.native_draws / 300u),
                    (unsigned long long)(timing.sorted_draws / 300u),
                    (unsigned long long)(timing.once_polys / 300u),
                    (unsigned long long)(timing.run_polys / 300u),
                    (unsigned long long)(timing.late_polys / 300u),
                    (unsigned long long)(timing.entries / 300u));
        log_present("gpu3d: raster3d.comp with the HUD's 3D sequences (reaction mark, reticles) in %llu of 300 frames: "
                    "%.2f ms each (worst %.2f); without them %.2f ms each (worst %.2f); %.1f%% of its groups dispatched "
                    "in %.1f boxes a frame (one box: %.1f%%)",
                    (unsigned long long)timing.seq_frames,
                    timing.seq_frames ? timing.seq_ticks / GPU_TICKS_PER_MS / (double)timing.seq_frames : 0.0,
                    timing.seq_worst / GPU_TICKS_PER_MS,
                    timing.seq_frames < 300u ? (timing.raster_ticks - timing.seq_ticks) / GPU_TICKS_PER_MS /
                                                   (double)(300u - timing.seq_frames)
                                             : 0.0,
                    timing.plain_worst / GPU_TICKS_PER_MS,
                    timing.all_groups ? 100.0 * (double)timing.work_groups / (double)timing.all_groups : 0.0,
                    (double)timing.boxes / 300.0,
                    timing.all_groups ? 100.0 * (double)timing.one_box_groups / (double)timing.all_groups : 0.0);
        log_present("gpu3d: seq_marks %s: marks3d.comp drew them in %llu of those frames, %.1f polygons each",
                    khdays_switch_settings()->seq_marks == 2 ? "ab" : khdays_switch_settings()->seq_marks ? "on" : "off",
                    (unsigned long long)timing.marks_frames,
                    timing.marks_frames ? (double)timing.marks / (double)timing.marks_frames : 0.0);
        log_present("gpu3d: see-through polygons without their empty solid draw: %llu a frame",
                    (unsigned long long)(timing.faint_polys / 300u));
        if (khdays_switch_settings()->hd_3d_once_skin != 0) {
            /* hd_3d_once_skin: this window's skinned two-pass polygons drawn once of all, and the native 3D's GPU ms
             * mean; ab keeps the other side's last window to set beside it (the windows alternate with lever_turn) */
            static double side_ms[2] = {-1.0, -1.0};
            const int on = once_skin_on() ? 1 : 0;
            const double native_ms = timing.native_ticks / GPU_TICKS_PER_MS / 300.0;
            side_ms[on] = native_ms;
            log_present("gpu3d: once_skin %s: skinned two-pass polygons drawn once %llu of %llu a frame; native 3D "
                        "%.2f ms each; last window on %.2f off %.2f ms (a side not yet seen: -1)",
                        khdays_switch_settings()->hd_3d_once_skin == 2 ? (on ? "ab on" : "ab off") : "on",
                        (unsigned long long)(timing.skin_once / 300u), (unsigned long long)(timing.skin_runs / 300u),
                        native_ms, side_ms[1], side_ms[0]);
        }
        if (timing.whole_polys != 0u) {
            log_present("gpu3d: hd_3d_whole: %llu solid HD polygons a frame tested before shading",
                        (unsigned long long)(timing.whole_polys / 300u));
        }
        if (timing.run_polys > timing.once_polys) {
            const unsigned *w = khdays_native3d_nx_why;
            log_present("gpu3d: hd_3d_once drew twice (per frame): mod vertex alpha %u, skinned mesh translucent %u, "
                        "replacement not opaque %u, "
                        "DS texture in-between alpha %u (last tex 0x%08x), too big or no texture %u, cache full %u",
                        w[NX_WHY_MOD_ALPHA] / 300u, w[NX_WHY_SKIN_TRANSLUCENT] / 300u, w[NX_WHY_REPLACEMENT] / 300u,
                        w[NX_WHY_DS_ALPHA] / 300u,
                        (unsigned)khdays_native3d_nx_why_tex, w[NX_WHY_DS_BIG] / 300u, w[NX_WHY_DS_FULL] / 300u);
        }
        if (timing.clip_frames > 0) {
            log_present("gpu3d: hd_3d_clip_tiles: %llu of 300 frames with clip volumes drawn natively, raster3d.comp "
                        "redrawing %.1f%% of their tiles in %.2f ms each",
                        (unsigned long long)timing.clip_frames,
                        100.0 * (double)timing.fresh_tiles / (double)timing.clip_all_tiles,
                        timing.clip_timed ? (double)timing.clip_ticks / GPU_TICKS_PER_MS / (double)timing.clip_timed
                                          : 0.0);
        }
        if (timing.skip_frames > 0) {
            log_present("gpu3d: hd_3d_clip_tiles skip: %llu of 300 frames with clip volumes, the volumes left out "
                        "(all native, no redraw)", (unsigned long long)timing.skip_frames);
        }
        if (native_failed > 0) {
            log_present("gpu3d: the native 3D failed %d of 300 frames (raster3d.comp drew them whole), the last at "
                        "native3d_deko3d.c line %d", native_failed, khdays_native3d_nx_fail_line);
            native_failed = 0;
        }
        {
            const unsigned *s = khdays_native3d_nx_slim;
            log_present("gpu3d: hd_3d_slim's polygons (per frame): HD %u, DS %u; not: w buffer %u, decal %u, "
                        "toon %u, shadow %u, wire %u, untextured %u, edge marking %u, effect/marker %u",
                        s[NX_SLIM_HD] / 300u, s[NX_SLIM_DS] / 300u, s[NX_SLIM_W] / 300u,
                        s[NX_SLIM_DECAL] / 300u, s[NX_SLIM_TOON] / 300u, s[NX_SLIM_SHADOW] / 300u, s[NX_SLIM_WIRE] / 300u,
                        s[NX_SLIM_UNTEXTURED] / 300u, s[NX_SLIM_EDGES] / 300u, s[NX_SLIM_OTHER] / 300u);
            memset(khdays_native3d_nx_slim, 0, sizeof(khdays_native3d_nx_slim));
        }
        if (khdays_switch_settings()->hd_hw_tex) {
            khdays_hd_nx_images_log();
        }
        if (khdays_switch_settings()->hd_layer_bias) {
            log_present("gpu3d: hd_layer_bias: %u mod blend-layer polygons a frame drawn a hair nearer (no z-fighting "
                        "with the floor under them)", khdays_native3d_nx_layers / 300u);
            khdays_native3d_nx_layers = 0u;
        }
        if (khdays_native3d_nx_ds[NX_DS_DECODED] + khdays_native3d_nx_ds[NX_DS_PIXELS] > 0u) {
            const unsigned *d = khdays_native3d_nx_ds;
            log_present("gpu3d: hd_3d_ds_decode (per frame): %u DS polygons read decoded texels, %u decode their own "
                        "(%u textures past the limits); %u textures, %u texels decoded in %.2f ms (within the draws)",
                        d[NX_DS_DECODED] / 300u, d[NX_DS_PIXELS] / 300u, d[NX_DS_FULL] / 300u, d[NX_DS_JOBS] / 300u,
                        d[NX_DS_TEXELS] / 300u, timing.decode_ticks / GPU_TICKS_PER_MS / 300.0);
        }
        memset(khdays_native3d_nx_ds, 0, sizeof(khdays_native3d_nx_ds));
        memset(khdays_native3d_nx_why, 0, sizeof(khdays_native3d_nx_why));
        ++cache_turn;
        memset(&timing, 0, sizeof(timing));
    }
    return 1;
}

/* The 3D waited last's own stamps: its GPU start and end (the whole pass, native to finish, 614.4 MHz
 * ticks; 0: not drawn), for onescreen_switch.c's timeline of the frame's three passes. */
void khdays_raster3d_nx_stamp(uint64_t *start, uint64_t *end)
{
    const uint64_t *stamp = (const uint64_t *)((const uint8_t *)dkMemBlockGetCpuAddr(nx.finished) + STAMPS_AT);
    armDCacheFlush((void *)stamp, STAMPS * 16u);
    *start = stamp[1];
    *end = stamp[7];
}

DkFence *khdays_raster3d_nx_fence(void)
{
    return inflight_columns != 0 ? &nx.fence : NULL;
}

int khdays_raster3d_nx_draw(const KhdaysFramePackage *p, const KhdaysG3dList *list, int columns, int origin,
                            uint32_t *out)
{
    if (!khdays_raster3d_nx_submit(p, list, columns, origin, 1)) {
        return trim_kept_pixels(out, columns); /* the skipped pass's kept pixels, or 0 as before */
    }
    return khdays_raster3d_nx_collect(out);
}

/* FSR3D: the 3D's draw N for the next submit (0: not fsr3d) and whether the grow is the light (bilinear) one */
void khdays_raster3d_nx_fsr3d(int draw_scale, int light)
{
    fsr_draw = draw_scale;
    fsr_light = light != 0;
}

/* FSR3D: the window's tally taken (and cleared): the EASU's mean GPU ms, frames grown by EASU / bilinear / drawn
 * whole (native3d's full_only or no pack) / not native at all */
void khdays_raster3d_nx_fsr3d_take(double *easu_ms, unsigned counts[4])
{
    *easu_ms = fsr_tally.pack_n != 0u ? fsr_tally.pack_sum / (double)fsr_tally.pack_n : 0.0;
    counts[0] = fsr_tally.grown;
    counts[1] = fsr_tally.bilinear;
    counts[2] = fsr_tally.full_only;
    counts[3] = fsr_tally.frames - fsr_tally.grown - fsr_tally.bilinear - fsr_tally.full_only; /* not native */
    memset(&fsr_tally, 0, sizeof(fsr_tally));
}

int khdays_raster3d_nx_scale(const KhdaysG3dList *list, int scale)
{
    return khdays_slow3d_scale(&slow3d, scale, menus_3d(list));
}

int khdays_raster3d_nx_given_up(void)
{
    return nx.state < 0;
}
