/* The present on the Switch (host/render's place, on deko3d): both DS screens, fully composed by
 * the game's thread (runtime/display/display.c's reference draw), drawn as two textured quads at
 * the display's resolution -- 720p handheld, 1080p docked, whichever the console's window gives
 * at boot. The backdrop around them is a black quad: dkCmdBufClear leaks control memory in stock
 * deko3d 0.5.0 (PORTING_PLAN.md), so nothing here clears.
 *
 * One thread does everything (window_switch.c): the game's thread hands a finished frame over,
 * and this copies it into a staging slot the GPU is done with, records the frame's list (bind the
 * swapchain image, upload both screens, draw the three quads), submits, signals the slot's fence
 * and presents. deko3d's pitfalls are avoided by the book: the fence is flushed (a signal alone
 * does not submit), and the upload is followed by a full barrier with an image invalidate. */
#include "present_deko3d.h"

#include <deko3d.hpp>
#include <switch.h>

#include <cstddef>
#include <cstdio>
#include <cstring>

#include "../render/two_screens.h"
#include "present_vert_dksh.h"
#include "present_frag_dksh.h"

namespace {

constexpr unsigned NumFramebuffers = 2;
constexpr unsigned NumStaging = 3; /* the GPU may still be reading one while another is filled */
constexpr unsigned ScreenW = 256, ScreenH = 192;
constexpr unsigned ScreenBytes = ScreenW * ScreenH * 4;
constexpr unsigned StagingBytes = 2 * ScreenBytes;
constexpr unsigned PerFrameCmdSize = 0x10000;

struct Vertex {
    float x, y;
    float u, v;
};

constexpr DkVtxAttribState kVertexAttribs[] = {
    DkVtxAttribState{0, 0, offsetof(Vertex, x), DkVtxAttribSize_2x32, DkVtxAttribType_Float, 0},
    DkVtxAttribState{0, 0, offsetof(Vertex, u), DkVtxAttribSize_2x32, DkVtxAttribType_Float, 0},
};
constexpr DkVtxBufferState kVertexBuffers[] = {
    DkVtxBufferState{sizeof(Vertex), 0},
};

/* A .dksh module's own header (SampleFramework/CShader.cpp's). */
struct DkshHeader {
    uint32_t magic, header_sz, control_sz, code_sz, programs_off, num_programs;
};

/* The present's one and only state, on the window's thread. */
struct Present {
    dk::UniqueDevice device;
    dk::UniqueQueue queue;
    dk::UniqueCmdBuf static_cmdbuf; /* the framebuffer bind lists and the backdrop, kept for good */
    dk::UniqueCmdBuf cmdbuf;        /* each frame's own list, cleared and re-recorded */
    dk::UniqueMemBlock pool_images; /* the swapchain's images */
    dk::UniqueMemBlock pool_data;   /* staging, vertices, descriptors, command memory */
    dk::UniqueMemBlock pool_code;   /* the two .dksh modules */
    dk::Image framebuffers[NumFramebuffers];
    DkCmdList framebuffer_lists[NumFramebuffers];
    dk::UniqueSwapchain swapchain;
    dk::Image screens[2]; /* the DS's two screens, 256x192 BGRA8 */
    dk::Image backdrop;   /* 1x1 black, behind them */
    dk::Fence fences[NumStaging] = {};
    dk::Shader vertex, fragment;
    uint32_t width = 1280, height = 720;
    unsigned staging_next = 0;
    bool ready = false;
};

Present present;

/* Everything the data pool holds, by its offset in it. */
constexpr uint32_t kStagingOffset = 0;
constexpr uint32_t kVerticesOffset = kStagingOffset + NumStaging * StagingBytes;
constexpr uint32_t kDescriptorsOffset = (kVerticesOffset + sizeof(Vertex) * 18 + 0x1f) & ~0x1fu;
constexpr uint32_t kSamplerOffset = kDescriptorsOffset + 3 * DK_IMAGE_DESCRIPTOR_ALIGNMENT;
constexpr uint32_t kCmdmemStaticOffset = (kSamplerOffset + DK_SAMPLER_DESCRIPTOR_ALIGNMENT + 0xfff) & ~0xfffu;
constexpr uint32_t kCmdmemFrameOffset = kCmdmemStaticOffset + PerFrameCmdSize;
constexpr uint32_t kDataPoolSize = kCmdmemFrameOffset + NumStaging * PerFrameCmdSize;

/* The picture's pieces in display pixels: the DS's stacked pair, kept whole and centred. */
void picture_rects(float rects[3][4])
{
    const KhdaysTwoScreensLayout layout = khdays_two_screens_layout(0, 256, 256.0f, 256.0f);
    const float scale = present.width / (float)layout.width < present.height / (float)layout.height
                            ? present.width / (float)layout.width
                            : present.height / (float)layout.height;
    const float ox = (present.width - layout.width * scale) / 2.0f;
    const float oy = (present.height - layout.height * scale) / 2.0f;
    rects[0][0] = 0.0f;
    rects[0][1] = 0.0f;
    rects[0][2] = (float)present.width;
    rects[0][3] = (float)present.height;
    rects[1][0] = ox + layout.upper.x * scale;
    rects[1][1] = oy + layout.upper.y * scale;
    rects[1][2] = layout.upper.w * scale;
    rects[1][3] = layout.upper.h * scale;
    rects[2][0] = ox + layout.lower.x * scale;
    rects[2][1] = oy + layout.lower.y * scale;
    rects[2][2] = layout.lower.w * scale;
    rects[2][3] = layout.lower.h * scale;
}

} // namespace

int khdays_present_width(void)
{
    return (int)present.width;
}

int khdays_present_height(void)
{
    return (int)present.height;
}

void khdays_present_screen_rect(int screen, int *x, int *y, int *w, int *h)
{
    float rects[3][4];
    picture_rects(rects);
    const int which = screen == 0 ? 1 : 2;
    *x = (int)rects[which][0];
    *y = (int)rects[which][1];
    *w = (int)rects[which][2];
    *h = (int)rects[which][3];
}

/* The three quads' corners, six vertices each: the backdrop, the upper screen, the lower. */
static void build_vertices(Vertex *vertices)
{
    float rects[3][4];
    picture_rects(rects);
    for (int quad = 0; quad < 3; ++quad) {
        const float px0 = rects[quad][0], py0 = rects[quad][1];
        const float px1 = rects[quad][0] + rects[quad][2], py1 = rects[quad][1] + rects[quad][3];
        const float x0 = px0 / present.width * 2.0f - 1.0f;
        const float y0 = 1.0f - py0 / present.height * 2.0f;
        const float x1 = px1 / present.width * 2.0f - 1.0f;
        const float y1 = 1.0f - py1 / present.height * 2.0f;
        Vertex *corner = vertices + quad * 6;
        corner[0] = Vertex{x0, y0, 0.0f, 0.0f};
        corner[1] = Vertex{x1, y0, 1.0f, 0.0f};
        corner[2] = Vertex{x0, y1, 0.0f, 1.0f};
        corner[3] = Vertex{x1, y0, 1.0f, 0.0f};
        corner[4] = Vertex{x1, y1, 1.0f, 1.0f};
        corner[5] = Vertex{x0, y1, 0.0f, 1.0f};
    }
}

/* Loads one .dksh module: its control words to host memory, its code to the code pool. */
static bool load_shader(const unsigned char *dksh, unsigned size, dk::Shader &shader, uint32_t &code_offset)
{
    const DkshHeader *header = (const DkshHeader *)dksh;
    void *control;
    if (size < sizeof(*header) || header->code_sz == 0) {
        return false;
    }
    control = malloc(header->control_sz);
    if (control == NULL) {
        return false;
    }
    memcpy(control, dksh, header->control_sz);
    {
        void *code = (unsigned char *)present.pool_code.getCpuAddr() + code_offset;
        memcpy(code, dksh + header->control_sz, header->code_sz);
    }
    dk::ShaderMaker{present.pool_code, code_offset}
        .setControl(control)
        .setProgramId(0)
        .initialize(shader);
    code_offset = (code_offset + header->code_sz + DK_SHADER_CODE_ALIGNMENT - 1) & ~(DK_SHADER_CODE_ALIGNMENT - 1);
    free(control);
    return true;
}

int khdays_present_init(void)
{
    NWindow *window = nwindowGetDefault();
    uint32_t width = 0, height = 0;
    unsigned code_offset = 0;
    dk::RasterizerState rasterizer{};
    dk::ColorState color{};
    dk::ColorWriteState color_write{};
    dk::Sampler sampler;
    dk::SamplerDescriptor *sampler_descriptor;
    Vertex *vertices;
    uint32_t *backdrop;
    uint32_t code_size;

    present.device = dk::DeviceMaker{}.create();
    present.queue = dk::QueueMaker{present.device}.setFlags(DkQueueFlags_Graphics).create();
    present.cmdbuf = dk::CmdBufMaker{present.device}.create();
    present.static_cmdbuf = dk::CmdBufMaker{present.device}.create();
    if (R_FAILED(nwindowGetDimensions(window, &width, &height)) || width == 0 || height == 0) {
        width = 1280; /* handheld's */
        height = 720;
    }
    present.width = width;
    present.height = height;

    /* the pools */
    present.pool_code = dk::MemBlockMaker{present.device, 0x40000}
                            .setFlags(DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code)
                            .create();
    present.pool_data = dk::MemBlockMaker{present.device, (kDataPoolSize + 0xfff) & ~0xfffull}
                            .setFlags(DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached)
                            .create();
    /* The static lists' command memory is never given back and never cleared (a clear destroys
     * the lists a cmdbuf made), so it has its own slice of the data pool. */
    present.static_cmdbuf.addMemory(present.pool_data, kCmdmemStaticOffset, PerFrameCmdSize);
    if (!load_shader(present_vert_dksh, present_vert_dksh_size, present.vertex, code_offset) ||
        !load_shader(present_frag_dksh, present_frag_dksh_size, present.fragment, code_offset)) {
        fprintf(stderr, "present: a shader module would not load\n");
        return 0;
    }

    /* the two screens and the backdrop, sampled: the image pool starts with them, then the
     * swapchain's images (below), each at its layout's own size and alignment */
    {
        dk::ImageLayout layout_screen;
        dk::ImageLayoutMaker{present.device}
            .setFormat(DkImageFormat_BGRA8_Unorm)
            .setDimensions(ScreenW, ScreenH)
            .initialize(layout_screen);
        const uint64_t size = layout_screen.getSize();
        const uint32_t align = layout_screen.getAlignment();
        uint32_t at = 0;
        present.pool_images = dk::MemBlockMaker{present.device, 0x200000}
                                  .setFlags(DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image)
                                  .create();
        for (int s = 0; s < 2; ++s) {
            at = (at + align - 1) & ~(align - 1);
            present.screens[s].initialize(layout_screen, present.pool_images, at);
            at += (uint32_t)size;
        }
        dk::ImageLayout layout_backdrop;
        dk::ImageLayoutMaker{present.device}
            .setFormat(DkImageFormat_BGRA8_Unorm)
            .setDimensions(1, 1)
            .initialize(layout_backdrop);
        at = (at + layout_backdrop.getAlignment() - 1) & ~(layout_backdrop.getAlignment() - 1);
        present.backdrop.initialize(layout_backdrop, present.pool_images, at);
        at += 64;
    }

    /* the swapchain's images, above the screens in the image pool, each with a list that binds it */
    {
        dk::ImageLayout layout_framebuffer;
        dk::ImageLayoutMaker{present.device}
            .setFlags(DkImageFlags_UsageRender | DkImageFlags_UsagePresent | DkImageFlags_HwCompression)
            .setFormat(DkImageFormat_RGBA8_Unorm)
            .setDimensions(width, height)
            .initialize(layout_framebuffer);
        const uint64_t size = layout_framebuffer.getSize();
        const uint32_t align = layout_framebuffer.getAlignment();
        uint32_t at = (uint32_t)(ScreenW * ScreenH * 2 * 4) + 64; /* past the screens and the backdrop */
        const DkImage *images[NumFramebuffers];
        for (unsigned i = 0; i < NumFramebuffers; ++i) {
            at = (at + align - 1) & ~(align - 1);
            present.framebuffers[i].initialize(layout_framebuffer, present.pool_images, at);
            dk::ImageView color_target{present.framebuffers[i]};
            present.static_cmdbuf.bindRenderTargets(&color_target);
            present.framebuffer_lists[i] = present.static_cmdbuf.finishList();
            images[i] = &present.framebuffers[i];
            at += (uint32_t)size;
        }
        present.swapchain =
            dk::SwapchainMaker{present.device, nwindowGetDefault(), images, NumFramebuffers}.create();
    }

    /* the descriptors: the two screens, the backdrop, one sampler */
    {
        uint8_t *at = (uint8_t *)present.pool_data.getCpuAddr() + kDescriptorsOffset;
        for (int s = 0; s < 2; ++s) {
            dk::ImageView view{present.screens[s]};
            ((dk::ImageDescriptor *)at)->initialize(view, false, false);
            at += DK_IMAGE_DESCRIPTOR_ALIGNMENT;
        }
        {
            dk::ImageView view{present.backdrop};
            ((dk::ImageDescriptor *)at)->initialize(view, false, false);
            at += DK_IMAGE_DESCRIPTOR_ALIGNMENT;
        }
        sampler.setFilter(DkFilter_Linear, DkFilter_Linear);
        sampler.setWrapMode(DkWrapMode_ClampToEdge, DkWrapMode_ClampToEdge, DkWrapMode_ClampToEdge);
        sampler_descriptor = (dk::SamplerDescriptor *)((uint8_t *)present.pool_data.getCpuAddr() + kSamplerOffset);
        sampler_descriptor->initialize(sampler);
    }

    /* the vertices, the backdrop's black pixel, then both are made real on the GPU */
    vertices = (Vertex *)((uint8_t *)present.pool_data.getCpuAddr() + kVerticesOffset);
    build_vertices(vertices);
    backdrop = (uint32_t *)((uint8_t *)present.pool_data.getCpuAddr() + kStagingOffset);
    *backdrop = 0x00000000u; /* BGRA8: opaque black (the fragment makes the alpha one) */
    {
        dk::ImageView backdrop_view{present.backdrop};
        present.static_cmdbuf.bindImageDescriptorSet(present.pool_data.getGpuAddr() + kDescriptorsOffset, 3);
        present.static_cmdbuf.bindSamplerDescriptorSet(present.pool_data.getGpuAddr() + kSamplerOffset, 1);
        present.static_cmdbuf.copyBufferToImage(
            {present.pool_data.getGpuAddr() + kStagingOffset, 4, 1}, backdrop_view,
            {0, 0, 0, 1, 1, 1}, 0);
        present.static_cmdbuf.barrier(DkBarrier_Full, DkInvalidateFlags_Image);
        present.queue.submitCommands(present.static_cmdbuf.finishList());
        present.queue.flush();
    }

    /* the fences start signalled, so the first frames need not wait on one */
    present.queue.waitIdle();
    for (unsigned i = 0; i < NumStaging; ++i) {
        present.queue.signalFence(present.fences[i], true);
    }
    present.queue.flush();
    present.ready = true;
    return 1;
}

void khdays_present_stop(void)
{
    if (!present.ready) {
        return;
    }
    present.queue.waitIdle();
}

void khdays_present_frame(const void *upper, const void *lower)
{
    const unsigned staging = present.staging_next;
    uint8_t *slot;
    int image;
    if (!present.ready) {
        return;
    }
    present.staging_next = (staging + 1) % NumStaging;
    /* the GPU is past this slot's last use, or has never touched it (the fences start signalled) */
    present.queue.waitFence(present.fences[staging]);
    slot = (uint8_t *)present.pool_data.getCpuAddr() + kStagingOffset + staging * StagingBytes;
    memcpy(slot, upper, ScreenBytes);
    memcpy(slot + ScreenBytes, lower, ScreenBytes);

    image = present.queue.acquireImage(present.swapchain);
    present.queue.submitCommands(present.framebuffer_lists[image]);

    present.cmdbuf.clear();
    present.cmdbuf.addMemory(present.pool_data, kCmdmemFrameOffset + staging * PerFrameCmdSize,
                             PerFrameCmdSize);
    {
        dk::RasterizerState rasterizer{};
        dk::ColorState color{};
        dk::ColorWriteState color_write{};
        const DkResHandle backdrop_handle = dkMakeTextureHandle(2, 0);
        const DkResHandle screen_handles[2] = {dkMakeTextureHandle(0, 0), dkMakeTextureHandle(1, 0)};
        const uint32_t staging_gpu = (uint32_t)(present.pool_data.getGpuAddr() + kStagingOffset +
                                                staging * StagingBytes);
        const DkShader *const shaders[2] = {&present.vertex, &present.fragment};
        dk::ImageView upper_view{present.screens[0]};
        dk::ImageView lower_view{present.screens[1]};
        present.cmdbuf.setViewports(0, {{0.0f, 0.0f, (float)present.width, (float)present.height, 0.0f, 1.0f}});
        present.cmdbuf.setScissors(0, {{0, 0, present.width, present.height}});
        present.cmdbuf.bindShaders(DkStageFlag_GraphicsMask, {2, shaders});
        present.cmdbuf.bindRasterizerState(rasterizer);
        present.cmdbuf.bindColorState(color);
        present.cmdbuf.bindColorWriteState(color_write);
        present.cmdbuf.bindVtxBuffer(0, present.pool_data.getGpuAddr() + kVerticesOffset,
                                     sizeof(Vertex) * 18);
        present.cmdbuf.bindVtxAttribState({2, kVertexAttribs});
        present.cmdbuf.bindVtxBufferState({1, kVertexBuffers});
        present.cmdbuf.bindImageDescriptorSet(present.pool_data.getGpuAddr() + kDescriptorsOffset, 3);
        present.cmdbuf.bindSamplerDescriptorSet(present.pool_data.getGpuAddr() + kSamplerOffset, 1);

        /* the backdrop over what the last frame left (nothing here clears: deko3d 0.5.0's
         * dkCmdBufClear leaks control memory) */
        present.cmdbuf.bindTextures(DkStage_Fragment, 0, {1, &backdrop_handle});
        present.cmdbuf.draw(DkPrimitive_Triangles, 6, 1, 0, 0);

        /* both screens uploaded, then drawn, the upper first as the DS has them */
        present.cmdbuf.copyBufferToImage({staging_gpu, ScreenW * 4, ScreenH},
                                         upper_view, {0, 0, 0, ScreenW, ScreenH, 1}, 0);
        present.cmdbuf.copyBufferToImage({staging_gpu + ScreenBytes, ScreenW * 4, ScreenH},
                                         lower_view, {0, 0, 0, ScreenW, ScreenH, 1}, 0);
        present.cmdbuf.barrier(DkBarrier_Full, DkInvalidateFlags_Image);
        present.cmdbuf.bindTextures(DkStage_Fragment, 0, {2, screen_handles});
        present.cmdbuf.draw(DkPrimitive_Triangles, 6, 1, 6, 0);
        present.cmdbuf.draw(DkPrimitive_Triangles, 6, 1, 12, 0);

        present.queue.submitCommands(present.cmdbuf.finishList());
    }
    present.queue.signalFence(present.fences[staging], true); /* a signal alone does not submit */
    present.queue.flush();
    present.queue.presentImage(present.swapchain, image);
}
