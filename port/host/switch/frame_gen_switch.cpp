/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The frame_gen flow (frame_gen_switch.h): the vendored lsfg-deko3d (GPL, third_party/lsfg-deko3d)
 * generating one frame between two real ones. Compiled only with KHDAYS_FRAME_GEN; without it these
 * are stubs and nothing here touches the lsfg headers, the GPU or memory. */
#include "frame_gen_switch.h"

#include "present_deko3d.h"
#include "switch_sys.h"

#if KHDAYS_FRAME_GEN

#include <lsfg/backend/binding.hpp>
#include <lsfg/backend/cache_load.hpp>
#include <lsfg/backend/layout.hpp>
#include <lsfg/backend/schedule.hpp>
#include <lsfg/common/cache_store.hpp>
#include <lsfg/common/image_graph.hpp>

#include <switch.h>

#include <cstdio>
#include <cstring>
#include <vector>

extern "C" {
/* the present's log (present_deko3d.cpp): the house declares it where it needs it */
void log_present(const char *format, ...);
/* raster3d_deko3d.c's .dksh loader, shared with compose2d_deko3d.c: splits a module's control from
 * its code and initializes the DkShader (the cache's passes are .dksh modules) */
int khdays_nx_load_shader(DkMemBlock code, const unsigned char *dksh, unsigned size, DkShader *shader,
                          uint32_t *code_at);
}

/* the Switch GPU's timer, the repo's everywhere (614.4 MHz ticks) */
#define FG_TICKS_PER_MS 614400.0
#define FG_CACHE_DIR "sdmc:/switch/khdays/lsfg/Cache"
#define FG_TALLY 60
/* deko3d aborts on a memory block whose size is not a whole number of DK_MEMBLOCK_ALIGNMENT (4 KB) */
#define FG_BLOCK(bytes) (((uint32_t)(bytes) + DK_MEMBLOCK_ALIGNMENT - 1u) & ~(uint32_t)(DK_MEMBLOCK_ALIGNMENT - 1u))
#define FG_RESIZE_AFTER 30 /* pictures at a new content size before the flow is remade for it */
#define FG_SLOTS 2 /* lists in flight: their command memory, fence and stamp pair */
#define FG_CMD_BYTES (256u * 1024u) /* 100 compute dispatches a list, each with its own job state: room to spare */

namespace {

/* One submitted list's bookkeeping: every list (a feed alone, or a feed and the generation together)
 * takes a slot, waits the slot's last fence before its command memory is rewritten, and carries its
 * own {value, timestamp} counter pair (32 bytes, the picture tally's shape) when it generated. */
struct FgSlot {
    DkFence fence;
    int armed;     /* the stamps below hold a generation's, not yet read */
    int full;      /* its list ran the whole flow (else the prepass alone: frame_gen_lean) */
    uint64_t last; /* the start timestamp last read: a pair read twice counts once */
};

struct Fg {
    int inited;
    DkDevice device;
    DkQueue queue;
    DkCmdBuf cmd;

    lsfg::cache::Loaded cache;
    lsfg::backend::Plan plan;
    lsfg::backend::DescriptorLayout layout;
    lsfg::backend::Schedule sched;

    DkMemBlock image_mem, code_mem, uniform_mem, desc_mem, cmd_mem, stamp_mem;
    uint32_t image_bytes;

    std::vector<DkImageLayout> image_layouts;
    std::vector<DkImage> images;
    std::vector<DkShader> shaders;
    uint32_t history[lsfg::graph::history_image_count];
    uint32_t history_n;
    uint32_t generated;
    uint32_t fed;   /* real pictures fed: the pair holds two after 2 */
    uint64_t frame; /* the flow's phase: one per generation */

    FgSlot slots[FG_SLOTS];
    uint32_t next;

    /* the tally: the generations' GPU times, the picture tally's shape */
    double samples[FG_TALLY];
    int samples_n;
    int loaded;                    /* the cache, shaders and constants are in (khdays_frame_gen_start) */
    uint32_t out_w, out_h;         /* the flow's size (0: none made yet) */
    uint32_t want_w, want_h, want_n; /* a new content size and the pictures seen at it */
    uint32_t ran, shown, busy; /* generations run, shown in a gap, and lists skipped (GPU still busy) */
    int dumped;                /* frame_gen_dump: written once a run */
    double lean_ms;            /* frame_gen_lean: the prepass-only lists' GPU time and count */
    uint32_t lean_n;
};

Fg fg;

void tally_log(void)
{
    double sort[FG_TALLY], mean = 0.0, med, p95;
    int i, j;
    if (fg.samples_n <= 0) {
        return;
    }
    for (i = 0; i < fg.samples_n; ++i) {
        sort[i] = fg.samples[i];
        mean += sort[i];
    }
    mean /= fg.samples_n;
    for (i = 1; i < fg.samples_n; ++i) { /* insertion sort: 300 once every 300 */
        const double v = sort[i];
        for (j = i; j > 0 && sort[j - 1] > v; --j) {
            sort[j] = sort[j - 1];
        }
        sort[j] = v;
    }
    med = (fg.samples_n & 1) != 0 ? sort[fg.samples_n / 2]
                                  : (sort[fg.samples_n / 2 - 1] + sort[fg.samples_n / 2]) / 2.0;
    i = (95 * fg.samples_n + 99) / 100 - 1;
    if (i < 0) {
        i = 0;
    }
    if (i > fg.samples_n - 1) {
        i = fg.samples_n - 1;
    }
    p95 = sort[i];
    log_present("frame_gen: the GPU's own time for the generated frame over %d: med %.2f p95 %.2f mean %.2f ms "
                "(%u run, %u shown, %u skipped: GPU busy; %u prepass only, %.2f ms each)",
                fg.samples_n, med, p95, mean, fg.ran, fg.shown, fg.busy, fg.lean_n,
                fg.lean_n ? fg.lean_ms / fg.lean_n : 0.0);
    fg.samples_n = 0;
    fg.ran = fg.shown = fg.busy = 0;
    fg.lean_ms = 0.0;
    fg.lean_n = 0;
}

/* the flow's images in one block: internal and constant are the library's own working set, the
 * history pair and the generated frame are ours to feed and present (the plan's imported roles).
 * Placed by the real DkImageLayout's size and alignment, not the plan's estimate. */
int make_images(void)
{
    lsfg::backend::Arena arena;
    std::vector<uint32_t> at(fg.plan.images.size());
    DkMemBlockMaker maker;
    uint32_t i;

    fg.image_layouts.resize(fg.plan.images.size());
    for (i = 0; i < fg.plan.images.size(); ++i) {
        const lsfg::backend::ImagePlan &p = fg.plan.images[i];
        DkImageLayoutMaker lm;
        DkImageFormat fmt;
        switch (p.format) {
        case lsfg::graph::Format::rgba8:
            fmt = DkImageFormat_RGBA8_Unorm;
            break;
        case lsfg::graph::Format::r8:
            fmt = DkImageFormat_R8_Unorm;
            break;
        case lsfg::graph::Format::rgba16f: /* the high-precision cache's working images */
            fmt = DkImageFormat_RGBA16_Float;
            break;
        default:
            log_present("frame_gen: a cache image format this build does not know (%u)", (unsigned)p.format);
            return 0;
        }
        dkImageLayoutMakerDefaults(&lm, fg.device);
        lm.type = DkImageType_2D;
        lm.flags = DkImageFlags_UsageLoadStore; /* the passes write them as storage images */
        lm.format = fmt;
        lm.dimensions[0] = p.extent.width;
        lm.dimensions[1] = p.extent.height;
        dkImageLayoutInitialize(&fg.image_layouts[i], &lm);
        at[i] = arena.place(dkImageLayoutGetSize(&fg.image_layouts[i]),
                            dkImageLayoutGetAlignment(&fg.image_layouts[i]));
    }
    if (arena.overflowed()) {
        return 0;
    }
    fg.image_bytes = (uint32_t)arena.block_size();
    dkMemBlockMakerDefaults(&maker, fg.device, FG_BLOCK(fg.image_bytes));
    maker.flags |= DkMemBlockFlags_Image;
    fg.image_mem = dkMemBlockCreate(&maker);
    if (!fg.image_mem) {
        return 0;
    }
    /* the flow reads images it never writes: the 4x4 "black" constant is the coarsest level's coarser
     * motion (gamma/delta step 0), which must be zero -- left as the allocator's leftovers it starts
     * every motion search from garbage (a broken generated frame). All of it zeroed: the new block is
     * the GPU's to use only after this, and zero is every format's black. */
    memset(dkMemBlockGetCpuAddr(fg.image_mem), 0, FG_BLOCK(fg.image_bytes));
    armDCacheFlush(dkMemBlockGetCpuAddr(fg.image_mem), FG_BLOCK(fg.image_bytes));
    fg.images.resize(fg.plan.images.size());
    fg.history_n = 0;
    fg.generated = lsfg::backend::no_descriptor;
    for (i = 0; i < fg.plan.images.size(); ++i) {
        dkImageInitialize(&fg.images[i], &fg.image_layouts[i], fg.image_mem, at[i]);
        if (fg.plan.images[i].role == lsfg::graph::ImageRole::history &&
            fg.history_n < lsfg::graph::history_image_count) {
            fg.history[fg.history_n++] = i;
        } else if (fg.plan.images[i].role == lsfg::graph::ImageRole::generated) {
            if (fg.generated != lsfg::backend::no_descriptor) {
                log_present("frame_gen: a cache generating more than one frame a gap: not what this "
                            "build presents (it generates one)");
                return 0;
            }
            fg.generated = i;
        }
    }
    if (fg.history_n != lsfg::graph::history_image_count || fg.generated == lsfg::backend::no_descriptor) {
        return 0;
    }
    /* the feed copies the picture exactly and the generated frame stands in for it at the present:
     * all three must be the picture's own size */
    for (i = 0; i < fg.history_n + 1u; ++i) {
        const uint32_t idx = i < fg.history_n ? fg.history[i] : fg.generated;
        if (fg.plan.images[idx].extent.width != fg.plan.output.width ||
            fg.plan.images[idx].extent.height != fg.plan.output.height) {
            log_present("frame_gen: the flow keeps its %s at %ux%u, not the picture's %ux%u: running "
                        "without generation",
                        i < fg.history_n ? "history" : "generated frame",
                        fg.plan.images[idx].extent.width, fg.plan.images[idx].extent.height,
                        fg.plan.output.width, fg.plan.output.height);
            return 0;
        }
    }
    return 1;
}

/* the passes' .dksh compute modules, from the cache's own words (raster3d's loader splits them) */
int make_shaders(void)
{
    uint64_t total = 0;
    uint32_t code_at = 0;
    DkMemBlockMaker maker;
    uint32_t i;

    for (i = 0; i < fg.cache.passes.size(); ++i) {
        total += fg.cache.passes[i].dksh.size() + DK_SHADER_CODE_ALIGNMENT;
    }
    dkMemBlockMakerDefaults(&maker, fg.device, FG_BLOCK(total));
    maker.flags = DkMemBlockFlags_Code | DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuUncached;
    fg.code_mem = dkMemBlockCreate(&maker);
    if (!fg.code_mem) {
        return 0;
    }
    fg.shaders.resize(fg.cache.passes.size());
    for (i = 0; i < fg.cache.passes.size(); ++i) {
        const std::vector<uint8_t> &dksh = fg.cache.passes[i].dksh;
        if (!khdays_nx_load_shader(fg.code_mem, dksh.data(), (unsigned)dksh.size(), &fg.shaders[i], &code_at)) {
            return 0;
        }
    }
    return 1;
}

/* one image descriptor per view describe() asked for (sampled and/or storage), and the four samplers
 * the flow names: border black, border white, edge, and the compiler-introduced one (edge again) */
int make_descriptors(void)
{
    const uint64_t image_bytes = (uint64_t)fg.layout.image_descriptors * DK_IMAGE_DESCRIPTOR_ALIGNMENT;
    const uint64_t sampler_bytes =
        (uint64_t)lsfg::backend::sampler_descriptor_count * DK_SAMPLER_DESCRIPTOR_ALIGNMENT;
    DkMemBlockMaker maker;
    uint8_t *cpu;
    uint32_t i;

    dkMemBlockMakerDefaults(&maker, fg.device, FG_BLOCK(image_bytes + sampler_bytes));
    fg.desc_mem = dkMemBlockCreate(&maker);
    if (!fg.desc_mem) {
        return 0;
    }
    cpu = (uint8_t *)dkMemBlockGetCpuAddr(fg.desc_mem);
    for (i = 0; i < fg.plan.images.size(); ++i) {
        const lsfg::backend::ImageDescriptors &d = fg.layout.images[i];
        DkImageView view;
        dkImageViewDefaults(&view, &fg.images[i]);
        if (d.sampled != lsfg::backend::no_descriptor) {
            dkImageDescriptorInitialize(
                (DkImageDescriptor *)(cpu + d.sampled * DK_IMAGE_DESCRIPTOR_ALIGNMENT), &view, false, false);
        }
        if (d.storage != lsfg::backend::no_descriptor) {
            dkImageDescriptorInitialize(
                (DkImageDescriptor *)(cpu + d.storage * DK_IMAGE_DESCRIPTOR_ALIGNMENT), &view, true, false);
        }
    }
    cpu += image_bytes;
    for (i = 0; i < lsfg::backend::sampler_descriptor_count; ++i) {
        DkSampler sampler;
        dkSamplerDefaults(&sampler);
        sampler.minFilter = sampler.magFilter = DkFilter_Linear;
        switch (i) {
        case 0: /* border black */
            sampler.wrapMode[0] = sampler.wrapMode[1] = sampler.wrapMode[2] = DkWrapMode_ClampToBorder;
            break;
        case 1: /* border white */
            sampler.wrapMode[0] = sampler.wrapMode[1] = sampler.wrapMode[2] = DkWrapMode_ClampToBorder;
            for (unsigned c = 0; c < 4; ++c) {
                sampler.borderColor[c].value_f = 1.0f;
            }
            break;
        default: /* edge, and the introduced one */
            sampler.wrapMode[0] = sampler.wrapMode[1] = sampler.wrapMode[2] = DkWrapMode_ClampToEdge;
            break;
        }
        dkSamplerDescriptorInitialize((DkSamplerDescriptor *)(cpu + i * DK_SAMPLER_DESCRIPTOR_ALIGNMENT), &sampler);
    }
    return 1;
}

/* A generation's stamps, once its list is done: read and count one sample. Called once a VBlank and
 * again before a slot is recorded over (a pair read twice counts once: the slot's `last`). */
void harvest(uint32_t i)
{
    FgSlot &s = fg.slots[i];
    uint64_t *stamp;
    if (!s.armed || dkFenceWait(&s.fence, 0) != DkResult_Success) {
        return;
    }
    s.armed = 0;
    stamp = (uint64_t *)((uint8_t *)dkMemBlockGetCpuAddr(fg.stamp_mem) + (uint64_t)i * 32u);
    armDCacheFlush(stamp, 32);
    /* the GPU's own time ({value, timestamp} reports, 614.4 MHz ticks), the picture tally's way */
    if (stamp[1] == 0 || stamp[3] < stamp[1] || stamp[1] == s.last) {
        return;
    }
    s.last = stamp[1];
    if (!s.full) {
        fg.lean_ms += (double)(stamp[3] - stamp[1]) / FG_TICKS_PER_MS;
        ++fg.lean_n;
        return;
    }
    if (fg.samples_n < FG_TALLY) {
        fg.samples[fg.samples_n++] = (double)(stamp[3] - stamp[1]) / FG_TICKS_PER_MS;
        if (fg.samples_n == FG_TALLY) {
            tally_log();
        }
    }
}

/* frame_gen_dump: the pair and the generated frame of one generation, written as raw RGBA8 with a
 * 8-byte {width, height} header to sdmc:/switch/khdays/logs/fg-{prev,newest,generated}.rgba. Stalls
 * the queue once (a debug look). `phase` is the generation's: history[phase%2] its newest picture. */
void fg_dump(uint32_t phase)
{
    const uint32_t w = fg.out_w, h = fg.out_h, bytes = w * h * 4u;
    const uint32_t which[3] = {fg.history[(phase + 1u) % lsfg::graph::history_image_count],
                               fg.history[phase % lsfg::graph::history_image_count], fg.generated};
    const char *names[3] = {"prev", "newest", "generated"};
    DkMemBlockMaker maker;
    DkMemBlock mem;
    DkCmdBufMaker cm;
    DkCmdBuf cmd;
    DkMemBlock cmd_mem;
    uint32_t i;

    dkMemBlockMakerDefaults(&maker, fg.device, FG_BLOCK(3u * bytes));
    maker.flags = DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuCached;
    mem = dkMemBlockCreate(&maker);
    dkMemBlockMakerDefaults(&maker, fg.device, FG_BLOCK(16u * 1024u));
    cmd_mem = dkMemBlockCreate(&maker);
    dkCmdBufMakerDefaults(&cm, fg.device);
    cmd = dkCmdBufCreate(&cm);
    if (!mem || !cmd_mem || !cmd) {
        log_present("frame_gen: no memory for the dump");
        return;
    }
    dkQueueWaitIdle(fg.queue);
    dkCmdBufAddMemory(cmd, cmd_mem, 0, FG_BLOCK(16u * 1024u));
    dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
    for (i = 0; i < 3u; ++i) {
        DkImageView view;
        DkImageRect rect = {0u, 0u, 0u, w, h, 1u};
        DkCopyBuf buf = {dkMemBlockGetGpuAddr(mem) + (uint64_t)i * bytes, 0u, 0u};
        dkImageViewDefaults(&view, &fg.images[which[i]]);
        dkCmdBufCopyImageToBuffer(cmd, &view, &rect, &buf, 0);
    }
    dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_L2Cache);
    dkQueueSubmitCommands(fg.queue, dkCmdBufFinishList(cmd));
    dkQueueWaitIdle(fg.queue);
    armDCacheFlush(dkMemBlockGetCpuAddr(mem), 3u * bytes);
    for (i = 0; i < 3u; ++i) {
        char path[96];
        snprintf(path, sizeof path, "sdmc:/switch/khdays/logs/fg-%s.rgba", names[i]);
        FILE *f = fopen(path, "wb");
        if (f != nullptr) {
            const uint32_t head[2] = {w, h};
            fwrite(head, sizeof head, 1, f);
            fwrite((uint8_t *)dkMemBlockGetCpuAddr(mem) + (uint64_t)i * bytes, 1, bytes, f);
            fclose(f);
        }
    }
    log_present("frame_gen: dumped generation %u (phase %u, %ux%u) to logs/fg-{prev,newest,generated}.rgba",
                (unsigned)fg.frame, (unsigned)phase, (unsigned)w, (unsigned)h);
    dkCmdBufDestroy(cmd);
    dkMemBlockDestroy(cmd_mem);
    dkMemBlockDestroy(mem);
}

/* One list: the real picture fed into the history pair this phase reads as its newest (the other
 * keeps the previous one), then -- with `generate` -- the flow's dispatches, timed between two
 * counter reports. Returns the generated image (to present in the gap's place) or NULL. */
const DkImage *fg_record(const DkImage *picture, int width, int height, int generate)
{
    const uint32_t slot = fg.next;
    FgSlot &s = fg.slots[slot];
    uint64_t stamp_gpu;
    DkImageView src, dst;
    DkImageRect full;
    uint32_t d;

    if (dkFenceWait(&s.fence, 0) != DkResult_Success) {
        ++fg.busy;
        return nullptr; /* the GPU is still on the last list: this gap shows the real frame */
    }
    harvest(slot); /* the stamps this slot held, before the list below reuses it */
    s.armed = 0;
    dkCmdBufClear(fg.cmd);
    dkCmdBufAddMemory(fg.cmd, fg.cmd_mem, slot * FG_CMD_BYTES, FG_CMD_BYTES);
    dkCmdBufBarrier(fg.cmd, DkBarrier_Full,
                    DkInvalidateFlags_Shader | DkInvalidateFlags_Descriptors | DkInvalidateFlags_Image |
                        DkInvalidateFlags_L2Cache);

    full.x = full.y = full.z = 0u;
    full.width = (uint32_t)width;
    full.height = (uint32_t)height;
    full.depth = 1u;
    dkImageViewDefaults(&src, picture);
    /* the flow runs on every real picture, gap or not, with phase = the feed's index: phase p builds
     * the newest picture's pyramid from history[p] and generates between history[1-p] and history[p]
     * (image_graph.cpp), and its internal images carry state from the last run. Another phase or a
     * skipped run blends the pair backwards (a flicker). `generate` only decides the showing; the
     * warmup's runs (the pair not yet two pictures) are not shown. */
    const uint32_t phase = fg.fed;
    /* frame_gen_lean: a run whose frame will not be shown (no gap, or the warmup) stops after the
     * prepass stage -- the history the next runs read; the generation stage reads only the prepass's
     * images and its own of the same run (tools/tests/fg_prepass_split.cpp proves it on the graph) */
    const int show = generate && fg.frame + 1u > fg.sched.warmup_frames && fg.frame + 1u >= 2u;
    const int whole = show || !khdays_switch_settings()->frame_gen_lean ||
                     (khdays_switch_settings()->frame_gen_dump && !fg.dumped && fg.frame + 1u == 120u);
    const uint32_t run_n = whole || fg.sched.stages.size() < 2u ? (uint32_t)fg.plan.dispatches.size()
                                                                : fg.sched.stages[1].first;
    dkImageViewDefaults(&dst, &fg.images[fg.history[phase % lsfg::graph::history_image_count]]);
    dkCmdBufCopyImage(fg.cmd, &src, &full, &dst, &full, 0);
    ++fg.fed;

    dkCmdBufBarrier(fg.cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
    dkCmdBufBindImageDescriptorSet(fg.cmd, dkMemBlockGetGpuAddr(fg.desc_mem), fg.layout.image_descriptors);
    dkCmdBufBindSamplerDescriptorSet(
        fg.cmd,
        dkMemBlockGetGpuAddr(fg.desc_mem) +
            (uint64_t)fg.layout.image_descriptors * DK_IMAGE_DESCRIPTOR_ALIGNMENT,
        lsfg::backend::sampler_descriptor_count);

    stamp_gpu = dkMemBlockGetGpuAddr(fg.stamp_mem) + (uint64_t)slot * 32u;
    dkCmdBufReportCounter(fg.cmd, DkCounter_Timestamp, stamp_gpu);
    for (d = 0; d < run_n; ++d) {
        lsfg::backend::DispatchBinding b{};
        uint32_t t;
        if (lsfg::backend::bind(fg.cache, fg.plan, fg.layout, d, phase, b) != lsfg::ErrorCode::ok) {
            log_present("frame_gen: dispatch %u does not bind: this gap shows the real frame", d);
            dkCmdBufReportCounter(fg.cmd, DkCounter_Timestamp, stamp_gpu + 16u);
            dkQueueSubmitCommands(fg.queue, dkCmdBufFinishList(fg.cmd));
            dkQueueSignalFence(fg.queue, &s.fence, true);
            fg.next = (slot + 1u) % FG_SLOTS;
            return nullptr;
        }
        if (b.uniform_slot != lsfg::backend::no_slot) {
            /* the constant buffers are fixed per slot (constant_buffer writes them at start) */
            dkCmdBufBindUniformBuffer(fg.cmd, DkStage_Compute, b.uniform_slot,
                                      dkMemBlockGetGpuAddr(fg.uniform_mem) +
                                          (uint64_t)b.uniform_buffer * lsfg::backend::uniform_buffer_stride,
                                      lsfg::backend::uniform_buffer_stride);
        }
        for (t = 0; t < b.texture_count; ++t) {
            dkCmdBufBindTexture(fg.cmd, DkStage_Compute, b.textures[t].slot,
                                dkMakeTextureHandle(b.textures[t].descriptor, b.textures[t].sampler));
        }
        for (t = 0; t < b.storage_count; ++t) {
            dkCmdBufBindImage(fg.cmd, DkStage_Compute, b.storages[t].slot,
                              dkMakeImageHandle(b.storages[t].descriptor));
        }
        const DkShader *sh = &fg.shaders[b.pass];
        dkCmdBufBindShaders(fg.cmd, DkStageFlag_Compute, &sh, 1);
        dkCmdBufDispatchCompute(fg.cmd, b.groups_x, b.groups_y, 1);
        dkCmdBufBarrier(fg.cmd, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
    }
    dkCmdBufReportCounter(fg.cmd, DkCounter_Timestamp, stamp_gpu + 16u);
    dkQueueSubmitCommands(fg.queue, dkCmdBufFinishList(fg.cmd));
    dkQueueSignalFence(fg.queue, &s.fence, true);
    s.armed = 1;
    s.full = run_n == (uint32_t)fg.plan.dispatches.size();
    fg.next = (slot + 1u) % FG_SLOTS;
    ++fg.frame;
    ++fg.ran;
    if (khdays_switch_settings()->frame_gen_dump && !fg.dumped && fg.frame == 120u) {
        fg.dumped = 1;
        fg_dump(phase);
    }
    /* the warmup's first runs fill the flow's state: their frames are not pictures yet */
    if (!generate || fg.frame <= fg.sched.warmup_frames || fg.frame < 2u) {
        return nullptr;
    }
    ++fg.shown;
    return &fg.images[fg.generated];
}

/* The size-dependent part (plan, layout, schedule, images, descriptors) at width x height: the
 * one-screen picture's content, columns x scale by 192 x scale -- not its whole image, whose spare
 * columns would cost the flow for nothing. Rebuilt when the content's size changes for good. */
int fg_size(int width, int height)
{
    lsfg::backend::Request request;
    lsfg::backend::Rejection why{};
    const lsfg::cache::Precision precisions[2] = {lsfg::cache::Precision::high, lsfg::cache::Precision::low};
    uint32_t i;
    int p;

    if (fg.image_mem != nullptr || fg.desc_mem != nullptr) {
        /* the last flow's lists and the presents of its generated frame are on this queue */
        dkQueueWaitIdle(fg.queue);
        if (fg.desc_mem != nullptr) {
            dkMemBlockDestroy(fg.desc_mem);
        }
        if (fg.image_mem != nullptr) {
            dkMemBlockDestroy(fg.image_mem);
        }
        fg.desc_mem = fg.image_mem = nullptr;
    }
    fg.images.clear();
    fg.image_layouts.clear();
    fg.generated = lsfg::backend::no_descriptor;
    fg.fed = 0;
    fg.frame = 0;
    for (i = 0; i < FG_SLOTS; ++i) {
        fg.slots[i].armed = 0;
    }
    fg.out_w = (uint32_t)width;
    fg.out_h = (uint32_t)height;

    request.config = fg.cache.graph.config;
    request.output = {(uint32_t)width, (uint32_t)height};
    for (p = 0; p < 2; ++p) {
        request.precision = precisions[p];
        if (lsfg::backend::accept(fg.cache, request, fg.plan, why)) {
            break;
        }
    }
    if (p == 2) {
        log_present("frame_gen: the cache does not serve %dx%d (%.*s): no generation at this size", width,
                    height, (int)why.reason.size(), why.reason.data());
        return 0;
    }
    if (lsfg::backend::describe(fg.cache.graph, fg.layout) != lsfg::ErrorCode::ok ||
        lsfg::backend::schedule(fg.cache.graph, fg.sched) != lsfg::ErrorCode::ok) {
        log_present("frame_gen: the cache's plan is unusable: no generation at this size");
        return 0;
    }
    /* the present queue's scratch is its maker's default (4 * DK_PER_WARP_SCRATCH_MEM_ALIGNMENT): a
     * pass wanting more than that would run with too little (a wrong picture or a hang) */
    if (fg.plan.max_scratch_bytes_per_warp > 4u * DK_PER_WARP_SCRATCH_MEM_ALIGNMENT) {
        log_present("frame_gen: the flow's passes want %u B of scratch a warp, the present queue has %u: no "
                    "generation",
                    fg.plan.max_scratch_bytes_per_warp, 4u * DK_PER_WARP_SCRATCH_MEM_ALIGNMENT);
        return 0;
    }
    if (!make_images() || !make_descriptors()) {
        log_present("frame_gen: out of memory for the flow at %dx%d: no generation at this size", width, height);
        fg.images.clear();
        return 0;
    }
    log_present("frame_gen: one frame generated between two real ones (%dx%d, %u images %u KB, %u dispatches a "
                "generation, warmup %u, performance %d, flow %u/%u)",
                width, height, (unsigned)fg.plan.images.size(), fg.image_bytes / 1024u,
                (unsigned)fg.plan.dispatches.size(), fg.sched.warmup_frames, (int)fg.cache.graph.config.performance,
                fg.cache.graph.config.flow_numerator, fg.cache.graph.config.flow_denominator);
    return 1;
}

} // namespace

/* the size-independent part: the cache, its shaders, the constant buffers, stamps and command memory */
extern "C" int khdays_frame_gen_start(DkDevice device, DkQueue queue)
{
    lsfg::graph::Config config;
    DkMemBlockMaker maker;
    lsfg::ErrorCode err;
    uint8_t *cpu;
    unsigned u, ubos;

    if (fg.inited) {
        return fg.loaded;
    }
    fg.inited = 1;
    fg.device = device;
    fg.queue = queue;

    err = lsfg::cache::read(FG_CACHE_DIR, fg.cache);
    if (err != lsfg::ErrorCode::ok) {
        log_present("frame_gen: no shader cache at " FG_CACHE_DIR " (manifest.bin + NN.dksh from the "
                    "Lossless.dll, the player's own, like the ROM): running without generation");
        return 0;
    }
    config = fg.cache.graph.config;
    if (config.generated_frames != 1u) {
        log_present("frame_gen: a cache generating %u frames a gap: this build generates one between "
                    "two real ones: running without generation",
                    config.generated_frames);
        return 0;
    }
    ubos = fg.cache.graph.uniform_buffer_count;
    if (!make_shaders()) {
        log_present("frame_gen: out of memory for the flow's shaders: running without generation");
        return 0;
    }
    dkMemBlockMakerDefaults(&maker, fg.device, FG_BLOCK((uint64_t)ubos * lsfg::backend::uniform_buffer_stride));
    fg.uniform_mem = dkMemBlockCreate(&maker);
    dkMemBlockMakerDefaults(&maker, fg.device, FG_BLOCK(FG_SLOTS * 32u));
    fg.stamp_mem = dkMemBlockCreate(&maker);
    dkMemBlockMakerDefaults(&maker, fg.device, FG_BLOCK(FG_SLOTS * FG_CMD_BYTES));
    fg.cmd_mem = dkMemBlockCreate(&maker);
    if (!fg.uniform_mem || !fg.stamp_mem || !fg.cmd_mem) {
        log_present("frame_gen: out of memory for the flow's uniforms: running without generation");
        return 0;
    }
    /* the constant buffers depend on the cache's configuration only, not the size */
    cpu = (uint8_t *)dkMemBlockGetCpuAddr(fg.uniform_mem);
    for (u = 0; u < ubos; ++u) {
        const lsfg::graph::ConstantBuffer cb = lsfg::graph::constant_buffer(u, config);
        memcpy(cpu + (uint64_t)u * lsfg::backend::uniform_buffer_stride, &cb, sizeof cb);
    }
    armDCacheFlush(cpu, (uint64_t)ubos * lsfg::backend::uniform_buffer_stride);
    {
        DkCmdBufMaker cm;
        dkCmdBufMakerDefaults(&cm, fg.device);
        fg.cmd = dkCmdBufCreate(&cm);
        if (!fg.cmd) {
            return 0;
        }
    }
    fg.loaded = 1;
    log_present("frame_gen: cache " FG_CACHE_DIR " loaded (performance %d, flow %u/%u): the flow is made at "
                "the picture's content size",
                (int)config.performance, config.flow_numerator, config.flow_denominator);
    return 1;
}

extern "C" int khdays_frame_gen_active(void)
{
    return fg.inited && fg.loaded;
}

extern "C" const DkImage *khdays_frame_gen_real(const DkImage *picture, int width, int height,
                                                DkFence *ready, int generate)
{
    if (!khdays_frame_gen_active() || width <= 0 || height <= 0) {
        return nullptr;
    }
    if ((uint32_t)width != fg.out_w || (uint32_t)height != fg.out_h) {
        /* a new content size: made at once the first time, else after FG_RESIZE_AFTER pictures at it
         * (a menu's few pictures at another width do not remake the flow) */
        if ((uint32_t)width != fg.want_w || (uint32_t)height != fg.want_h) {
            fg.want_w = (uint32_t)width;
            fg.want_h = (uint32_t)height;
            fg.want_n = 0;
        }
        if (fg.out_w != 0u && ++fg.want_n < FG_RESIZE_AFTER) {
            return nullptr;
        }
        fg_size(width, height);
    }
    if (fg.images.empty()) {
        return nullptr; /* this size failed (logged once when it was tried) */
    }
    if (ready != nullptr) {
        dkQueueWaitFence(fg.queue, ready); /* onescreen's queue made the picture */
    }
    return fg_record(picture, width, height, generate);
}

extern "C" void khdays_frame_gen_tally(void)
{
    uint32_t i;
    if (!khdays_frame_gen_active()) {
        return;
    }
    for (i = 0; i < FG_SLOTS; ++i) {
        harvest(i);
    }
}

#else /* !KHDAYS_FRAME_GEN: the default build: the calls exist, nothing else does */

extern "C" int khdays_frame_gen_start(DkDevice device, DkQueue queue)
{
    (void)device;
    (void)queue;
    return 0;
}

extern "C" int khdays_frame_gen_active(void)
{
    return 0;
}

extern "C" const DkImage *khdays_frame_gen_real(const DkImage *picture, int width, int height,
                                                DkFence *ready, int generate)
{
    (void)picture;
    (void)width;
    (void)height;
    (void)ready;
    (void)generate;
    return nullptr;
}

extern "C" void khdays_frame_gen_tally(void)
{
}

#endif
