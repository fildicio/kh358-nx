/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* RASTER2DPROBE (STUDY-2D-RASTER's step 1): the slim tile shader's GPU micro-benchmark --
 * the measurement of what the single-target raster design proposes to draw: once every 300
 * compose frames, about 2M fragments of instanced 8x8 tile quads (the map entry decoded in the
 * vertex stage, an indexed-texel + palette lookup in the fragment --
 * port/switch/shaders/raster2d_probe.*.glsl) into a THROWAWAY render target nothing ever reads,
 * bracketed by GPU timestamps. The log's `raster2d probe:` line: fragments, the pass's GPU ms,
 * ns a fragment (pass if <= 3 ns).
 *
 * The picture is never touched and the frame is never held: the probe is its OWN command list,
 * submitted to the compose's queue right AFTER the frame's fence signal (khdays_compose2d_nx_
 * submit's tail), so the frame's wait never covers it; the timestamps are read and decoded a
 * frame or more later in khdays_raster2d_probe_collect (the fence wait's tail) -- no CPU wait
 * anywhere in the hot path.
 *
 * The GPU wiring is STUDY section 5's checklist, all of it the proven compose2d quads pattern
 * (compose2d_deko3d.c's draw block): corners from a VERTEX BUFFER and one record an instance
 * (never gl_VertexID / gl_InstanceID -- the CB1 miscompile; check-dksh.py's whitelist stays
 * closed, which this pair must satisfy), cull explicitly DkFace_None, no depth target with a
 * zeroed depth state, an explicit blend state and colour write mask, and the compose's own
 * image/sampler descriptor sets and viewport RESUMED after the draw (persistent state: the
 * next list would inherit whatever this one left). The throwaway target's writes need no
 * barrier against the picture (nothing reads them) -- only the two full barriers that make
 * the timestamps measure the raster, not the queue's bookkeeping.
 */
#include <string.h>
#include <malloc.h>

#include <deko3d.h>
#include <switch.h> /* armDCacheFlush (libnx): the stamps' cache, as compose2d flushes its own */

DkMemBlock khdays_nx_make_block(DkDevice device, uint32_t size, uint32_t flags); /* raster3d_deko3d.c's */
int khdays_nx_load_shader(DkMemBlock code, const unsigned char *dksh, unsigned size, DkShader *shader,
                          uint32_t *code_at);
void log_present(const char *format, ...);

#include "raster2d_probe_vert_dksh.h"
#include "raster2d_probe_frag_dksh.h"

#define CODE_BYTES 0x20000u /* the two small modules' code arena (khdays_nx_load_shader's) */
#define CMD_BYTES 0x4000u   /* the probe's own little command list */
#define GARBAGE 0x1000u

#define RT_W 2048u /* the throwaway target: 8x8 tiles at 16x16 output texels (2x) = 256x128 tiles */
#define RT_H 1024u
#define TILE_OUT 16u
#define TILES_X (RT_W / TILE_OUT)  /* 256 */
#define TILES_Y (RT_H / TILE_OUT)  /* 128 */
#define INSTANCES (TILES_X * TILES_Y) /* 32,768 tile quads */
#define FRAGMENTS (INSTANCES * 64u)   /* 2,097,152 */

#define CORNERS 6u
#define UNIFORMS 0x100u /* one page (DK_UNIFORM_BUF_ALIGNMENT) */
#define VERT_BYTES (CORNERS * 2u * 4u + INSTANCES * 4u * 4u) /* the corners, then the records */
#define SHEET_BYTES (1024u * 32u) /* 1024 tiles x 8 words of 4-bit indices */
#define PAL_BYTES (256u * 4u)     /* 16 banks x 16 RGBA8 words */
/* six dkCmdBufReportCounter {value, timestamp} reports: before and after the draw, each the timestamp,
 * the fragment-shader invocations and the samples passed */
#define MARK_BYTES 96u
/* The heap block's layout, one offset each (15 Dec run77: the pieces were placed at shifted offsets --
 * the records past VERT_BYTES, the sheet a whole SHEET_BYTES further -- and the CPU's writes ran ~0.5 MB
 * past the block into the process heap: mallinfo's walk crashed on the damage). */
#define OFF_CORNERS UNIFORMS
#define OFF_RECORDS (OFF_CORNERS + CORNERS * 2u * 4u)
#define OFF_SHEET (UNIFORMS + VERT_BYTES)
#define OFF_PAL (OFF_SHEET + SHEET_BYTES)
#define OFF_MARKS (OFF_PAL + PAL_BYTES)
#define HEAP_BYTES (OFF_MARKS + MARK_BYTES)
_Static_assert(OFF_RECORDS + INSTANCES * 4u * 4u == OFF_SHEET, "the records end where the sheet starts");
_Static_assert(OFF_RECORDS % 16u == 0u && OFF_SHEET % 16u == 0u && OFF_PAL % 16u == 0u &&
                   OFF_MARKS % 16u == 0u, "every piece 16-byte aligned");

typedef struct {
    int state; /* <0: failed, given up; 0: not made; 1: ready */
    DkMemBlock code, heap, cmd, target_block;
    DkCmdBuf cmdbuf;
    DkShader vert, frag;
    DkImage target;
    DkImageView view;
    unsigned code_at;
    uint32_t *uniforms, *corners, *records, *sheet, *pal;
    uint64_t *marks;
    DkGpuAddr uni_addr, corner_addr, rec_addr, sheet_addr, pal_addr, marks_addr;
    uint32_t pending; /* the probe's stamps not yet read; no new probe until they are */
    uint32_t frames;  /* compose frames since the last probe (the 300-frame cadence) */
    uint32_t waited;  /* waits since the pending probe (a lost one is given up after 120) */
} R2Probe;

static R2Probe r2p;

/* the six corners of the quad (two triangles: 0 1 2 2 1 3, quads2d's order), floats in tile space */
static const float R2_CORNERS[CORNERS * 2] = {
    0.0f, 0.0f,  0.0f, 1.0f,  1.0f, 0.0f,  1.0f, 0.0f,  0.0f, 1.0f,  1.0f, 1.0f,
};

/* the base uniform block the vertex stage reads (std140: one page) */
typedef struct {
    uint32_t width, height, tile, _pad;
} R2Uniforms;

static int r2_make(DkDevice device)
{
    DkImageLayoutMaker maker;
    DkCmdBufMaker cmk;
    DkImageLayout layout;
    uint32_t align, bytes;
    uintptr_t at;

    memset(&r2p, 0, sizeof(r2p));
    r2p.code = khdays_nx_make_block(device, CODE_BYTES,
                                    DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached |
                                        DkMemBlockFlags_Code);
    r2p.heap = khdays_nx_make_block(device,
                                    HEAP_BYTES,
                                    DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    r2p.cmd = khdays_nx_make_block(device, CMD_BYTES + GARBAGE,
                                   DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached |
                                       DkMemBlockFlags_Code);
    if (r2p.code == NULL || r2p.heap == NULL || r2p.cmd == NULL) {
        return 0;
    }
    if (!khdays_nx_load_shader(r2p.code, raster2d_probe_vert_dksh, raster2d_probe_vert_dksh_size,
                               &r2p.vert, &r2p.code_at) ||
        !khdays_nx_load_shader(r2p.code, raster2d_probe_frag_dksh, raster2d_probe_frag_dksh_size,
                               &r2p.frag, &r2p.code_at)) {
        return 0;
    }
    /* the throwaway target: 2048x1024 RGBA8, a render image of its own, never read, never
     * presented, never copied anywhere */
    dkImageLayoutMakerDefaults(&maker, device);
    maker.flags = DkImageFlags_UsageRender;
    maker.format = DkImageFormat_RGBA8_Unorm;
    maker.dimensions[0] = RT_W;
    maker.dimensions[1] = RT_H;
    dkImageLayoutInitialize(&layout, &maker);
    align = dkImageLayoutGetAlignment(&layout);
    bytes = (uint32_t)dkImageLayoutGetSize(&layout) + align;
    r2p.target_block = khdays_nx_make_block(device, bytes, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
    if (r2p.target_block == NULL) {
        return 0;
    }
    dkImageInitialize(&r2p.target, &layout, r2p.target_block, 0);
    dkImageViewDefaults(&r2p.view, &r2p.target);

    dkCmdBufMakerDefaults(&cmk, device);
    r2p.cmdbuf = dkCmdBufCreate(&cmk);
    if (r2p.cmdbuf == NULL) {
        return 0;
    }

    at = (uintptr_t)dkMemBlockGetCpuAddr(r2p.heap);
    r2p.uniforms = (uint32_t *)at;
    r2p.corners = (uint32_t *)(at + OFF_CORNERS);
    r2p.records = (uint32_t *)(at + OFF_RECORDS);
    r2p.sheet = (uint32_t *)(at + OFF_SHEET);
    r2p.pal = (uint32_t *)(at + OFF_PAL);
    r2p.marks = (uint64_t *)(at + OFF_MARKS); /* the heap's tail */
    r2p.uni_addr = dkMemBlockGetGpuAddr(r2p.heap);
    r2p.corner_addr = r2p.uni_addr + OFF_CORNERS;
    r2p.rec_addr = r2p.uni_addr + OFF_RECORDS;
    r2p.sheet_addr = r2p.uni_addr + OFF_SHEET;
    r2p.pal_addr = r2p.uni_addr + OFF_PAL;
    r2p.marks_addr = r2p.uni_addr + OFF_MARKS;
    memcpy(r2p.corners, R2_CORNERS, sizeof(R2_CORNERS));
    /* the synthetic DS-shaped data: 1024 tiles of 4-bit indices (a gradient so neither the
     * indexed fetch nor the flip decode can flatten) and 256 palette words. Never game data;
     * nothing else reads these areas. */
    for (uint32_t t = 0; t < 1024u; ++t) {
        for (uint32_t row = 0; row < 8u; ++row) {
            uint32_t word = 0u;
            for (uint32_t col = 0; col < 8u; ++col) {
                word |= ((t + row * 3u + col * 5u) & 0xfu) << (col * 4u);
            }
            r2p.sheet[t * 8u + row] = word;
        }
    }
    for (uint32_t i = 0; i < 256u; ++i) {
        r2p.pal[i] = 0xff000000u | ((i * 37u) & 0xffu) | (((i * 59u) & 0xffu) << 8) |
                     (((i * 83u) & 0xffu) << 16);
    }
    {
        R2Uniforms u;
        u.width = RT_W;
        u.height = RT_H;
        u.tile = TILE_OUT;
        u._pad = 0u;
        memcpy(r2p.uniforms, &u, sizeof(u));
    }
    r2p.state = 1;
    return 1;
}

/* khdays_compose2d_nx_submit's tail, AFTER dkQueueSignalFence (so the frame's wait never
 * covers the probe): the draw recorded into the probe's own list and handed to the compose's
 * queue. The timestamps bracket the pass: report, full barrier, draw, full barrier, report --
 * the span is the raster and its render-target write, not the queue's idle time. */
void khdays_raster2d_probe_record(DkDevice device, DkQueue queue, DkGpuAddr desc_set,
                                  uint32_t desc_count, DkGpuAddr smp_set, uint32_t smp_count,
                                  uint32_t vp_w, uint32_t vp_h)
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
    DkImageView const *targets[1];

    if (r2p.state < 0 || r2p.pending != 0u) {
        return; /* a lost or running probe: this frame's chance is simply dropped */
    }
    if (++r2p.frames < 300u) {
        return;
    }
    r2p.frames = 0u;
    if (r2p.state == 0 && !r2_make(device)) {
        r2p.state = -1;
        log_present("raster2d probe: FAILED to make the probe's blocks (no probe)");
        return;
    }
    /* the instance records: the tiles' places in the target and a synthetic DS text map entry
     * (bits 0-9 tile, 10-11 flips, 12-15 palette) cycling across the sheet */
    for (uint32_t y = 0; y < TILES_Y; ++y) {
        for (uint32_t x = 0; x < TILES_X; ++x) {
            const uint32_t i = y * TILES_X + x, e = i * 4u;
            r2p.records[e + 0] = x;
            r2p.records[e + 1] = y;
            r2p.records[e + 2] = (i & 0x3ffu) | (((i >> 4) & 3u) << 10) | (((i >> 8) & 0xfu) << 12);
            r2p.records[e + 3] = 0u;
        }
    }
    memset(r2p.marks, 0, MARK_BYTES); /* the collect reads both stamps as written once non-zero */

    /* the list's own memory, added per list exactly as compose2d adds its own (the proven reuse
     * of one DkCmdBuf across frames: FinishList, then next list's AddMemory and records) */
    dkCmdBufAddMemory(r2p.cmdbuf, r2p.cmd, 0, CMD_BYTES);
    dkCmdBufAddMemory(r2p.cmdbuf, r2p.cmd, CMD_BYTES, GARBAGE);
    dkCmdBufReportCounter(r2p.cmdbuf, DkCounter_Timestamp, r2p.marks_addr);
    dkCmdBufReportCounter(r2p.cmdbuf, DkCounter_FragmentShaderInvocations, r2p.marks_addr + 16u);
    dkCmdBufReportCounter(r2p.cmdbuf, DkCounter_SamplesPassed, r2p.marks_addr + 32u);
    dkCmdBufBarrier(r2p.cmdbuf, DkBarrier_Full, DkInvalidateFlags_L2Cache);
    dkCmdBufBindUniformBuffer(r2p.cmdbuf, DkStage_Vertex, 0, r2p.uni_addr, UNIFORMS);
    dkCmdBufBindStorageBuffer(r2p.cmdbuf, DkStage_Fragment, 0, r2p.sheet_addr, SHEET_BYTES);
    dkCmdBufBindStorageBuffer(r2p.cmdbuf, DkStage_Fragment, 1, r2p.pal_addr, PAL_BYTES);
    dkCmdBufBindVtxBuffer(r2p.cmdbuf, 0, r2p.corner_addr, CORNERS * 2u * 4u);
    dkCmdBufBindVtxBuffer(r2p.cmdbuf, 1, r2p.rec_addr, INSTANCES * 4u * 4u);
    attrs[0] = (DkVtxAttribState){ 0, 0, 0, DkVtxAttribSize_2x32, DkVtxAttribType_Float, 0 };
    attrs[1] = (DkVtxAttribState){ 1, 0, 0, DkVtxAttribSize_4x32, DkVtxAttribType_Uint, 0 };
    vbufs[0] = (DkVtxBufferState){ CORNERS * 2u * 4u, 0 };
    vbufs[1] = (DkVtxBufferState){ 4u * 4u, 1 }; /* divisor 1: one record an instance */
    dkCmdBufBindVtxAttribState(r2p.cmdbuf, attrs, 2);
    dkCmdBufBindVtxBufferState(r2p.cmdbuf, vbufs, 2);
    viewport.x = 0.0f;
    viewport.y = 0.0f;
    viewport.width = (float)RT_W;
    viewport.height = (float)RT_H;
    viewport.near = 0.0f;
    viewport.far = 1.0f;
    dkCmdBufSetViewports(r2p.cmdbuf, 0, &viewport, 1);
    scissor.x = 0;
    scissor.y = 0;
    scissor.width = RT_W;
    scissor.height = RT_H;
    dkCmdBufSetScissors(r2p.cmdbuf, 0, &scissor, 1);
    targets[0] = &r2p.view;
    dkCmdBufBindRenderTargets(r2p.cmdbuf, targets, 1, NULL); /* no depth target */
    /* draw-state: the section-5 checklist, all explicit (check-draw-state.py reads this block) */
    dkRasterizerStateDefaults(&raster);
    raster.cullMode = DkFace_None; /* the quads wound either way: cull nothing */
    dkCmdBufBindRasterizerState(r2p.cmdbuf, &raster);
    memset(&depth, 0, sizeof(depth)); /* no depth target: every test off, not the defaults' on */
    dkCmdBufBindDepthStencilState(r2p.cmdbuf, &depth);
    dkColorStateDefaults(&color);
    dkColorStateSetBlendEnable(&color, 0, false); /* straight overwrite */
    dkCmdBufBindColorState(r2p.cmdbuf, &color);
    dkBlendStateDefaults(&blend); /* the explicit blend state the checklist asks for */
    dkCmdBufBindBlendStates(r2p.cmdbuf, 0, &blend, 1);
    dkColorWriteStateDefaults(&write);
    dkColorWriteStateSetMask(&write, 0, DkColorMask_RGBA);
    dkCmdBufBindColorWriteState(r2p.cmdbuf, &write);
    {
        const DkShader *sh[2] = { &r2p.vert, &r2p.frag };
        dkCmdBufBindShaders(r2p.cmdbuf, DkStageFlag_GraphicsMask, sh, 2);
    }
    dkCmdBufDraw(r2p.cmdbuf, DkPrimitive_Triangles, CORNERS, INSTANCES, 0u, 0u);
    dkCmdBufBarrier(r2p.cmdbuf, DkBarrier_Full, DkInvalidateFlags_L2Cache); /* the target's writes in */
    dkCmdBufReportCounter(r2p.cmdbuf, DkCounter_Timestamp, r2p.marks_addr + 48u);
    dkCmdBufReportCounter(r2p.cmdbuf, DkCounter_FragmentShaderInvocations, r2p.marks_addr + 64u);
    dkCmdBufReportCounter(r2p.cmdbuf, DkCounter_SamplesPassed, r2p.marks_addr + 80u);
    /* the compose's own state RESUMED (persistent across lists): its image and sampler
     * descriptor sets and its frame's viewport and scissor, exactly its own values */
    dkCmdBufBindImageDescriptorSet(r2p.cmdbuf, desc_set, desc_count);
    dkCmdBufBindSamplerDescriptorSet(r2p.cmdbuf, smp_set, smp_count);
    viewport.width = (float)vp_w;
    viewport.height = (float)vp_h;
    dkCmdBufSetViewports(r2p.cmdbuf, 0, &viewport, 1);
    scissor.width = vp_w;
    scissor.height = vp_h;
    dkCmdBufSetScissors(r2p.cmdbuf, 0, &scissor, 1);
    dkQueueSubmitCommands(queue, dkCmdBufFinishList(r2p.cmdbuf));
    r2p.pending = 1u;
    r2p.waited = 0u;
}

/* khdays_compose2d_nx_wait's tail (after the frame's fence): read the pair's buffer and, when
 * both of the probe's stamps are in, print the line. dkCmdBufReportCounter writes a
 * {value, timestamp} pair (compose2d's own decode: stamps 614.4 MHz). One frame or more late
 * is the norm; a probe whose stamps never come is given up after 120 waits (120 frames). */
void khdays_raster2d_probe_collect(void)
{
    double ms, ns_frag;
    if (r2p.state <= 0 || r2p.pending == 0u) {
        return;
    }
    armDCacheFlush((void *)r2p.marks, MARK_BYTES);
    /* each report is {value, timestamp}: the six arrive when their timestamps are non-zero */
    if (r2p.marks[1] == 0u || r2p.marks[3] == 0u || r2p.marks[5] == 0u || r2p.marks[7] == 0u ||
        r2p.marks[9] == 0u || r2p.marks[11] == 0u) {
        if (++r2p.waited > 120u) {
            r2p.pending = 0u;
            log_present("raster2d probe: stamps never arrived (probe dropped)");
        }
        return;
    }
    /* 15 Dec run79: the old line divided by FRAGMENTS (tiles x 64 DS dots, 524288) while each tile covers
     * TILE_OUT^2 output texels -- and 0.17 ms for the whole 2048x1024 target would be ~49 GB/s, past the
     * Switch's memory. So the GPU's own counters now say what ran: the fragment-shader invocations and the
     * samples written, and the ns are per COUNTED fragment; the coverage the draw should have is printed
     * beside them (RT_W x RT_H) */
    {
        const uint64_t frags = r2p.marks[8] - r2p.marks[2], samples = r2p.marks[10] - r2p.marks[4];
        ms = r2p.marks[7] > r2p.marks[1] ? (double)(r2p.marks[7] - r2p.marks[1]) / 614400.0 : 0.0;
        ns_frag = frags != 0u ? ms * 1.0e6 / (double)frags : 0.0;
        log_present("raster2d probe: %.3f ms; GPU counted %llu fragment-shader runs and %llu samples written "
                    "(the draw should cover %u texels); %.3f ns per counted fragment (pass if <= 3 ns)%s",
                    ms, (unsigned long long)frags, (unsigned long long)samples, RT_W * RT_H, ns_frag,
                    frags == 0u ? " -- NO FRAGMENTS COUNTED" : ns_frag <= 3.0 ? "" : " -- OVER BUDGET");
    }
    r2p.pending = 0u;
}
