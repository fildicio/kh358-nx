/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gl2d_switch — the gl2d backend's deko3d emitter and frame driver (docs/SWITCHGL_MIGRATION.md, Step 5's
 * wiring): what turns the shadow's frame into deko3d commands, recorded into the compose's OWN command
 * buffer mid-list (the same queue, so the ordering with the 3D and the present stands).
 *
 * The model is deferred: the hooks only record (the shadow's state holds the bindings; bind_program's
 * page is copied out), and frame_end replays the whole frame in the order the hardware wants:
 *   the six targets cleared (an all-zero texel is "nothing drew here", render2d.h's contract);
 *   the layers' draws, each into its own target (the b-th text/affine draw of the frame, in the frame's
 *     own b order -- gl2d_render2d_frame's own sequence);
 *   the sprites' colour draw (two targets and the D24 depth, LESS: the depth test IS the DS's own
 *     selection, Gate 4b) and then the window draw (no depth, the meta target's A alone through its
 *     write mask);
 *   the render targets off, a Tiles barrier handing them to the compute (the 29 Nov lesson);
 *   the stack dispatch, reading the targets and the desc through the compose's own uploads
 *     (KhdaysGl2dGpu's addresses -- the same bytes the compute path reads), writing the engine's out
 *     screen, the image the one-screen pass reads as ever.
 *
 * The emitter never reads the shadow's texture pixels: the buffers it binds are the compose's own
 * GPU copies (the staging copies the shadow makes are the offline gates' business). The coverage rule
 * (khdays_gl2d_can) keeps every frame the shaders cannot take on the compute path: any element, a
 * layer kind outside NONE/TEXT/affine/bitmap/3D, or a 2D above 4x (the targets' memory).
 *
 * Build with the port's other switch sources; no game data. */

#include "gl2d_switch.h"

#include "gl2d_layer_vert_dksh.h"
#include "gl2d_text_frag_dksh.h"
#include "gl2d_affine_frag_dksh.h"
#include "gl2d_sprites_vert_dksh.h"
#include "gl2d_sprites_frag_dksh.h"
#include "gl2d_stack_comp_dksh.h"

#include <string.h>

/* raster3d_deko3d.c's own (verified against deko3d.h 0.5.0) */
DkMemBlock khdays_nx_make_block(DkDevice device, uint32_t size, uint32_t flags);
int khdays_nx_load_shader(DkMemBlock code, const unsigned char *dksh, unsigned size, DkShader *shader,
                          uint32_t *code_at);
void log_present(const char *format, ...);

#define W 256
#define H 192
#define TARGETS 6      /* the four layers' and the sprites' two */
#define MAX_DRAWS 12   /* four layers, the sprites' two passes, spare */
#define UNIFORMS 0x100 /* one page a program (DK_UNIFORM_BUF_ALIGNMENT, the band-uniform lesson) */
#define VERT_ROOM 0x10000u
#define INDEX_ROOM 0x1000u

typedef struct Gl2dDraw {
    uint32_t program; /* the shadow's program name: 1 text, 2 affine, 3 sprites */
    uint32_t vao;     /* the shadow's VAO name */
    uint32_t count;   /* vertices (the layers' 6) or indices (the sprites') */
    uint32_t units[8]; /* the shadow's texture names at draw time (the emitter's own table keys) */
} Gl2dDraw;

static struct {
    int open, made_scale;
    DkDevice device;
    DkMemBlock code, images, scratch, descriptors;
    DkShader layer_vert, text_frag, affine_frag, sprites_vert, sprites_frag, stack;
    DkImage layer[4], spr_colour, spr_meta, depth;
    DkImageView view[7], depth_view;
    uint32_t handles[7]; /* the descriptor slots: 0 the out screen, 1-4 the layers, 5-6 the sprites' */

    /* the frame being recorded */
    DkCmdBuf cmdbuf;
    const KhdaysGl2dGpu *gpu;
    DkImage *out;
    uint32_t source3d, scale, sprites_passes;
    uint8_t uniforms[8][UNIFORMS]; /* bind_program's pages, by name */
    uint32_t uniforms_bytes[8];
    Gl2dDraw draws[MAX_DRAWS];
    uint32_t draws_n, layer_draws;

    /* the scratch: the uniforms and the vertex/index data, one CPU-written block */
    uint8_t *scratch_cpu;
    DkGpuAddr scratch_gpu;
    uint32_t scratch_at;

    gl2d_ctx ctx;
} g;

/* ---- the shadow's own frame --------------------------------------------------------------- */

static void hook_frame_begin(void *user)
{
    (void)user;
    g.draws_n = 0;
    g.layer_draws = 0;
    g.sprites_passes = 0;
}

static void hook_bind_program(void *user, uint32_t name, const uint8_t *uniforms, uint32_t bytes)
{
    (void)user;
    if (name < 8u && bytes <= UNIFORMS) {
        memcpy(g.uniforms[name], uniforms, bytes);
        g.uniforms_bytes[name] = bytes;
    }
}

static void hook_draw(void *user, uint32_t mode, uint32_t first, uint32_t count, const gl2d_state *s)
{
    Gl2dDraw *d;
    (void)user;
    (void)mode;
    (void)first;
    if (g.draws_n >= MAX_DRAWS || count == 0u) {
        return;
    }
    d = &g.draws[g.draws_n++];
    d->program = s->program;
    d->vao = s->vao;
    d->count = count;
    memcpy(d->units, s->texture_units, sizeof(d->units));
}

/* ---- the resources ----------------------------------------------------------------------- */

static int open(DkDevice device)
{
    uint32_t code_at = 0;
    DkImageLayoutMaker maker;
    DkImageLayout layout;
    uint32_t align, images_bytes = 0, at = 0;
    DkImageView view;

    g.device = device;
    g.code = khdays_nx_make_block(device,
                                  gl2d_layer_vert_dksh_size + gl2d_text_frag_dksh_size +
                                      gl2d_affine_frag_dksh_size + gl2d_sprites_vert_dksh_size +
                                      gl2d_sprites_frag_dksh_size + gl2d_stack_comp_dksh_size +
                                      6u * DK_SHADER_CODE_ALIGNMENT,
                                  DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code);
    g.scratch = khdays_nx_make_block(device, 8u * UNIFORMS + VERT_ROOM + INDEX_ROOM,
                                     DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    /* the descriptors: the seven images the stack reads (the out screen and the six targets) */
    g.descriptors = khdays_nx_make_block(device, 8u * DK_IMAGE_DESCRIPTOR_ALIGNMENT,
                                        DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    if (g.code == NULL || g.scratch == NULL || g.descriptors == NULL) {
        return 0;
    }
    g.scratch_cpu = (uint8_t *)dkMemBlockGetCpuAddr(g.scratch);
    g.scratch_gpu = dkMemBlockGetGpuAddr(g.scratch);
    if (!khdays_nx_load_shader(g.code, gl2d_layer_vert_dksh, gl2d_layer_vert_dksh_size, &g.layer_vert,
                               &code_at) ||
        !khdays_nx_load_shader(g.code, gl2d_text_frag_dksh, gl2d_text_frag_dksh_size, &g.text_frag, &code_at) ||
        !khdays_nx_load_shader(g.code, gl2d_affine_frag_dksh, gl2d_affine_frag_dksh_size, &g.affine_frag,
                               &code_at) ||
        !khdays_nx_load_shader(g.code, gl2d_sprites_vert_dksh, gl2d_sprites_vert_dksh_size, &g.sprites_vert,
                               &code_at) ||
        !khdays_nx_load_shader(g.code, gl2d_sprites_frag_dksh, gl2d_sprites_frag_dksh_size, &g.sprites_frag,
                               &code_at) ||
        !khdays_nx_load_shader(g.code, gl2d_stack_comp_dksh, gl2d_stack_comp_dksh_size, &g.stack, &code_at)) {
        return 0;
    }
    /* the images' room: the targets' sizes at the largest N, made when a frame first asks for it */
    dkImageLayoutMakerDefaults(&maker, device);
    maker.flags = DkImageFlags_UsageRender | DkImageFlags_UsageLoad;
    maker.format = DkImageFormat_RGBA8_Unorm;
    maker.dimensions[0] = W * 6u;
    maker.dimensions[1] = H * 6u;
    dkImageLayoutInitialize(&layout, &maker);
    align = dkImageLayoutGetAlignment(&layout);
    images_bytes = 6u * dkImageLayoutGetSize(&layout);
    dkImageLayoutMakerDefaults(&maker, device);
    maker.flags = DkImageFlags_UsageRender;
    maker.format = DkImageFormat_Z24X8;
    maker.dimensions[0] = W * 6u;
    maker.dimensions[1] = H * 6u;
    dkImageLayoutInitialize(&layout, &maker);
    images_bytes += dkImageLayoutGetSize(&layout);
    g.images = khdays_nx_make_block(
        device, (images_bytes + align * 7u + 0xfffU) & ~0xfffU, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
    if (g.images == NULL) {
        return 0;
    }
    return 1;
}

/* (Re)makes the targets when the scale grows. 0 on failure. */
static int make_targets(void)
{
    DkImageLayoutMaker maker;
    DkImageLayout layout;
    DkImage *all[TARGETS] = {&g.layer[0], &g.layer[1], &g.layer[2], &g.layer[3], &g.spr_colour, &g.spr_meta};
    uint32_t at = 0, size, align;
    int i;

    dkImageLayoutMakerDefaults(&maker, g.device);
    maker.flags = DkImageFlags_UsageRender | DkImageFlags_UsageLoad;
    maker.format = DkImageFormat_RGBA8_Unorm;
    maker.dimensions[0] = W * g.scale;
    maker.dimensions[1] = H * g.scale;
    dkImageLayoutInitialize(&layout, &maker);
    size = dkImageLayoutGetSize(&layout);
    align = dkImageLayoutGetAlignment(&layout);
    for (i = 0; i < TARGETS; ++i) {
        at = (at + align - 1u) & ~(align - 1u);
        dkImageInitialize(all[i], &layout, g.images, at);
        dkImageViewDefaults(&g.view[1 + i], all[i]);
        dkImageDescriptorInitialize((DkImageDescriptor *)((uint8_t *)dkMemBlockGetCpuAddr(g.descriptors) +
                                                          (1 + (uint32_t)i) * DK_IMAGE_DESCRIPTOR_ALIGNMENT),
                                   &g.view[1 + i], true, false);
        at += size;
    }
    dkImageLayoutMakerDefaults(&maker, g.device);
    maker.flags = DkImageFlags_UsageRender;
    maker.format = DkImageFormat_Z24X8;
    maker.dimensions[0] = W * g.scale;
    maker.dimensions[1] = H * g.scale;
    dkImageLayoutInitialize(&layout, &maker);
    at = (at + align - 1u) & ~(align - 1u);
    dkImageInitialize(&g.depth, &layout, g.images, at);
    dkImageViewDefaults(&g.depth_view, &g.depth);
    dkImageDescriptorInitialize((DkImageDescriptor *)((uint8_t *)dkMemBlockGetCpuAddr(g.descriptors)),
                                &g.view[0], true, false); /* placeholder until the out screen's turn */
    g.made_scale = (int)g.scale;
    return 1;
}

/* ---- the replay -------------------------------------------------------------------------- */

/* The GPU buffers a program's units mean, from the compose's own uploads. */
static void unit_extents(const Gl2dDraw *d, DkBufExtents out[4])
{
    const KhdaysGl2dGpu *gpu = g.gpu;
    if (d->program == 1u) { /* the text layer: desc, bg, bgext, hd */
        out[0].addr = gpu->desc;
        out[0].size = gpu->desc_bytes;
        out[1].addr = gpu->bg;
        out[1].size = gpu->bg_bytes;
        out[2].addr = gpu->bgext;
        out[2].size = gpu->bgext_bytes;
        out[3].addr = gpu->hd;
        out[3].size = gpu->hd_bytes;
    } else if (d->program == 2u) { /* the affine/bitmap layers: bg, bgext, palette, hd */
        out[0].addr = gpu->bg;
        out[0].size = gpu->bg_bytes;
        out[1].addr = gpu->bgext;
        out[1].size = gpu->bgext_bytes;
        out[2].addr = gpu->palette;
        out[2].size = 0x400u;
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

static void clear_targets(void)
{
    DkImageView *none = NULL;
    int i;
    for (i = 0; i < TARGETS; ++i) {
        const DkImageView *targets[1] = {&g.view[1 + i]};
        dkCmdBufBindRenderTargets(g.cmdbuf, targets, 1, NULL);
        dkCmdBufClearColorFloat(g.cmdbuf, 0, DkColorMask_RGBA, 0.0f, 0.0f, 0.0f, 0.0f);
    }
    {
        const DkImageView *targets[1] = {&g.spr_colour_view_dummy};
        (void)targets;
    }
    /* the depth with the sprite targets bound (its clear rides the same target bind) */
    {
        const DkImageView *targets[2] = {&g.view[5], &g.view[6]};
        dkCmdBufBindRenderTargets(g.cmdbuf, targets, 2, &g.depth_view);
        dkCmdBufClearColorFloat(g.cmdbuf, 0, DkColorMask_RGBA, 0.0f, 0.0f, 0.0f, 0.0f);
        dkCmdBufClearColorFloat(g.cmdbuf, 1, DkColorMask_RGBA, 0.0f, 0.0f, 0.0f, 0.0f);
        dkCmdBufClearDepthStencil(g.cmdbuf, true, 1.0f, 0x00, 0x00);
    }
    (void)none;
}

static void replay(void)
{
    DkViewport viewport;
    DkRasterizerState raster;
    DkColorState color;
    DkColorWriteState write;
    DkDepthStencilState depth_test, depth_off;
    DkVtxBufferState vbuf;
    DkVtxAttribState attribs[4];
    uint32_t i, scratch_uniforms = 0;

    clear_targets();
    dkRasterizerStateDefaults(&raster);
    dkColorStateDefaults(&color);
    dkColorWriteStateDefaults(&write);
    depth_test.depthTestEnable = 1;
    depth_test.depthWriteEnable = 1;
    depth_test.stencilTestEnable = 0;
    depth_test.depthCompareOp = DkCompareOp_Less;
    depth_off.depthTestEnable = 0;
    depth_off.depthWriteEnable = 0;
    depth_off.stencilTestEnable = 0;
    depth_off.depthCompareOp = DkCompareOp_Always;
    viewport.near = 0.0f;
    viewport.far = 1.0f;

    for (i = 0; i < g.draws_n; ++i) {
        const Gl2dDraw *d = &g.draws[i];
        const gl2d_vao *vao = &g.ctx.state.vaos[d->vao];
        DkBufExtents inputs[4];
        uint32_t at;

        if (d->program == 1u || d->program == 2u) {
            /* one full-screen layer quad into the b-th target (the frame's own b order) */
            const DkShader *sh[2] = {&g.layer_vert,
                                     d->program == 1u ? &g.text_frag : &g.affine_frag};
            const DkImageView *targets[1] = {&g.view[1 + g.layer_draws]};
            if (g.layer_draws >= 4u) {
                continue;
            }
            ++g.layer_draws;
            at = g.scratch_at;
            memcpy(g.scratch_cpu + at, g.uniforms[d->program], UNIFORMS);
            g.scratch_at += UNIFORMS;
            unit_extents(d, inputs);
            dkCmdBufBindRenderTargets(g.cmdbuf, targets, 1, NULL);
            dkCmdBufBindShaders(g.cmdbuf, DkStageFlag_GraphicsMask_Compute, 0, 0, 0); /* the compute off */
            dkCmdBufBindShaders(g.cmdbuf, DkStageFlag_Vertex, sh, 1);
            dkCmdBufBindShaders(g.cmdbuf, DkStageFlag_Fragment, sh + 1, 1);
            dkCmdBufBindRasterizerState(g.cmdbuf, &raster);
            dkCmdBufBindColorState(g.cmdbuf, &color);
            dkCmdBufBindColorWriteState(g.cmdbuf, &write);
            dkCmdBufBindDepthStencilState(g.cmdbuf, &depth_off);
            {
                const DkBufExtents uniform = {g.scratch_gpu + at, UNIFORMS};
                dkCmdBufBindUniformBuffers(g.cmdbuf, DkStageFlag_Fragment, 0, &uniform, 1);
                dkCmdBufBindStorageBuffers(g.cmdbuf, DkStageFlag_Fragment, 0, inputs, 4);
            }
            viewport.x = 0.0f;
            viewport.y = 0.0f;
            viewport.width = (float)(W * g.scale);
            viewport.height = (float)(H * g.scale);
            dkCmdBufSetViewports(g.cmdbuf, 0, &viewport, 1);
            dkCmdBufDraw(g.cmdbuf, DkPrimitive_Triangles, d->count, 1, 0, 0);
            continue;
        }
        if (d->program == 3u) {
            /* the sprites: the colour pass (two targets, D24 LESS), then the window pass */
            const DkShader *sh[2] = {&g.sprites_vert, &g.sprites_frag};
            const gl2d_buffer *verts = &g.ctx.state.buffers[vao->vertex_buffer];
            const gl2d_buffer *indices = vao->index_buffer != 0u ? &g.ctx.state.buffers[vao->index_buffer] : NULL;
            const int window = (g.uniforms[3][GL2D_SU_PASS] != 0u);
            const DkImageView *targets[2] = {&g.view[5], &g.view[6]};
            const DkColorWriteState *mask = &write;

            if (indices == NULL || verts->bytes > VERT_ROOM || indices->bytes > INDEX_ROOM) {
                continue;
            }
            at = g.scratch_at;
            memcpy(g.scratch_cpu + at, verts->data, verts->bytes);
            {
                const DkBufExtents vb = {g.scratch_gpu + at, verts->bytes};
                at += verts->bytes;
                memcpy(g.scratch_cpu + at, indices->data, indices->bytes);
                g.scratch_at = at + INDEX_ROOM;
                dkCmdBufBindRenderTargets(g.cmdbuf, targets, 2, window ? NULL : &g.depth_view);
                dkCmdBufBindShaders(g.cmdbuf, DkStageFlag_Vertex, sh, 1);
                dkCmdBufBindShaders(g.cmdbuf, DkStageFlag_Fragment, sh + 1, 1);
                dkCmdBufBindRasterizerState(g.cmdbuf, &raster);
                dkCmdBufBindColorState(g.cmdbuf, &color);
                if (window) {
                    dkColorWriteStateSetMask(&write, 0, 0); /* the colour target alone */
                    dkColorWriteStateSetMask(&write, 1, DkColorMask_A); /* the window bit's own channel */
                    mask = &write;
                    dkCmdBufBindDepthStencilState(g.cmdbuf, &depth_off);
                } else {
                    dkCmdBufBindDepthStencilState(g.cmdbuf, &depth_test);
                }
                dkCmdBufBindColorWriteState(g.cmdbuf, mask);
                {
                    const DkBufExtents uniform = {g.scratch_gpu + 0, UNIFORMS};
                    /* the sprites' uniform page: bind_program's own copy, written below */
                    (void)uniform;
                }
                unit_extents(d, inputs);
                dkCmdBufBindStorageBuffers(g.cmdbuf, DkStageFlag_Fragment, 0, inputs, 4);
                {
                    const DkVtxAttribState sprite_attribs[4] = {
                        {0, 0, 0, DkVtxAttribSize_4x32, DkVtxAttribType_Float, 0},
                        {1, 0, 16u, DkVtxAttribSize_4x32, DkVtxAttribType_Uint, 0},
                        {2, 0, 32u, DkVtxAttribSize_4x32, DkVtxAttribType_Uint, 0},
                        {3, 0, 48u, DkVtxAttribSize_3x32, DkVtxAttribType_Uint, 0},
                    };
                    const DkBufExtents vb2[1] = {vb};
                    memcpy(attribs, sprite_attribs, sizeof(attribs));
                    vbuf.stride = GL2D_SV_WORDS * 4u;
                    vbuf.divisor = 0;
                    dkCmdBufBindVtxAttribState(g.cmdbuf, attribs, 4);
                    dkCmdBufBindVtxBufferState(g.cmdbuf, &vbuf, 1);
                    dkCmdBufBindVtxBuffers(g.cmdbuf, 0, vb2, 1);
                    dkCmdBufBindIdxBuffer(g.cmdbuf, DkIdxFormat_Uint16, g.scratch_gpu + at);
                }
                viewport.x = 0.0f;
                viewport.y = 0.0f;
                viewport.width = (float)(W * g.scale);
                viewport.height = (float)(H * g.scale);
                dkCmdBufSetViewports(g.cmdbuf, 0, &viewport, 1);
                dkCmdBufDrawIndexed(g.cmdbuf, DkPrimitive_Triangles, d->count, 1, 0, 0, 0);
            }
            continue;
        }
    }
    (void)scratch_uniforms;
}
