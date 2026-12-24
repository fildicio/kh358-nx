/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The 3D list drawn by the Switch GPU's own rasterizer: host/render/gpu_native3d.c through deko3d. Each
 * polygon a fan of triangles, drawn in the list's order, with the DS's per-pixel rules a fragment shader
 * cannot carry in the GPU's fixed stages: the depth test, the polygon IDs and shadow masks in the stencil,
 * the blending into native3d.hlsl's six targets; consecutive polygons drawn alike are one draw.
 * native3d_pack.comp then makes raster3d's two targets from them, and raster3d.comp resumes from those for
 * the polygons it cannot draw (the native sequences, the mods' clip volumes).
 *
 * The draws are gpu_native3d.c's build, word for word; what differs is deko3d's: no pipeline objects (each
 * draw binds the state its key says, when it changes), the targets made once at the widest picture, and
 * the clip space's y the other way (deko3d's upper-left origin puts -1 at the top, the PC's SDL GPU +1). */
#include "native3d_deko3d.h"

#include <switch.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "../../gfx/character_shadow.h"
#include "../../runtime/display/frame_package.h"
#include "../../runtime/menus/camp.h"
#include "../../runtime/mods/textures.h"
#include "switch_sys.h"
#include "skin_deko3d.h" /* KHDAYS_G3D_SKINNED draws read the kernel's rows (khdays_skin_nx_arena) */
#include "hd_deko3d.h"   /* gpu3d_probe: the replacements' footprints */
#include "alpha_kind.h"
#include "native3d_sort.h"
#include "hw_compress.h"
#include "blackdiag.h"
#include "../../gfx/g3d_ledger.h"
#include "native3d_once.h" /* hd_3d_once_skin's gate (host-tested: tools/tests/native3d_once_test.c) */
#include "native3d_frag_dksh.h"
#include "native3d_pack_comp_dksh.h"
#include "native3d_pack_lean_comp_dksh.h"
#include "native3d_pack_dyn_comp_dksh.h"
#include "native3d_pack_dyn_easu_comp_dksh.h"
#include "native3d_pack_dyn_sharp_comp_dksh.h"
#include "native3d_rear_frag_dksh.h"
#include "native3d_rear_vert_dksh.h"
#include "native3d_vert_dksh.h"
#include "native3d_tex_frag_dksh.h"
#include "native3d_tex_z_frag_dksh.h"
#include "native3d_fast_frag_dksh.h"
#include "native3d_fast_z_frag_dksh.h"
#include "native3d_floor_frag_dksh.h"
#include "native3d_floor_z_frag_dksh.h"
#include "native3d_notex_frag_dksh.h"
#include "native3d_notex_z_frag_dksh.h"
#include "native3d_ds_frag_dksh.h"
#include "native3d_ds_z_frag_dksh.h"
#include "native3d_early_z_frag_dksh.h"
#include "native3d_hd_vert_dksh.h"
#include "native3d_hd_frag_dksh.h"
#include "native3d_hd_early_frag_dksh.h"
#include "native3d_hd_hw_vert_dksh.h"
#include "native3d_hd_hw_frag_dksh.h"
#include "native3d_hd_hw_early_frag_dksh.h"
#include "native3d_hd_hw_whole_early_frag_dksh.h"
#include "native3d_hd_hw_lean_frag_dksh.h"
#include "native3d_hd_hw_lean_early_frag_dksh.h"
#include "native3d_hd_hw_whole_lean_early_frag_dksh.h"
#include "native3d_depth_only_early_frag_dksh.h"
#include "native3d_hd_plain_frag_dksh.h"
#include "native3d_hd_plain_early_frag_dksh.h"
#include "native3d_ds_slim_frag_dksh.h"
#include "native3d_ds_slim_early_frag_dksh.h"
#include "native3d_ds_lean_frag_dksh.h"
#include "native3d_ds_lean_early_frag_dksh.h"
#include "native3d_ds_lean_rr_frag_dksh.h"
#include "native3d_ds_lean_rr_early_frag_dksh.h"
#include "native3d_ds_lean_cc_frag_dksh.h"
#include "native3d_ds_lean_cc_early_frag_dksh.h"
#include "native3d_ds_decode_comp_dksh.h"
#include "native3d_z_frag_dksh.h"
#include "gpu3d_probe.h"
#include "clear_skip.h"
#include "occl_probe.h"

/* raster3d_deko3d.c's */
DkMemBlock khdays_nx_make_code_block(DkDevice device, uint32_t bytes, uint32_t shaders, uint32_t flags);
void khdays_nx_shader_publish(DkCmdBuf cmd, DkMemBlock code);
int khdays_nx_load_shader_stage(DkMemBlock code, const unsigned char *dksh, unsigned size, DkShader *shader,
                                uint32_t *code_at, int stage);
int khdays_nx_load_shader(DkMemBlock code, const unsigned char *dksh, unsigned size, DkShader *shader,
                          uint32_t *code_at);
DkMemBlock khdays_nx_make_block(DkDevice device, uint32_t size, uint32_t flags);
void khdays_nx_free_block(DkMemBlock block);
void log_present(const char *format, ...);

#define TARGETS 6
#define H KHDAYS_FRAME_H
/* the most draws a picture records (raster3d_deko3d.c's command memory holds them); more: raster3d.comp's */
#define MAX_DRAWS 2000
#define PARAMS_BYTES 0x100u
/* hd_3d_ds_decode: the DS textures a picture's slim DS polygons draw, decoded once each (native3d_ds_decode.hlsl) into
 * the ds block: its jobs first (word 0 how many, word 1 their texels; four words a job from byte 16), then the texels,
 * a word each. A texture past either limit is decoded by each pixel as before. */
#define DS_JOBS 512
#define DS_JOBS_BYTES (16u + DS_JOBS * 16u)
#define DS_TEXELS_AT 0x4000u
#define DS_TEXEL_WORDS (1u << 21) /* 8 MB: a picture's DS textures, each once a palette */
#define DS_HASH 2048               /* the jobs found by texture and palette, a quarter full at most */
#define NO_SLOT 0xffffffffu
#define ALIGN(v, a) (((v) + (a) - 1u) & ~((a) - 1u))

/* The shaders' constant buffer (shaders/native3d_params.hlsli), register for register. */
typedef struct Params {
    uint32_t scale, width, height, disp3dcnt, swap_params, alpha_ref, clear_color, clear_depth, smooth;
    int32_t origin_x;
    uint32_t fine, outputs;
    float to_clip[4];
    uint32_t toon[16];
    /* dyn_res (native3d_pack_dyn.comp.glsl's only): drawn pixels per target pixel across and down, the drawn width
     * and height; zero when the draws cover the whole target */
    float dyn[4];
} Params;

/* hd_layer_bias (native3d_sort.h holds KEY_LAYER): 2^-24 depth units (Z24S8's step) and the polygon's depth slope's
 * multiple, so a blend layer beats the floor it lies on wherever their two triangulations' depths differ by float
 * noise; a few hundredths of a DS depth step at most, nothing a real surface in front would lose to */
#define LAYER_UNITS 64.0f
#define LAYER_SLOPE 2.0f
unsigned khdays_native3d_nx_layers;
extern int khdays_switch_ab_turn(void); /* compose2d_deko3d.c: lever_turn's bit 0 (the flip) */
/* depth_prepass's window: the solid draws pre-passed, the frames it ran in, of the frames recorded */
static unsigned n3_prepassed, n3_prepass_frames, n3_prepass_window;

static const DkImageFormat formats[TARGETS] = {DkImageFormat_RGBA8_Unorm, DkImageFormat_RGBA8_Unorm,
                                               DkImageFormat_RGBA8_Unorm, DkImageFormat_RGBA8_Unorm,
                                               DkImageFormat_RGBA8_Unorm, DkImageFormat_R32_Float};
static const int target_output[TARGETS] = {0, OUT_FIRST, OUT_FOG, OUT_IDS, 0, OUT_DEPTH};

enum { SHADERS_POLYGON, SHADERS_POLYGON_Z, SHADERS_REAR, SHADERS_EARLY, SHADERS_HD, SHADERS_HD_EARLY, SHADERS_DS, SHADERS_DS_EARLY,
       SHADERS_DS_RR, SHADERS_DS_RR_EARLY, SHADERS_DS_CC, SHADERS_DS_CC_EARLY, SHADERS_HD_HW, SHADERS_HD_HW_EARLY,
       SHADERS_HD_HW_WHOLE,
       SHADERS_COUNT };

/* What a draw's key binds: gpu_native3d.c's pipeline, as deko3d's states. */
typedef struct State {
    DkDepthStencilState depth;
    DkBlendState blend[TARGETS];
    DkColorState color;
    DkColorWriteState write;
    uint8_t write_mask, compare_mask; /* the stencil's */
    int shaders;
    int bias; /* 1 hd_zcull: the "equal" test's 0x200 nearer as a depth bias, not the shader's depth; 2 KEY_LAYER's */
} State;

static struct {
    DkDevice device;
    DkMemBlock code, params, images, corners, ds;
    uint32_t corners_bytes;
    uint32_t slots_at; /* the prepared picture's ds slots in the corners' block (native3d_hd.hlsl ds_slots) */
    DkShader vs, ps, ps_z, ps_tex, ps_tex_z, ps_fast, ps_fast_z, ps_probe[4][2], ps_early_z, hd_vs, hd_ps, hd_early_ps, hd_plain_ps[2], ds_ps, ds_early_ps, ds_lean_ps, ds_lean_early_ps, ds_lean_wrap_ps[2][2], ds_decode, rear_vs, rear_ps, pack;
    DkShader hd_hw_vs, hd_hw_ps, hd_hw_early_ps; /* hd_hw_tex: native3d_hd_hw(_early), after every other */
    DkShader depth_only_ps; /* depth_prepass: native3d_depth_only_early (depth_only_ok 0: no pre-pass) */
    int depth_only_ok;
    DkShader hd_hw_whole_ps; /* hd_3d_whole: native3d_hd_hw_whole_early; hw_whole_ok 0: hd_hw_early_ps in its place */
    int hw_whole_ok;
    /* the three above for a picture that writes only the colour and the flags (outputs 0): native3d_hd_hw_lean,
     * _lean_early, _whole_lean_early; with native3d_lean off, or one not loaded, the three above */
    DkShader hd_hw_lean_ps[3];
    int frag_lean_ok, frag_lean; /* loaded; this picture's (tt_test turns it) */
    int hd_hw_ok;
    DkShader pack_dyn[3]; /* dyn_res: the pack growing the shrunk draws back: bilinear, FSR EASU, sharp unsharp */
    int pack_dyn_ok;      /* all three loaded */
    DkShader pack_lean;   /* native3d_lean: native3d_pack_lean.comp.glsl, after every other */
    int pack_lean_ok;
    int lean;             /* the prepared picture's: solid draws unblended, the stencil wipes cleared */
    int depth_read;       /* its pack reads the depth buffer: raster3d.comp's marks need the depth, no target holds it */
    int full_only;        /* the prepared picture's draws need the whole target (dyn_res: edges, a wireframe, the clear image) */
    int dyn_drawn;        /* the recorded picture's draws shrunk (dyn_res) */
    DkImage target[TARGETS], depth;
    DkImageView target_view[TARGETS], depth_view;
    int max_width, max_height;
    int outputs; /* the prepared picture's OUT_* */
    int texels;  /* the recorded picture reads the replacements through the texture cache (ps_tex, ps_tex_z) */
    int fast;    /* and the DS's textures too (hd_3d_cache: ps_fast, ps_fast_z) */
    int early;   /* hd_3d_early: two-pass polygons' translucent draws tested before shading (ps_early_z) */
    int slim;    /* hd_3d_slim: KEY_HD's polygons drawn by native3d_hd.hlsl */
    int slim_ds; /* hd_3d_slim_ds: KEY_DS's drawn by native3d_ds_slim.hlsl */
    int split;   /* hd_3d_split: 1 the HD shader's polygons plain, 2 the DS slim shader's, 3 the rest's (ps_fast), 4 no second
                  * (translucent) draws, 5 all plain; 0 real */
    int probe;   /* hd_3d_probe: ps_probe's (1 plain, 2 no textures, 3 the DS's textures), 0 the real ones */
    KhClearSkip clear_skip; /* clear_skip: the armed clear */
    uint32_t clear_frames;
    uint64_t clear_logged_skipped, clear_logged_sent;
} n3;

static uint32_t *corners;
static uint32_t corner_count, corner_room;
static Draw *draws;
static int draw_count, draw_room;
static int *run;
static int run_count, run_room;
static int run_opaque_key, run_translucent_key;
static uint8_t run_opaque_reference, run_translucent_reference;

/* gpu3d_probe (gpu3d_probe.h): the prepared picture's counts, the recorded one's segments and counts (read back by
 * khdays_native3d_nx_probe_collect), the timestamps' block and the 5 s window */
static struct {
    int on;          /* the prepared picture's (settings' gpu3d_probe, the block made) */
    int recorded;    /* a recorded picture's stamps await their collect */
    uint32_t skip;   /* PROBE3D_SKIP bits (probe_skip_*) */
    DkMemBlock block;
    Probe3dCounts counts, inflight;
    Probe3dSegments segments;
    Probe3dTexSeen tex;
    Probe3dWindow window;
    uint64_t at;
} probe;

/* occl_probe (occl_probe.h): the one probe frame in OCCL_PERIOD. `on` is the prepared picture's (set in prepare, so the
 * mod draws are told apart); the queries are recorded in the draw loop and read back at khdays_native3d_nx_occl_collect. */
static struct {
    OcclSampler sampler;
    int on;           /* the prepared picture is the probe frame */
    int recorded;     /* its queries await their collect */
    DkMemBlock block;
    OcclQuery q[OCCL_MAX_QUERIES];
    int count;
    uint32_t unqueried;
    uint32_t frame_no;
} occl;

static void close_nx(void)
{
    DkMemBlock *blocks[] = {&n3.code, &n3.params, &n3.images, &n3.corners, &n3.ds};
    for (unsigned i = 0; i < sizeof(blocks) / sizeof(blocks[0]); ++i) {
        if (*blocks[i] != NULL) {
            khdays_nx_free_block(*blocks[i]);
            *blocks[i] = NULL;
        }
    }
    n3.corners_bytes = 0;
}

/* The corners' block, grown to hold `bytes` (made again, larger, when it does not). */
static int corners_room(uint32_t bytes)
{
    if (bytes <= n3.corners_bytes) {
        return 1;
    }
    if (n3.corners != NULL) {
        khdays_nx_free_block(n3.corners);
    }
    n3.corners_bytes = ALIGN(bytes + bytes / 2, DK_MEMBLOCK_ALIGNMENT);
    n3.corners = khdays_nx_make_block(n3.device, n3.corners_bytes,
                                      DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    if (n3.corners == NULL) {
        n3.corners_bytes = 0;
        return 0;
    }
    return 1;
}

int khdays_native3d_nx_open(DkDevice device, int max_width, int max_height, DkImageDescriptor *descriptors)
{
    const unsigned code_bytes = native3d_vert_dksh_size + native3d_frag_dksh_size + native3d_z_frag_dksh_size +
                                native3d_rear_vert_dksh_size + native3d_rear_frag_dksh_size +
                                native3d_pack_comp_dksh_size + native3d_pack_lean_comp_dksh_size + native3d_tex_frag_dksh_size +
                                native3d_tex_z_frag_dksh_size + native3d_fast_frag_dksh_size +
                                native3d_fast_z_frag_dksh_size + native3d_floor_frag_dksh_size +
                                native3d_floor_z_frag_dksh_size + native3d_notex_frag_dksh_size +
                                native3d_notex_z_frag_dksh_size + native3d_ds_frag_dksh_size + native3d_ds_z_frag_dksh_size +
                                native3d_early_z_frag_dksh_size + native3d_hd_vert_dksh_size +
                                native3d_hd_frag_dksh_size + native3d_hd_early_frag_dksh_size +
                                native3d_hd_plain_frag_dksh_size + native3d_hd_plain_early_frag_dksh_size +
                                native3d_ds_slim_frag_dksh_size + native3d_ds_slim_early_frag_dksh_size +
                                native3d_ds_lean_frag_dksh_size + native3d_ds_lean_early_frag_dksh_size +
                                native3d_ds_lean_rr_frag_dksh_size + native3d_ds_lean_rr_early_frag_dksh_size +
                                native3d_ds_lean_cc_frag_dksh_size + native3d_ds_lean_cc_early_frag_dksh_size +
                                native3d_ds_decode_comp_dksh_size + native3d_pack_dyn_comp_dksh_size +
                                native3d_pack_dyn_easu_comp_dksh_size + native3d_pack_dyn_sharp_comp_dksh_size +
                                native3d_hd_hw_vert_dksh_size +
                                native3d_hd_hw_frag_dksh_size + native3d_hd_hw_early_frag_dksh_size +
                                native3d_hd_hw_whole_early_frag_dksh_size + native3d_depth_only_early_frag_dksh_size +
                                native3d_hd_hw_lean_frag_dksh_size + native3d_hd_hw_lean_early_frag_dksh_size +
                                native3d_hd_hw_whole_lean_early_frag_dksh_size +
                                42u * DK_SHADER_CODE_ALIGNMENT;
    DkImageLayoutMaker maker;
    DkImageLayout layout[TARGETS + 1];
    uint32_t offset[TARGETS + 1], at = 0, code_at = 0;
    n3.device = device;
    kh_cs_reset(&n3.clear_skip); /* new targets: nothing is cleared yet */
    n3.max_width = max_width;
    n3.max_height = max_height;
    n3.code = khdays_nx_make_code_block(device, code_bytes, 45,
                                   DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code);
    n3.params = khdays_nx_make_block(device, PARAMS_BYTES, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    /* the per-frame lists at a DS frame's worst (2048 polygons) so the render thread never reallocs mid-play
     * (they double from there on demand, as before) */
    if (draws == NULL && (draws = (Draw *)malloc(2048u * sizeof(Draw))) != NULL) {
        draw_room = 2048;
    }
    if (run == NULL && (run = (int *)malloc(2048u * sizeof(int))) != NULL) {
        run_room = 2048;
    }
    if (n3.code == NULL || n3.params == NULL || !corners_room(1u << 16) ||
        !khdays_nx_load_shader(n3.code, native3d_vert_dksh, native3d_vert_dksh_size, &n3.vs, &code_at) ||
        !khdays_nx_load_shader(n3.code, native3d_frag_dksh, native3d_frag_dksh_size, &n3.ps, &code_at) ||
        !khdays_nx_load_shader(n3.code, native3d_z_frag_dksh, native3d_z_frag_dksh_size, &n3.ps_z, &code_at) ||
        !khdays_nx_load_shader(n3.code, native3d_tex_frag_dksh, native3d_tex_frag_dksh_size, &n3.ps_tex, &code_at) ||
        !khdays_nx_load_shader(n3.code, native3d_tex_z_frag_dksh, native3d_tex_z_frag_dksh_size, &n3.ps_tex_z,
                               &code_at) ||
        !khdays_nx_load_shader(n3.code, native3d_fast_frag_dksh, native3d_fast_frag_dksh_size, &n3.ps_fast,
                               &code_at) ||
        !khdays_nx_load_shader(n3.code, native3d_fast_z_frag_dksh, native3d_fast_z_frag_dksh_size, &n3.ps_fast_z,
                               &code_at) ||
        !khdays_nx_load_shader(n3.code, native3d_floor_frag_dksh, native3d_floor_frag_dksh_size, &n3.ps_probe[1][0],
                               &code_at) ||
        !khdays_nx_load_shader(n3.code, native3d_floor_z_frag_dksh, native3d_floor_z_frag_dksh_size, &n3.ps_probe[1][1],
                               &code_at) ||
        !khdays_nx_load_shader(n3.code, native3d_notex_frag_dksh, native3d_notex_frag_dksh_size, &n3.ps_probe[2][0],
                               &code_at) ||
        !khdays_nx_load_shader(n3.code, native3d_notex_z_frag_dksh, native3d_notex_z_frag_dksh_size,
                               &n3.ps_probe[2][1], &code_at) ||
        !khdays_nx_load_shader(n3.code, native3d_ds_frag_dksh, native3d_ds_frag_dksh_size, &n3.ps_probe[3][0],
                               &code_at) ||
        !khdays_nx_load_shader(n3.code, native3d_ds_z_frag_dksh, native3d_ds_z_frag_dksh_size, &n3.ps_probe[3][1],
                               &code_at) ||
        !khdays_nx_load_shader(n3.code, native3d_early_z_frag_dksh, native3d_early_z_frag_dksh_size, &n3.ps_early_z,
                               &code_at) ||
        !khdays_nx_load_shader(n3.code, native3d_hd_vert_dksh, native3d_hd_vert_dksh_size, &n3.hd_vs, &code_at) ||
        !khdays_nx_load_shader(n3.code, native3d_hd_frag_dksh, native3d_hd_frag_dksh_size, &n3.hd_ps, &code_at) ||
        !khdays_nx_load_shader(n3.code, native3d_hd_early_frag_dksh, native3d_hd_early_frag_dksh_size,
                               &n3.hd_early_ps, &code_at) ||
        !khdays_nx_load_shader(n3.code, native3d_hd_plain_frag_dksh, native3d_hd_plain_frag_dksh_size,
                               &n3.hd_plain_ps[0], &code_at) ||
        !khdays_nx_load_shader(n3.code, native3d_hd_plain_early_frag_dksh, native3d_hd_plain_early_frag_dksh_size,
                               &n3.hd_plain_ps[1], &code_at) ||
        !khdays_nx_load_shader(n3.code, native3d_ds_slim_frag_dksh, native3d_ds_slim_frag_dksh_size, &n3.ds_ps,
                               &code_at) ||
        !khdays_nx_load_shader(n3.code, native3d_ds_slim_early_frag_dksh, native3d_ds_slim_early_frag_dksh_size,
                               &n3.ds_early_ps, &code_at) ||
        !khdays_nx_load_shader(n3.code, native3d_ds_lean_frag_dksh, native3d_ds_lean_frag_dksh_size, &n3.ds_lean_ps,
                               &code_at) ||
        !khdays_nx_load_shader(n3.code, native3d_ds_lean_early_frag_dksh, native3d_ds_lean_early_frag_dksh_size,
                               &n3.ds_lean_early_ps, &code_at) ||
        !khdays_nx_load_shader(n3.code, native3d_ds_lean_rr_frag_dksh, native3d_ds_lean_rr_frag_dksh_size,
                               &n3.ds_lean_wrap_ps[0][0], &code_at) ||
        !khdays_nx_load_shader(n3.code, native3d_ds_lean_rr_early_frag_dksh, native3d_ds_lean_rr_early_frag_dksh_size,
                               &n3.ds_lean_wrap_ps[0][1], &code_at) ||
        !khdays_nx_load_shader(n3.code, native3d_ds_lean_cc_frag_dksh, native3d_ds_lean_cc_frag_dksh_size,
                               &n3.ds_lean_wrap_ps[1][0], &code_at) ||
        !khdays_nx_load_shader(n3.code, native3d_ds_lean_cc_early_frag_dksh, native3d_ds_lean_cc_early_frag_dksh_size,
                               &n3.ds_lean_wrap_ps[1][1], &code_at) ||
        !khdays_nx_load_shader(n3.code, native3d_ds_decode_comp_dksh, native3d_ds_decode_comp_dksh_size,
                               &n3.ds_decode, &code_at) ||
        !khdays_nx_load_shader(n3.code, native3d_rear_vert_dksh, native3d_rear_vert_dksh_size, &n3.rear_vs,
                               &code_at) ||
        !khdays_nx_load_shader(n3.code, native3d_rear_frag_dksh, native3d_rear_frag_dksh_size, &n3.rear_ps,
                               &code_at) ||
        !khdays_nx_load_shader(n3.code, native3d_pack_comp_dksh, native3d_pack_comp_dksh_size, &n3.pack,
                               &code_at)) {
        close_nx();
        return 0;
    }
    /* dyn_res's packs, after every other (their place moves none): without them the draws always cover the target */
    n3.pack_dyn_ok = khdays_nx_load_shader(n3.code, native3d_pack_dyn_comp_dksh, native3d_pack_dyn_comp_dksh_size,
                                           &n3.pack_dyn[0], &code_at) &&
                     khdays_nx_load_shader(n3.code, native3d_pack_dyn_easu_comp_dksh,
                                           native3d_pack_dyn_easu_comp_dksh_size, &n3.pack_dyn[1], &code_at) &&
                     khdays_nx_load_shader(n3.code, native3d_pack_dyn_sharp_comp_dksh,
                                           native3d_pack_dyn_sharp_comp_dksh_size, &n3.pack_dyn[2], &code_at);
    /* hd_hw_tex's, after those (their place moves none): without them every HD polygon reads in software */
    n3.hd_hw_ok = khdays_nx_load_shader(n3.code, native3d_hd_hw_vert_dksh, native3d_hd_hw_vert_dksh_size, &n3.hd_hw_vs,
                                        &code_at) &&
                  khdays_nx_load_shader(n3.code, native3d_hd_hw_frag_dksh, native3d_hd_hw_frag_dksh_size, &n3.hd_hw_ps,
                                        &code_at) &&
                  khdays_nx_load_shader(n3.code, native3d_hd_hw_early_frag_dksh, native3d_hd_hw_early_frag_dksh_size,
                                        &n3.hd_hw_early_ps, &code_at);
    n3.hw_whole_ok = khdays_nx_load_shader(n3.code, native3d_hd_hw_whole_early_frag_dksh,
                                           native3d_hd_hw_whole_early_frag_dksh_size, &n3.hd_hw_whole_ps, &code_at);
    n3.frag_lean_ok = khdays_nx_load_shader(n3.code, native3d_hd_hw_lean_frag_dksh, native3d_hd_hw_lean_frag_dksh_size,
                                            &n3.hd_hw_lean_ps[0], &code_at) &&
                      khdays_nx_load_shader(n3.code, native3d_hd_hw_lean_early_frag_dksh,
                                            native3d_hd_hw_lean_early_frag_dksh_size, &n3.hd_hw_lean_ps[1], &code_at) &&
                      khdays_nx_load_shader(n3.code, native3d_hd_hw_whole_lean_early_frag_dksh,
                                            native3d_hd_hw_whole_lean_early_frag_dksh_size, &n3.hd_hw_lean_ps[2], &code_at);
    n3.depth_only_ok = khdays_nx_load_shader(n3.code, native3d_depth_only_early_frag_dksh, native3d_depth_only_early_frag_dksh_size,
                                             &n3.depth_only_ps, &code_at);
    n3.pack_lean_ok = khdays_nx_load_shader(n3.code, native3d_pack_lean_comp_dksh, native3d_pack_lean_comp_dksh_size,
                                            &n3.pack_lean, &code_at);
    /* the six targets, drawn into and read by the pack, and the depth and stencil */
    for (int i = 0; i <= TARGETS; ++i) {
        dkImageLayoutMakerDefaults(&maker, device);
        /* hw_compress: the depth always; the colour targets are bound as compute images (load/store): plain */
        maker.flags = i < TARGETS ? khdays_hwc_flags(DkImageFlags_UsageRender | DkImageFlags_UsageLoadStore,
                                                     DkImageFlags_HwCompression, khdays_switch_settings()->hw_compress,
                                                     HWC_LOADSTORE)
                      : khdays_native3d_nx_zcull()
                          ? DkImageFlags_UsageRender | DkImageFlags_HwCompression
                          : khdays_hwc_flags(DkImageFlags_UsageRender, DkImageFlags_HwCompression,
                                             khdays_switch_settings()->hw_compress, HWC_DEPTH);
        /* hd_depth24: the DS's 24-bit depth in the GPU's own 32-bit depth and stencil (half the bytes a test,
         * its depth compression and Z-cull); else a float's, 64 bits a pixel */
        maker.format = i < TARGETS                            ? formats[i]
                       : khdays_switch_settings()->hd_depth24 ? DkImageFormat_Z24S8
                                                              : DkImageFormat_ZF32_X24S8;
        maker.dimensions[0] = (uint32_t)max_width;
        maker.dimensions[1] = (uint32_t)max_height;
        dkImageLayoutInitialize(&layout[i], &maker);
        at = ALIGN(at, dkImageLayoutGetAlignment(&layout[i]));
        offset[i] = at;
        at += (uint32_t)dkImageLayoutGetSize(&layout[i]);
    }
    n3.images = khdays_nx_make_block(device, at, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
    if (n3.images == NULL) {
        close_nx();
        return 0;
    }
    for (int i = 0; i < TARGETS; ++i) {
        dkImageInitialize(&n3.target[i], &layout[i], n3.images, offset[i]);
        dkImageViewDefaults(&n3.target_view[i], &n3.target[i]);
        dkImageDescriptorInitialize(&descriptors[i], &n3.target_view[i], true, false);
    }
    dkImageInitialize(&n3.depth, &layout[TARGETS], n3.images, offset[TARGETS]);
    dkImageViewDefaults(&n3.depth_view, &n3.depth);
    dkImageDescriptorInitialize(&descriptors[KHDAYS_NATIVE3D_NX_DEPTH_AT], &n3.depth_view, false, false);
    /* hd_3d_ds_decode's; without it the pixels decode their texels as before */
    n3.ds = khdays_nx_make_block(device, DS_TEXELS_AT + DS_TEXEL_WORDS * 4u,
                                 DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    return 1;
}

DkMemBlock khdays_native3d_nx_ds_texels(uint32_t *offset, uint32_t *words)
{
    *offset = DS_TEXELS_AT;
    *words = DS_TEXEL_WORDS;
    return n3.ds;
}

int khdays_native3d_nx_count(const KhdaysG3dList *list, int32_t hidden, int32_t late)
{
    const int32_t raster3d_only =
        (KHDAYS_G3D_SEQUENCE | KHDAYS_G3D_CLIP | (KHDAYS_G3D_SHADOW_RECEIVER & ~hidden)) & ~late;
    for (int i = 0; i < list->npolys; ++i) {
        if (list->polys[i].flags & raster3d_only) {
            return i;
        }
    }
    return list->npolys;
}

DkGpuAddr khdays_native3d_nx_stamp;
DkGpuAddr khdays_native3d_nx_decode_stamp;

int khdays_native3d_nx_dyn_drawn(void)
{
    return n3.dyn_drawn;
}

int khdays_native3d_nx_full_only(void)
{
    return n3.full_only;
}

int khdays_native3d_nx_draws(void)
{
    return draw_count;
}

/* ---- the states (gpu_native3d.c's polygon_targets, effect_targets, make_full, polygon_pipeline) ---- */

static void blend(DkBlendState *b, DkBlendFactor src, DkBlendFactor dst, DkBlendFactor src_alpha,
                  DkBlendFactor dst_alpha, DkBlendOp alpha_op)
{
    dkBlendStateDefaults(b);
    dkBlendStateSetOps(b, DkBlendOp_Add, alpha_op);
    dkBlendStateSetFactors(b, src, dst, src_alpha, dst_alpha);
}

static void polygon_targets(State *s, int colours, int depth_written, int blending, int out)
{
    for (int i = 0; i < TARGETS; ++i) {
        dkColorWriteStateSetMask(&s->write, (uint32_t)i,
                                 colours && (target_output[i] & ~out) == 0 ? DkColorMask_RGBA : 0);
    }
    blend(&s->blend[0], DkBlendFactor_One, DkBlendFactor_InvSrcAlpha, DkBlendFactor_Zero, DkBlendFactor_InvSrcAlpha,
          DkBlendOp_Add);
    blend(&s->blend[1], DkBlendFactor_InvDstAlpha, DkBlendFactor_One, DkBlendFactor_InvDstAlpha, DkBlendFactor_One,
          DkBlendOp_Add);
    for (int i = 2; i <= 3; ++i) {
        blend(&s->blend[i], DkBlendFactor_SrcAlpha, DkBlendFactor_InvSrcAlpha, DkBlendFactor_One, DkBlendFactor_Zero,
              DkBlendOp_Add);
    }
    blend(&s->blend[4], DkBlendFactor_One, DkBlendFactor_Zero, DkBlendFactor_One, DkBlendFactor_Zero,
          blending ? DkBlendOp_Max : DkBlendOp_Add);
    for (int i = 0; i <= 4; ++i) {
        dkColorStateSetBlendEnable(&s->color, (uint32_t)i, true);
    }
    dkColorWriteStateSetMask(&s->write, 5, colours && depth_written && (out & OUT_DEPTH) ? DkColorMask_R : 0);
}

/* native3d_lean (KEY_SOLID): polygon_targets's results for a pixel whose alpha is 31, without reading what lies there. The
 * colour's blend adds nothing of it (its factor is 1 - 1) and leaves alpha 0, which only the first translucent colour is
 * multiplied by: without that target the alpha is not read, so no blend at all; with it the factors say the 0, and the
 * first colour itself is then multiplied by 0 for good, so it is not written. The rest are plain writes. */
static void solid_targets(State *s, int out)
{
    for (int i = 0; i <= 4; ++i) {
        dkColorStateSetBlendEnable(&s->color, (uint32_t)i, i == 0 && (out & OUT_FIRST));
    }
    blend(&s->blend[0], DkBlendFactor_One, DkBlendFactor_Zero, DkBlendFactor_Zero, DkBlendFactor_Zero, DkBlendOp_Add);
    dkColorWriteStateSetMask(&s->write, 1, 0);
}

static void effect_targets(State *s, int effect, int depth_written, int out)
{
    DkBlendFactor src = DkBlendFactor_One, dst = DkBlendFactor_InvSrcAlpha;
    DkBlendOp op = DkBlendOp_Add;
    for (int i = 0; i < TARGETS; ++i) {
        dkColorWriteStateSetMask(&s->write, (uint32_t)i, 0);
    }
    switch (effect) {
    case EFFECT_ADD: dst = DkBlendFactor_One; break;
    case EFFECT_SUBTRACT:
        dst = DkBlendFactor_One;
        op = DkBlendOp_RevSub;
        break;
    case EFFECT_DARKEN: src = DkBlendFactor_Zero; break;
    case EFFECT_REPLACE: dst = DkBlendFactor_Zero; break;
    default: break;
    }
    if (effect != EFFECT_DEPTH_ONLY) {
        dkColorWriteStateSetMask(&s->write, 0, DkColorMask_RGBA);
        dkColorStateSetBlendEnable(&s->color, 0, true);
        dkBlendStateDefaults(&s->blend[0]);
        dkBlendStateSetOps(&s->blend[0], op, DkBlendOp_Add);
        dkBlendStateSetFactors(&s->blend[0], src, dst, DkBlendFactor_Zero, DkBlendFactor_One);
    }
    dkColorWriteStateSetMask(&s->write, 5, depth_written && (out & OUT_DEPTH) ? DkColorMask_R : 0);
}

static int effect_blend(const KhdaysG3dPolygon *p)
{
    static int said;
    if (p->flags & KHDAYS_G3D_EFFECT_DEPTH_ONLY) {
        return EFFECT_DEPTH_ONLY;
    }
    switch (p->pltt & 0xffu) {
    case 0x44: return EFFECT_ALPHA;
    case 0x48: return EFFECT_ADD;
    case 0x42: return EFFECT_SUBTRACT;
    case 0x46: return EFFECT_DARKEN;
    case 0x88: return EFFECT_REPLACE;
    default:
        if (!said) {
            said = 1;
            log_present("native3d: a KH2 effect's GS blend %02x drawn as 44 (said once)", (unsigned)(p->pltt & 0xffu));
        }
        return EFFECT_ALPHA;
    }
}

static void stencil_ops(State *s, DkCompareOp compare, DkStencilOp pass, DkStencilOp depth_fail)
{
    s->depth.stencilFrontFailOp = s->depth.stencilBackFailOp = DkStencilOp_Keep;
    s->depth.stencilFrontPassOp = s->depth.stencilBackPassOp = pass;
    s->depth.stencilFrontDepthFailOp = s->depth.stencilBackDepthFailOp = depth_fail;
    s->depth.stencilFrontCompareOp = s->depth.stencilBackCompareOp = compare;
}

/* `key`'s state: a polygon's (KEY, EFFECT_KEY), or a whole-target triangle's (CLEAR_*, REAR with `out`). */
static void state_for(int key, int out, State *s)
{
    memset(s, 0, sizeof(*s));
    dkDepthStencilStateDefaults(&s->depth); /* draw-state: depth-target -- n3.depth_view is bound (dkCmdBufBindRenderTargets
                                                 below) and every key sets its own compare/write */
    s->depth.stencilTestEnable = true;
    dkColorStateDefaults(&s->color);
    dkColorWriteStateDefaults(&s->write);
    for (int i = 0; i < TARGETS; ++i) {
        dkBlendStateDefaults(&s->blend[i]);
    }
    s->compare_mask = 0xff;
    s->write_mask = 0x7f;
    if (key < 0) {
        /* the rear plane writes the picture's targets, depth and stencil; a clear only its stencil bit */
        const int clear_bit = key == CLEAR_MASKS ? 0x80 : key == CLEAR_TRANSLUCENT ? 0x40 : 0;
        s->shaders = SHADERS_REAR;
        s->depth.depthCompareOp = DkCompareOp_Always;
        s->depth.depthWriteEnable = clear_bit == 0;
        for (int i = 0; i < TARGETS; ++i) {
            dkColorWriteStateSetMask(&s->write, (uint32_t)i,
                                     clear_bit == 0 && (target_output[i] & ~out) == 0 ? DkColorMask_RGBA : 0);
        }
        if (clear_bit != 0) {
            stencil_ops(s, DkCompareOp_Always, DkStencilOp_Zero, DkStencilOp_Zero);
            s->write_mask = (uint8_t)clear_bit;
        } else {
            stencil_ops(s, DkCompareOp_Always, DkStencilOp_Replace, DkStencilOp_Replace);
            s->write_mask = 0xff;
        }
        return;
    }
    {
        static const DkCompareOp depth_ops[4] = {DkCompareOp_Less, DkCompareOp_Lequal, DkCompareOp_Always,
                                                 DkCompareOp_Always};
        const int compare = key & 3, write = (key >> 2) & 1, rules = (key >> 3) & 7, blending = (key >> 6) & 1;
        const int key_out = (key >> 7) & (OUTPUTS - 1), z = (key >> 11) & 1, effect = (key >> 12) & 15;
        const int hd = z && (key & KEY_HD) != 0 && n3.slim, ds = z && (key & KEY_DS) != 0 && n3.slim_ds;
        /* hd_3d_early: no depth written, so the early tests' writes are the stencil's alone; a pixel discarded
         * there (a clear texel) still takes this polygon's ID, which only a same-ID translucent pixel would see */
        const int early = z && (rules == STENCIL_SECOND || (key & KEY_SECOND) != 0) && !write && effect == EFFECT_NONE && n3.early;
        /* hd_3d_whole: a solid polygon's opaque draw (no pixel of it is ever discarded, so testing before shading
         * writes the same depth and stencil): what lies behind a nearer one is not shaded */
        const int whole = hd && (key & KEY_WHOLE) != 0 && rules == STENCIL_OPAQUE && write && effect == EFFECT_NONE && n3.early;
        s->shaders = whole ? ((key & KEY_HW) ? SHADERS_HD_HW_WHOLE : SHADERS_HD_EARLY)
                     : hd && (key & KEY_HW) ? (early ? SHADERS_HD_HW_EARLY : SHADERS_HD_HW)
                     : hd ? (early ? SHADERS_HD_EARLY : SHADERS_HD)
                     : ds && (key & KEY_WRAP_REPEAT) ? (early ? SHADERS_DS_RR_EARLY : SHADERS_DS_RR)
                     : ds && (key & KEY_WRAP_CLAMP)  ? (early ? SHADERS_DS_CC_EARLY : SHADERS_DS_CC)
                     : ds ? (early ? SHADERS_DS_EARLY : SHADERS_DS)
                     : early ? SHADERS_EARLY
                     : z     ? SHADERS_POLYGON_Z
                             : SHADERS_POLYGON;
        s->bias = !z ? 0 : compare == DEPTH_EQUAL ? 1 : (key & KEY_LAYER) ? 2 : 0;
        s->depth.depthCompareOp = depth_ops[compare];
        s->depth.depthWriteEnable = write != 0;
        switch (rules) {
        case STENCIL_SAME_ID:
        case STENCIL_SECOND:
            stencil_ops(s, DkCompareOp_NotEqual, DkStencilOp_Replace, DkStencilOp_Keep);
            s->compare_mask = 0x7f;
            break;
        case STENCIL_MASK:
            stencil_ops(s, DkCompareOp_Always, DkStencilOp_Keep, DkStencilOp_Replace);
            s->write_mask = 0x80;
            break;
        case STENCIL_SHADOW_PRE:
            stencil_ops(s, DkCompareOp_Equal, DkStencilOp_Zero, DkStencilOp_Keep);
            s->compare_mask = 0xbf;
            s->write_mask = 0x80;
            break;
        case STENCIL_SHADOW:
            stencil_ops(s, DkCompareOp_Equal, DkStencilOp_Replace, DkStencilOp_Keep);
            s->compare_mask = 0x80;
            break;
        case STENCIL_EFFECT:
            stencil_ops(s, DkCompareOp_Always, DkStencilOp_Keep, DkStencilOp_Keep);
            s->write_mask = 0;
            break;
        default:
            stencil_ops(s, DkCompareOp_Always, DkStencilOp_Replace, DkStencilOp_Keep);
            break;
        }
        if (effect != EFFECT_NONE) {
            effect_targets(s, effect, write, key_out);
        } else {
            polygon_targets(s, rules != STENCIL_MASK && rules != STENCIL_SHADOW_PRE, write, blending, key_out);
            if (key & KEY_SOLID) {
                solid_targets(s, key_out);
            }
        }
    }
}

/* ---- the draws (gpu_native3d.c's, word for word) ---- */

/* the line of the last native picture's failure (raster3d_deko3d.c logs it with how many failed) */
int khdays_native3d_nx_fail_line;
static int fail_here(int line)
{
    khdays_native3d_nx_fail_line = line;
    return 0;
}

static int corners_for(uint32_t more)
{
    if (corner_count + more > corner_room) {
        const uint32_t room = (corner_count + more) * 2u;
        uint32_t *grown = (uint32_t *)realloc(corners, (size_t)room * 2u * sizeof(uint32_t));
        if (grown == NULL) {
            return fail_here(__LINE__);
        }
        corners = grown;
        corner_room = room;
    }
    return 1;
}

static Draw *new_draw(int key, uint8_t reference, int alone, int skinned)
{
    Draw *d;
    if (draw_count == draw_room) {
        const int room = draw_room > 0 ? draw_room * 2 : 256;
        Draw *grown = (Draw *)realloc(draws, (size_t)room * sizeof(Draw));
        if (grown == NULL) {
            return fail_here(__LINE__), (Draw *)NULL;
        }
        draws = grown;
        draw_room = room;
    }
    d = &draws[draw_count++];
    d->first = corner_count;
    d->count = 0;
    d->key = key;
    d->reference = reference;
    d->alone = (uint8_t)alone;
    d->skinned = (uint8_t)skinned;
    d->mod = 0;
    d->zmin = 1e30f; /* gpu_front_to_back: the first polygon added sets it (a clear's stays: never sorted) */
    return d;
}

enum { PIXELS_ALL, PIXELS_OPAQUE, PIXELS_TRANSLUCENT };

static int add_polygon(const KhdaysG3dList *list, const KhdaysG3dPolygon *p, int index, int pixels, int key,
                       uint8_t reference, int alone)
{
    const int skinned = (p->flags & KHDAYS_G3D_SKINNED) != 0;
    /* a skinned record is a run of whole triangles (gpu_skin_runs: count 3 x its triangles), the others a fan */
    const uint32_t n = skinned ? (uint32_t)p->count : 3u * (uint32_t)(p->count - 2),
                   word = (uint32_t)index | (uint32_t)pixels << 30;
    const int mod = (probe.on || occl.on) && (p->flags & KHDAYS_G3D_MOD) != 0;
    Draw *d = draw_count > 0 ? &draws[draw_count - 1] : NULL;
    if (!corners_for(n)) {
        return fail_here(__LINE__);
    }
    if (d == NULL || d->key != key || d->reference != reference || d->alone || alone || d->skinned != skinned ||
        d->mod != mod) {
        d = new_draw(key, reference, alone, skinned);
        if (d == NULL) {
            return fail_here(__LINE__);
        }
        d->mod = (uint8_t)mod;
    }
    if (probe.on) {
        const int g = khdays_probe3d_group(key, skinned, mod);
        uint32_t bytes, width, height;
        ++probe.counts.polys[g];
        probe.counts.verts[g] += (uint32_t)p->count;
        if (p->replacement >= 0 && ((p->tex >> 26) & 7u) != 0u &&
            khdays_probe3d_tex_first(&probe.tex, (uint32_t)p->replacement)) {
            const int format = khdays_hd_nx_footprint((uint32_t)p->replacement, &bytes, &width, &height);
            if (format != 0) {
                khdays_probe3d_tex_add(&probe.counts, khdays_probe3d_tex_class(format), bytes, width, height);
            }
        }
    }
    if (!skinned) {
        /* gpu_front_to_back: the draw's nearest corner (z / w, the GPU's depth of it before the test);
         * a skinned draw's rows are the kernel's, not read here, so it is never sorted */
        for (int k = 0; k < p->count; ++k) {
            const float z = list->verts[p->first + k].z;
            if (z < d->zmin) {
                d->zmin = z;
            }
        }
    }
    if (skinned) {
        uint32_t *c = corners + 2u * corner_count;
        for (uint32_t k = 0; k < n; ++k) {
            c[2u * k] = (uint32_t)p->first + k;
            c[2u * k + 1u] = word;
        }
        corner_count += n;
        d->count += n;
        return 1;
    }
    for (int k = 1; k + 1 < p->count; ++k) {
        uint32_t *c = corners + 2u * corner_count;
        c[0] = (uint32_t)p->first;
        c[1] = word;
        c[2] = (uint32_t)(p->first + k);
        c[3] = word;
        c[4] = (uint32_t)(p->first + k + 1);
        c[5] = word;
        corner_count += 3u;
    }
    d->count += n;
    return 1;
}

int khdays_native3d_nx_zcull(void)
{
    return khdays_switch_settings()->hd_zcull && khdays_switch_settings()->hd_depth24;
}

/* hd_3d_once: whether replacement `id`'s texels are all opaque (alpha 31 in the shader's 5 bits), so a polygon
 * drawing it whole leaves no translucent pixel and needs no second, translucent draw. Found once a picture (the
 * texels never change but for a changing one's, never taken as opaque). */
static uint8_t *opaque_known; /* 0 not looked at, 1 opaque, 2 not, 3 a cut-out (each texel clear or solid) */
static int cutout_now;         /* hd_3d_cutout this picture: a cut-out drawn once (hd_deko3d.c rounds its smaller copies) */
static int once_skin_now;      /* hd_3d_once_skin this picture: skinned polygons' second draws skipped too */
static uint32_t *opaque_version; /* the replacement's version when looked at: looked at again when it changes */
static int opaque_room;
static int said_not; /* the not-opaque replacements logged */
static int rescans;  /* changed replacements looked at again, one forgotten every other frame (a blinking face goes on all session) */
int khdays_native3d_nx_skin_once;
int khdays_native3d_nx_skin_runs;
int khdays_native3d_nx_faint; /* the last picture's polygons without their (empty) opaque draw */
int khdays_native3d_nx_whole; /* hd_3d_whole: the last picture's solid polygons tested before shading */
int khdays_native3d_nx_once;  /* the last picture's polygons drawn once by it (raster3d_deko3d.c's line) */
int khdays_native3d_nx_sorted; /* gpu_front_to_back: the last picture's draws the sort moved to a nearer place */

static uint64_t looked_ticks; /* this picture's looks at new replacements' alpha, and how many (prepare's line) */
static uint32_t looked;

static int opaque_replacement(int32_t id)
{
    const KhdaysTextureReplacement *r;
    int held = 0;
    if (id < 0) {
        return 0;
    }
    if (id >= opaque_room) {
        const int room = id + 256;
        uint8_t *grown = (uint8_t *)realloc(opaque_known, (size_t)room);
        uint32_t *versions;
        if (grown == NULL) {
            return 0;
        }
        opaque_known = grown;
        versions = (uint32_t *)realloc(opaque_version, (size_t)room * sizeof(uint32_t));
        if (versions == NULL) {
            return 0;
        }
        opaque_version = versions;
        memset(grown + opaque_room, 0, (size_t)(room - opaque_room));
        memset(versions + opaque_room, 0, (size_t)(room - opaque_room) * sizeof(uint32_t));
        opaque_room = room;
    }
    if (id >= khdays_textures_replacements()) {
        return 0;
    }
    if (opaque_known[id] != 0 && opaque_version[id] == khdays_textures_version(id)) {
        return opaque_known[id] == 1 || (opaque_known[id] == 3 && cutout_now);
    }
    if (opaque_known[id] != 0 && ++rescans > 64) {
        return 0; /* a texture that keeps changing: not looked at again and again (a megapixel's scan each) */
    }
    if (khdays_textures_evicted(id) && khdays_textures_try_resident(id) != 1) {
        return 0; /* hd_tex_ram_mb: freed texels are being read again on core 3 (or lost): not looked at, asked again next
                   * frame (nothing is remembered, so the scan runs once they are back) */
    }
    const int was_known = opaque_known[id];
    opaque_known[id] = 2;
    opaque_version[id] = khdays_textures_version(id);
    r = khdays_textures_replacement(id);
    held = khdays_textures_version(id) == 0; /* a changing one stays as it was: unlocked (its writer would wait the scan) */
    if (held) {
        khdays_textures_read_begin(id); /* hd_tex_ram_mb: freed texels read again, and kept while scanned */
    }
    if (r == NULL || r->rgba == NULL || r->width < 1 || r->height < 1 ||
        (r->info & (KHDAYS_REPLACEMENT_INDEXED | KHDAYS_REPLACEMENT_TILES | KHDAYS_REPLACEMENT_BITMAP)) != 0u) {
        if (said_not < 8) {
            ++said_not;
            log_present("native3d: hd_3d_once: replacement %d not looked at: %s, %dx%d, info 0x%x, version %u", (int)id,
                        r == NULL ? "none" : r->rgba == NULL ? "no texels in memory" : "its kind or size", r ? r->width : 0,
                        r ? r->height : 0, r ? (unsigned)r->info : 0u, (unsigned)khdays_textures_version(id));
        }
        if (held) {
            khdays_textures_read_end(id);
        }
        return 0;
    }
    if ((r->info & (KHDAYS_REPLACEMENT_BC1 | KHDAYS_REPLACEMENT_BC3)) == 0u && was_known == 2) {
        /* a changed picture that was not solid: solid now or not, no slower look at it (one AND over the texels: alpha
         * 248 and up is 31 in 5 bits) */
        const size_t n = (size_t)r->width * (size_t)r->height;
        uint32_t all = 0xffffffffu;
        for (size_t k = 0; k < n; ++k) {
            all &= r->rgba[k];
        }
        opaque_known[id] = all >= 0xf8000000u ? KHDAYS_ALPHA_SOLID : KHDAYS_ALPHA_MIXED;
        if (held) {
            khdays_textures_read_end(id);
        }
        return opaque_known[id] == 1;
    }
    {
        /* alpha_kind.h: 1 solid, 2 mixed, 3 a cut-out (noted whatever hd_3d_cutout, used only when it is on). A block
         * compressed picture is answered by its blocks: a room's first picture asks for a hundred, and each texel's
         * alpha decoded held it for 220-330 ms. BC3 is never a cut-out: its smaller copies keep bc_encode's averaged
         * alpha (hd_deko3d.c rounds an RGBA8 picture's only), so drawn once its far texels with in-between alpha
         * would drop out instead of blending in a second draw */
        const uint64_t look_at = armGetSystemTick();
        const uint32_t w = (uint32_t)r->width, h = (uint32_t)r->height;
        opaque_known[id] = (uint8_t)((r->info & KHDAYS_REPLACEMENT_BC1) != 0u   ? khdays_alpha_kind_bc1(r->rgba, w, h)
                                     : (r->info & KHDAYS_REPLACEMENT_BC3) != 0u ? khdays_alpha_kind_bc3(r->rgba, w, h)
                                                                                : khdays_alpha_kind_rgba(r->rgba, (size_t)w * h));
        looked_ticks += armGetSystemTick() - look_at;
        ++looked;
        if (opaque_known[id] == KHDAYS_ALPHA_MIXED && said_not < 8) {
            ++said_not;
            log_present("native3d: hd_3d_once: replacement %d %dx%d info 0x%x version %u has translucent texels", (int)id,
                        r->width, r->height, (unsigned)r->info, (unsigned)opaque_version[id]);
        }
    }
    if (held) {
        khdays_textures_read_end(id);
    }
    return opaque_known[id] == 1 || (opaque_known[id] == 3 && cutout_now);
}

/* hd_3d_whole: whether every texel of replacement `id` is solid, a cut-out's clear ones not among them (only after
 * opaque_replacement looked at it as it is now) */
static int whole_replacement(int32_t id)
{
    return id >= 0 && id < opaque_room && opaque_known[id] == 1 && opaque_version[id] == khdays_textures_version(id);
}

/* hd_3d_once with the DS's own textures: a texture of format 1 (A3I5) or 6 (A5I3) whose texels are each
 * clear or whole (alpha 0 or 31: a clear one is not drawn either way, smoothing keeps the nearest texel's alpha),
 * looked at once a picture (the texture slots change between pictures) */
#define DS_KNOWN 64
static const uint8_t *frame_tex;
static uint32_t ds_known_key[DS_KNOWN];
static uint8_t ds_known_opaque[DS_KNOWN];
static int ds_known_count;
int khdays_native3d_nx_runs;
/* why a two-pass polygon was drawn twice (raster3d_deko3d.c logs and clears them): see enum below */
unsigned khdays_native3d_nx_why[NX_WHY_COUNT];
unsigned khdays_native3d_nx_slim[NX_SLIM_COUNT];
uint32_t khdays_native3d_nx_why_tex; /* the last DS texture found with in-between alpha */
static int ds_why; /* ds_texture_whole's reason when it says no */

static int ds_texture_whole(uint32_t tex)
{
    const uint32_t key = tex & 0x1fffffffu, format = (tex >> 26) & 7u;
    const uint32_t base = (tex & 0xffffu) * 8u, w = 8u << ((tex >> 20) & 7u), h = 8u << ((tex >> 23) & 7u);
    const uint8_t clear = 0, whole = format == 1u ? 7u : 31u;
    const int shift = format == 1u ? 5 : 3;
    int opaque = 1;
    ds_why = NX_WHY_DS_BIG;
    if (frame_tex == NULL || (format != 1u && format != 6u) || w * h > 256u * 256u) {
        return 0;
    }
    ds_why = NX_WHY_DS_ALPHA;
    for (int k = 0; k < ds_known_count; ++k) {
        if (ds_known_key[k] == key) {
            return ds_known_opaque[k];
        }
    }
    if (ds_known_count >= DS_KNOWN) {
        ds_why = NX_WHY_DS_FULL;
    }
    for (uint32_t i = 0; i < w * h && opaque; ++i) {
        const uint8_t a = (uint8_t)(frame_tex[(base + i) & 0x7ffffu] >> shift);
        opaque = a == clear || a == whole;
    }
    if (ds_known_count < DS_KNOWN) {
        ds_known_key[ds_known_count] = key;
        ds_known_opaque[ds_known_count++] = (uint8_t)opaque;
    }
    if (!opaque) {
        khdays_native3d_nx_why_tex = tex;
    }
    return opaque;
}

/* Whether a two-pass polygon (opaque pixels, then translucent) leaves no translucent pixel: its alpha
 * (g3d_polygon.hlsli polygon_color) 0 or 31 at every pixel, so its second draw draws nothing. */
static int no_translucent_pixels(const KhdaysG3dList *list, const KhdaysG3dPolygon *p, int textured, uint32_t format,
                                 uint32_t mode)
{
    if (p->flags & KHDAYS_G3D_MOD) {
        /* a mod's vertex alpha scales the polygon's: whole only at all its corners (31 a + 0.5 >= 31) */
        for (int k = 0; k < p->count; ++k) {
            if (list->verts[p->first + k].a < 30.5f / 31.0f) {
                ++khdays_native3d_nx_why[NX_WHY_MOD_ALPHA];
                return 0;
            }
        }
    }
    if (!textured || mode == 1u) {
        return 1; /* no texture, or a decal: the polygon's own alpha, 31 */
    }
    if (p->replacement >= 0) {
        if (!opaque_replacement(p->replacement)) { /* smoothed and smaller copies blend alpha: all whole */
            ++khdays_native3d_nx_why[NX_WHY_REPLACEMENT];
            return 0;
        }
        return 1;
    }
    if (format == 1u || format == 6u) {
        if (!ds_texture_whole(p->tex)) {
            ++khdays_native3d_nx_why[ds_why];
            return 0;
        }
        return 1;
    }
    return 1; /* the other formats' texels are clear or whole */
}

/* hd_layer_bias: whether mod polygon p is a blend layer -- its material's alpha below whole or a corner's vertex alpha
 * (no_translucent_pixels' test): a layer laid over a floor, faded in by its corners as KH2's maps blend ground */
static int blend_layer(const KhdaysG3dList *list, const KhdaysG3dPolygon *p, uint32_t alpha)
{
    if ((p->flags & KHDAYS_G3D_MOD) == 0 || (p->flags & KHDAYS_G3D_EFFECT) != 0 || p->first < 0 ||
        p->count < 1 || p->first > list->nverts - p->count) {
        return 0;
    }
    if (alpha < 31u) {
        return 1;
    }
    for (int k = 0; k < p->count; ++k) {
        if (list->verts[p->first + k].a < 30.5f / 31.0f) {
            return 1;
        }
    }
    return 0;
}

/* a run's polygon (its index) whose texture is all opaque (hd_3d_once): no translucent draw */
#define RUN_ONCE 0x40000000
/* and one with no clear pixel either (hd_3d_whole): its opaque draw is KEY_WHOLE's */
#define RUN_WHOLE 0x20000000
/* and one no pixel of which is whole: no opaque draw (khdays_native3d_faint_skin) */
#define RUN_FAINT 0x10000000
#define RUN_FLAGS (RUN_ONCE | RUN_WHOLE | RUN_FAINT)
static int whole_now;       /* hd_3d_whole this picture */
static int hw_now;          /* hd_hw_tex this picture: KEY_HD polygons with an image keyed KEY_HW (frame->hw_tex) */
extern void khdays_onescreen_switch_diag(int out[16]); /* onescreen_switch.c: the last composition's choices */
static uint32_t hw_polys_last[2]; /* blackdiag: the picture before's */
static uint32_t hw_polys[2]; /* hd_hw_tex: this picture's HD polygons by the software read [0] and the images [1] */
static int wrap_now;        /* hd_3d_ds_wrap this picture: KEY_DS polygons keyed by their wrap (frame->ds_wrap) */
static int no_second_draws; /* hd_3d_split's kind 4: a test of the second draws' cost (wrong edges) */

static int flush_run(const KhdaysG3dList *list)
{
    khdays_native3d_nx_runs += run_count;
    for (int k = 0; k < run_count; ++k) {
        const int index = run[k] & ~RUN_FLAGS;
        if (list->polys[index].flags & KHDAYS_G3D_SKINNED) {
            ++khdays_native3d_nx_skin_runs;
            khdays_native3d_nx_skin_once += (run[k] & RUN_ONCE) != 0;
        }
        if (run[k] & RUN_FAINT) {
            ++khdays_native3d_nx_faint;
            continue;
        }
        if (!add_polygon(list, &list->polys[index], index, PIXELS_OPAQUE,
                         run_opaque_key | ((run[k] & RUN_WHOLE) ? KEY_WHOLE : 0), run_opaque_reference, 0)) {
            return fail_here(__LINE__);
        }
    }
    for (int k = 0; k < run_count; ++k) {
        if ((run[k] & RUN_ONCE) || no_second_draws) {
            ++khdays_native3d_nx_once;
            continue;
        }
        const int index = run[k] & ~RUN_FLAGS;
        if (!add_polygon(list, &list->polys[index], index, PIXELS_TRANSLUCENT, run_translucent_key,
                         run_translucent_reference, 0)) {
            return fail_here(__LINE__);
        }
    }
    run_count = 0;
    return 1;
}

static int add_to_run(const KhdaysG3dList *list, int index, int opaque_key, uint8_t opaque_reference,
                      int translucent_key, uint8_t translucent_reference)
{
    if (run_count > 0 &&
        (opaque_key != run_opaque_key || opaque_reference != run_opaque_reference ||
         translucent_key != run_translucent_key || translucent_reference != run_translucent_reference)) {
        if (!flush_run(list)) {
            return fail_here(__LINE__);
        }
    }
    if (run_count == run_room) {
        const int room = run_room > 0 ? run_room * 2 : 64;
        int *grown = (int *)realloc(run, (size_t)room * sizeof(int));
        if (grown == NULL) {
            return fail_here(__LINE__);
        }
        run = grown;
        run_room = room;
    }
    run[run_count++] = index;
    run_opaque_key = opaque_key;
    run_opaque_reference = opaque_reference;
    run_translucent_key = translucent_key;
    run_translucent_reference = translucent_reference;
    return 1;
}

/* ---- hd_3d_ds_decode: the decoded textures, kept (hd_3d_ds_cache) ---- */

/* A texture and palette decoded: where in the block, which texture and palette pages it was decoded from (bits 0-31
 * the texture's, 32-37 the palettes') and the VRAM's change serial then; it is decoded again once one of them changed
 * after. Without hd_3d_ds_cache the table is emptied every picture (all decoded again). */
typedef struct {
    uint32_t tex, pltt, first, at, checked;
    uint64_t pages;
} DsTexture;

static int ds_decoding;       /* this picture's DS textures decoded (the frame's ds_texels, the block made) */
static uint32_t *ds_slot;     /* a polygon's texture's first word in the decoded texels, NO_SLOT: decoded by its pixels */
static int ds_slot_room;
static uint32_t ds_jobs, ds_total; /* this picture's jobs and their texels (threads) */
static uint32_t ds_misses;         /* this picture's textured DS polygons left NO_SLOT (native3d_ds_lean then not) */
static int ds_lean;                /* hd_3d_ds_lean: this picture's DS polygons by native3d_ds_lean.hlsl */
static DsTexture ds_table[DS_HASH];
static uint8_t ds_table_used[DS_HASH];
static uint32_t ds_entries, ds_alloc; /* the table's textures, the block's words given out */
static int ds_flush = 1;              /* the table emptied before the next picture's (full, or the first) */
static int ds_unrecorded;             /* a picture's jobs prepared, not recorded (its entries not decoded): flush */
static uint32_t ds_fine = 2u;         /* the precision the kept texels were decoded at */
static uint32_t ds_picture;           /* this picture's number, DsTexture.checked's */
static const uint32_t *ds_serial;     /* the frame's VRAM page serials, and the serial now */
static uint32_t ds_serial_now;
unsigned khdays_native3d_nx_ds[NX_DS_COUNT];

#define TEX_PAGE_SHIFT 14 /* the frame package's 16 KB pages: 32 of texture (512 KB), 6 of palette (96 KB) */
#define TEX_PAGE_COUNT 32u
#define PAL_PAGE_COUNT 6u

/* the pages texel() reads for texture `tex` with palette `pltt` (all palettes for 4x4 compressed: its blocks pick
 * theirs) */
static uint64_t ds_pages(uint32_t tex, uint32_t pltt, uint32_t texels)
{
    static const uint8_t bits[8] = {0, 8, 2, 4, 8, 2, 8, 16};
    const uint32_t format = (tex >> 26) & 7u, at = (tex & 0xffffu) << 3;
    const uint32_t bytes = texels * bits[format] / 8u;
    uint64_t pages = 0;
    for (uint32_t b = at & ~0x3fffu; b < at + bytes; b += 1u << TEX_PAGE_SHIFT) {
        pages |= 1ull << ((b >> TEX_PAGE_SHIFT) & (TEX_PAGE_COUNT - 1u));
    }
    if (format == 5u) {
        pages |= 0xffull << (0x20000u >> TEX_PAGE_SHIFT); /* slot 1: the blocks' palette indexes */
        pages |= ((1ull << PAL_PAGE_COUNT) - 1ull) << TEX_PAGE_COUNT;
    } else if (format != 7u) {
        const uint32_t base = format == 2u ? pltt << 3 : pltt << 4;
        const uint32_t first = (base >> TEX_PAGE_SHIFT) % PAL_PAGE_COUNT, last = ((base + 511u) >> TEX_PAGE_SHIFT) % PAL_PAGE_COUNT;
        pages |= 1ull << (TEX_PAGE_COUNT + first);
        pages |= 1ull << (TEX_PAGE_COUNT + last);
    }
    return pages;
}

/* whether one of `pages` changed after serial `at` */
static int ds_changed(uint64_t pages, uint32_t at)
{
    for (uint32_t n = 0; n < TEX_PAGE_COUNT + PAL_PAGE_COUNT; ++n) {
        if ((pages >> n) & 1u) {
            if (ds_serial[n] > at) {
                return 1;
            }
        }
    }
    return 0;
}

/* a job: the texture decoded into `first` this picture */
static int ds_job(const DsTexture *t, uint32_t log2_width, uint32_t texels)
{
    uint32_t *job;
    if (ds_jobs >= DS_JOBS) {
        ++khdays_native3d_nx_ds[NX_DS_FULL];
        return 0;
    }
    job = (uint32_t *)dkMemBlockGetCpuAddr(n3.ds) + 4u + 4u * ds_jobs;
    job[0] = t->tex;
    job[1] = t->pltt;
    job[2] = t->first;
    job[3] = ds_total << 4 | log2_width;
    ds_total += texels;
    ++ds_jobs;
    return 1;
}

/* The first word of polygon `p`'s texture in the decoded texels: kept from a picture before while its pages are
 * unchanged, else decoded this picture (a job); NO_SLOT when the block, the table or the jobs are full (its pixels
 * decode it, and the table is emptied for the next picture). */
static uint32_t ds_slot_for(const KhdaysG3dPolygon *p)
{
    /* what texel() reads: the address, the size, the format and colour 0's transparency; the palette but for direct
     * colour (format 7) */
    const uint32_t tex = p->tex & 0x3ff0ffffu, format = (tex >> 26) & 7u, pltt = format == 7u ? 0u : p->pltt;
    const uint32_t log2_width = 3u + ((tex >> 20) & 7u), texels = 1u << (log2_width + 3u + ((tex >> 23) & 7u));
    uint32_t h = ((tex * 0x9e3779b1u) ^ (pltt * 0x85ebca6bu)) >> 21;
    DsTexture *t;
    for (; ds_table_used[h]; h = (h + 1u) & (DS_HASH - 1u)) {
        t = &ds_table[h];
        if (t->tex == tex && t->pltt == pltt) {
            if (t->checked != ds_picture) {
                if (ds_changed(t->pages, t->at)) {
                    if (!ds_job(t, log2_width, texels)) {
                        return NO_SLOT; /* still stale: decoded when a picture has room */
                    }
                    t->at = ds_serial_now;
                }
                t->checked = ds_picture;
            }
            return t->first;
        }
    }
    if (ds_entries >= DS_HASH / 2u || texels > DS_TEXEL_WORDS - ds_alloc) {
        ds_flush = 1;
        ++khdays_native3d_nx_ds[NX_DS_FULL];
        return NO_SLOT;
    }
    t = &ds_table[h];
    t->tex = tex;
    t->pltt = pltt;
    t->first = ds_alloc;
    if (!ds_job(t, log2_width, texels)) {
        return NO_SLOT;
    }
    ds_table_used[h] = 1;
    ++ds_entries;
    ds_alloc += texels;
    t->pages = ds_pages(tex, pltt, texels);
    t->at = ds_serial_now;
    t->checked = ds_picture;
    return t->first;
}

static int build(const KhdaysG3dList *list, int count, int32_t hidden, uint32_t disp3dcnt, int out)
{
    const int zbuffer = (list->swap_params & 2u) == 0u;
    const int zcull = khdays_native3d_nx_zcull();
    const int layer_bias = khdays_switch_settings()->hd_layer_bias;
    const int front_to_back = khdays_switch_settings()->gpu_front_to_back;
    static int said;
    const int blending = (disp3dcnt & 8u) != 0;
    int shadows = 0, masks = 0, markers = 0, lines = 0;
    {
        /* CUTDIAG (15 Dec, cutscenes black after a cut): once a second, what the 3D is drawn with -- polygons by
         * mode (modulate, decal, toon/highlight, shadow), by texture (HD replacement, DS, none), their first
         * vertex's mean colour (0..63 each) and alpha, and DISP3DCNT. Black world + NPCs with HD art intact
         * names it: colours ~0 (lights/material), alpha 0, a mode, or none of these (then not the 3D's) */
        static unsigned frames;
        if (khdays_switch_settings()->diagnostics && ++frames % 60u == 0u) {
            unsigned mode[4] = {0, 0, 0, 0}, hd = 0, ds = 0, plain = 0, mods = 0, wire = 0;
            double r = 0, g = 0, b = 0, a = 0;
            unsigned n = 0;
            for (int i = 0; i < list->npolys; ++i) {
                const KhdaysG3dPolygon *q = &list->polys[i];
                if (q->flags & (KHDAYS_G3D_MOD | KHDAYS_G3D_SKINNED)) {
                    ++mods;
                    continue;
                }
                ++mode[(q->attr >> 4) & 3u];
                const uint32_t format = (q->tex >> 26) & 7u;
                if (format == 0u) {
                    ++plain;
                } else if (q->replacement >= 0) {
                    ++hd;
                } else {
                    ++ds;
                }
                if (((q->attr >> 16) & 31u) == 0u) {
                    ++wire;
                }
                if (q->count > 0) {
                    const KhdaysG3dVertex *v = &list->verts[q->first];
                    r += v->r;
                    g += v->g;
                    b += v->b;
                    a += v->a;
                    ++n;
                }
            }
            log_present("cutdiag: %d polys (mods %u): modulate %u decal %u toon %u shadow %u; HD %u DS %u untextured %u, "
                        "alpha-0 %u; first vertex mean rgb %.1f %.1f %.1f a %.2f; disp3dcnt 0x%x",
                        list->npolys, mods, mode[0], mode[1], mode[2], mode[3], hd, ds, plain, wire,
                        n ? r / n : 0.0, n ? g / n : 0.0, n ? b / n : 0.0, n ? a / n : 0.0, (unsigned)disp3dcnt);
        }
    }
    if (khdays_switch_settings()->diagnostics) {
        /* BLACKDIAG (15 Dec, the Darkside / Heartless cutscenes black): every picture is summarised; an episode of
         * the list holding only the mods' polygons (or a dark game's list) says what the 3D, the camera and the HD
         * pictures were, and what the picture before it had (blackdiag.h). Rate-limited, no effect on drawing. */
        static KhdaysBlackDiag bd;
        static unsigned pictures;
        KhdaysBlackSummary bs;
        int say;
        ++pictures;
        khdays_blackdiag_summarise(list, &bs);
        say = khdays_blackdiag_step(&bd, &bs);
        {
            /* LEDGERDIAG (20 Dec, g3d_ledger.h): the flashing frames (an empty list, or a list a third SwapBuffers
             * dropped since the picture before) say the last swaps: game/mod polygons recorded, flushes, shape lists
             * the mod path ate or left, draws claimed, nesting, dropped/shown. Read racily on purpose (a diagnostic) */
            static G3dLedgerSay ledger_say;
            static uint32_t drops_seen;
            const uint32_t drops = khdays_g3d_third_drops();
            const unsigned new_drops = (unsigned)(drops - drops_seen);
            drops_seen = drops;
            if (g3d_ledger_due(&ledger_say, list->npolys == 0, new_drops)) {
                char text[900];
                uint32_t empty_vblanks = 0;
                khdays_g3d_ledger_text(text, sizeof(text), 8, &empty_vblanks);
                log_present("flashdiag: picture %u: %s; %u third-list drops since the last picture (%u in all), %u VBlanks "
                            "found no list | last swaps: %s",
                            pictures, list->npolys == 0 ? "the list is EMPTY" : "a list was dropped", new_drops,
                            (unsigned)drops, (unsigned)empty_vblanks, text);
            }
        }
        if (say != BLACKDIAG_SAY_NO) {
            const KhdaysBlackSummary *g = &bd.last_good;
            char clock[16] = "";
            time_t now = time(NULL);
            {
                const struct tm *tm = localtime(&now); /* may be NULL: never handed to strftime */
                if (tm != NULL) {
                    strftime(clock, sizeof(clock), "%H:%M:%S", tm);
                }
            }
            if (say == BLACKDIAG_SAY_LEFT) {
                int cd[16];
                khdays_onescreen_switch_diag(cd);
                log_present("blackdiag: composition at the end: layout for situation %d (states 0x%x), screens %d, brightness "
                            "mode %d, hide3d_all %d, engine A is screen %d, engine swaps %d of 8, MASTER_BRIGHT A 0x%x B 0x%x, "
                            "bits 0x%x (the pause's, to compare with the black's)",
                            cd[3], (unsigned)cd[14], cd[0], cd[12], cd[1], cd[7], cd[4], (unsigned)cd[5], (unsigned)cd[6],
                            (unsigned)cd[15]);
                log_present("blackdiag: %s picture %u: the black ended after %u pictures; now %d polys (mods %d, game's %d)",
                            clock, pictures, bd.builds_in, bs.polys, bs.mods, bs.ds);
            } else {
                int story, cd[16];
                char notes[400];
                khdays_g3d_model_notes(notes, sizeof(notes));
                {
                    char text[900];
                    khdays_g3d_ledger_text(text, sizeof(text), 8, NULL);
                    log_present("blackdiag: last swaps (g game polygons recorded, m mods', f flushes, eat/pass the game's "
                                "shape lists the mod path ate / left, d/c model draws begun / claimed, dep nesting): %s", text);
                }
                log_present("blackdiag: mod models drawn (the latest draws, biggest first): %s | the shot's textures: %d of %d "
                            "mod polygons have no picture; before clipping %d, now %d (clipped %d)",
                            notes[0] ? notes : "none noted", bs.mods_nohd, bs.mods, bs.npre, bs.polys, bs.npre - bs.polys);
                khdays_onescreen_switch_diag(cd);
                log_present("blackdiag: composition: layout for situation %d (states 0x%x), screens %d, brightness mode %d, "
                            "hide3d_all %d, 3D shapes %d, shapes %d, lower_whole %d, backdrop/animated/movie/pause bits 0x%x | "
                            "engine A is screen %d, engine swaps %d of 8 | the game's fade: MASTER_BRIGHT A 0x%x B 0x%x "
                            "(desc A 0x%x B 0x%x), BLDCNT/BLDALPHA A 0x%x | mods placed: %d of %d inside the view, box "
                            "%.0f,%.0f..%.0f,%.0f, z %.2f..%.2f | swaps %u, third-list drops %u",
                            cd[3], (unsigned)cd[14], cd[0], cd[12], cd[1], cd[2], cd[11], cd[10], (unsigned)cd[15], cd[7],
                            cd[4], (unsigned)cd[5], (unsigned)cd[6], (unsigned)cd[8], (unsigned)cd[9], (unsigned)cd[13],
                            bs.mods_inside, bs.mods, (double)bs.box[0], (double)bs.box[1], (double)bs.box[2],
                            (double)bs.box[3], (double)bs.zrange[0], (double)bs.zrange[1],
                            (unsigned)khdays_g3d_swap_count(), (unsigned)khdays_g3d_third_drops());
                log_present("blackdiag: %s picture %u: %s (%s, %u pictures in), disp3dcnt 0x%x camp %d, camera at %.2f %.2f %.2f, "
                            "%d flushes | now %d polys: mods %d (skinned %d, no picture %d, mean rgb %.1f %.1f %.1f a %.2f), the game's "
                            "%d (HD %d, DS %d, plain %d, rgb %.1f %.1f %.1f), before clipping %d, beyond the DS %d | HD pictures "
                            "last frame: %u by the texture unit, %u by the software shader | before the black: %d polys, mods %d, "
                            "the game's %d (HD %d, DS %d)",
                            clock, pictures, say == BLACKDIAG_SAY_ENTER ? "black begins" : "still black",
                            bs.reason == BLACKDIAG_EMPTY ? "only the mods' polygons, none of the game's"
                                                         : "the game's polygons are dark",
                            bd.builds_in, (unsigned)disp3dcnt, khdays_camp_screen(&story),
                            (double)list->camera[9] / 4096.0, (double)list->camera[10] / 4096.0,
                            (double)list->camera[11] / 4096.0, bs.flushes, bs.polys, bs.mods, bs.skinned, bs.mods_nohd,
                            bs.mod_rgb[0], bs.mod_rgb[1], bs.mod_rgb[2], bs.mod_alpha, bs.ds, bs.ds_hd, bs.ds_none, bs.plain,
                            bs.ds_rgb[0], bs.ds_rgb[1], bs.ds_rgb[2], bs.npre, bs.beyond_ds, hw_polys_last[1], hw_polys_last[0],
                            bd.have_good ? g->polys : -1, g->mods, g->ds, g->ds_hd, g->ds_none);
            }
        }
    }
    draw_count = 0;
    corner_count = 0;
    run_count = 0;
    khdays_native3d_nx_once = 0;
    khdays_native3d_nx_whole = 0;
    {
        static unsigned pictures;
        rescans -= (++pictures & 1u) == 0u && rescans > 0;
    }
    khdays_native3d_nx_runs = 0;
    khdays_native3d_nx_skin_once = 0;
    khdays_native3d_nx_skin_runs = 0;
    khdays_native3d_nx_faint = 0;
    khdays_native3d_nx_sorted = 0;
    /* the ds slots' words a polygon each (native3d_hd.hlsl reads them by the polygon's index): room for
     * every polygon, the ones past `count`'s split included (a KHDAYS_G3D_SKINNED one draws natively
     * wherever the sort left it) */
    if (list->npolys > ds_slot_room) {
        uint32_t *grown = (uint32_t *)realloc(ds_slot, (size_t)list->npolys * 2u * sizeof(uint32_t));
        if (grown == NULL) {
            return fail_here(__LINE__);
        }
        ds_slot = grown;
        ds_slot_room = list->npolys * 2;
    }
    memset(ds_slot, 0xff, (size_t)list->npolys * sizeof(uint32_t)); /* NO_SLOT */
    /* native3d.hlsl's edge_at and native3d_rear.hlsl's clear image read the pixel's place at N: such a picture's
     * draws cover the whole target (dyn_res) */
    n3.full_only = (disp3dcnt & 0x4020u) != 0u;
    ds_jobs = 0u;
    ds_total = 0u;
    ds_misses = 0u;
    ++ds_picture;
    for (int i = 0; i < count; ++i) {
        const uint32_t attr = list->polys[i].attr;
        shadows |= ((attr >> 4) & 3u) == 3u && ((attr >> 24) & 63u) != 0u;
    }
    for (int i = 0; i < list->npolys; ++i) {
        const KhdaysG3dPolygon *p = &list->polys[i];
        const uint32_t attr = p->attr, mode = (attr >> 4) & 3u, id = (attr >> 24) & 63u, alpha = (attr >> 16) & 31u;
        const uint32_t format = (p->tex >> 26) & 7u;
        const int textured = format != 0u && (disp3dcnt & 1u) != 0u;
        const int marker = (p->flags & KHDAYS_G3D_MARKER) != 0;
        /* a GPU-skinned triangle's rows are the skin output's, wherever the sort left the polygon: drawn
         * natively even past `count`'s split (raster3d leaves it out: raster3d_deko3d.c's left_out) */
        const int skinned = (p->flags & KHDAYS_G3D_SKINNED) != 0;
        if (i >= count && !skinned) {
            continue;
        }
        const int depth_test = marker ? DEPTH_ALWAYS : (attr & 0x4000u) ? DEPTH_EQUAL : DEPTH_LESS;
        const int z = zbuffer && (depth_test != DEPTH_EQUAL || zcull);
        const int write_opaque = !marker, write_translucent = !marker && (attr & 0x800u) != 0;
        /* hd_3d_slim(_ds): native3d_hd.hlsl's polygons (its header says which), with a replacement (KEY_HD) or the
         * DS's own texture or none (KEY_DS) */
        const int common = z && mode == 0u && alpha > 0u && (disp3dcnt & 0x20u) == 0u &&
                           (p->flags & KHDAYS_G3D_EFFECT) == 0 && !marker;
        const uint32_t wrap = (p->tex >> 16) & 15u; /* repeat S, T; flip S, T */
        const int lean = !common                           ? 0
                         : p->replacement < 0              ? KEY_DS | (wrap_now && textured && wrap == 3u ? KEY_WRAP_REPEAT
                                                                     : wrap_now && textured && (wrap & 3u) == 0u ? KEY_WRAP_CLAMP
                                                                                                                 : 0)
                         : textured                        ? KEY_HD
                                                           : 0;
        if (!(p->flags & hidden)) {
            ++khdays_native3d_nx_slim[lean == KEY_HD         ? NX_SLIM_HD
                                      : (lean & KEY_DS)      ? NX_SLIM_DS
                                      : !z                   ? NX_SLIM_W
                                      : mode == 1u           ? NX_SLIM_DECAL
                                      : mode == 2u           ? NX_SLIM_TOON
                                      : mode == 3u           ? NX_SLIM_SHADOW
                                      : alpha == 0u          ? NX_SLIM_WIRE
                                      : !textured            ? NX_SLIM_UNTEXTURED
                                      : (disp3dcnt & 0x20u)  ? NX_SLIM_EDGES
                                                             : NX_SLIM_OTHER];
        }
        const uint8_t opaque_reference = (uint8_t)(shadows ? id : 0u);
        /* a mod blend layer blends over what lies under it (the blend is on for every draw): hd_layer_bias draws it
         * nearer, and gpu_front_to_back must never move it ahead of the floor it fades into (KEY_BLENDS) */
        /* a GPU-skinned record has no corners here (its rows are the kernel's): its translucent mark stands for the
         * corners' test -- a KH2 room's blend layers (the Back Alley's floor decals) are skinned, and z-fought the
         * floor under them without the bias */
        /* room_layers: a solid room mesh lying on another's floor (KHDAYS_G3D_LAYER) takes the same nudge */
        const int blends = z && depth_test == DEPTH_LESS && (layer_bias || front_to_back) &&
                           ((p->flags & (KHDAYS_G3D_LAYER | KHDAYS_G3D_EFFECT)) == KHDAYS_G3D_LAYER ||
                            (skinned ? (p->flags & KHDAYS_G3D_MOD) != 0 && (p->flags & KHDAYS_G3D_EFFECT) == 0 &&
                                           p->translucent != 0
                                     : blend_layer(list, p, alpha)));
        const int layer = blends ? (layer_bias ? KEY_LAYER : 0) | KEY_BLENDS : 0;
        /* hd_hw_tex: the picture's image (its handle in the table the vertex shader reads), else KEY_HD's software
         * read draws the polygon */
        int hw = 0;
        if (lean == KEY_HD && hw_now && !(p->flags & hidden)) {
            DkResHandle handle;
            hw = khdays_hd_nx_image((uint32_t)p->replacement, &handle) ? KEY_HW : 0;
            ++hw_polys[hw != 0];
        }
        const int opaque_key = KEY(depth_test, write_opaque, STENCIL_OPAQUE, blending, out, z) | lean | hw | layer;
        const int translucent_key =
            KEY(depth_test, write_translucent, (p->flags & KHDAYS_G3D_MOD) ? STENCIL_ANY_ID : STENCIL_SAME_ID, blending,
                out, z) |
            lean | hw | layer;
        int ok;
        if (p->flags & hidden) {
            continue;
        }
        if (p->count < 1 || p->first < 0 || (!skinned && p->first > list->nverts - p->count) ||
            (skinned && (p->count < 3 || p->count % 3 != 0)) || p->ymax < 0.0f || p->ymin >= (float)KHDAYS_FRAME_H) {
            continue;
        }
        if (p->count < 3) {
            ++lines;
            continue;
        }
        n3.full_only |= alpha == 0u; /* a wireframe: drawn by its edges (edge_at) */
        khdays_native3d_nx_layers += layer != 0;
        if ((lean & KEY_DS) && textured && ds_decoding) {
            ds_slot[i] = ds_slot_for(p);
            ++khdays_native3d_nx_ds[ds_slot[i] != NO_SLOT ? NX_DS_DECODED : NX_DS_PIXELS];
            ds_misses += ds_slot[i] == NO_SLOT;
        }
        if (p->flags & KHDAYS_G3D_EFFECT) {
            const int effect_depth = (p->flags & KHDAYS_G3D_EFFECT_NO_DEPTH_TEST) ? DEPTH_ALWAYS : DEPTH_LESS;
            const int effect_write = (p->flags & KHDAYS_G3D_EFFECT_DEPTH_WRITE) != 0;
            if (run_count > 0 && !flush_run(list)) {
                return fail_here(__LINE__);
            }
            if (!add_polygon(list, p, i, PIXELS_ALL,
                             EFFECT_KEY(KEY(effect_depth, effect_write, STENCIL_EFFECT, blending, out, zbuffer),
                                        effect_blend(p)),
                             0, 0)) {
                return fail_here(__LINE__);
            }
            continue;
        }
        if (mode != 3u && alpha == 31u &&
            ((p->flags & KHDAYS_G3D_MOD) || (textured && (format == 1u || format == 6u || p->replacement >= 0)))) {
            /* hd_3d_once looks at the rows' alpha in the list (no_translucent_pixels); a skinned
             * triangle's are the kernel's, so hd_3d_once_skin judges it by what its rows' alpha and its
             * texture are known to be at load (native3d_once.h's gate), or it is drawn as with the levers
             * off (both passes) */
            int once = 0, faint = 0;
            if (list->npolys > KHDAYS_NX_LEVER_POLYS) {
                if (skinned) {
                    if (once_skin_now) {
                        /* its corners all whole: only its picture's texels can be part way (g3d.h's kinds) */
                        const int part = p->translucent == KHDAYS_G3D_TRANSLUCENT_WHOLE ? 0 : p->translucent;
                        faint = khdays_native3d_faint_skin(p->translucent);
                        once = khdays_native3d_once_skin(alpha == 31u, part, textured,
                                                         p->replacement >= 0 && opaque_replacement(p->replacement));
                        if (!once && !faint) {
                            ++khdays_native3d_nx_why[part ? NX_WHY_SKIN_TRANSLUCENT : NX_WHY_REPLACEMENT];
                        }
                    }
                } else if (khdays_switch_settings()->hd_3d_once) {
                    once = no_translucent_pixels(list, p, textured, format, mode);
                }
            }
            const int second_key = (p->flags & KHDAYS_G3D_MOD)
                                       ? translucent_key | KEY_SECOND
                                       : KEY(depth_test, write_translucent, STENCIL_SECOND, blending, out, z) | lean;
            /* solid at every pixel: drawn once, its picture without a clear texel (not a cut-out) */
            const int whole = once && whole_now && lean == KEY_HD && !blends && whole_replacement(p->replacement);
            khdays_native3d_nx_whole += whole;
            if (!add_to_run(list, once ? i | RUN_ONCE | (whole ? RUN_WHOLE : 0) : faint ? i | RUN_FAINT : i, opaque_key | (n3.lean ? KEY_SOLID : 0), opaque_reference, second_key,
                            (uint8_t)(0x40u | id))) {
                return fail_here(__LINE__);
            }
            continue;
        }
        if (run_count > 0 && !flush_run(list)) {
            return fail_here(__LINE__);
        }
        if (mode == 3u && id == 0u) {
            if (!masks && new_draw(CLEAR_MASKS, 0, 1, 0) == NULL) {
                return fail_here(__LINE__);
            }
            masks = 1;
            if (!add_polygon(list, p, i, PIXELS_ALL, KEY(depth_test, 0, STENCIL_MASK, blending, out, z), 0x80,
                            0)) {
                return fail_here(__LINE__);
            }
            continue;
        }
        masks = 0;
        if (marker && !markers) {
            if (new_draw(CLEAR_TRANSLUCENT, 0, 1, 0) == NULL) {
                return fail_here(__LINE__);
            }
            markers = 1;
        }
        if (mode == 3u) {
            ok = add_polygon(list, p, i, PIXELS_ALL, KEY(DEPTH_ALWAYS, 0, STENCIL_SHADOW_PRE, blending, out, z),
                             (uint8_t)(0x80u | id), 1) &&
                 add_polygon(list, p, i, PIXELS_ALL, KEY(depth_test, write_translucent, STENCIL_SHADOW, blending, out, z),
                             (uint8_t)(0xc0u | id), 1);
        } else if (alpha > 0u && alpha < 31u) {
            ok = add_polygon(list, p, i, PIXELS_ALL, translucent_key, (uint8_t)(0x40u | id), 0);
        } else {
            ok = add_polygon(list, p, i, PIXELS_ALL, opaque_key, opaque_reference, 0);
        }
        if (!ok) {
            return fail_here(__LINE__);
        }
    }
    if (run_count > 0 && !flush_run(list)) {
        return fail_here(__LINE__);
    }
    /* gpu_front_to_back: the picture's opaque draws nearest-first (native3d_sort.c: the same pixels, the
     * depth test settles them alone; the nearer ones drawn first, the GPU's early test then rejects what
     * they cover instead of shading every overlapping room piece) */
    if (khdays_switch_settings()->gpu_front_to_back) {
        khdays_native3d_nx_sorted += khdays_native3d_sort_front_to_back(draws, draw_count);
    }
    if (lines > 0 && !said) {
        said = 1;
        log_present("native3d: %d polygons of fewer than three corners not drawn (said once)", lines);
    }
    return 1;
}

/* probe_cycle: once a run, armed by the first Twilight Town room on screen (models.cpp), gpu3d_probe times the 3D
 * in 300-frame turns -- 0 normal, 1 flat: every HD picture's handle read as 0, the shaders' plain white with no
 * texture read, all else the same -- three rounds after a settling turn, then the probe off for good. (1222t's run
 * said the pixels cost it all, 9.4 ms against 1.7 with none; this splits them into the textures' reads and the
 * shader's own work.) Each turn starts a fresh timing window, so every gpu3d_probe line is one mode's. */
static struct {
    int armed, done, flat;
    unsigned frames, turn;
    DkMemBlock zeros; /* the handles' table, all 0 */
    uint32_t zeros_size;
} cycle;

void khdays_native3d_nx_probe_cycle_arm(void)
{
    if (!cycle.armed && !cycle.done && khdays_switch_settings()->probe_cycle)
        cycle.armed = 1;
}

static void probe_cycle_step(void)
{
    enum { TURN = 300, TURNS = 7 }; /* turn 0 settles (normal), turns 1-6: normal, flat x3 */
    if (!cycle.armed || cycle.done)
        return;
    if (cycle.frames++ % TURN != 0u)
        return;
    if (cycle.turn >= TURNS) {
        khdays_switch_set_probe(0, 0, 0);
        cycle.flat = 0;
        cycle.done = 1;
        log_present("probe_cycle: done -- the probe off, the picture as played");
        return;
    }
    cycle.flat = cycle.turn != 0u && cycle.turn % 2u == 0u;
    khdays_switch_set_probe(1, 0, 0);
    memset(&probe.window, 0, sizeof(probe.window)); /* the next line is this mode's alone */
    probe.at = 0;
    log_present("probe_cycle: turn %u of %d: %s", cycle.turn, TURNS - 1,
                cycle.flat ? "flat (no texture reads)" : "normal");
    ++cycle.turn;
}

/* The handles' table the draws read: hd_deko3d.c's, or in a flat turn one as large of zeros */
static DkBufExtents cycle_handles(DkBufExtents handles)
{
    if (!cycle.flat || handles.size == 0u)
        return handles;
    if (cycle.zeros == NULL) {
        const uint32_t size = ((uint32_t)handles.size + 0xfffu) & ~0xfffu;
        cycle.zeros = khdays_nx_make_block(n3.device, size, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
        if (cycle.zeros != NULL) {
            memset(dkMemBlockGetCpuAddr(cycle.zeros), 0, size);
            cycle.zeros_size = size;
        }
    }
    if (cycle.zeros == NULL || cycle.zeros_size < handles.size) {
        log_present("probe_cycle: no table of zeros: this flat turn is a normal one");
        return handles;
    }
    handles.addr = dkMemBlockGetGpuAddr(cycle.zeros);
    return handles;
}

int khdays_native3d_nx_prepare(const KhdaysG3dList *list, int count, int32_t hidden, int rest,
                               const KhdaysNative3dNxFrame *frame)
{
    static int said;
    uint32_t bytes;
    if (n3.images == NULL || frame->scale < 1 || frame->width < 1 || frame->width > n3.max_width ||
        frame->height < 1 || frame->height > n3.max_height) {
        return fail_here(__LINE__);
    }
    n3.outputs = ((frame->clear_color >> 16) & 31u) == 0u || (frame->disp3dcnt & 0x4000u) ? OUT_FIRST : 0;
    n3.outputs |= (frame->disp3dcnt & 0x80u) ? OUT_FOG : 0;
    n3.outputs |= (frame->disp3dcnt & 0x20u) || rest ? OUT_IDS : 0;
    n3.outputs |= (n3.outputs & (OUT_FOG | OUT_IDS)) || rest ? OUT_DEPTH : 0;
    n3.lean = frame->lean != 0u;
    n3.frag_lean = frame->frag_lean != 0u;
    n3.depth_read = 0;
    if (n3.lean && n3.pack_lean_ok && rest && frame->marks_only != 0u && (frame->disp3dcnt & 0x40a0u) == 0u) {
        n3.outputs &= ~(OUT_IDS | OUT_DEPTH); /* no edges, no fog: only the marks' depth test, from the depth buffer */
        n3.depth_read = 1;
    }
    if (khdays_native3d_nx_zcull() && (frame->swap_params & 2u) != 0u) {
        return 0; /* a W-buffer picture: its shaders write the depth, which Z-cull does not see (raster3d.comp) */
    }
    probe_cycle_step();
    probe.on = 0;
    if (khdays_switch_settings()->gpu3d_probe) {
        if (probe.block == NULL) {
            probe.block = khdays_nx_make_block(n3.device, 0x1000u,
                                               DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
        }
        probe.on = probe.block != NULL;
        memset(&probe.counts, 0, sizeof(probe.counts));
        khdays_probe3d_tex_frame(&probe.tex);
    }
    occl.on = 0;
    if (khdays_switch_settings()->occl_probe && khdays_occl_sampler_frame(&occl.sampler, 1)) {
        if (occl.block == NULL) {
            occl.block = khdays_nx_make_block(n3.device, 16u * OCCL_SLOTS,
                                              DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
        }
        occl.on = occl.block != NULL;
    }
    frame_tex = frame->tex;
    cutout_now = frame->cutout != 0u;
    once_skin_now = frame->once_skin != 0u;
    /* never where the alpha test drops even a solid pixel (its reference 31) */
    whole_now = khdays_switch_settings()->hd_3d_whole && ((frame->disp3dcnt & 4u) == 0u || (frame->alpha_ref & 31u) != 31u);
    no_second_draws = frame->split == 4u;
    wrap_now = frame->ds_wrap != 0u;
    hw_now = frame->hw_tex != 0u && n3.hd_hw_ok && khdays_hd_nx_images_frame();
    hw_polys_last[0] = hw_polys[0];
    hw_polys_last[1] = hw_polys[1];
    hw_polys[0] = hw_polys[1] = 0u;
    ds_decoding = frame->ds_texels != 0u && n3.ds != NULL && frame->vram_serial != NULL;
    if (ds_decoding) {
        const uint32_t fine = frame->fine != 0u;
        ds_serial = frame->vram_serial;
        ds_serial_now = frame->vram_serial_now;
        {
            /* cutblack2: a fade rewrote a slot's palette bytes: every kept decoded texture is decoded again from the
             * VRAM as it is now (a kept black one must not outlive the fade) */
            static unsigned palette_seen;
            const unsigned epoch = khdays_textures_palette_epoch();
            if (epoch != palette_seen) {
                palette_seen = epoch;
                ds_flush = 1;
            }
        }
        if (ds_flush || ds_unrecorded || !frame->ds_cache || fine != ds_fine) { /* cache off: all again each picture */
            memset(ds_table_used, 0, sizeof(ds_table_used));
            ds_entries = 0u;
            ds_alloc = 0u;
            ds_flush = 0;
            ds_fine = fine;
        }
        ds_unrecorded = 1;
    }
    ds_known_count = 0;
    {
        static uint32_t said_cnt = 0xffffffffu;
        static int said_out = -1, said_camp = -9, said_times;
        /* the camp's screen (`khdays_camp_screen`): 0 the menu, 2 Panels, 4 Save; -1 between two,
         * -2 no camp -- whether the "targets written 0" frames are the Panels page's (the empty grid).
         * The camp's own disp3dcnt can be the field's, so a camp-screen change fires the line too */
        int story;
        const int camp = khdays_camp_screen(&story);
        if ((said_cnt != (frame->disp3dcnt & 0xffffu) || said_out != n3.outputs || said_camp != camp) &&
            said_times++ < 40) {
            said_cnt = frame->disp3dcnt & 0xffffu;
            said_out = n3.outputs;
            said_camp = camp;
            log_present("native3d: disp3dcnt %04x, targets written %x (first 1, fog 2, ids 4, depth 8), "
                        "%d of %d polys, camp screen %d, zcull %s",
                        (unsigned)said_cnt, (unsigned)said_out, count, list->npolys, camp,
                        khdays_native3d_nx_zcull() ? "on" : "off");
        }
    }
    looked_ticks = 0;
    looked = 0;
    const uint64_t build_at = armGetSystemTick();
    if (!build(list, count, hidden, frame->disp3dcnt, n3.outputs)) {
        return fail_here(__LINE__);
    }
    {
        /* a slow build said: a room's first picture (its new replacements looked at) is where one would show */
        static int slow_said;
        const double ms = (double)(armGetSystemTick() - build_at) / 19200.0;
        if (ms > 15.0 && slow_said < 60) {
            ++slow_said;
            log_present("native3d: slow build %.1f ms: %u new textures looked at in %.1f ms, %d draws", ms, looked,
                        (double)looked_ticks / 19200.0, draw_count);
        }
    }
    if (hw_now) {
        khdays_hd_nx_images_drawn(hw_polys[1], hw_polys[0]);
    }
    if (draw_count > MAX_DRAWS) {
        if (!said) {
            said = 1;
            log_present("native3d: %d draws, more than %d: raster3d.comp draws such frames (said once)", draw_count,
                        MAX_DRAWS);
        }
        return fail_here(__LINE__);
    }
    /* the corners, then a word a polygon for native3d_hd.hlsl's ds_slots (every polygon: a skinned one's
     * index may pass `count`'s split) */
    bytes = corner_count * 2u * (uint32_t)sizeof(uint32_t);
    n3.slots_at = ALIGN(bytes, 0x100u);
    if (!corners_room(n3.slots_at + (uint32_t)(list->npolys > 0 ? list->npolys : 1) * 4u)) {
        return fail_here(__LINE__);
    }
    memcpy(dkMemBlockGetCpuAddr(n3.corners), corners, bytes);
    memcpy((uint8_t *)dkMemBlockGetCpuAddr(n3.corners) + n3.slots_at, ds_slot,
           (size_t)list->npolys * sizeof(uint32_t));
    /* the lean shader has no decode of its own: only when every DS polygon's texture is decoded */
    ds_lean = ds_decoding && frame->ds_lean != 0u && frame->ds_rgba != 0u && ds_misses == 0u && frame->ds_probe == 0u;
    if (ds_jobs > 0u) {
        uint32_t *header = (uint32_t *)dkMemBlockGetCpuAddr(n3.ds);
        header[0] = ds_jobs;
        header[1] = ds_total;
        header[2] = ds_fine;
        khdays_native3d_nx_ds[NX_DS_JOBS] += ds_jobs;
        khdays_native3d_nx_ds[NX_DS_TEXELS] += ds_total;
    }
    return 1;
}

/* ---- the recording ---- */

/* gpu3d_probe: the GPU's time once everything before it has drawn (a fragment barrier: the groups' times do
 * not overlap; it costs a little of the draws' own overlap) */
static void probe_stamp(DkCmdBuf cmd, int at)
{
    dkCmdBufBarrier(cmd, DkBarrier_Fragments, 0);
    dkCmdBufReportCounter(cmd, DkCounter_Timestamp, dkMemBlockGetGpuAddr(probe.block) + 16u * (uint32_t)at);
}

static void bind_rasterizer(DkCmdBuf cmd, int bias)
{
    DkRasterizerState raster;
    dkRasterizerStateDefaults(&raster);
    raster.cullMode = DkFace_None;
    raster.provokingVertex = DkProvokingVertex_First;
    raster.depthBiasEnableMask = bias ? DkPolygonFlag_Fill : 0u;
    dkCmdBufBindRasterizerState(cmd, &raster);
    if (bias == 2) {
        dkCmdBufSetDepthBias(cmd, -LAYER_UNITS, 0.0f, -LAYER_SLOPE);
    } else if (bias == 1) {
        dkCmdBufSetDepthBias(cmd, -512.0f, 0.0f, 0.0f);
    }
}

static void bind_state(DkCmdBuf cmd, const State *s, const State *was)
{
    static const DkShader *shaders[SHADERS_COUNT][2];
    shaders[SHADERS_POLYGON][0] = &n3.vs;
    const int hd_plain = n3.split == 1 || n3.split == 5, ds_plain = n3.split == 2 || n3.split == 5;
    const int others_plain = n3.split == 3 || n3.split == 5;
    shaders[SHADERS_POLYGON][1] = others_plain ? &n3.ps_probe[1][0] : n3.probe != 0 ? &n3.ps_probe[n3.probe][0] : n3.fast ? &n3.ps_fast : n3.texels ? &n3.ps_tex : &n3.ps;
    shaders[SHADERS_POLYGON_Z][0] = &n3.vs;
    shaders[SHADERS_POLYGON_Z][1] = others_plain ? &n3.ps_probe[1][1] : n3.probe != 0 ? &n3.ps_probe[n3.probe][1] : n3.fast ? &n3.ps_fast_z : n3.texels ? &n3.ps_tex_z : &n3.ps_z;
    shaders[SHADERS_REAR][0] = &n3.rear_vs;
    shaders[SHADERS_REAR][1] = &n3.rear_ps;
    shaders[SHADERS_EARLY][0] = &n3.vs;
    shaders[SHADERS_EARLY][1] = others_plain ? &n3.ps_probe[1][1] : &n3.ps_early_z;
    shaders[SHADERS_HD][0] = &n3.hd_vs;
    shaders[SHADERS_HD][1] = hd_plain ? &n3.hd_plain_ps[0] : &n3.hd_ps;
    shaders[SHADERS_HD_EARLY][0] = &n3.hd_vs;
    shaders[SHADERS_HD_EARLY][1] = hd_plain ? &n3.hd_plain_ps[1] : &n3.hd_early_ps;
    /* hd_hw_tex: TEXCOORD2.x the image's handle (hd_3d_split's plain HD: KEY_HD's own shaders) */
    shaders[SHADERS_HD_HW][0] = hd_plain ? &n3.hd_vs : &n3.hd_hw_vs;
    shaders[SHADERS_HD_HW][1] = hd_plain ? &n3.hd_plain_ps[0] : &n3.hd_hw_ps;
    shaders[SHADERS_HD_HW_EARLY][0] = hd_plain ? &n3.hd_vs : &n3.hd_hw_vs;
    shaders[SHADERS_HD_HW_EARLY][1] = hd_plain ? &n3.hd_plain_ps[1] : &n3.hd_hw_early_ps;
    shaders[SHADERS_HD_HW_WHOLE][0] = hd_plain ? &n3.hd_vs : &n3.hd_hw_vs;
    shaders[SHADERS_HD_HW_WHOLE][1] = hd_plain ? &n3.hd_plain_ps[1] : n3.hw_whole_ok ? &n3.hd_hw_whole_ps : &n3.hd_hw_early_ps;
    if (n3.frag_lean && n3.lean && n3.outputs == 0 && n3.frag_lean_ok && !hd_plain) {
        shaders[SHADERS_HD_HW][1] = &n3.hd_hw_lean_ps[0];
        shaders[SHADERS_HD_HW_EARLY][1] = &n3.hd_hw_lean_ps[1];
        shaders[SHADERS_HD_HW_WHOLE][1] = &n3.hd_hw_lean_ps[2];
    }
    shaders[SHADERS_DS][0] = &n3.hd_vs;
    shaders[SHADERS_DS][1] = ds_plain ? &n3.hd_plain_ps[0] : ds_lean ? &n3.ds_lean_ps : &n3.ds_ps;
    shaders[SHADERS_DS_EARLY][0] = &n3.hd_vs;
    shaders[SHADERS_DS_EARLY][1] = ds_plain ? &n3.hd_plain_ps[1] : ds_lean ? &n3.ds_lean_early_ps : &n3.ds_early_ps;
    /* hd_3d_ds_wrap's variants: the lean shader's only; otherwise their polygons take the generic DS shaders */
    for (int w = 0; w < 2; ++w) {
        for (int e = 0; e < 2; ++e) {
            const int slot = SHADERS_DS_RR + w * 2 + e;
            shaders[slot][0] = &n3.hd_vs;
            shaders[slot][1] = ds_lean && !ds_plain ? &n3.ds_lean_wrap_ps[w][e] : shaders[SHADERS_DS + e][1];
        }
    }
    if (was == NULL || was->shaders != s->shaders) {
        dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, shaders[s->shaders], 2);
    }
    if (was == NULL || was->bias != s->bias) {
        bind_rasterizer(cmd, s->bias);
    }
    if (was == NULL || memcmp(&was->depth, &s->depth, sizeof(s->depth)) != 0) {
        dkCmdBufBindDepthStencilState(cmd, &s->depth);
    }
    if (was == NULL || memcmp(was->blend, s->blend, sizeof(s->blend)) != 0) {
        dkCmdBufBindBlendStates(cmd, 0, s->blend, TARGETS);
    }
    if (was == NULL || memcmp(&was->color, &s->color, sizeof(s->color)) != 0) {
        dkCmdBufBindColorState(cmd, &s->color);
    }
    if (was == NULL || was->write.masks != s->write.masks) {
        dkCmdBufBindColorWriteState(cmd, &s->write);
    }
}

/* depth_prepass: a draw whose depth the pre-pass writes -- a solid HD polygon (SHADERS_HD_HW_WHOLE: every pixel drawn,
 * no discard), the nearer-wins test, depth written, no nudge, and a stencil that never refuses a pixel (the
 * opaque rule: always, replace) -- so where it would have drawn, its depth is the pre-pass's */
static int prepass_draw(const State *s)
{
    return s->shaders == SHADERS_HD_HW_WHOLE && s->bias == 0 && s->depth.depthWriteEnable &&
           s->depth.depthCompareOp == DkCompareOp_Less &&
           (!s->depth.stencilTestEnable || (s->depth.stencilFrontCompareOp == DkCompareOp_Always &&
                                            s->depth.stencilBackCompareOp == DkCompareOp_Always));
}

/* depth_prepass's turn: 0 off, 1 on, 2 (ab) on in the A/B lever's "on" turns */
static int prepass_on(void)
{
    const int v = khdays_switch_settings()->depth_prepass;
    return v == 2 ? khdays_switch_ab_turn() != 0 : v != 0;
}

void khdays_native3d_nx_record(DkCmdBuf cmd, const KhdaysNative3dNxFrame *frame, const DkBufExtents buffers[4],
                               uint32_t targets, uint32_t out_color, uint32_t out_attr)
{
    const DkGpuAddr params_gpu = dkMemBlockGetGpuAddr(n3.params);
    const DkBufExtents params = {params_gpu, PARAMS_BYTES};
    const uint32_t cc = frame->clear_color, cd = frame->clear_depth & 0x7fffu;
    const uint32_t alpha = (cc >> 16) & 31u, fog = (cc >> 15) & 1u, id = (cc >> 24) & 63u;
    const uint32_t rear_depth = cd * 0x200u + ((cd + 1u) / 0x8000u) * 0x1ffu;
    const DkImageView *views[TARGETS];
    State states[2];
    const State *was = NULL;
    int bound_key = 0x7fffffff, reference = -1;
    int skinned_bound = 0; /* the vertices' slot: the list's rows, or the skin output's (skinned draws) */
    /* dyn_res: the draws over the target's upper-left drawn_w x drawn_h (the same clip space: only the viewport
     * shrinks), the pack growing them back into raster3d's full-size targets */
    const int dyn = n3.pack_dyn_ok && !n3.full_only && frame->dyn_width > 0 && frame->dyn_height > 0 &&
                    frame->dyn_width <= frame->width && frame->dyn_height <= frame->height &&
                    (frame->dyn_width < frame->width || frame->dyn_height < frame->height);
    const int drawn_w = dyn ? frame->dyn_width : frame->width, drawn_h = dyn ? frame->dyn_height : frame->height;
    Params pr;
    memset(&pr, 0, sizeof(pr));
    n3.dyn_drawn = dyn;
    pr.scale = (uint32_t)frame->scale;
    pr.width = (uint32_t)frame->width;
    pr.height = (uint32_t)frame->height;
    pr.disp3dcnt = frame->disp3dcnt;
    pr.swap_params = frame->swap_params;
    pr.alpha_ref = frame->alpha_ref;
    pr.clear_color = frame->clear_color;
    pr.clear_depth = frame->clear_depth;
    pr.smooth = frame->smooth | (ds_decoding ? (frame->ds_probe & 3u) << 8 : 0u); /* native3d_hd.hlsl's probe */
    pr.origin_x = frame->origin_x;
    pr.fine = frame->fine;
    pr.outputs = (uint32_t)n3.outputs | (n3.depth_read ? 16u : 0u); /* 16: native3d_pack_lean's */
    /* a DS pixel's column and row to the clip space's -1..1, row 0 at -1 (deko3d's upper-left origin);
     * gpu_native3d.c's, N target pixels a DS pixel */
    pr.to_clip[0] = 2.0f * (float)frame->scale / (float)frame->width;
    pr.to_clip[1] = -2.0f * (float)frame->origin_x * (float)frame->scale / (float)frame->width - 1.0f;
    /* the same as the PC: the tested Switch picture was upside down otherwise */
    pr.to_clip[2] = -2.0f * (float)frame->scale / (float)frame->height;
    pr.to_clip[3] = 1.0f;
    memcpy(pr.toon, frame->toon, sizeof(pr.toon));
    if (dyn) {
        pr.dyn[0] = (float)drawn_w / (float)frame->width;
        pr.dyn[1] = (float)drawn_h / (float)frame->height;
        pr.dyn[2] = (float)drawn_w;
        pr.dyn[3] = (float)drawn_h;
    }
    memcpy(dkMemBlockGetCpuAddr(n3.params), &pr, sizeof(pr));

    for (int i = 0; i < TARGETS; ++i) {
        views[i] = &n3.target_view[i];
    }
    dkCmdBufBindRenderTargets(cmd, views, TARGETS, &n3.depth_view);
    {
        const DkViewport viewport = {0.0f, 0.0f, (float)drawn_w, (float)drawn_h, 0.0f, 1.0f};
        const DkScissor scissor = {0, 0, (uint32_t)drawn_w, (uint32_t)drawn_h};
        DkVtxAttribState attrib;
        const DkVtxBufferState stride = {2u * sizeof(uint32_t), 0};
        dkCmdBufSetViewports(cmd, 0, &viewport, 1);
        dkCmdBufSetScissors(cmd, 0, &scissor, 1);
        bind_rasterizer(cmd, 0);
        /* the "equal" test passes up to 0x200 nearer (native3d.hlsl): 24-bit depth units, exact in Z24S8 */
        dkCmdBufSetDepthBias(cmd, -512.0f, 0.0f, 0.0f);
        /* each corner: its vertex and its polygon */
        memset(&attrib, 0, sizeof(attrib));
        attrib.bufferId = 0;
        attrib.offset = 0;
        attrib.size = DkVtxAttribSize_2x32;
        attrib.type = DkVtxAttribType_Uint;
        dkCmdBufBindVtxAttribState(cmd, &attrib, 1);
        dkCmdBufBindVtxBufferState(cmd, &stride, 1);
        dkCmdBufBindVtxBuffer(cmd, 0, dkMemBlockGetGpuAddr(n3.corners), n3.corners_bytes);
    }
    dkCmdBufBindUniformBuffers(cmd, DkStage_Vertex, 0, &params, 1);
    dkCmdBufBindUniformBuffers(cmd, DkStage_Fragment, 0, &params, 1);
    {
        /* native3d_hd.hlsl's reads the replacements' entries and the polygons' ds slots */
        const DkBufExtents vertex[5] = {buffers[0], buffers[1], buffers[2], buffers[3],
                                        {dkMemBlockGetGpuAddr(n3.corners) + n3.slots_at, n3.corners_bytes - n3.slots_at}};
        dkCmdBufBindStorageBuffers(cmd, DkStage_Vertex, 0, vertex, 5);
    }
    if (hw_now) {
        /* hd_hw_tex: native3d_hd_hw.vert's handles (hd_deko3d.c's; its images' set bound by raster3d_deko3d.c) */
        const DkBufExtents handles = cycle_handles(khdays_hd_nx_image_handles());
        dkCmdBufBindStorageBuffers(cmd, DkStage_Vertex, 5, &handles, 1);
    }
    dkCmdBufBindStorageBuffers(cmd, DkStage_Fragment, 0, buffers, 4);
    n3.texels = frame->hd_texels != 0u;
    n3.fast = n3.texels && frame->vram_texels != 0u;
    n3.early = n3.fast && frame->early != 0u; /* ps_early_z reads as ps_fast_z */
    /* native3d_hd.hlsl reads the replacements through the texture cache, its texel the nearest (smoothing off) */
    n3.slim = n3.texels && frame->slim != 0u && (frame->smooth & 1u) == 0u && frame->probe == 0u;
    n3.probe = n3.fast ? (int)frame->probe : 0; /* the probes read through the texture cache as ps_fast */
    n3.slim_ds = n3.slim && n3.fast && frame->slim_ds != 0u; /* native3d_ds_slim.hlsl reads the DS's texels as ps_fast */
    n3.split = n3.slim && n3.fast && n3.probe == 0 && frame->split <= 5u ? (int)frame->split : 0; /* the plain ones read as ps_fast */
    if (n3.texels) {
        dkCmdBufBindTexture(cmd, DkStage_Fragment, 3, dkMakeTextureHandle(frame->hd_texels - 1u, 0));
    }
    if (n3.fast) {
        dkCmdBufBindTexture(cmd, DkStage_Fragment, 4, dkMakeTextureHandle(frame->vram_texels - 1u, 0));
    }
    if (probe.on) {
        const KhdaysSwitchSettings *st = khdays_switch_settings();
        memset(dkMemBlockGetCpuAddr(probe.block), 0, PROBE3D_STAMPS * 16u); /* a missing report reads 0 */
        khdays_probe3d_segments_begin(&probe.segments);
        probe.skip = (st->probe_skip_skinned ? PROBE3D_SKIP(PROBE3D_SKIN) : 0u) |
                     (st->probe_skip_rooms ? PROBE3D_SKIP(PROBE3D_ROOM) : 0u) |
                     (st->probe_skip_ds ? PROBE3D_SKIP(PROBE3D_DS) : 0u);
        probe_stamp(cmd, PROBE3D_AT_START);
    }
    if (ds_decoding) {
        ds_unrecorded = 0;
        if (ds_jobs > 0u) {
            /* hd_3d_ds_decode: the picture's new and changed DS textures, decoded before the draws read them (the
             * texture cache's copy of the last picture's dropped) */
            const DkGpuAddr ds_gpu = dkMemBlockGetGpuAddr(n3.ds);
            const DkShader *decode[] = {&n3.ds_decode};
            const DkBufExtents decode_buffers[3] = {
                buffers[2], {ds_gpu, DS_JOBS_BYTES}, {ds_gpu + DS_TEXELS_AT, DS_TEXEL_WORDS * 4u}};
            dkCmdBufBindShaders(cmd, DkStageFlag_Compute, decode, 1);
            dkCmdBufBindStorageBuffers(cmd, DkStage_Compute, 0, decode_buffers, 3);
            dkCmdBufDispatchCompute(cmd, (ds_total + 63u) / 64u, 1, 1);
            dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image);
        }
        if (khdays_native3d_nx_decode_stamp != 0) {
            dkCmdBufReportCounter(cmd, DkCounter_Timestamp, khdays_native3d_nx_decode_stamp); /* the decode done */
        }
        /* native3d_ds_lean reads the words as RGBA8 (its own view of them), native3d_ds_slim as uint */
        dkCmdBufBindTexture(cmd, DkStage_Fragment, 5,
                            dkMakeTextureHandle((ds_lean ? frame->ds_rgba : frame->ds_texels) - 1u, 0));
    }
    if (probe.on) {
        probe_stamp(cmd, PROBE3D_AT_DECODE);
    }

    /* the rear plane: the clear colour, depth and polygon ID as the targets' clear values (the clear image
     * drawn instead); an empty pixel (alpha 0) takes the first translucent colour drawn on it whole */
    /* clear_skip: a frame whose clears repeat the last frame's (same colour, depth, id, targets, area) with
     * nothing drawn since (an empty frame) leaves the targets as the last clear made them */
    int skip_clears = 0;
    if (khdays_switch_settings()->clear_skip && !probe.on) {
        const uint32_t key[8] = {cc, cd, frame->disp3dcnt & 0x4000u, (uint32_t)frame->fine, (uint32_t)n3.outputs,
                                 (uint32_t)drawn_w, (uint32_t)drawn_h, 0u};
        skip_clears = kh_cs_clear(&n3.clear_skip, key, sizeof(key));
        if (++n3.clear_frames >= 300u) {
            log_present("clear_skip: %llu of %llu clears left out in %u frames (%llu skipped, %llu sent in all)",
                        (unsigned long long)(n3.clear_skip.skipped - n3.clear_logged_skipped),
                        (unsigned long long)(n3.clear_skip.skipped + n3.clear_skip.sent - n3.clear_logged_skipped -
                                             n3.clear_logged_sent),
                        n3.clear_frames, (unsigned long long)n3.clear_skip.skipped,
                        (unsigned long long)n3.clear_skip.sent);
            n3.clear_logged_skipped = n3.clear_skip.skipped;
            n3.clear_logged_sent = n3.clear_skip.sent;
            n3.clear_frames = 0;
        }
    }
    if (!skip_clears && !(frame->disp3dcnt & 0x4000u)) {
        const float cmax = frame->fine ? 255.0f : 63.0f;
        float rgb[3], clear[TARGETS][4];
        for (int c = 0; c < 3; ++c) {
            const uint32_t v = (cc >> (5 * c)) & 31u;
            rgb[c] = (float)(frame->fine ? (v << 3) | (v >> 2) : v != 0u ? v * 2u + 1u : 0u) / cmax;
        }
        memset(clear, 0, sizeof(clear));
        if (alpha > 0u) {
            clear[0][0] = rgb[0];
            clear[0][1] = rgb[1];
            clear[0][2] = rgb[2];
            clear[1][3] = 1.0f;
        } else {
            clear[0][3] = 1.0f;
        }
        clear[2][0] = (float)fog;
        clear[2][3] = 1.0f;
        clear[3][0] = (float)id / 255.0f;
        clear[3][3] = 1.0f;
        clear[4][3] = (float)alpha / 31.0f;
        clear[5][0] = (float)rear_depth;
        for (int i = 0; i < TARGETS; ++i) {
            if ((target_output[i] & ~n3.outputs) == 0) {
                dkCmdBufClearColor(cmd, (uint32_t)i, DkColorMask_RGBA, clear[i]);
            }
        }
    }
    if (!skip_clears) {
        dkCmdBufClearDepthStencil(cmd, true, (float)rear_depth / 16777216.0f, 0xff, (uint8_t)id);
    }
    if (probe.on && khdays_switch_settings()->probe_tiny_viewport) {
        const DkScissor tiny = {0, 0, 1, 1}; /* no pixels: the vertices, triangles and fixed costs alone */
        dkCmdBufSetScissors(cmd, 0, &tiny, 1);
    }
    if (frame->disp3dcnt & 0x4000u) {
        state_for(REAR, n3.outputs, &states[0]);
        bind_state(cmd, &states[0], NULL);
        was = &states[0];
        dkCmdBufSetStencil(cmd, DkFace_FrontAndBack, states[0].write_mask, (uint8_t)id, states[0].compare_mask);
        dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
        kh_cs_drawn(&n3.clear_skip);
        if (khdays_native3d_nx_zcull()) {
            /* the clear image's depth is the shader's: Z-cull forgets what it knew of the cleared depth */
            dkCmdBufBarrier(cmd, DkBarrier_Fragments, DkInvalidateFlags_Zcull);
        }
        bound_key = REAR;
    }
    if (probe.on) {
        probe_stamp(cmd, PROBE3D_AT_CLEARS);
    }
    if (draw_count > 0) {
        kh_cs_drawn(&n3.clear_skip); /* clear_skip: the targets are drawn to from here */
    }
    if (occl.on) {
        /* every report starts "unwritten" so a missing one is not read as 0 samples */
        uint64_t *words = (uint64_t *)dkMemBlockGetCpuAddr(occl.block);
        for (int w = 0; w < 2 * OCCL_SLOTS; ++w) {
            words[w] = OCCL_REPORT_UNWRITTEN;
        }
        occl.count = 0;
        occl.unqueried = 0;
        ++occl.frame_no;
        dkCmdBufReportCounter(cmd, DkCounter_Timestamp, dkMemBlockGetGpuAddr(occl.block) + 16u * OCCL_AT_START);
    }
    /* depth_prepass: the solid HD polygons' depth first (no colour, no texture), then the picture's pass shades a
     * pixel of theirs only where it ends nearest -- a room merged into ~109 draws cannot be sorted nearest-first
     * inside them, and every hidden layer was shaded and textured. The same picture: their colour pass tests LEQUAL
     * against their own depth (the same vertex shader: the same depth to the bit); any other draw sees the solid
     * depth early, where it would have been painted over by it anyway */
    const int prepass = n3.depth_only_ok && n3.split != 1 && n3.split != 5 && !probe.on && prepass_on();
    unsigned prepassed = 0;
    if (prepass) {
        State p;
        int key = 0x7fffffff, ok = 0, bound = 0;
        for (int i = 0; i < draw_count; ++i) {
            const Draw *d = &draws[i];
            if (d->key < 0)
                continue;
            if (d->key != key) {
                state_for(d->key, n3.outputs, &p);
                key = d->key;
                ok = prepass_draw(&p);
            }
            if (!ok)
                continue;
            if (!bound) {
                const DkShader *depth_shaders[2] = {&n3.hd_hw_vs, &n3.depth_only_ps};
                DkDepthStencilState depth = p.depth;
                DkColorWriteState none;
                dkColorWriteStateDefaults(&none);
                for (int t = 0; t < TARGETS; ++t)
                    dkColorWriteStateSetMask(&none, (uint32_t)t, 0);
                depth.stencilTestEnable = false;
                dkCmdBufBindShaders(cmd, DkStageFlag_GraphicsMask, depth_shaders, 2);
                bind_rasterizer(cmd, 0);
                dkCmdBufBindDepthStencilState(cmd, &depth);
                dkCmdBufBindColorWriteState(cmd, &none);
                bound = 1;
            }
            if ((int)d->skinned != skinned_bound) {
                DkBufExtents rows = buffers[1];
                if (d->skinned)
                    khdays_skin_nx_arena(&rows.addr, &rows.size);
                dkCmdBufBindStorageBuffers(cmd, DkStage_Vertex, 1, &rows, 1);
                dkCmdBufBindStorageBuffers(cmd, DkStage_Fragment, 1, &rows, 1);
                skinned_bound = d->skinned != 0;
            }
            dkCmdBufDraw(cmd, DkPrimitive_Triangles, d->count, 1, d->first, 0);
            ++prepassed;
        }
        if (bound) {
            was = NULL; /* the picture's pass binds every state again */
            bound_key = 0x7fffffff;
            reference = -1;
        }
    }
    n3_prepassed += prepassed;
    n3_prepass_frames += prepass != 0;
    if (++n3_prepass_window >= 300u) {
        if (khdays_switch_settings()->depth_prepass != 0)
            log_present("depth_prepass: on in %u of 300 frames, %u solid HD draws a frame's depth first (ab turn %d)",
                        n3_prepass_frames, n3_prepass_frames ? n3_prepassed / n3_prepass_frames : 0u,
                        khdays_switch_ab_turn());
        n3_prepassed = n3_prepass_frames = n3_prepass_window = 0;
    }
    for (int i = 0; i < draw_count; ++i) {
        const Draw *d = &draws[i];
        const int group = probe.on ? khdays_probe3d_group(d->key, d->skinned, d->mod) : 0;
        if (probe.on && khdays_probe3d_segment_draw(&probe.segments, group)) {
            probe_stamp(cmd, PROBE3D_AT_SEGMENT(probe.segments.count - 2)); /* the last segment's end */
        }
        if (n3.lean && (d->key == CLEAR_MASKS || d->key == CLEAR_TRANSLUCENT)) {
            /* a stencil bit wiped over the picture: the GPU's own clear, not a triangle's pixels (deko3d puts the
             * bound stencil mask back after it; no other state changes) */
            dkCmdBufClearDepthStencil(cmd, false, 0.0f, d->key == CLEAR_MASKS ? 0x80 : 0x40, 0);
            continue;
        }
        if (d->key != bound_key) {
            State *s = &states[was == &states[0] ? 1 : 0];
            state_for(d->key, n3.outputs, s);
            if (prepassed > 0 && prepass_draw(s))
                s->depth.depthCompareOp = DkCompareOp_Lequal; /* its own pre-passed depth passes */
            bind_state(cmd, s, was);
            was = s;
            bound_key = d->key;
            reference = -1;
        }
        if (reference != (int)d->reference) {
            dkCmdBufSetStencil(cmd, DkFace_FrontAndBack, was->write_mask, d->reference, was->compare_mask);
            reference = (int)d->reference;
        }
        /* a skinned draw reads its rows from the skin output (KHDAYS_G3D_SKINNED: khdays_skin_nx_arena),
         * the vertices' slot rebound to the whole arena: the rows' numbers index it directly */
        if ((int)d->skinned != skinned_bound) {
            DkBufExtents rows = buffers[1];
            if (d->skinned) {
                khdays_skin_nx_arena(&rows.addr, &rows.size); /* the kernel's rows (records need it open) */
            }
            dkCmdBufBindStorageBuffers(cmd, DkStage_Vertex, 1, &rows, 1);
            dkCmdBufBindStorageBuffers(cmd, DkStage_Fragment, 1, &rows, 1);
            skinned_bound = d->skinned != 0;
        }
        if (probe.on) {
            if (probe.skip & PROBE3D_SKIP(group)) {
                continue;
            }
            ++probe.counts.draws[group];
            probe.counts.corners[group] += d->key < 0 ? 3u : d->count;
        }
        {
            /* occl_probe: a model draw (a mod's) wrapped in a samples-passed query, drawn as always */
            const int query = occl.on && d->mod && d->key >= 0;
            int q = -1;
            if (query) {
                if (occl.count < OCCL_MAX_QUERIES) {
                    q = occl.count++;
                    occl.q[q].tris = d->count / 3u;
                    occl.q[q].verts = d->count;
                    dkCmdBufResetCounter(cmd, DkCounter_SamplesPassed);
                } else {
                    ++occl.unqueried;
                }
            }
            if (d->key < 0) {
                dkCmdBufDraw(cmd, DkPrimitive_Triangles, 3, 1, 0, 0);
            } else {
                dkCmdBufDraw(cmd, DkPrimitive_Triangles, d->count, 1, d->first, 0);
            }
            if (q >= 0) {
                dkCmdBufReportCounter(cmd, DkCounter_SamplesPassed,
                                      dkMemBlockGetGpuAddr(occl.block) + 16u * (uint32_t)OCCL_AT_QUERY(q));
            }
        }
    }
    if (occl.on) {
        dkCmdBufReportCounter(cmd, DkCounter_Timestamp, dkMemBlockGetGpuAddr(occl.block) + 16u * OCCL_AT_END);
        occl.recorded = 1;
    }

    if (probe.on && probe.segments.count > 0) {
        probe_stamp(cmd, PROBE3D_AT_SEGMENT(probe.segments.count - 1));
    }
    if (probe.on && khdays_switch_settings()->probe_tiny_viewport) {
        const DkScissor whole = {0, 0, (uint32_t)drawn_w, (uint32_t)drawn_h};
        dkCmdBufSetScissors(cmd, 0, &whole, 1);
    }
    /* the targets into raster3d's two, once the drawing is done */
    dkCmdBufBarrier(cmd, DkBarrier_Primitives, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
    if (khdays_native3d_nx_stamp != 0) {
        dkCmdBufReportCounter(cmd, DkCounter_Timestamp, khdays_native3d_nx_stamp); /* the draws done */
    }
    if (probe.on) {
        dkCmdBufReportCounter(cmd, DkCounter_Timestamp,
                              dkMemBlockGetGpuAddr(probe.block) + 16u * PROBE3D_AT_DRAWS(probe.segments.count));
    }
    {
        const int lean = n3.lean && n3.pack_lean_ok && !dyn && (n3.outputs & ~OUT_FIRST) == 0 && !(frame->disp3dcnt & 0x4000u);
        const DkShader *pack[] = {lean   ? &n3.pack_lean
                                  : !dyn ? &n3.pack
                                       : &n3.pack_dyn[frame->dyn_fsr == 2u ? 2 : frame->dyn_fsr != 0u ? 1 : 0]};
        DkResHandle images[TARGETS + 2];
        for (int i = 0; i < TARGETS; ++i) {
            images[i] = dkMakeImageHandle(targets + (uint32_t)i);
        }
        images[TARGETS] = dkMakeImageHandle(out_color);
        images[TARGETS + 1] = dkMakeImageHandle(out_attr);
        dkCmdBufBindShaders(cmd, DkStageFlag_Compute, pack, 1);
        dkCmdBufBindStorageBuffers(cmd, DkStage_Compute, 0, &buffers[2], 1);
        dkCmdBufBindUniformBuffers(cmd, DkStage_Compute, 0, &params, 1);
        dkCmdBufBindImages(cmd, DkStage_Compute, 0, images, TARGETS + 2);
        if (lean) {
            dkCmdBufBindTexture(cmd, DkStage_Compute, 0,
                                dkMakeTextureHandle(targets + KHDAYS_NATIVE3D_NX_DEPTH_AT, 0));
        }
        dkCmdBufDispatchCompute(cmd, ((uint32_t)frame->width + 7u) / 8u, ((uint32_t)frame->height + 7u) / 8u, 1);
    }
    dkCmdBufBarrier(cmd, DkBarrier_Primitives, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
    if (probe.on) {
        dkCmdBufReportCounter(cmd, DkCounter_Timestamp,
                              dkMemBlockGetGpuAddr(probe.block) + 16u * PROBE3D_AT_PACK(probe.segments.count));
        probe.inflight = probe.counts;
        probe.recorded = 1;
    }
}

/* occl_probe: the probe frame's reports, read once its picture is finished */
void khdays_native3d_nx_occl_collect(void)
{
    OcclResult r;
    char line[600];
    if (!occl.recorded) {
        return;
    }
    occl.recorded = 0;
    khdays_occl_collect((const uint64_t *)dkMemBlockGetCpuAddr(occl.block), occl.q, occl.count, occl.unqueried, &r);
    khdays_occl_format(&r, occl.frame_no, line, sizeof(line));
    log_present("%s", line);
}

void khdays_native3d_nx_probe_collect(double skin_ms, double raster_ms, double finish_ms)
{
    const KhdaysSwitchSettings *st = khdays_switch_settings();
    const uint64_t now = armGetSystemTick();
    Probe3dSpans spans;
    uint64_t ticks[PROBE3D_STAMPS];
    if (!probe.recorded) {
        return;
    }
    probe.recorded = 0;
    {
        /* each report {value, timestamp} */
        const uint64_t *report = (const uint64_t *)dkMemBlockGetCpuAddr(probe.block);
        for (int i = 0; i < PROBE3D_STAMPS; ++i) {
            ticks[i] = report[2 * i + 1];
        }
    }
    khdays_probe3d_add_counts(&probe.window, &probe.inflight);
    if (khdays_probe3d_frame(&probe.segments, ticks, &spans)) {
        khdays_probe3d_add_spans(&probe.window, &spans, probe.segments.merged);
    } else {
        ++probe.window.untimed;
    }
    khdays_probe3d_add_others(&probe.window, skin_ms, raster_ms, finish_ms);
    if (probe.at == 0) {
        probe.at = now;
    } else if (armTicksToNs(now - probe.at) >= 5000000000ull) {
        char first[768], second[1024], toggles[96];
        snprintf(toggles, sizeof(toggles), "%s%s%s%s%s", st->probe_tiny_viewport ? "tiny_viewport " : "",
                 st->probe_flat_tex ? "flat_tex " : "", st->probe_skip_skinned ? "skip_skinned " : "",
                 st->probe_skip_rooms ? "skip_rooms " : "", st->probe_skip_ds ? "skip_ds " : "");
        khdays_probe3d_format(&probe.window, toggles, first, sizeof(first), second, sizeof(second));
        log_present("%s", first);
        log_present("%s", second);
        memset(&probe.window, 0, sizeof(probe.window));
        probe.at = now;
    }
}
