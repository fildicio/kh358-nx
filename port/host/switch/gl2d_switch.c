/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gl2d_switch.c — see gl2d_switch.h. The emitter's model is DEFERRED: the hooks only record (the
 * shadow's state holds the bindings, bind_program copies its page out), and frame_end replays the
 * frame into the compose's command buffer in the order the hardware wants:
 *
 *   the six targets and the depth cleared (an all-zero texel is "nothing drew here", render2d.h's
 *     own contract; the depth to 1.0, the D24 LESS clear);
 *   the layers' draws, each into its own target -- the b-th text/affine draw of the frame, in the
 *     frame's own b order (gl2d_render2d_frame draws b = 0..3);
 *   the sprites' colour draw (two targets, D24 LESS, writes on: the depth test IS the DS's own
 *     selection, Gate 4b) and the window draw after it (no depth, the meta target's A alone
 *     through its write mask);
 *   the render targets off and a Tiles barrier handing them to the compute (the 29 Nov bands
 *     lesson: never leave a raster-written image bound when the compute reads it);
 *   the stack dispatch, the seven images by the emitter's own descriptor set (the out screen's
 *     view written into slot 0 per frame) and the desc/layer3d/vram as the compose's own buffers.
 *
 * Every deko3d name here is verified against deko3d.h 0.5.0. Build with the port's other switch
 * sources; no game data. */

#include "gl2d_switch.h"

#include "switch_sys.h" /* khdays_switch_settings: the hd_2d_gl lever and its bisect modes */

#include "gl2d_affine_frag_dksh.h"
#include "gl2d_clear_frag_dksh.h"
#include "gl2d_clear_vert_dksh.h"
#include "gl2d_elements_frag_dksh.h"
#include "gl2d_elements_vert_dksh.h"
#include "gl2d_layer_vert_dksh.h"
#include "gl2d_sprites_frag_dksh.h"
#include "gl2d_sprites_vert_dksh.h"
#include "gl2d_stack_comp_dksh.h"
#include "gl2d_text_frag_dksh.h"

#include <stdio.h>
#include <string.h>

/* raster3d_deko3d.c's own */
DkMemBlock khdays_nx_make_block(DkDevice device, uint32_t size, uint32_t flags);
DkMemBlock khdays_nx_make_code_block(DkDevice device, uint32_t bytes, uint32_t shaders, uint32_t flags);
void khdays_nx_shader_publish(DkCmdBuf cmd, DkMemBlock code);
int khdays_nx_load_shader(DkMemBlock code, const unsigned char *dksh, unsigned size, DkShader *shader,
                          uint32_t *code_at);
void log_present(const char *format, ...);
const DkShader *khdays_compose2d_quad_shader(int frag); /* compose2d_deko3d.c's: the PROVEN quads2d
                                                           pair (the canary debugging reads it) */

#define W 256
#define H 192
#define TARGETS 7        /* the four layers', the sprites' two, the elements' fold atlas */
#define MAX_DRAWS 12     /* four layers, the sprites' two passes, spare: each draw's own page slot */
#define UNIFORMS 0x100   /* one page a program (DK_UNIFORM_BUF_ALIGNMENT, the band-uniform lesson) */
#define UNIFORM_ROOM ((MAX_DRAWS + 1) * UNIFORMS) /* the draws' slots and the stack's own */
#define STACK_SLOT (MAX_DRAWS * UNIFORMS)        /* the stack dispatch's page */
#define VERT_AT UNIFORM_ROOM /* the scratch's vertex data, past the uniform pages */
#define VERT_ROOM 0x10000u
#define INDEX_ROOM 0x1000u
#define BINDS 16 /* bind_program events a frame: 4 layers, the sprites' two, the stack's */
/* Both engines record into the one command buffer before it is submitted, so each engine owns a
 * half of the CPU-written scratch and of the descriptor set: one shared copy would hold only the
 * last engine's data by the time the GPU runs the first engine's commands. */
#define SCRATCH_ROOM (UNIFORM_ROOM + VERT_ROOM + INDEX_ROOM)
#define CORNER_AT (SCRATCH_ROOM - 0x100u) /* the CB1 fix's six-corner vertex buffer: the tail */
#define SET_BYTES (8u * DK_IMAGE_DESCRIPTOR_ALIGNMENT)

typedef struct Gl2dDraw {
    uint32_t program;
    uint32_t count;  /* vertices (the layers' 6) or indices (the sprites') */
    uint32_t bind;   /* the bind_program event whose uniform page the draw runs under */
    uint32_t vao;    /* the shadow's VAO name (the sprites' own vertex and index buffers) */
    uint32_t layer;  /* a layer draw's BG: it renders into layer target 1 + layer */
} Gl2dDraw;

static struct {
    int open, said_fallback;
    uint32_t made_scale;
    DkDevice device;
    DkMemBlock code, images, scratch, descriptors;
    DkShader layer_vert, text_frag, affine_frag, sprites_vert, sprites_frag, elements_vert, elements_frag, stack,
        clear_vert, clear_frag;
    DkImage layer[4], spr_colour, spr_meta, depth, el_fold; /* the depth: the sprites' D24 LESS target */
    DkImageView view[9]; /* 1-4 the layers, 5-6 the sprites, 7 the elements' atlas, 8 the depth; slot 0's out view per frame */

    /* the frame being recorded */
    DkCmdBuf cmdbuf;
    const KhdaysGl2dGpu *gpu;
    DkImage *out;
    uint32_t source3d, scale;
    uint8_t bind_pages[BINDS][UNIFORMS]; /* each bind_program's own page (the sprites' two passes
                                             differ by their pass word) */
    uint32_t binds_n, last_bind;
    Gl2dDraw draws[MAX_DRAWS];
    uint32_t draws_n, layer_draws;
    DkGpuAddr spr_index; /* where the sprite draw's indices landed in the scratch */

    uint8_t *scratch_cpu; /* the uniforms and the vertex/index data: this engine's half */
    DkGpuAddr scratch_gpu;
    uint32_t set_at;      /* this engine's descriptor set: its byte offset in `descriptors' */

    gl2d_ctx ctx;

    /* the frame's draws by program, counted in hook_draw for a fault's summary (khdays_gl2d_describe) */
    uint32_t last_layers, last_sprites, last_elements;
} g;

/* ---- the shadow's frame: record only ------------------------------------------------------- */

static void hook_frame_begin(void *user)
{
    (void)user;
    g.draws_n = 0;
    g.layer_draws = 0;
    g.binds_n = 0;
    g.last_bind = 0;
    g.last_layers = 0;
    g.last_sprites = 0;
    g.last_elements = 0;
}

/* THE STALE-PAGE FIX (3 Dec): the page is copied from the shadow when the draw (or the stack's
 * dispatch) happens, never at bind time. bind_program fires only when the program CHANGES and
 * BEFORE gl2d_program_uniform writes the new page, so the old hook gave a layer the previous
 * call's page (the other engine's or last frame's) and gave a second same-program draw (BG1
 * after BG0, the sprites' window pass, the stack) its predecessor's page. Those are the missing
 * day text and dialogue box, and the stale stack page is the magenta of 3 Dec. */
static uint32_t snapshot_page(uint32_t program)
{
    if (g.binds_n >= BINDS) {
        return BINDS - 1u;
    }
    memset(g.bind_pages[g.binds_n], 0, UNIFORMS);
    if (program >= 1u && program <= GL2D_MAX_PROGRAMS && g.ctx.state.programs[program - 1].used) {
        memcpy(g.bind_pages[g.binds_n], g.ctx.state.programs[program - 1].uniforms, UNIFORMS);
    }
    g.last_bind = g.binds_n;
    return g.binds_n++;
}

static void hook_draw(void *user, uint32_t mode, uint32_t first, uint32_t count, const gl2d_state *s)
{
    (void)user;
    (void)mode;
    (void)first;
    if (count == 0u) {
        return;
    }
    /* the tally first, whatever the tables have room for: a fault's summary wants the frame's shape
       (an element record is a quad, six indices; a sprite pass six a sprite) */
    if (s->program == 4u) {
        g.last_elements += count / 6u;
    } else if (s->program == 3u) {
        ++g.last_sprites;
    } else {
        ++g.last_layers;
    }
    if (g.draws_n < MAX_DRAWS) {
        g.draws[g.draws_n].program = s->program;
        g.draws[g.draws_n].count = count;
        g.draws[g.draws_n].bind = snapshot_page(s->program);
        g.draws[g.draws_n].vao = s->vao;
        g.draws[g.draws_n].layer = (uint32_t)g.ctx.layer;
        ++g.draws_n;
    }
}

/* ---- the resources ----------------------------------------------------------------------- */

static int open(DkDevice device)
{
    static const gl2d_emitter emitter = {
        NULL,          /* user */
        NULL, NULL, NULL, NULL, NULL, /* the object lifetimes: the shadow owns its copies */
        hook_frame_begin,
        NULL,          /* blend: the layer and sprite draws take none */
        NULL,          /* scissor: none */
        NULL,          /* viewport: the emitter sets its own */
        NULL,          /* bind_program: the pages are taken at draw time (snapshot_page) */
        NULL,          /* bind_texture: the GPU table is the driver's, not the shadow's */
        NULL,          /* bind_fbo */
        NULL,          /* bind_vao: the draw's own state carries it */
        NULL,          /* clear: the targets are cleared in the replay */
        hook_draw,
        NULL,          /* frame_end: the driver replays when the shadow's frame is done */
    };
    DkImageLayoutMaker maker;
    DkImageLayout layout;
    uint32_t code_at = 0, align, images_bytes = 0;

    g.device = device;
    gl2d_init(&g.ctx, &emitter);
    g.code = khdays_nx_make_code_block(device,
                                  gl2d_layer_vert_dksh_size + gl2d_text_frag_dksh_size +
                                      gl2d_affine_frag_dksh_size + gl2d_sprites_vert_dksh_size +
                                      gl2d_sprites_frag_dksh_size + gl2d_elements_vert_dksh_size +
                                      gl2d_elements_frag_dksh_size + gl2d_stack_comp_dksh_size +
                                      gl2d_clear_vert_dksh_size + gl2d_clear_frag_dksh_size +
                                      10u * DK_SHADER_CODE_ALIGNMENT, 10,
                                  DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code);
    g.scratch = khdays_nx_make_block(device, 2u * SCRATCH_ROOM,
                                     DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    /* two descriptor sets (one an engine): the seven images the stack reads, the out screen's slot
     * written per frame */
    g.descriptors = khdays_nx_make_block(device, 2u * SET_BYTES,
                                        DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    if (g.code == NULL || g.scratch == NULL || g.descriptors == NULL) {
        return 0;
    }
    g.scratch_cpu = (uint8_t *)dkMemBlockGetCpuAddr(g.scratch);
    g.scratch_gpu = dkMemBlockGetGpuAddr(g.scratch);
    if (!khdays_nx_load_shader(g.code, gl2d_layer_vert_dksh, gl2d_layer_vert_dksh_size, &g.layer_vert, &code_at) ||
        !khdays_nx_load_shader(g.code, gl2d_text_frag_dksh, gl2d_text_frag_dksh_size, &g.text_frag, &code_at) ||
        !khdays_nx_load_shader(g.code, gl2d_affine_frag_dksh, gl2d_affine_frag_dksh_size, &g.affine_frag,
                               &code_at) ||
        !khdays_nx_load_shader(g.code, gl2d_sprites_vert_dksh, gl2d_sprites_vert_dksh_size, &g.sprites_vert,
                               &code_at) ||
        !khdays_nx_load_shader(g.code, gl2d_sprites_frag_dksh, gl2d_sprites_frag_dksh_size, &g.sprites_frag,
                               &code_at) ||
        !khdays_nx_load_shader(g.code, gl2d_elements_vert_dksh, gl2d_elements_vert_dksh_size, &g.elements_vert,
                               &code_at) ||
        !khdays_nx_load_shader(g.code, gl2d_elements_frag_dksh, gl2d_elements_frag_dksh_size, &g.elements_frag,
                               &code_at) ||
        !khdays_nx_load_shader(g.code, gl2d_stack_comp_dksh, gl2d_stack_comp_dksh_size, &g.stack, &code_at) ||
        !khdays_nx_load_shader(g.code, gl2d_clear_vert_dksh, gl2d_clear_vert_dksh_size, &g.clear_vert, &code_at) ||
        !khdays_nx_load_shader(g.code, gl2d_clear_frag_dksh, gl2d_clear_frag_dksh_size, &g.clear_frag,
                               &code_at)) {
        return 0;
    }
    /* the targets' room: the six screen-sized ones and the depth at the path's largest N (4x, the
       coverage rule's own cap), the elements' fold atlas beside them (eight blocks stacked) */
    dkImageLayoutMakerDefaults(&maker, device);
    maker.flags = DkImageFlags_UsageRender | DkImageFlags_UsageLoadStore;
    maker.format = DkImageFormat_RGBA8_Unorm;
    maker.dimensions[0] = W * 4u;
    maker.dimensions[1] = H * 4u;
    dkImageLayoutInitialize(&layout, &maker);
    align = dkImageLayoutGetAlignment(&layout);
    images_bytes = 6u * dkImageLayoutGetSize(&layout);
    maker.dimensions[0] = W * 4u;
    maker.dimensions[1] = 8u * H * 4u; /* the elements' fold: the four slots' and the four prios' blocks */
    dkImageLayoutInitialize(&layout, &maker);
    images_bytes += dkImageLayoutGetSize(&layout);
    dkImageLayoutMakerDefaults(&maker, device);
    maker.flags = DkImageFlags_UsageRender;
    maker.format = DkImageFormat_Z24S8; /* native3d's own choice (hd_depth24): the safe depth form */
    maker.dimensions[0] = W * 4u;
    maker.dimensions[1] = H * 4u;
    dkImageLayoutInitialize(&layout, &maker);
    images_bytes += dkImageLayoutGetSize(&layout);
    g.images = khdays_nx_make_block(device, (uint32_t)(images_bytes + 7ull * align + 0xfffU) & ~0xfffU,
                                    DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
    if (g.images == NULL) {
        return 0;
    }
    g.open = 1;
    log_present("gpu2d: hd_2d_gl: the raster 2D backend open (%u bytes of targets' room, compose2d's own queue)",
                (unsigned)((images_bytes + 7ull * align + 0xfffU) & ~0xfffU));
    return 1;
}

/* (Re)makes the targets when the scale changes. 0 on failure. */
static int make_targets(void)
{
    DkImageLayoutMaker maker;
    DkImageLayout layout;
    DkImage *all[TARGETS] = {&g.layer[0], &g.layer[1], &g.layer[2], &g.layer[3], &g.spr_colour, &g.spr_meta,
                             &g.el_fold};
    uint8_t *descriptors = (uint8_t *)dkMemBlockGetCpuAddr(g.descriptors);
    uint32_t at = 0, size, align, fold_bytes;
    int i;

    dkImageLayoutMakerDefaults(&maker, g.device);
    maker.flags = DkImageFlags_UsageRender | DkImageFlags_UsageLoadStore;
    maker.format = DkImageFormat_RGBA8_Unorm;
    maker.dimensions[0] = W * g.scale;
    maker.dimensions[1] = H * g.scale;
    dkImageLayoutInitialize(&layout, &maker);
    size = (uint32_t)dkImageLayoutGetSize(&layout);
    align = dkImageLayoutGetAlignment(&layout);
    for (i = 0; i < 6; ++i) {
        at = (at + align - 1u) & ~(align - 1u);
        dkImageInitialize(all[i], &layout, g.images, at);
        dkImageViewDefaults(&g.view[1 + i], all[i]);
        for (uint32_t set = 0; set < 2u; ++set) {
            dkImageDescriptorInitialize((DkImageDescriptor *)(descriptors + set * SET_BYTES +
                                                              (1u + (uint32_t)i) * DK_IMAGE_DESCRIPTOR_ALIGNMENT),
                                       &g.view[1 + i], true, false);
        }
        at += size;
    }
    /* the elements' fold atlas: one image, eight blocks of the screen's size stacked (the four BG
       slots' folds and the four sprite priorities'), the descriptor's own slot 7 */
    at = (at + align - 1u) & ~(align - 1u);
    maker.dimensions[0] = W * g.scale;
    maker.dimensions[1] = 8u * H * g.scale;
    dkImageLayoutInitialize(&layout, &maker);
    fold_bytes = (uint32_t)dkImageLayoutGetSize(&layout);
    dkImageInitialize(&g.el_fold, &layout, g.images, at);
    dkImageViewDefaults(&g.view[7], &g.el_fold);
    for (uint32_t set = 0; set < 2u; ++set) {
        dkImageDescriptorInitialize((DkImageDescriptor *)(descriptors + set * SET_BYTES +
                                                          7u * DK_IMAGE_DESCRIPTOR_ALIGNMENT),
                                   &g.view[7], true, false);
    }
    at += fold_bytes;
    dkImageLayoutMakerDefaults(&maker, g.device);
    maker.flags = DkImageFlags_UsageRender;
    maker.format = DkImageFormat_Z24S8; /* native3d's own (hd_depth24): the safe depth form */
    maker.dimensions[0] = W * g.scale;
    maker.dimensions[1] = H * g.scale;
    dkImageLayoutInitialize(&layout, &maker);
    at = (at + align - 1u) & ~(align - 1u);
    dkImageInitialize(&g.depth, &layout, g.images, at);
    dkImageViewDefaults(&g.view[8], &g.depth); /* the replay's own depth bind */
    g.made_scale = g.scale;
    return 1;
}

/* ---- the replay -------------------------------------------------------------------------- */

/* The GPU buffers a program's units mean (gl2d_switch.h's table). */
static void unit_extents(uint32_t program, DkBufExtents out[4])
{
    const KhdaysGl2dGpu *gpu = g.gpu;
    if (program == 1u) { /* the text layer: desc, bg, bgext, hd */
        out[0].addr = gpu->desc;
        out[0].size = gpu->desc_bytes;
        out[1].addr = gpu->bg;
        out[1].size = gpu->bg_bytes;
        out[2].addr = gpu->bgext;
        out[2].size = gpu->bgext_bytes;
        out[3].addr = gpu->hd;
        out[3].size = gpu->hd_bytes;
    } else if (program == 2u) { /* the affine/bitmap layers: bg, bgext, palette, hd */
        out[0].addr = gpu->bg;
        out[0].size = gpu->bg_bytes;
        out[1].addr = gpu->bgext;
        out[1].size = gpu->bgext_bytes;
        out[2].addr = gpu->palette;
        out[2].size = 0x400u;
        out[3].addr = gpu->hd;
        out[3].size = gpu->hd_bytes;
    } else if (program == 4u) { /* DEAD BRANCH: the elements bind their own local inputs[3]
                                   (desc, bgext, hd) at firstId=1 -- slots 1/2/3, matching the
                                   frag's declarations; unit_extents is never called for them.
                                   Kept correct for any future firstId=0 call: slot 0 a dummy,
                                   desc/bgext/hd at 1/2/3 (3 Dec: an earlier comment here
                                   claimed a binding bug that was NOT one -- the call site's
                                   firstId was the missing fact) */
        out[0].addr = g.scratch_gpu;
        out[0].size = 0x100u;
        out[1].addr = gpu->desc;
        out[1].size = gpu->desc_bytes;
        out[2].addr = gpu->bgext;
        out[2].size = gpu->bgext_bytes;
        out[3].addr = gpu->hd;
        out[3].size = gpu->hd_bytes;
    } else { /* the sprites: obj, objext, palette, hd */
        out[0].addr = gpu->obj;
        out[0].size = gpu->obj_bytes;
        out[1].addr = gpu->objext;
        out[1].size = gpu->objext_bytes;
        out[2].addr = gpu->palette;
        out[2].size = 0x400u;
        out[3].addr = gpu->hd;
        out[3].size = gpu->hd_bytes;
    }
}

/* THE CB1 FIX (2 Dec, the fault hunt's end): the six corners as (x, y) DS pixels, the vertex
 * buffer the clear/layer stages take as an attribute. Taking the corners from gl_VertexID
 * instead compiled to the DRIVER's constbuf-1 system-values table (the .dksh carried cb1
 * off=512 sz=192) -- a path no shader ever successfully ran on the compose's queue, and every
 * gl2d draw produced no fragments, faultlessly, through four earlier fixes. The attribute is
 * the pattern of every proven stage (present.vert, native3d.vert: all cb1 0,0). */
static void write_corners(void)
{
    static const float corners[6][2] = {{0.0f, 0.0f},    {0.0f, 192.0f},  {256.0f, 0.0f},
                                       {256.0f, 192.0f}, {0.0f, 192.0f}, {256.0f, 0.0f}};
    memcpy(g.scratch_cpu + CORNER_AT, corners, sizeof(corners));
}

static void clear_targets(void)
{
    /* ONE full-screen quad instead of deko3d's clear commands: the port never ran their shadow-ram
     * and MME-macro machinery on this queue before, and the pusher desynced there (the field's
     * [b197:984], the startup hang). All seven colour targets bound at once (blend One, Zero writes
     * the zeros) with the depth beside them: the quad's own z = 1.0 and a depth pass of Always with
     * writes on clear it in the same draw. */
    const DkImageView *targets[7] = {&g.view[1], &g.view[2], &g.view[3], &g.view[4],
                                     &g.view[5], &g.view[6], &g.view[7]};
    const DkShader *sh[2] = {&g.clear_vert, &g.clear_frag};
    DkRasterizerState raster;
    DkColorState color;
    DkColorWriteState write;
    DkDepthStencilState depth_always;
    DkBlendState replaces[7]; /* one a colour target: the MRT's own seven */
    DkViewport viewport;
    DkScissor scissor;
    /* the dummy vertex state the working quads pass binds for its own gl_VertexID-only draws
       ("a state fully bound, fetching nothing the shader looks at") -- here it carries the
       CORNER buffer the CB1-fixed shaders actually read (write_corners above) */
    DkVtxAttribState corner_attrib;
    DkVtxBufferState corner_vbuf;
    DkBufExtents corner_vb[1];
    int i;

    dkCmdBufBindRenderTargets(g.cmdbuf, targets, 7, &g.view[8]);
    dkCmdBufBindShaders(g.cmdbuf, DkStageFlag_GraphicsMask, sh, 2);
    dkRasterizerStateDefaults(&raster);
    raster.cullMode = DkFace_None; /* the clear quad must land whatever way it wound -- the same
                                      default-cull trap as the draws below (2 Dec: the targets
                                      never cleared either) */
    dkCmdBufBindRasterizerState(g.cmdbuf, &raster);
    dkColorStateDefaults(&color);
    dkCmdBufBindColorState(g.cmdbuf, &color);
    dkColorWriteStateDefaults(&write);
    dkCmdBufBindColorWriteState(g.cmdbuf, &write);
    memset(&corner_attrib, 0, sizeof(corner_attrib)); /* the whole struct: the unassigned fields
        are stack garbage the GPU reads otherwise */
    corner_attrib.size = DkVtxAttribSize_2x32;
    corner_attrib.type = DkVtxAttribType_Float;
    corner_vbuf.stride = 8u;
    corner_vbuf.divisor = 0u;
    write_corners();
    corner_vb[0].addr = g.scratch_gpu + CORNER_AT;
    corner_vb[0].size = 0x40u;
    dkDepthStencilStateDefaults(&depth_always); /* no half-set GPU state: the quads pass zeroes
        its own ("no depth target: every test off") -- the unassigned stencil fields of a stack
        struct are garbage the GPU reads */
    depth_always.depthTestEnable = 1;
    depth_always.depthWriteEnable = 1;
    depth_always.stencilTestEnable = 0;
    depth_always.depthCompareOp = DkCompareOp_Always;
    dkCmdBufBindDepthStencilState(g.cmdbuf, &depth_always);
    for (i = 0; i < 7; ++i) {
        dkBlendStateDefaults(&replaces[i]);
        dkBlendStateSetOps(&replaces[i], DkBlendOp_Add, DkBlendOp_Add);
        dkBlendStateSetFactors(&replaces[i], DkBlendFactor_One, DkBlendFactor_Zero, DkBlendFactor_One,
                               DkBlendFactor_Zero);
    }
    dkCmdBufBindBlendStates(g.cmdbuf, 0, replaces, 7);
    viewport.x = 0.0f;
    viewport.y = 0.0f;
    viewport.width = (float)(W * g.scale);
    /* the fold atlas is eight blocks tall: the clear covers its whole height, the smaller targets
       clip what lies past their own */
    viewport.height = (float)(8u * H * g.scale);
    viewport.near = 0.0f;
    viewport.far = 1.0f;
    dkCmdBufSetViewports(g.cmdbuf, 0, &viewport, 1);
    /* the scissor is GPU state that outlives the command buffer: the last element draw left it on
       one 192-row block, so without this the clear missed the atlas's other seven blocks */
    scissor.x = 0;
    scissor.y = 0;
    scissor.width = W * g.scale;
    scissor.height = 8u * H * g.scale;
    dkCmdBufSetScissors(g.cmdbuf, 0, &scissor, 1);
    dkCmdBufBindVtxAttribState(g.cmdbuf, &corner_attrib, 1); /* the corners' vertex state */
    dkCmdBufBindVtxBufferState(g.cmdbuf, &corner_vbuf, 1);
    dkCmdBufBindVtxBuffers(g.cmdbuf, 0, corner_vb, 1);
    dkCmdBufDraw(g.cmdbuf, DkPrimitive_Triangles, 6u, 1, 0, 0);
    dkCmdBufBindRenderTargets(g.cmdbuf, NULL, 0, NULL);
}

/* The shadow's object tables are 1-based (gl2d_state.c keeps name N at slot N-1). Resolve a buffer
 * name to its slot safely -- 0 ("none"), out of range or unused means NULL, never a wild read. The
 * replay once indexed them raw (`buffers[vao->vertex_buffer]`), which read the NEXT slot: a draw
 * whose VAO was the last used landed on an unused (zeroed) slot, got vertex_buffer 0, and looked up
 * a buffer that was not there -- the sprites/elements drew nothing (the Saix box). The layers were
 * immune: they bind the corner buffer directly, never d->vao. */
static void skip_draw(const char *what, const char *why)
{
    static int said;
    if (!said) {
        said = 1;
        log_present("gpu2d: a %s draw was skipped: %s (defence in depth -- never bind a zero address)",
                    what, why);
    }
}

static const gl2d_buffer *buffer_named(uint32_t name)
{
    return name >= 1u && name <= GL2D_MAX_BUFFERS && g.ctx.state.buffers[name - 1u].used
               ? &g.ctx.state.buffers[name - 1u]
               : NULL;
}

/* The VAO a draw recorded, likewise 1-based (NULL when the name is none or resolves to nothing). */
static const gl2d_vao *vao_named(uint32_t name)
{
    return name >= 1u && name <= GL2D_MAX_VAOS && g.ctx.state.vaos[name - 1u].used
               ? &g.ctx.state.vaos[name - 1u]
               : NULL;
}

static void replay(void)
{
    DkViewport viewport;
    DkScissor scissor;
    DkBlendState blend_off;
    int debug = khdays_switch_settings()->hd_2d_gl; /* the bisect: 3 all the draws alone (no stack),
                                                       4 the stack alone, 9 the clears alone, 5 layers
                                                       only, 6 sprites only, 7 elements only -- each
                                                       its own draws + the stack, so the picture
                                                       names the culprit; 8 the ladder cycling */
    static const int ladder[4] = {10, 11, 12, 13}; /* the clear quad alone first (the MRT-7 bind, the
                                                      one command nothing proven ever did), the stack,
                                                      then each draw kind, all together last */
    static uint32_t diag_composes;
    if (debug == 8) {
        const int stage = (int)((diag_composes / 300u) % 4u);
        debug = ladder[stage];
        if (diag_composes % 300u == 0u) {
            log_present("gpu2d: hd_2d_gl diag: stage %d of the stack's own bisect (%s)", stage + 1,
                        debug == 10 ? "every image the out screen alone"
                        : debug == 11 ? "the out and the layers"
                        : debug == 12 ? "the out, the layers, the sprites"
                                     : "every image real (the full stack)");
        }
        ++diag_composes;
    }
    DkRasterizerState raster;
    DkColorState color;
    DkColorWriteState write_all, write_window;
    DkDepthStencilState depth_less, depth_off;
    DkVtxBufferState vbuf;
    DkVtxAttribState attribs[4];
    /* the corners' vertex state (the CB1 fix, write_corners above): the layer stages read the
       corner buffer as an attribute -- the clear's own, below */
    DkVtxAttribState corner_attrib;
    DkVtxBufferState corner_vbuf;
    DkBufExtents corner_vb[1];
    uint32_t i, sprites_at = 0;
    DkGpuAddr spr_index = 0;

    /* the targets are shared by both engines: the other engine's stack must finish reading them
     * before this engine's clear overwrites them */
    dkCmdBufBarrier(g.cmdbuf, DkBarrier_Full, DkInvalidateFlags_Image);
    clear_targets();
    dkRasterizerStateDefaults(&raster);
    raster.cullMode = DkFace_None; /* deko3d's default culls back faces (DkFace_Back, front CCW):
                                      every gl2d quad wound the wrong way and the GPU culled it
                                      whole -- the layers, the sprites, the elements' folds all
                                      drew nothing on hardware (2 Dec: the box missing in every
                                      bisect mode). compose2d's own quads pass sets the same
                                      ("the quads wound either way: cull nothing") */
    dkColorStateDefaults(&color);
    dkColorWriteStateDefaults(&write_all);
    write_window = write_all;
    dkColorWriteStateSetMask(&write_window, 0, 0);           /* the colour target untouched */
    dkColorWriteStateSetMask(&write_window, 1, DkColorMask_A); /* the window bit's own channel */
    dkDepthStencilStateDefaults(&depth_less); /* no half-set GPU state: the unassigned stencil
        fields of a stack struct are garbage the GPU reads -- the quads pass zeroes its own */
    dkDepthStencilStateDefaults(&depth_off);
    depth_less.depthTestEnable = 1;
    depth_less.depthWriteEnable = 1;
    depth_less.stencilTestEnable = 0;
    depth_less.depthCompareOp = DkCompareOp_Less;
    depth_off.depthTestEnable = 0;
    depth_off.depthWriteEnable = 0;
    depth_off.stencilTestEnable = 0;
    depth_off.depthCompareOp = DkCompareOp_Always;
    viewport.x = 0.0f;
    viewport.y = 0.0f;
    viewport.width = (float)(W * g.scale);
    viewport.height = (float)(H * g.scale);
    viewport.near = 0.0f;
    viewport.far = 1.0f;
    scissor.x = 0;
    scissor.y = 0;
    scissor.width = W * g.scale;
    scissor.height = H * g.scale;
    dkBlendStateDefaults(&blend_off); /* the layers take no blend: bound, never inherited */
    memset(attribs, 0, sizeof(attribs)); /* the whole structs: the unassigned fields (isFixed,
        isBgra) are stack garbage the GPU reads otherwise */
    memset(&corner_attrib, 0, sizeof(corner_attrib));
    corner_attrib.size = DkVtxAttribSize_2x32;
    corner_attrib.type = DkVtxAttribType_Float;
    corner_vbuf.stride = 8u;
    corner_vbuf.divisor = 0u;
    write_corners();
    corner_vb[0].addr = g.scratch_gpu + CORNER_AT;
    corner_vb[0].size = 0x40u;
    vbuf.stride = GL2D_SV_WORDS * 4u;
    vbuf.divisor = 0;
    attribs[0].bufferId = 0;
    attribs[0].offset = 0;
    attribs[0].size = DkVtxAttribSize_4x32;
    attribs[0].type = DkVtxAttribType_Float;
    attribs[1].bufferId = 0;
    attribs[1].offset = 16u;
    attribs[1].size = DkVtxAttribSize_4x32;
    attribs[1].type = DkVtxAttribType_Uint;
    attribs[2].bufferId = 0;
    attribs[2].offset = 32u;
    attribs[2].size = DkVtxAttribSize_4x32;
    attribs[2].type = DkVtxAttribType_Uint;
    attribs[3].bufferId = 0;
    attribs[3].offset = 48u;
    attribs[3].size = DkVtxAttribSize_3x32;
    attribs[3].type = DkVtxAttribType_Uint;

    if (debug == 3) {
        static int said3;
        if (!said3) {
            said3 = 1;
            log_present("gpu2d: hd_2d_gl = 3: the draws alone, the stack dispatch left out (the fault's bisect)");
        }
    }
    if (debug >= 5 && debug <= 7) {
        static int said_part;
        if (!said_part) {
            said_part = 1;
            log_present("gpu2d: hd_2d_gl = %d: the %s' draws alone of the frame, then the stack (the box's bisect)",
                        debug, debug == 5 ? "layers" : debug == 6 ? "sprites" : "elements");
        }
    }
    if (debug != 4 && debug != 9 && debug != 10 && debug != 11 && debug != 12 && debug != 13) {
        /* the draws: the stack- and clear-alone modes leave them out; 5/6/7 draw their own part
           (the per-program checks below pick it out), 3 draws everything */
    for (i = 0; i < g.draws_n; ++i) {
        const Gl2dDraw *d = &g.draws[i];
        DkBufExtents inputs[4];
        const DkBufExtents uniform[1] = {{g.scratch_gpu + i * UNIFORMS, UNIFORMS}};

        if (d->program == 1u || d->program == 2u) {
            if (debug >= 6) { /* the bisect: 6 the sprites alone, 7 the elements alone */
                continue;
            }
            /* one full-screen layer quad into the b-th target (the frame's own b order) */
            const DkShader *sh[2] = {&g.layer_vert, d->program == 1u ? &g.text_frag : &g.affine_frag};
            const DkImageView *targets[1] = {&g.view[1 + (d->layer & 3u)]};
            if (d->layer >= 4u) {
                continue;
            }
            ++g.layer_draws;
            memcpy(g.scratch_cpu + i * UNIFORMS, g.bind_pages[d->bind], UNIFORMS);
            unit_extents(d->program, inputs);
            dkCmdBufBindRenderTargets(g.cmdbuf, targets, 1, NULL);
            dkCmdBufBindShaders(g.cmdbuf, DkStageFlag_GraphicsMask, sh, 2);
            /* the corners' vertex state: the layer quads read the corner buffer as their
               attribute (the CB1 fix -- gl2d_layer.vert's header has the story) */
            dkCmdBufBindVtxAttribState(g.cmdbuf, &corner_attrib, 1);
            dkCmdBufBindVtxBufferState(g.cmdbuf, &corner_vbuf, 1);
            dkCmdBufBindVtxBuffers(g.cmdbuf, 0, corner_vb, 1);
            dkCmdBufBindRasterizerState(g.cmdbuf, &raster);
            dkCmdBufBindColorState(g.cmdbuf, &color);
            dkCmdBufBindColorWriteState(g.cmdbuf, &write_all);
            dkCmdBufBindDepthStencilState(g.cmdbuf, &depth_off);
            dkCmdBufBindBlendStates(g.cmdbuf, 0, &blend_off, 1);
            dkCmdBufSetScissors(g.cmdbuf, 0, &scissor, 1);
            dkCmdBufBindUniformBuffers(g.cmdbuf, DkStage_Fragment, 0, uniform, 1);
            dkCmdBufBindStorageBuffers(g.cmdbuf, DkStage_Fragment, 0, inputs, 4);
            dkCmdBufSetViewports(g.cmdbuf, 0, &viewport, 1);
            dkCmdBufDraw(g.cmdbuf, DkPrimitive_Triangles, d->count, 1, 0, 0);
        } else if (d->program == 3u) {
            if (debug == 5 || debug == 7) { /* the bisect: 5 the layers alone, 7 the elements alone */
                continue;
            }
            /* the sprites: the colour pass (two targets, D24 LESS) and the window pass after it,
             * told apart by the draw's own uniform page (GL2D_SU_PASS) */
            const DkShader *sh[2] = {&g.sprites_vert, &g.sprites_frag};
            const gl2d_vao *vao = vao_named(d->vao);
            const gl2d_buffer *verts = vao != NULL ? buffer_named(vao->vertex_buffer) : NULL;
            const gl2d_buffer *indices = vao != NULL ? buffer_named(vao->index_buffer) : NULL;
            const int window = g.bind_pages[d->bind][GL2D_SU_PASS] != 0u;
            const DkImageView *targets[2] = {&g.view[5], &g.view[6]};
            const DkBufExtents vb[1] = {{g.scratch_gpu + VERT_AT, verts != NULL ? verts->bytes : 0u}};

            if (verts == NULL || indices == NULL || verts->data == NULL || indices->data == NULL ||
                verts->bytes > VERT_ROOM || indices->bytes > INDEX_ROOM ||
                sprites_at + verts->bytes + indices->bytes > VERT_ROOM + INDEX_ROOM) {
                skip_draw("sprite", "its vertex/index buffer resolved to none or the frame's room cannot hold it");
                continue; /* a frame the room cannot hold: the caller's coverage should have kept it out */
            }
            if (!window) {
                /* the vertex and index data of the colour pass (the window pass's the same) */
                memcpy(g.scratch_cpu + VERT_AT + sprites_at, verts->data, verts->bytes);
                spr_index = g.scratch_gpu + VERT_AT + sprites_at + verts->bytes;
                memcpy(g.scratch_cpu + VERT_AT + sprites_at + verts->bytes, indices->data, indices->bytes);
                sprites_at += verts->bytes + indices->bytes;
            }
            if (spr_index == 0u) {
                skip_draw("sprite window", "no colour pass ran before it to lay its indices down");
                continue; /* never dkCmdBufBindIdxBuffer(..., 0): the index fetch would read address 0 */
            }
            memcpy(g.scratch_cpu + i * UNIFORMS, g.bind_pages[d->bind], UNIFORMS);
            unit_extents(d->program, inputs);
            dkCmdBufBindRenderTargets(g.cmdbuf, targets, 2, window ? NULL : &g.view[8]);
            dkCmdBufBindShaders(g.cmdbuf, DkStageFlag_GraphicsMask, sh, 2);
            dkCmdBufBindRasterizerState(g.cmdbuf, &raster);
            dkCmdBufBindColorState(g.cmdbuf, &color);
            dkCmdBufBindColorWriteState(g.cmdbuf, window ? &write_window : &write_all);
            dkCmdBufBindDepthStencilState(g.cmdbuf, window ? &depth_off : &depth_less);
            dkCmdBufBindUniformBuffers(g.cmdbuf, DkStage_Vertex, 0, uniform, 1);
            dkCmdBufBindUniformBuffers(g.cmdbuf, DkStage_Fragment, 0, uniform, 1);
            dkCmdBufBindStorageBuffers(g.cmdbuf, DkStage_Fragment, 0, inputs, 4);
            dkCmdBufBindVtxAttribState(g.cmdbuf, attribs, 4);
            dkCmdBufBindVtxBufferState(g.cmdbuf, &vbuf, 1);
            dkCmdBufBindVtxBuffers(g.cmdbuf, 0, vb, 1);
            dkCmdBufBindIdxBuffer(g.cmdbuf, DkIdxFormat_Uint16, spr_index);
            dkCmdBufSetViewports(g.cmdbuf, 0, &viewport, 1);
            dkCmdBufSetScissors(g.cmdbuf, 0, &scissor, 1);
            dkCmdBufDrawIndexed(g.cmdbuf, DkPrimitive_Triangles, d->count, 1, 0, 0, 0);
        } else if (d->program == 4u) {
            if (debug == 5 || debug == 6) { /* the bisect: 5 the layers alone, 6 the sprites alone */
                continue;
            }
            /* the elements' quads, each record into its own fold-atlas block: the layers' slots in
             * the stream's own order (the topmost first -- the UNDER-fold's blend (over_cover)
             * accumulates the eval's algebra, each new record blending under the fold so far, as
             * kd_element_layer_walk stacks them), then the sprites' priorities in REVERSE (the
             * replace-fold's: the topmost drawn last wins whole) */
            const gl2d_vao *vao = vao_named(d->vao);
            const gl2d_buffer *verts = vao != NULL ? buffer_named(vao->vertex_buffer) : NULL;
            const gl2d_buffer *indices = vao != NULL ? buffer_named(vao->index_buffer) : NULL;
            const uint32_t records = d->count / 6u;
            const DkImageView *targets[1] = {&g.view[7]};
            DkBlendState over_cover, replace;
            DkVtxAttribState el_attribs[3];
            uint32_t k, el_at;

            if (verts == NULL || indices == NULL || verts->data == NULL || indices->data == NULL ||
                records == 0u || d->count % 6u != 0u ||
                sprites_at + verts->bytes + indices->bytes > VERT_ROOM + INDEX_ROOM) {
                skip_draw("elements", "its vertex/index buffer resolved to none or the frame's room cannot hold it");
                continue;
            }
            memcpy(g.scratch_cpu + VERT_AT + sprites_at, verts->data, verts->bytes);
            el_at = sprites_at + verts->bytes;
            memcpy(g.scratch_cpu + VERT_AT + el_at, indices->data, indices->bytes);
            sprites_at = el_at + indices->bytes;
            memcpy(g.scratch_cpu + i * UNIFORMS, g.bind_pages[d->bind], UNIFORMS);
            dkBlendStateDefaults(&over_cover); /* a layer-slot element folds UNDER what is above it:
             * records draw topmost-first, so each new one blends under the fold so far (a direct's
             * premultiplied (C*a,a), an indexed's whole-cover (C,1)) -- kd_element_layer_walk's
             * r += through*a*C; through *= 1-a */
            dkBlendStateSetOps(&over_cover, DkBlendOp_Add, DkBlendOp_Add);
            dkBlendStateSetFactors(&over_cover, DkBlendFactor_InvDstAlpha, DkBlendFactor_One,
                                   DkBlendFactor_InvDstAlpha, DkBlendFactor_One);
            dkBlendStateDefaults(&replace); /* a sprite-priority element: the topmost wins whole */
            dkBlendStateSetOps(&replace, DkBlendOp_Add, DkBlendOp_Add);
            dkBlendStateSetFactors(&replace, DkBlendFactor_One, DkBlendFactor_Zero, DkBlendFactor_One,
                                   DkBlendFactor_Zero);
            memset(el_attribs, 0, sizeof(el_attribs)); /* the whole structs, as the sprites' above */
            el_attribs[0].bufferId = 0;
            el_attribs[0].size = DkVtxAttribSize_4x32;
            el_attribs[0].type = DkVtxAttribType_Float;
            el_attribs[1].bufferId = 0;
            el_attribs[1].offset = 16u;
            el_attribs[1].size = DkVtxAttribSize_4x32;
            el_attribs[1].type = DkVtxAttribType_Uint;
            el_attribs[2].bufferId = 0;
            el_attribs[2].offset = 32u;
            el_attribs[2].size = DkVtxAttribSize_4x32;
            el_attribs[2].type = DkVtxAttribType_Uint;
            vbuf.stride = GL2D_EV_WORDS * 4u;
            {
                const uint32_t *words = (const uint32_t *)verts->data;
                const DkBufExtents inputs[3] = {{g.gpu->desc, g.gpu->desc_bytes},
                                                {g.gpu->bgext, g.gpu->bgext_bytes},
                                                {g.gpu->hd, g.gpu->hd_bytes}};
                const DkBufExtents vb[1] = {{g.scratch_gpu + VERT_AT + el_at - verts->bytes, verts->bytes}};
                const DkBufExtents uniform[1] = {{g.scratch_gpu + i * UNIFORMS, UNIFORMS}};
                const DkShader *el_sh[2] = {&g.elements_vert, &g.elements_frag};

                dkCmdBufBindRenderTargets(g.cmdbuf, targets, 1, NULL);
                dkCmdBufBindShaders(g.cmdbuf, DkStageFlag_GraphicsMask, el_sh, 2);
                dkCmdBufBindRasterizerState(g.cmdbuf, &raster);
                dkCmdBufBindColorState(g.cmdbuf, &color);
                dkCmdBufBindColorWriteState(g.cmdbuf, &write_all); /* not the sprites' window mask */
                dkCmdBufBindDepthStencilState(g.cmdbuf, &depth_off);
                dkCmdBufBindUniformBuffers(g.cmdbuf, DkStage_Vertex, 0, uniform, 1);
                dkCmdBufBindUniformBuffers(g.cmdbuf, DkStage_Fragment, 0, uniform, 1);
                dkCmdBufBindStorageBuffers(g.cmdbuf, DkStage_Fragment, 1, inputs, 3);
                dkCmdBufBindVtxAttribState(g.cmdbuf, el_attribs, 3);
                dkCmdBufBindVtxBufferState(g.cmdbuf, &vbuf, 1);
                dkCmdBufBindVtxBuffers(g.cmdbuf, 0, vb, 1);
                dkCmdBufBindIdxBuffer(g.cmdbuf, DkIdxFormat_Uint16, g.scratch_gpu + VERT_AT + el_at);
                for (k = 0; k < records; ++k) {
                    const uint32_t slot = words[k * 4u * GL2D_EV_WORDS + GL2D_EV_SLOT];
                    DkViewport el_view = viewport;
                    if ((slot & 0x4u) != 0u) {
                        continue; /* the sprites' records: the reverse pass below */
                    }
                    el_view.y = (float)((slot & 0x3u) * 192u * g.scale);
                    {
                        DkScissor el_sc = scissor;
                        el_sc.y = (slot & 0x3u) * 192u * g.scale;
                        dkCmdBufBindBlendStates(g.cmdbuf, 0, &over_cover, 1); /* both forms fold UNDER:
                             the records draw topmost-first (render2d.c), so each new record must blend
                             under the fold so far -- over_cover (InvDstAlpha, One) = fold + (1-a)*src,
                             which is kd_element_layer_walk's r += through*a*C; through *= 1-a. The old
                             over_premult (One, InvSrcAlpha = src OVER fold) inverted the stack: the
                             bottom record rose to the top -- a panel's fill swallowed its art (white /
                             black boxes). The index cover is the same fold: dst.a -> 1 after an indexed
                             record hides all below, as walk's `under = c; break`. */
                        dkCmdBufSetViewports(g.cmdbuf, 0, &el_view, 1);
                        dkCmdBufSetScissors(g.cmdbuf, 0, &el_sc, 1); /* the block's own slice */
                    }
                    dkCmdBufDrawIndexed(g.cmdbuf, DkPrimitive_Triangles, 6u, 1, k * 6u, 0, 0);
                }
                for (k = records; k-- > 0u;) {
                    const uint32_t slot = words[k * 4u * GL2D_EV_WORDS + GL2D_EV_SLOT];
                    DkViewport el_view = viewport;
                    if ((slot & 0x4u) == 0u) {
                        continue;
                    }
                    el_view.y = (float)((4u + (slot & 0x3u)) * 192u * g.scale);
                    {
                        DkScissor el_sc = scissor;
                        el_sc.y = (4u + (slot & 0x3u)) * 192u * g.scale;
                        dkCmdBufBindBlendStates(g.cmdbuf, 0, &replace, 1);
                        dkCmdBufSetViewports(g.cmdbuf, 0, &el_view, 1);
                        dkCmdBufSetScissors(g.cmdbuf, 0, &el_sc, 1);
                    }
                    dkCmdBufDrawIndexed(g.cmdbuf, DkPrimitive_Triangles, 6u, 1, k * 6u, 0, 0);
                }
            }
        }
    }
    } /* the draws' half: every mode but the stack- and clear-alone ones */

    /* the raster's targets off the engines and into the compute's reach, then the stack: the eight
     * images by the emitter's own descriptor set (the out screen's slot written per frame). */
    if (debug == 4) {
        static int said;
        if (!said) {
            said = 1;
            log_present("gpu2d: hd_2d_gl = 4: the stack dispatch alone (the fault's bisect)");
        }
    }
    if (debug != 3 && debug != 9) { /* the stack: every mode runs it -- on and ab's raster turns, the
                                      part-draws bisect (5/6/7), the ladder's own stages -- except
                                      the draws-alone (3) and clears-alone (9) fault modes */
    dkCmdBufBarrier(g.cmdbuf, DkBarrier_Tiles, DkInvalidateFlags_Image);
    {
        const DkShader *sh[1] = {&g.stack};
        const uint32_t stack_bind = snapshot_page(5u); /* render2d_stack's page: program 5 */
        DkBufExtents inputs[3];
        DkResHandle images[8];
        memcpy(g.scratch_cpu + STACK_SLOT, g.bind_pages[stack_bind], UNIFORMS);
        inputs[0].addr = g.gpu->desc;
        inputs[0].size = g.gpu->desc_bytes;
        inputs[1].addr = g.gpu->layer3d;
        inputs[1].size = g.gpu->layer3d_bytes;
        inputs[2].addr = g.gpu->vram;
        inputs[2].size = g.gpu->vram_bytes;
        images[0] = dkMakeImageHandle(0); /* the out screen */
        if (debug >= 10 && debug <= 12) {
            /* the stack's own bisect: the slots past the stage's own reals point at the out screen
               (a valid descriptor every one -- the reads give wrong pixels, never a hang) */
            const uint32_t reals = debug == 10 ? 0u : debug == 11 ? 4u : 6u;
            for (uint32_t k = 1u; k < 7u; ++k) {
                images[k] = dkMakeImageHandle(k <= reals ? k : 0u);
            }
        } else {
            images[1] = dkMakeImageHandle(1);
            images[2] = dkMakeImageHandle(2);
            images[3] = dkMakeImageHandle(3);
            images[4] = dkMakeImageHandle(4);
            images[5] = dkMakeImageHandle(5);
            images[6] = dkMakeImageHandle(6);
        }
        images[7] = (debug >= 10 && debug <= 12) ? dkMakeImageHandle(0u) : dkMakeImageHandle(7);
        {
            const DkBufExtents uniform[1] = {{g.scratch_gpu + STACK_SLOT, UNIFORMS}};
            dkCmdBufBindShaders(g.cmdbuf, DkStageFlag_Compute, sh, 1);
            dkCmdBufBindUniformBuffers(g.cmdbuf, DkStage_Compute, 0, uniform, 1);
            dkCmdBufBindStorageBuffers(g.cmdbuf, DkStage_Compute, 0, inputs, 3);
        }
        dkCmdBufBindImageDescriptorSet(g.cmdbuf, dkMemBlockGetGpuAddr(g.descriptors) + g.set_at, 8);
        dkCmdBufBindImages(g.cmdbuf, DkStage_Compute, 0, images, 8);
        dkCmdBufDispatchCompute(g.cmdbuf, (W * g.scale) / 8u, (H * g.scale) / 8u, 1);
    }
    } /* debug != 3: the stack's half of the bisect */
}

/* ---- the driver --------------------------------------------------------------------------- */

const DkImage *khdays_gl2d_target(uint32_t i)
{
    if (!g.open || i > 6u) {
        return NULL;
    }
    return i == 6u ? &g.el_fold
         : i == 5u ? &g.spr_meta
         : i == 4u ? &g.spr_colour
                   : &g.layer[i];
}

void khdays_gl2d_describe(char *out, unsigned n)
{
    snprintf(out, n, "the last raster frame: %u layer draws, %u sprite passes, %u element records",
             (unsigned)g.last_layers, (unsigned)g.last_sprites, (unsigned)g.last_elements);
}

/* THE TABLE LEAK (3 Dec): render2d generates new textures, buffers and VAOs for every draw and
 * the shadow's tables hold only 64/16/8. The offline gates start a fresh context per frame; the
 * Switch kept one forever, so after the title's first frames gl2d_gen_vao returned 0 and every
 * layer draw was dropped silently (the zero targets, the missing day banner and dialogue box).
 * The replay has copied what it needs into the scratch, so the frame's objects go here. */
static void release_frame_objects(void)
{
    uint32_t name;
    for (name = 1; name <= GL2D_MAX_VAOS; ++name) {
        gl2d_delete_vao(&g.ctx, name);
    }
    for (name = 1; name <= GL2D_MAX_BUFFERS; ++name) {
        gl2d_delete_buffer(&g.ctx, name);
    }
    for (name = 1; name <= GL2D_MAX_TEXTURES; ++name) {
        gl2d_delete_texture(&g.ctx, name);
    }
}

int khdays_gl2d_can(const uint32_t *desc, uint32_t elements, uint32_t scale)
{
    int b;
    /* Kept elements back on the RASTER path (4 Dec): the safety ban of 3 Dec 20:43 is lifted now the
       replay is guarded. Two fixes landed for element-bearing frames: (1) the VAO/buffer lookups
       were 1-based names indexed raw (off by one) -- a draw whose VAO was the last used read the
       NEXT, unused slot and resolved its buffers to nothing (the Saix box never drew); (2) every
       sprite/element draw now skips and logs rather than bind a zero address (the `spr_index == 0`
       window pass and any name that resolves to none). The rule below is the plan's own test cap:
       the stream's 128 (render2d.c's static). If a field run still faults, `hd_2d_dump = on` names
       the draw -- the address-0 READ was never in the binds (every declared slot is bound, every
       area has its size), so a residual fault is a NEW signature to chase, not this one. */
    if (elements > 128u) {
        return 0; /* over the raster stream's cap (render2d.c's static 128) -> compute. Within the
                     cap the elements draw on the raster path again (4 Dec): the sprite-slot palette
                     fix (60fa254d) makes the panels composite correctly (the 12:09 white boxes were
                     the sprite palette read as the BG one). The mission panel frame is under the cap
                     (it rastered in that shot), so this is the perf-win rule the plan wanted. */
    }
    if (scale > 4u) {
        return 0; /* the targets' and the fold atlas's memory above 4x */
    }
    for (b = 0; b < 4; ++b) {
        const uint32_t kind = desc[KD_LAYERS + (uint32_t)b * KD_LAYER_WORDS + KDL_KIND] & 0xffu;
        if (kind > KDK_3D) {
            return 0; /* a kind the programs do not draw (KDK_3D itself is the stack's own read) */
        }
    }
    return 1;
}

int khdays_gl2d_compose(DkCmdBuf cmdbuf, DkDevice device, const gl2d_render2d_inputs *cpu,
                        uint32_t source3d, const KhdaysGl2dGpu *gpu, DkImage *out, uint32_t scale)
{
    DkImageView view;

    if (!g.open && !open(device)) {
        if (!g.said_fallback) {
            g.said_fallback = 1;
            log_present("gpu2d: hd_2d_gl: the backend would not open; the compute path stays");
        }
        return 0;
    }
    g.scale = scale;
    if (g.made_scale != g.scale && !make_targets()) {
        return 0;
    }
    /* the out screen's view into the descriptor set's slot 0 (the engine's own image) */
    dkImageViewDefaults(&view, out);
    g.set_at = cpu->engine_b ? SET_BYTES : 0u;
    g.scratch_cpu = (uint8_t *)dkMemBlockGetCpuAddr(g.scratch) + (cpu->engine_b ? SCRATCH_ROOM : 0u);
    g.scratch_gpu = dkMemBlockGetGpuAddr(g.scratch) + (cpu->engine_b ? SCRATCH_ROOM : 0u);
    dkImageDescriptorInitialize((DkImageDescriptor *)((uint8_t *)dkMemBlockGetCpuAddr(g.descriptors) + g.set_at),
                               &view, true, false);

    g.cmdbuf = cmdbuf;
    g.gpu = gpu;
    g.out = out;
    g.source3d = source3d;
    gl2d_begin_frame(&g.ctx);
    gl2d_render2d_frame(&g.ctx, cpu); /* the layers by their kind, the sprites, the elements (none) */
    gl2d_render2d_stack(&g.ctx, cpu, source3d);
    replay();
    release_frame_objects();
    return 1;
}
