/* RASTER2D's GPU side (raster2d_deko3d.h, raster2d_draw.h): the draw state is STUDY-2D-RASTER section 5's checklist,
 * all of it explicit and read by scripts/check-draw-state.py and check-gl2d-bindings.py: cull DkFace_None, the
 * depth/stencil state zeroed (no depth target: every test off, not the defaults' LESS), blend explicitly off (a plain
 * overwrite: the colour and the alpha mark are the fragment's), the six corners from a vertex buffer and the
 * quads from a divisor-1 buffer (never gl_VertexID / gl_InstanceID: the CB1 miscompile), viewport and scissor set on
 * every draw (they persist across command lists), the uniform page 0x100-aligned. Memory safety: the instance room is
 * KHR2D_MAX_INSTANCES quads an engine (a static assert below ties the block to it), khdays_r2d_build writes no more
 * than the cap it is given and reads nothing past the memories' sizes it is given. */
#include <string.h>

#include <deko3d.h>
#include <switch.h>

#include "raster2d_deko3d.h"
#include "../../gfx/frame.h"

DkMemBlock khdays_nx_make_block(DkDevice device, uint32_t size, uint32_t flags); /* raster3d_deko3d.c's */
int khdays_nx_load_shader(DkMemBlock code, const unsigned char *dksh, unsigned size, DkShader *shader,
                          uint32_t *code_at);
void log_present(const char *format, ...);

#include "raster2d_vert_dksh.h"
#include "raster2d_frag_dksh.h"

#define CODE_BYTES 0x20000u
#define UNIFORMS 0x100u /* the fragment's page (KHR2D_PARAM_WORDS words) */
#define CORNERS 6u
#define CORNER_BYTES (CORNERS * 2u * 4u)
#define INST_BYTES (KHR2D_MAX_INSTANCES * (uint32_t)sizeof(KhR2dInstance))
#define ALIGN256(v) (((v) + 255u) & ~255u)
/* one engine's slice of the heap: its uniform page, then its quads (the corners are shared, at the front) */
#define OFF_CORNERS 0u
#define SLICE_AT(e) (ALIGN256(CORNER_BYTES) + (uint32_t)(e) * (UNIFORMS + ALIGN256(INST_BYTES)))
#define HEAP_BYTES SLICE_AT(2)
_Static_assert(KHR2D_PARAM_WORDS * 4u <= UNIFORMS, "the params fit their page");
_Static_assert(sizeof(KhR2dInstance) == 16u, "one uvec4 an instance (the vertex buffer's stride)");
_Static_assert(SLICE_AT(0) % 256u == 0u && SLICE_AT(1) % 256u == 0u, "the uniform pages are 0x100-aligned");
_Static_assert(SLICE_AT(1) + UNIFORMS + INST_BYTES <= SLICE_AT(2), "an engine's quads stay inside its slice");

static struct {
    int state; /* <0 failed, 0 not made, 1 ready */
    int first_logged;
    DkMemBlock code, heap;
    DkShader vert, frag;
    uint32_t drawn, fell[KHR2D_FB_KINDS];
} r2d;

static const float R2_CORNERS[CORNERS * 2] = {
    0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f,
};

static int make(DkDevice device)
{
    uint32_t code_at = 0;
    r2d.code = khdays_nx_make_block(device, CODE_BYTES,
                                    DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code);
    r2d.heap = khdays_nx_make_block(device, HEAP_BYTES, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    if (r2d.code == NULL || r2d.heap == NULL) {
        return 0;
    }
    if (!khdays_nx_load_shader(r2d.code, raster2d_vert_dksh, raster2d_vert_dksh_size, &r2d.vert, &code_at) ||
        !khdays_nx_load_shader(r2d.code, raster2d_frag_dksh, raster2d_frag_dksh_size, &r2d.frag, &code_at)) {
        return 0;
    }
    memcpy((uint8_t *)dkMemBlockGetCpuAddr(r2d.heap) + OFF_CORNERS, R2_CORNERS, sizeof(R2_CORNERS));
    return 1;
}

int khdays_raster2d_draw_engine(DkDevice device, DkCmdBuf cmdbuf, int engine, const uint32_t *desc, const DkBufExtents inputs[6],
                                const uint8_t *bg, size_t bg_bytes, const uint8_t *obj, size_t obj_bytes,
                                const uint32_t *hd, const DkImage *image, uint32_t scale)
{
    DkRasterizerState raster;
    DkDepthStencilState depth;
    DkColorState color;
    DkBlendState blend;
    DkColorWriteState write;
    DkViewport viewport;
    DkScissor scissor;
    DkVtxAttribState attrs[2];
    DkVtxBufferState vbufs[2];
    DkImageView view;
    DkImageView const *targets[1];
    uint32_t params[KHR2D_PARAM_WORDS];
    uint8_t *base;
    DkGpuAddr gpu;
    int n;

    if (r2d.state < 0 || (engine != 0 && engine != 1) || scale < 1u || scale > 4u) {
        return 0;
    }
    if (r2d.state == 0) {
        if (!make(device)) {
            r2d.state = -1;
            log_present("raster2d: FAILED to make the raster's shaders or blocks (the compose keeps every frame)");
            return 0;
        }
        r2d.state = 1;
        log_present("raster2d: the single-target 2D raster is ready (%u KB of quads' room)", HEAP_BYTES / 1024u);
    }
    base = (uint8_t *)dkMemBlockGetCpuAddr(r2d.heap);
    gpu = dkMemBlockGetGpuAddr(r2d.heap);
    /* the quads straight into the engine's slice of the GPU's block: at most KHR2D_MAX_INSTANCES (the cap) */
    n = khdays_r2d_build(desc, bg, bg_bytes, obj, obj_bytes, hd, hd != NULL ? inputs[5].size / 4u : 0u,
                         (KhR2dInstance *)(base + SLICE_AT(engine) + UNIFORMS), KHR2D_MAX_INSTANCES, params);
    if (n < 0) {
        ++r2d.fell[-n - 1];
        return 0;
    }
    if (params[21] > inputs[0].size / 4u) { /* the description bound shorter than the records the gate read */
        ++r2d.fell[KHR2D_FB_BOUNDS];
        return 0;
    }
    memcpy(base + SLICE_AT(engine), params, sizeof(params));
    ++r2d.drawn;
    {
        /* the fault map: whether the raster drew quads or only cleared, when that changes for an engine */
        static int had_quads[2] = {-1, -1};
        static unsigned quad_lines;
        if ((n > 0) != had_quads[engine] && quad_lines < 200u) {
            ++quad_lines;
            log_present("raster2d: engine %d now draws %d quads (scale %u, target 0x%010llx)", engine, n, scale,
                        (unsigned long long)dkImageGetGpuAddr(image));
        }
        had_quads[engine] = n > 0;
    }
    if (!r2d.first_logged) { /* the hardware's first raster2d frame: what it drew, if the GPU faults right after */
        r2d.first_logged = 1;
        log_present("raster2d: first frame drawn: engine %d, %d quads, %u elements, hd %u words", engine, n,
                    desc[KD_ELEMENTS], (unsigned)(inputs[5].size / 4u));
    }

    dkImageViewDefaults(&view, image);
    targets[0] = &view;
    dkCmdBufBindRenderTargets(cmdbuf, targets, 1, NULL); /* no depth target */
    viewport.x = 0.0f;
    viewport.y = 0.0f;
    viewport.width = (float)(256u * scale);
    viewport.height = (float)(192u * scale);
    viewport.near = 0.0f;
    viewport.far = 1.0f;
    dkCmdBufSetViewports(cmdbuf, 0, &viewport, 1);
    scissor.x = 0;
    scissor.y = 0;
    scissor.width = 256u * scale;
    scissor.height = 192u * scale;
    dkCmdBufSetScissors(cmdbuf, 0, &scissor, 1);
    /* the picture starts as "nothing of the 2D here": 0 in every channel, the alpha mark included (the 3D shows) */
    dkColorWriteStateDefaults(&write);
    dkColorWriteStateSetMask(&write, 0, DkColorMask_RGBA);
    dkCmdBufBindColorWriteState(cmdbuf, &write);
    dkCmdBufClearColorFloat(cmdbuf, 0, DkColorMask_RGBA, 0.0f, 0.0f, 0.0f, 0.0f);
    if (n > 0) {
        const DkBufExtents page = {gpu + SLICE_AT(engine), UNIFORMS};
        /* draw-state: the section-5 checklist, all explicit (check-draw-state.py reads this block) */
        dkRasterizerStateDefaults(&raster);
        raster.cullMode = DkFace_None; /* the quads wound either way: cull nothing */
        dkCmdBufBindRasterizerState(cmdbuf, &raster);
        memset(&depth, 0, sizeof(depth)); /* no depth target: every test off, not the defaults' on */
        dkCmdBufBindDepthStencilState(cmdbuf, &depth);
        dkColorStateDefaults(&color);
        dkColorStateSetBlendEnable(&color, 0, false); /* straight overwrite: the fragment's colour and mark are final */
        dkCmdBufBindColorState(cmdbuf, &color);
        dkBlendStateDefaults(&blend);
        dkCmdBufBindBlendStates(cmdbuf, 0, &blend, 1);
        dkCmdBufBindColorWriteState(cmdbuf, &write);
        {
            const DkShader *sh[2] = {&r2d.vert, &r2d.frag};
            dkCmdBufBindShaders(cmdbuf, DkStageFlag_GraphicsMask, sh, 2);
        }
        dkCmdBufBindStorageBuffers(cmdbuf, DkStage_Fragment, 0, inputs, 6);
        dkCmdBufBindUniformBuffers(cmdbuf, DkStage_Fragment, 0, &page, 1);
        dkCmdBufBindVtxBuffer(cmdbuf, 0, gpu + OFF_CORNERS, CORNER_BYTES);
        dkCmdBufBindVtxBuffer(cmdbuf, 1, gpu + SLICE_AT(engine) + UNIFORMS, (uint32_t)n * (uint32_t)sizeof(KhR2dInstance));
        attrs[0] = (DkVtxAttribState){0, 0, 0, DkVtxAttribSize_2x32, DkVtxAttribType_Float, 0};
        attrs[1] = (DkVtxAttribState){1, 0, 0, DkVtxAttribSize_4x32, DkVtxAttribType_Uint, 0};
        vbufs[0] = (DkVtxBufferState){CORNER_BYTES / CORNERS, 0};
        vbufs[1] = (DkVtxBufferState){sizeof(KhR2dInstance), 1}; /* divisor 1: one record an instance */
        dkCmdBufBindVtxAttribState(cmdbuf, attrs, 2);
        dkCmdBufBindVtxBufferState(cmdbuf, vbufs, 2);
        dkCmdBufDraw(cmdbuf, DkPrimitive_Triangles, CORNERS, (uint32_t)n, 0u, 0u);
    }
    /* the picture's texels out of the render target's tile buffers and the target released, before what reads it */
    dkCmdBufBindRenderTargets(cmdbuf, NULL, 0, NULL);
    dkCmdBufBarrier(cmdbuf, DkBarrier_Full, DkInvalidateFlags_Image);
    return 1;
}

void khdays_raster2d_counts(uint32_t *drawn, uint32_t fell[KHR2D_FB_KINDS])
{
    *drawn = r2d.drawn;
    memcpy(fell, r2d.fell, sizeof(r2d.fell));
    r2d.drawn = 0u;
    memset(r2d.fell, 0, sizeof(r2d.fell));
}
