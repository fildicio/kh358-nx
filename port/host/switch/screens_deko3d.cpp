/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The port's overlay screens on the Switch, drawn natively on deko3d. The PC's window.c draws them
 * over the game's picture, each screen an SDL_Renderer client (camp_screen.c, overhaul_camp_screen.c,
 * save/shop/day/cine/room/select/mod_screen.c, movie_pause.cpp); here the same screens, compiled
 * unchanged, draw into the present's own frame list: every SDL call they make lands in this file,
 * recorded as deko3d commands between the picture's draw and the list's submit
 * (present_deko3d.cpp's khdays_present_one_gpu calls khdays_screens_overlay).
 *
 * The SDL they ask of is small -- SDL_RenderTexture and FillRect, RenderGeometry (the firefly's
 * trail and the fonts' glyphs), rotated textures (flipped at angle 0), render targets (the screens'
 * composed cards), the clip rect, logical presentation (their 1920x1080 letterboxed to the window),
 * blend modes including composed customs, and the texture colour/alpha mods -- and all of it maps
 * onto one vertex/fragment pair (shaders/overlay.vert|frag.glsl): a quad in clip space with its
 * texture place and modulated colour, the mods baked into the vertex colours, the blend state bound
 * per draw. The screens that read pixels back (the enemy viewer's page, the Moogle shop's takeover
 * snapshot) take the graceful NULL: their pieces degrade as the call sites' own fallbacks, until a
 * readback of a target is worth its own queue round trip.
 *
 * Memory: one CPU-uncached block holds the vertex arena (three slots of 8 MB, the present's staging
 * fence covering each) and the upload staging (the same three slots, 24 MB each -- a screen's atlas
 * and backdrop in one pass); the textures live in growable image blocks made the raster path's own
 * way (khdays_nx_make_block), their descriptors in ninety-six slots of the same CPU block. Nothing
 * here clears with dkCmdBufClear (stock deko3d leaks it); SDL_RenderClear is a full-target quad. */
#include "screens_texels.h"
#include "screens_deko3d.h"
#include "switch_sys.h"

#include <switch.h>

/* the SDL the screens call, declared by the shim and implemented below */
#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "../../render/png_io.h" /* png_io.c's own C header: the names must not mangle */
#include "overlay_vert_dksh.h"
#include "overlay_frag_dksh.h"

/* present_deko3d.cpp's log (extern "C" there): the lines reach the card through its ring. */
extern "C" void log_present(const char *format, ...);
/* raster3d_deko3d.c's block maker (raw DkMemBlock, NULL on failure, the project's own way). */
extern "C" DkMemBlock khdays_nx_make_block(DkDevice device, uint32_t size, uint32_t flags);
/* present_deko3d.cpp's: the window's size, the framebuffer the pass draws over. */
extern "C" int khdays_present_width(void);
extern "C" int khdays_present_height(void);

/* The screens themselves, as the PC's window.c "redraw" calls them (their headers are the PC's
 * C ones; the SDL they name is the shim's and lands here). */
extern "C" {
int khdays_save_screen_draw(SDL_Renderer *renderer);
int khdays_cine_screen_draw(SDL_Renderer *renderer);
int khdays_day_screen_draw(SDL_Renderer *renderer);
int khdays_room_screen_draw(SDL_Renderer *renderer);
int khdays_select_screen_draw(SDL_Renderer *renderer);
int khdays_shop_screen_draw(SDL_Renderer *renderer);
int khdays_shop_screen_draw_over(SDL_Renderer *renderer);
int khdays_camp_screen_draw(SDL_Renderer *renderer);
int khdays_mod_screen_draw(SDL_Renderer *renderer);
void khdays_movie_pause_draw(SDL_Renderer *renderer);
int khdays_movie_pause_menu(int *row, int *can_skip);
/* the HD video's own overlays (present_deko3d.cpp's khdays_present_movie draws the picture): its
 * subtitles (movies/movie_subtitles.h) and its DS-look pause (screens/movie_pause.h) */
int khdays_present_movie_state(double *time, double *fps, int *w, int *h, float *level);
void khdays_movie_subtitles_load(const char *movie, int language);
void khdays_movie_subtitles_draw(SDL_Renderer *renderer, double time, double fps, int width, int height);
int khdays_movie_hd_movie_pause(int *selected, int *lit, int *language);
SDL_Texture *khdays_movie_pause_panel(SDL_Renderer *renderer, int language, int selected, int lit);
int khdays_subtitles_shown(void);
int khdays_hd_voice_clock(char *name, size_t size, double *seconds);
int khdays_language_choose(int setting);
} /* overhaul_camp_screen.c's own draws happen inside khdays_camp_screen_draw */

extern "C" {
#include "../app/devices.h" /* khdays_devices_profile()->language, the subtitles' file's */
}

/* A .dksh module's own header (present_deko3d.cpp's loader of the same shape). */
struct OverlayDkshHeader {
    uint32_t magic, header_sz, control_sz, code_sz, programs_off, num_programs;
};

/* One draw's vertex: the quad's corner in clip space, its place in the texture, its modulated
 * colour (the texture's and alpha mods baked in, the draw colour for the untextured fills, the
 * geometry's own for SDL_RenderGeometry). */
struct OverlayVertex {
    float x, y;
    float u, v;
    uint8_t r, g, b, a;
};
static_assert(sizeof(OverlayVertex) == 20, "the vertex the shaders read");

/* The facade's SDL_Texture: a deko3d image in one of the image blocks, its descriptor slot, and
 * the per-texture state the screens set (blend, scale, address, colour and alpha mods). */
struct SDL_Texture {
    int w, h;
    int descriptor;            /* -1 once destroyed */
    uint32_t blend;            /* SDL_BLENDMODE_* or a composed custom */
    int scale;                 /* SDL_SCALEMODE_*: the sampler's half of the handle */
    float alpha_mod, color_mod[3];
    dk::Image image{};         /* in images[block] at offset */
    int block;
    uint32_t offset, bytes;
    int kind;    /* KHDAYS_TEXELS_*: how the pictures it is given come (its own texels are RGBA8) */
    int filled;  /* a whole picture reached it once, or it was drawn into */
    int waiting; /* its FIRST picture is still kept for the passes after: what it holds is the memory's old content */
};

/* The facade's one renderer: the pass's recording state. The shim's SDL_Renderer is this struct,
 * and every screen's SDL call reads or writes it. */
struct SDL_Renderer {
    DkDevice device;
    dk::CmdBuf *cmdbuf;
    const dk::Image *framebuffer; /* the swapchain image the picture was drawn into */
    int framebuffer_w, framebuffer_h; /* its drawn size (the window's) */
    unsigned staging;          /* the present's slot: this pass's arena and upload staging */
    SDL_Texture *target;       /* SDL_SetRenderTarget's, NULL while drawing onto the framebuffer */
    int target_w, target_h;

    /* the drawing state the screens set */
    uint32_t blend;            /* the renderer's own (fills and untextured geometry) */
    float draw_color[4];
    int clip_on;
    SDL_Rect clip;
    int logical_w, logical_h, logical_mode;
    int address;               /* SDL_TEXTURE_ADDRESS_*: the sampler's other half */
    uint32_t upload_at;        /* this pass's uploads so far, within the staging slot */

    /* what is bound in the list so far (a bind per change, not per draw) */
    int bound_handle;
    uint32_t bound_blend;
    int blend_known;
    int bound_clip_on;
    SDL_Rect bound_clip;
    const dk::Image *bound_target;

    /* the vertex arena, one bump per pass */
    uint32_t arena_at;
    int arena_full;

    /* said once */
    int upload_said;
};

namespace {

constexpr unsigned kArenaSlots = 3;         /* the present's staging cycle: its fence covers ours */
constexpr uint32_t kArenaBytes = 8u << 20;
constexpr uint32_t kStagingBytes = 24u << 20; /* one pass's uploads: a screen's atlas and backdrop */
constexpr uint32_t kDescriptors = 96;
constexpr uint32_t kSamplers = 4;           /* nearest/linear, clamp/wrap */
constexpr uint32_t kImageBlockBytes = 64u << 20;
constexpr uint32_t kCustomBlends = 8;

constexpr DkVtxAttribState kVertexAttribs[] = {
    DkVtxAttribState{0, 0, offsetof(OverlayVertex, x), DkVtxAttribSize_2x32, DkVtxAttribType_Float, 0},
    DkVtxAttribState{0, 0, offsetof(OverlayVertex, u), DkVtxAttribSize_2x32, DkVtxAttribType_Float, 0},
    DkVtxAttribState{0, 0, offsetof(OverlayVertex, r), DkVtxAttribSize_4x8, DkVtxAttribType_Unorm, 0},
};
constexpr DkVtxBufferState kVertexBuffers[] = {
    DkVtxBufferState{sizeof(OverlayVertex), 0},
};

/* The composed custom blend modes (SDL_ComposeCustomBlendMode): their factors and operations,
 * mapped to deko3d when the blend is bound. Their ids are 0x8000 + the index. */
struct CustomBlend {
    SDL_BlendFactor src_color, dst_color, src_alpha, dst_alpha;
    SDL_BlendOperation color_op, alpha_op;
};
CustomBlend custom_blends[kCustomBlends];
unsigned custom_blend_count;

/* One image memblock: textures carved out of it, freed places kept for reuse. */
struct FreePlace {
    uint32_t offset, bytes;
};
struct ImageBlock {
    DkMemBlock block;
    uint32_t used;
    std::vector<FreePlace> freed;
};

/* A picture that did not fit the pass's upload staging: kept whole for the passes after (the newest of
 * a texture wins), copied in bands as the staging has room. The screens free their pixels the moment
 * the texture is made (SDL_DestroySurface, khdays_png_free, the glyph image), so a refused upload used
 * to be a piece with no picture for the rest of the run: the camp's text, command buttons and panel
 * icons on 3 Dec 21:27 -- one pass's atlases, font strings and icon sheet past 24 MB. */
struct PendingUpload {
    SDL_Texture *texture;
    uint8_t *pixels; /* the texture's whole picture: `pitch` bytes a row, the texture's height of rows */
    int pitch;
    uint32_t rows_at; /* the rows already copied, from the top */
    int ahead;        /* made before it shows (khdays_screens_ahead): kAheadBytes a pass, until something wants it */
};
constexpr uint32_t kAheadBytes = 4u << 20;

/* The whole backend's state, the window thread's alone. */
struct Backend {
    int state;                /* 0 not made, 1 ready, -1 given up */
    int enabled;              /* the noscreens flag, looked for once */
    DkMemBlock pool_data;     /* arena + staging + descriptors + samplers */
    DkMemBlock pool_code;     /* the two .dksh modules */
    std::vector<ImageBlock> images;
    std::vector<PendingUpload> pending; /* the pictures kept for the passes after */
    dk::Shader vertex, fragment;
    SDL_Texture *white;
    int descriptor_used[kDescriptors];
    /* the pass's counters, for the log */
    unsigned passes, drew, draws, quads;
    uint32_t arena_peak, upload_kept; /* the arena's most; the KB of pictures kept for later passes */
    int blocked_said, upload_blocked_said;
    int ahead; /* the textures made now are for later (khdays_screens_ahead) */
    int hurry; /* a picture still on its way is wanted now: the ones ahead at the staging's full rate */
};

Backend backend;
SDL_Renderer renderer_state;

constexpr uint32_t kDescriptorsOffset = 0;
constexpr uint32_t kSamplersOffset = kDescriptorsOffset + kDescriptors * DK_IMAGE_DESCRIPTOR_ALIGNMENT;
constexpr uint32_t kArenaOffset =
    (kSamplersOffset + kSamplers * DK_SAMPLER_DESCRIPTOR_ALIGNMENT + 0xfffu) & ~0xfffu;
constexpr uint32_t kStagingOffset = kArenaOffset + kArenaSlots * kArenaBytes;
constexpr uint32_t kCodeOffset = kStagingOffset + kArenaSlots * kStagingBytes;
constexpr uint32_t kCodeBytes = 0x40000;
constexpr uint32_t kDataPoolSize = kCodeOffset + kCodeBytes;

} /* namespace */

SDL_Renderer &r = renderer_state; /* the one renderer, as the screens' calls see it */

/* ---- The backend's own pieces ------------------------------------------------------------------- */

namespace {

/* A .dksh module: its control words to host memory, its code to the code pool at code_offset,
 * the offset advanced per shader (present_deko3d.cpp's loader of the same shape). Two shaders
 * must never share the pool's first bytes -- the pair's first build put them both at offset 0,
 * the fragment's code over the vertex's, and the engine's lazy program load (at the first draw
 * that uses the stage) then read fragment SASS for the vertex slot and rejected the kickoff:
 * [b197:585] = 0, the draw macro's own VertexEndGl write, the present queue in error state, the
 * process gone -- at the day card, the first screen that ever drew through here. */
bool load_shader(const unsigned char *dksh, unsigned size, dk::Shader &shader, uint32_t &code_offset)
{
    const OverlayDkshHeader *header = (const OverlayDkshHeader *)dksh;
    void *control;
    if (size < sizeof(*header) || header->code_sz == 0) {
        return false;
    }
    control = malloc(header->control_sz);
    if (control == NULL) {
        return false;
    }
    memcpy(control, dksh, header->control_sz);
    memcpy((uint8_t *)dkMemBlockGetCpuAddr(backend.pool_code) + code_offset, dksh + header->control_sz,
           header->code_sz);
    dk::ShaderMaker{backend.pool_code, code_offset}
        .setControl(control)
        .setProgramId(0)
        .initialize(shader);
    code_offset = (code_offset + header->code_sz + DK_SHADER_CODE_ALIGNMENT - 1) &
                  ~(DK_SHADER_CODE_ALIGNMENT - 1);
    free(control);
    return true;
}

/* A texture's image, laid out and placed in one of the blocks (a freed place reused when it fits,
 * a new block grown when nothing does). Returns false only when memory is out. */
/* A texture's room given back (20 Dec, hardware: the shop and menu screens made a new 64 MB block four times in
 * 27 minutes, 256 MB never given back -- the session's whole growth -- and at 35 minutes dkMemBlockCreate failed
 * and the game aborted). The freed places were kept one by one and never joined, so a picture of another size
 * found no single place big enough and a new block was made. Now a freed place joins its neighbours, and a free
 * place at the block's end lowers `used`: the room is found again. Kept sorted by offset. */
void release_place(ImageBlock &block, uint32_t offset, uint32_t bytes)
{
    FreePlace place{offset, bytes};
    auto it = block.freed.begin();
    while (it != block.freed.end() && it->offset < place.offset) {
        ++it;
    }
    it = block.freed.insert(it, place);
    if (it + 1 != block.freed.end() && it->offset + it->bytes >= (it + 1)->offset) { /* joins the next */
        const uint32_t end = std::max(it->offset + it->bytes, (it + 1)->offset + (it + 1)->bytes);
        it->bytes = end - it->offset;
        block.freed.erase(it + 1);
    }
    if (it != block.freed.begin() && (it - 1)->offset + (it - 1)->bytes >= it->offset) { /* joins the one before */
        auto prev = it - 1;
        const uint32_t end = std::max(prev->offset + prev->bytes, it->offset + it->bytes);
        prev->bytes = end - prev->offset;
        block.freed.erase(it);
        it = prev;
    }
    if (!block.freed.empty() && block.freed.back().offset + block.freed.back().bytes >= block.used) {
        block.used = block.freed.back().offset; /* the end is free: the bump pointer takes it back */
        block.freed.pop_back();
    }
}

bool place_image(int w, int h, dk::ImageLayout *layout, int *block_out, uint32_t *offset_out)
{
    dk::ImageLayoutMaker{r.device}
        .setFlags(DkImageFlags_UsageRender)
        .setFormat(DkImageFormat_RGBA8_Unorm)
        .setDimensions((uint32_t)w, (uint32_t)h)
        .initialize(*layout);
    const uint32_t align = (uint32_t)layout->getAlignment(), bytes = (uint32_t)layout->getSize();
    for (int b = 0; b < (int)backend.images.size(); ++b) {
        ImageBlock &block = backend.images[b];
        for (size_t k = 0; k < block.freed.size(); ++k) {
            const FreePlace place = block.freed[k];
            const uint32_t at = (place.offset + align - 1) & ~(align - 1);
            if (at + bytes <= place.offset + place.bytes) {
                /* the place's room before and after the picture stays free (20 Dec: it was lost) */
                block.freed.erase(block.freed.begin() + (long)k);
                if (!khdays_switch_settings()->screens_join) {
                    *block_out = b; /* the old way (screens_join off): the place's leftover room is not kept */
                    *offset_out = at;
                    return true;
                }
                if (place.offset + place.bytes > at + bytes) {
                    block.freed.insert(block.freed.begin() + (long)k,
                                       FreePlace{at + bytes, place.offset + place.bytes - (at + bytes)});
                }
                if (at > place.offset) {
                    block.freed.insert(block.freed.begin() + (long)k, FreePlace{place.offset, at - place.offset});
                }
                *block_out = b;
                *offset_out = at;
                return true;
            }
        }
        const uint32_t at = (block.used + align - 1) & ~(align - 1);
        if (at + bytes <= kImageBlockBytes) {
            block.used = at + bytes;
            *block_out = b;
            *offset_out = at;
            return true;
        }
    }
    {
        /* 20 Dec: a new screens' block is the leak's sign: what the old ones held when it was needed */
        uint64_t free_bytes = 0, largest = 0, places = 0;
        for (const ImageBlock &b : backend.images) {
            free_bytes += kImageBlockBytes - b.used;
            for (const FreePlace &f : b.freed) {
                free_bytes += f.bytes, largest = std::max<uint64_t>(largest, f.bytes), ++places;
            }
        }
        log_present("screens: a new image block (%zu so far) for a %dx%d picture (%u KB): free %llu KB in %llu places, "
                    "the largest %llu KB", backend.images.size() + 1, w, h, bytes / 1024u,
                    (unsigned long long)(free_bytes / 1024u), (unsigned long long)places,
                    (unsigned long long)(largest / 1024u));
    }
    const DkMemBlock block = khdays_nx_make_block(
        r.device, kImageBlockBytes, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
    if (block == NULL) {
        return false;
    }
    backend.images.emplace_back();
    backend.images.back().block = block;
    backend.images.back().used = (bytes + align - 1) & ~(align - 1);
    *block_out = (int)backend.images.size() - 1;
    *offset_out = 0;
    return true;
}

/* A free descriptor slot, or -1 (said once: the screens' pieces then fail their own loads). */
int take_descriptor(void)
{
    for (uint32_t k = 0; k < kDescriptors; ++k) {
        if (backend.descriptor_used[k] == 0) {
            backend.descriptor_used[k] = 1;
            return (int)k;
        }
    }
    if (!backend.blocked_said) {
        backend.blocked_said = 1;
        log_present("screens: every descriptor slot is taken; a piece is left undrawn");
    }
    return -1;
}

/* A texture's image descriptor, written into its slot and the GPU's view of the set invalidated
 * (the slot may have been read with another image in it a frame ago). */
void write_descriptor(const SDL_Texture *t)
{
    DkImageView view;
    dkImageViewDefaults(&view, &t->image);
    dkImageDescriptorInitialize(
        (DkImageDescriptor *)((uint8_t *)dkMemBlockGetCpuAddr(backend.pool_data) + kDescriptorsOffset +
                              (uint32_t)t->descriptor * DK_IMAGE_DESCRIPTOR_ALIGNMENT),
        &view, false, false);
    r.cmdbuf->barrier(DkBarrier_Full, DkInvalidateFlags_Descriptors);
}

/* Rows of a picture into a texture's image through the pass's own staging slot (the same three-slot
 * cycle the present's fence covers): rows row0..row0+n of the texture, as one copy. The staging has
 * been asked first (rows_that_fit). */
bool copy_rows(SDL_Texture *t, const uint8_t *pixels, int pitch, uint32_t row0, uint32_t n)
{
    const uint32_t row_bytes = (uint32_t)t->w * 4u;
    uint8_t *const base = (uint8_t *)dkMemBlockGetCpuAddr(backend.pool_data) + kStagingOffset +
                          (uint32_t)r.staging * kStagingBytes;
    const uint32_t at32 = r.upload_at;
    for (uint32_t y = 0; y < n; ++y) {
        memcpy(base + at32 + (size_t)y * row_bytes, pixels + (size_t)(row0 + y) * (size_t)pitch, row_bytes);
    }
    r.upload_at = (at32 + n * row_bytes + 0xffu) & ~0xffu;
    DkImageView view;
    dkImageViewDefaults(&view, &t->image);
    r.cmdbuf->copyBufferToImage(
        {dkMemBlockGetGpuAddr(backend.pool_data) + kStagingOffset + (uint32_t)r.staging * kStagingBytes + at32,
         row_bytes, n},
        view, {0, row0, 0, (uint32_t)t->w, n, 1}, 0);
    r.cmdbuf->barrier(DkBarrier_Full, DkInvalidateFlags_Image);
    return true;
}

/* The rows of the texture's picture, from `row0`, that the pass's staging still has room for (none
 * past the texture's height, none once the staging is full -- also when the last copy's alignment
 * took it a little past the end). */
uint32_t rows_that_fit(const SDL_Texture *t, uint32_t row0, uint32_t most = kStagingBytes)
{
    const uint32_t row_bytes = (uint32_t)t->w * 4u;
    uint32_t n;
    if (row_bytes == 0u || r.upload_at >= kStagingBytes || row0 >= (uint32_t)t->h) {
        return 0;
    }
    n = kStagingBytes - r.upload_at;
    n = (n < most ? n : most) / row_bytes;
    if (n > (uint32_t)t->h - row0) {
        n = (uint32_t)t->h - row0;
    }
    return n;
}

/* A texture's kept picture, dropped: the texture is going, or a newer picture of it arrived (an older
 * one drained later would copy over the newer). */
void forget_pending(SDL_Texture *t)
{
    for (size_t k = 0; k < backend.pending.size();) {
        if (backend.pending[k].texture == t) {
            free(backend.pending[k].pixels);
            backend.pending.erase(backend.pending.begin() + (long)k);
        } else {
            ++k;
        }
    }
    t->waiting = 0;
}

/* The picture kept for the passes after, from its `rows_at` row. false only when memory is out: then
 * the piece keeps its old pixels, as before. */
bool defer_upload(SDL_Texture *t, const uint8_t *pixels, int pitch, uint32_t rows_at)
{
    const size_t bytes = (size_t)pitch * (size_t)t->h;
    uint8_t *const copy = (uint8_t *)malloc(bytes);
    if (copy == NULL) {
        if (!backend.blocked_said) {
            backend.blocked_said = 1;
            log_present("screens: no memory to keep a %u x %u picture for the passes after; the piece "
                        "keeps its old pixels", (unsigned)t->w, (unsigned)t->h);
        }
        return false;
    }
    memcpy(copy, pixels, bytes);
    backend.pending.push_back(PendingUpload{t, copy, pitch, rows_at, 0});
    t->waiting = !t->filled;
    return true;
}

/* Rows of RGBA into a texture's image: what the pass's staging has room for now, the rest kept for
 * the passes after (defer_upload, drain_pending). Returns false only when that could not be kept
 * either. */
bool upload_texture(SDL_Texture *t, const void *pixels, int pitch)
{
    forget_pending(t);
    const uint32_t now = rows_that_fit(t, 0u);
    if (now != 0u) {
        copy_rows(t, (const uint8_t *)pixels, pitch, 0u, now);
    }
    if (now >= (uint32_t)t->h) {
        t->filled = 1;
        return true;
    }
    if (!backend.upload_blocked_said) {
        backend.upload_blocked_said = 1;
        log_present("screens: a pass's uploads went past the %u MB staging; the rest is kept for the "
                    "passes after (said once)", kStagingBytes >> 20);
    }
    backend.upload_kept += (uint32_t)(((uint64_t)t->w * 4u * ((uint32_t)t->h - now)) >> 10);
    return defer_upload(t, (const uint8_t *)pixels, pitch, now);
}

/* The pictures kept, at a pass's start: the head of the queue first, a band at a time as this pass's
 * staging has room; what does not fit waits for the pass after. A finished picture is freed. */
void drain_pending(void)
{
    uint32_t ahead = kAheadBytes; /* what the pictures made ahead may still take of this pass */
    for (size_t k = 0; k < backend.pending.size();) {
        PendingUpload &p = backend.pending[k];
        const int slow = p.ahead && !backend.hurry;
        const uint32_t now = rows_that_fit(p.texture, p.rows_at, slow ? ahead : kStagingBytes);
        if (now == 0u) {
            if (slow && r.upload_at < kStagingBytes) {
                ++k; /* its turn is over, not the staging's */
                continue;
            }
            break;
        }
        if (slow) {
            ahead -= now * (uint32_t)p.texture->w * 4u;
        }
        copy_rows(p.texture, p.pixels, p.pitch, p.rows_at, now);
        p.rows_at += now;
        if (p.rows_at >= (uint32_t)p.texture->h) {
            p.texture->filled = 1;
            p.texture->waiting = 0;
            free(p.pixels);
            backend.pending.erase(backend.pending.begin() + (long)k);
        }
    }
    if (backend.pending.empty()) {
        backend.hurry = 0;
    }
}

} /* namespace */

/* A texture made of one picture, whole: the white pixel's own way, and SDL_CreateTexture's and
 * SDL_CreateTextureFromSurface's both. NULL when memory is out. */
SDL_Texture *screens_make_texture(const void *pixels, int w, int h)
{
    dk::ImageLayout layout;
    SDL_Texture *t;
    if (w <= 0 || h <= 0) {
        return NULL;
    }
    t = (SDL_Texture *)calloc(1, sizeof(*t));
    if (t == NULL) {
        return NULL;
    }
    t->w = w;
    t->h = h;
    t->blend = SDL_BLENDMODE_NONE;
    t->scale = SDL_SCALEMODE_NEAREST;
    t->alpha_mod = 1.0f;
    t->color_mod[0] = t->color_mod[1] = t->color_mod[2] = 1.0f;
    if (!place_image(w, h, &layout, &t->block, &t->offset)) {
        free(t);
        return NULL;
    }
    t->bytes = (uint32_t)layout.getSize();
    t->image.initialize(layout, backend.images[(size_t)t->block].block, t->offset);
    t->descriptor = take_descriptor();
    if (t->descriptor < 0) {
        free(t);
        return NULL;
    }
    write_descriptor(t);
    if (pixels != NULL && !upload_texture(t, pixels, w * 4)) {
        /* the texture is still made: its pixels are whatever the block held (memory was out for the
           kept picture -- upload_texture's word) */
    }
    return t;
}

namespace {

/* The one-time make: the pools, the shaders, the samplers and the white pixel (the untextured
 * fills and geometry sample it). Returns false only when memory is out, and gives up for good. */
bool make_backend(void)
{
    if (backend.state != 0) {
        return backend.state > 0;
    }
    backend.pool_code = khdays_nx_make_block(r.device, kCodeBytes,
                                             DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached |
                                                 DkMemBlockFlags_Code);
    backend.pool_data = khdays_nx_make_block(r.device, kDataPoolSize,
                                             DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    uint32_t code_offset = 0u;
    if (backend.pool_code == NULL || backend.pool_data == NULL ||
        !load_shader(overlay_vert_dksh, overlay_vert_dksh_size, backend.vertex, code_offset) ||
        !load_shader(overlay_frag_dksh, overlay_frag_dksh_size, backend.fragment, code_offset)) {
        backend.state = -1;
        log_present("screens: the backend would not make (pools or shaders); the DS's own menus stay");
        return false;
    }
    { /* the samplers: nearest and linear, clamp and wrap -- the screens' scale and address modes */
        DkSampler sampler;
        uint8_t *at = (uint8_t *)dkMemBlockGetCpuAddr(backend.pool_data) + kSamplersOffset;
        dkSamplerDefaults(&sampler);
        sampler.minFilter = DkFilter_Nearest;
        sampler.magFilter = DkFilter_Nearest;
        sampler.wrapMode[0] = sampler.wrapMode[1] = sampler.wrapMode[2] = DkWrapMode_ClampToEdge;
        dkSamplerDescriptorInitialize((DkSamplerDescriptor *)at, &sampler);
        sampler.wrapMode[0] = sampler.wrapMode[1] = sampler.wrapMode[2] = DkWrapMode_Repeat;
        dkSamplerDescriptorInitialize((DkSamplerDescriptor *)(at + DK_SAMPLER_DESCRIPTOR_ALIGNMENT),
                                      &sampler);
        sampler.minFilter = DkFilter_Linear;
        sampler.magFilter = DkFilter_Linear;
        dkSamplerDescriptorInitialize(
            (DkSamplerDescriptor *)(at + 2 * DK_SAMPLER_DESCRIPTOR_ALIGNMENT), &sampler);
        sampler.wrapMode[0] = sampler.wrapMode[1] = sampler.wrapMode[2] = DkWrapMode_ClampToEdge;
        dkSamplerDescriptorInitialize(
            (DkSamplerDescriptor *)(at + 3 * DK_SAMPLER_DESCRIPTOR_ALIGNMENT), &sampler);
    }
    {
        const uint32_t white = 0xFFFFFFFFu;
        backend.white = screens_make_texture(&white, 1, 1);
        if (backend.white == NULL) {
            backend.state = -1;
            log_present("screens: the white pixel would not make; the DS's own menus stay");
            return false;
        }
    }
    backend.state = 1;
    log_present("screens: up (the overlay menus on deko3d); the flag noscreens turns them off");
    return true;
}

} /* namespace */

/* ---- The blend modes ----------------------------------------------------------------------------- */

namespace {

/* deko3d's factors and operations of SDL's, a composed custom's included. */
DkBlendFactor blend_factor(SDL_BlendFactor factor)
{
    switch (factor) {
        case SDL_BLENDFACTOR_ZERO: return DkBlendFactor_Zero;
        case SDL_BLENDFACTOR_ONE: return DkBlendFactor_One;
        case SDL_BLENDFACTOR_SRC_COLOR: return DkBlendFactor_SrcColor;
        case SDL_BLENDFACTOR_ONE_MINUS_SRC_COLOR: return DkBlendFactor_InvSrcColor;
        case SDL_BLENDFACTOR_SRC_ALPHA: return DkBlendFactor_SrcAlpha;
        case SDL_BLENDFACTOR_ONE_MINUS_SRC_ALPHA: return DkBlendFactor_InvSrcAlpha;
        case SDL_BLENDFACTOR_DST_COLOR: return DkBlendFactor_DstColor;
        case SDL_BLENDFACTOR_ONE_MINUS_DST_COLOR: return DkBlendFactor_InvDstColor;
        case SDL_BLENDFACTOR_DST_ALPHA: return DkBlendFactor_DstAlpha;
        case SDL_BLENDFACTOR_ONE_MINUS_DST_ALPHA: return DkBlendFactor_InvDstAlpha;
    }
    return DkBlendFactor_Zero;
}

DkBlendOp blend_op(SDL_BlendOperation op)
{
    switch (op) {
        case SDL_BLENDOPERATION_ADD: return DkBlendOp_Add;
        case SDL_BLENDOPERATION_SUBTRACT: return DkBlendOp_Sub;
        case SDL_BLENDOPERATION_REV_SUBTRACT: return DkBlendOp_RevSub;
    }
    return DkBlendOp_Add;
}

/* Binds the blend the draws come with (per change, not per draw). The straight-alpha modes are
 * SDL's own defaults; both the colour and the alpha factor pairs are written whole (stock
 * deko3d copied the colour's into the alpha's -- this build's is the patched one). */
void bind_blend(uint32_t mode)
{
    if (r.blend_known && r.bound_blend == mode) {
        return;
    }
    dk::BlendState state{};
    switch (mode) {
        case SDL_BLENDMODE_NONE:
            break;
        case SDL_BLENDMODE_BLEND:
            state.setFactors(DkBlendFactor_SrcAlpha, DkBlendFactor_InvSrcAlpha, DkBlendFactor_One,
                             DkBlendFactor_InvSrcAlpha);
            break;
        case SDL_BLENDMODE_ADD:
            state.setFactors(DkBlendFactor_SrcAlpha, DkBlendFactor_One, DkBlendFactor_One,
                             DkBlendFactor_One);
            break;
        case SDL_BLENDMODE_ADD_PREMULTIPLIED:
            state.setFactors(DkBlendFactor_One, DkBlendFactor_One, DkBlendFactor_One,
                             DkBlendFactor_One);
            break;
        case SDL_BLENDMODE_BLEND_PREMULTIPLIED:
            state.setFactors(DkBlendFactor_One, DkBlendFactor_InvSrcAlpha, DkBlendFactor_One,
                             DkBlendFactor_InvSrcAlpha);
            break;
        default:
            if ((mode & 0xFF00u) == 0x8000u && (mode & 0xFFu) < kCustomBlends) {
                const CustomBlend &c = custom_blends[mode & 0xFFu];
                state.setFactors(blend_factor(c.src_color), blend_factor(c.dst_color),
                                 blend_factor(c.src_alpha), blend_factor(c.dst_alpha));
                state.setOps(blend_op(c.color_op), blend_op(c.alpha_op));
            }
            break;
    }
    dk::ColorState color{};
    if (mode != SDL_BLENDMODE_NONE) {
        color.setBlendEnableMask(1);
    }
    r.cmdbuf->bindColorState(color);
    r.cmdbuf->bindBlendStates(0, {1, &state});
    r.bound_blend = mode;
    r.blend_known = 1;
}

} /* namespace */

/* ---- The drawing state and the vertices ---------------------------------------------------------- */

namespace {

/* The logical presentation's place of a rendering coordinate, in the target's own pixels. */
void to_pixels(float x, float y, float *px, float *py)
{
    if (r.logical_mode == SDL_LOGICAL_PRESENTATION_LETTERBOX && r.logical_w > 0 && r.logical_h > 0) {
        const float s = fminf((float)r.target_w / (float)r.logical_w,
                              (float)r.target_h / (float)r.logical_h);
        *px = ((float)r.target_w - (float)r.logical_w * s) / 2.0f + x * s;
        *py = ((float)r.target_h - (float)r.logical_h * s) / 2.0f + y * s;
    } else {
        *px = x;
        *py = y;
    }
}

/* The scissor the clip rect says, in the target's pixels and never past it. */
void clip_scissor(DkScissor *out)
{
    if (!r.clip_on) {
        out->x = out->y = 0;
        out->width = (uint32_t)r.target_w;
        out->height = (uint32_t)r.target_h;
        return;
    }
    int x0 = r.clip.x, y0 = r.clip.y, x1 = r.clip.x + r.clip.w, y1 = r.clip.y + r.clip.h;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > r.target_w) x1 = r.target_w;
    if (y1 > r.target_h) y1 = r.target_h;
    out->x = (uint32_t)x0;
    out->y = (uint32_t)y0;
    out->width = x1 > x0 ? (uint32_t)(x1 - x0) : 0u;
    out->height = y1 > y0 ? (uint32_t)(y1 - y0) : 0u;
}

/* Binds the clip rect's scissor when it changed (the whole target while none is set). */
void bind_clip(void)
{
    DkScissor scissor;
    clip_scissor(&scissor);
    if (r.bound_clip_on == r.clip_on && r.bound_clip_on && r.bound_clip.x == r.clip.x &&
        r.bound_clip.y == r.clip.y && r.bound_clip.w == r.clip.w && r.bound_clip.h == r.clip.h) {
        return;
    }
    r.cmdbuf->setScissors(0, {1, &scissor});
    r.bound_clip_on = r.clip_on;
    r.bound_clip = r.clip;
}

/* A texture's handle: its descriptor slot, the sampler its scale asks, the wrap its address mode. */
int texture_handle(const SDL_Texture *t)
{
    const int linear = t->scale == SDL_SCALEMODE_LINEAR ? 1 : 0;
    const int wrap = r.address == SDL_TEXTURE_ADDRESS_WRAP ? 1 : 0;
    return (int)dkMakeTextureHandle((uint32_t)t->descriptor, (uint32_t)(linear * 2 + wrap));
}

/* Room in the arena for `n` more vertices, or a refusal said once per pass. */
OverlayVertex *arena_take(uint32_t n)
{
    if (r.arena_at + n * sizeof(OverlayVertex) > kArenaBytes) {
        if (!r.arena_full) {
            r.arena_full = 1;
            log_present("screens: a pass's vertices went past the %u MB arena; the rest is dropped",
                        kArenaBytes >> 20);
        }
        return NULL;
    }
    uint8_t *base = (uint8_t *)dkMemBlockGetCpuAddr(backend.pool_data) + kArenaOffset +
                    (uint32_t)r.staging * kArenaBytes;
    OverlayVertex *out = (OverlayVertex *)(base + r.arena_at);
    r.arena_at += n * sizeof(OverlayVertex);
    if (r.arena_at > backend.arena_peak) {
        backend.arena_peak = r.arena_at;
    }
    return out;
}

} /* namespace */

namespace {

/* Records `n` vertices already written in the arena, with the state they ask: the texture's
 * handle, the blend mode and the clip. The draws are plain triangles (the geometry's indices
 * expanded on the CPU), six a quad. */
void emit(uint32_t n, int handle, uint32_t blend)
{
    if (n == 0) {
        return;
    }
    if (handle != r.bound_handle) {
        const DkResHandle as_handle = (DkResHandle)handle;
        r.cmdbuf->bindTextures(DkStage_Fragment, 0, {1, &as_handle});
        r.bound_handle = handle;
    }
    bind_blend(blend);
    bind_clip();
    r.cmdbuf->draw(DkPrimitive_Triangles, n, 1,
                   (r.arena_at - n * sizeof(OverlayVertex)) / sizeof(OverlayVertex), 0);
    ++backend.draws;
    ++backend.quads;
}

/* The corners of a rectangle in the target's pixels, as clip-space x/y. */
void clip_corners(float px0, float py0, float px1, float py1, float *x0, float *y0, float *x1,
                  float *y1)
{
    *x0 = px0 / (float)r.target_w * 2.0f - 1.0f;
    *y0 = 1.0f - py0 / (float)r.target_h * 2.0f;
    *x1 = px1 / (float)r.target_w * 2.0f - 1.0f;
    *y1 = 1.0f - py1 / (float)r.target_h * 2.0f;
}

/* The target the draws go to: the framebuffer (what the pass began with) or a texture's image. */
void bind_target(void)
{
    const dk::Image *target = r.target != NULL ? &r.target->image : r.framebuffer;
    if (r.bound_target == target) {
        return;
    }
    DkImageView view;
    dkImageViewDefaults(&view, target);
    r.cmdbuf->bindRenderTargets(&view);
    r.bound_target = target;
    r.target_w = r.target != NULL ? r.target->w : r.framebuffer_w;
    r.target_h = r.target != NULL ? r.target->h : r.framebuffer_h;
    r.cmdbuf->setViewports(0, {{0.0f, 0.0f, (float)r.target_w, (float)r.target_h, 0.0f, 1.0f}});
    r.bound_clip_on = -1; /* the scissor is the target's own until the screens set one */
    bind_clip();
}

} /* namespace */

/* ---- The pass ----------------------------------------------------------------------------------- */

int khdays_screens_enabled(void)
{
    if (backend.enabled == 0) {
        FILE *const flag = fopen("sdmc:/switch/khdays/noscreens", "rb");
        if (flag != NULL) {
            fclose(flag);
            backend.enabled = -1;
            log_present("screens: the overlay menus asked off by the SD flag noscreens");
        } else {
            backend.enabled = 1;
        }
    }
    return backend.enabled > 0;
}

/* A day's monologue's subtitles at the voice's clock (the PC's window.c draw_voice_subtitles), over
 * whatever shows: the video it names (the theater's file of its lines), loaded when it changes. */
static void voice_over_draw(void)
{
    static char loaded[64] = "";
    char name[64] = "";
    double seconds = 0.0;
    if (!khdays_subtitles_shown() || !khdays_hd_voice_clock(name, sizeof(name), &seconds)) {
        if (loaded[0] != '\0') {
            loaded[0] = '\0';
            khdays_movie_subtitles_load("", 0); /* none */
        }
        return;
    }
    if (strcmp(name, loaded) != 0) {
        const int chosen = khdays_language_choose(khdays_devices_profile()->language);
        snprintf(loaded, sizeof(loaded), "%s", name);
        khdays_movie_subtitles_load(strncmp(name, "hd", 2) == 0 ? name + 2 : name,
                                    chosen >= 1 && chosen <= 5 ? chosen : 1);
    }
    SDL_SetRenderLogicalPresentation(&r, 1920, 1080, SDL_LOGICAL_PRESENTATION_LETTERBOX);
    khdays_movie_subtitles_draw(&r, seconds, 0.0, 1920, 1080);
}

/* The HD video's overlays over its picture (present_deko3d.cpp's khdays_present_movie), as the PC's
 * window draws them (gpu_present.c's draw_hd_movie and draw_movie_pause): its subtitles at the
 * picture's own clock, then, while the video is paused, the DS's darkening and the pause panel
 * centred over it at 4:3. */
static void movie_over_draw(void)
{
    double time = 0.0, fps = 0.0;
    int w = 0, h = 0;
    float level = 1.0f;
    if (!khdays_present_movie_state(&time, &fps, &w, &h, &level)) {
        voice_over_draw(); /* no video: a monologue's lines over the game's own picture */
        return;
    }
    SDL_SetRenderLogicalPresentation(&r, w, h, SDL_LOGICAL_PRESENTATION_LETTERBOX);
    if (khdays_subtitles_shown()) {
        khdays_movie_subtitles_draw(&r, time, fps, w, h);
    }
    {
        int selected, lit, language;
        SDL_Texture *panel;
        if (!khdays_movie_hd_movie_pause(&selected, &lit, &language)) {
            return;
        }
        SDL_SetRenderDrawBlendMode(&r, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(&r, 0, 0, 0, 128);
        SDL_RenderFillRect(&r, NULL);
        panel = khdays_movie_pause_panel(&r, language, selected, lit);
        if (panel != NULL) {
            const float ph = (float)h, pw = ph * 4.0f / 3.0f;
            const SDL_FRect at = {((float)w - pw) / 2.0f, 0.0f, pw, ph};
            SDL_RenderTexture(&r, panel, NULL, &at);
        }
    }
}

void khdays_screens_overlay(dk::Device &device, dk::Queue &queue, dk::CmdBuf &cmdbuf,
                            const dk::Image &framebuffer, unsigned staging)
{
    if (!khdays_screens_enabled()) {
        return;
    }
    r.device = device;
    r.cmdbuf = &cmdbuf;
    r.framebuffer = &framebuffer;
    r.staging = staging % kArenaSlots;
    /* before make_backend: its white pixel goes up through this pass's staging, and starting it again after let
     * the pass's next picture take the same bytes -- every plain fill (a list's veil, its chosen row, the
     * pause's darkening) then drew that picture's first texel, clear */
    r.upload_at = 0;
    if (!make_backend()) {
        return;
    }
    ++backend.passes;

    /* the pass's own state: the pipeline, the descriptors, the framebuffer, a clean slate */
    {
        dk::RasterizerState rasterizer{};
        rasterizer.setCullMode(DkFace_None);
        const DkShader *const shaders[2] = {&backend.vertex, &backend.fragment};
        cmdbuf.bindShaders(DkStageFlag_GraphicsMask, {2, shaders});
        cmdbuf.bindRasterizerState(rasterizer);
        /* dk::ColorWriteState (all channels on), never `{}`: that is the C DkColorWriteState zeroed,
         * masks 0 -- every draw runs, faultless, and writes no pixel */
        cmdbuf.bindColorWriteState(dk::ColorWriteState{});
        cmdbuf.bindVtxAttribState({3, kVertexAttribs});
        cmdbuf.bindVtxBufferState({1, kVertexBuffers});
        cmdbuf.bindImageDescriptorSet(dkMemBlockGetGpuAddr(backend.pool_data) + kDescriptorsOffset,
                                      kDescriptors);
        cmdbuf.bindSamplerDescriptorSet(dkMemBlockGetGpuAddr(backend.pool_data) + kSamplersOffset,
                                        kSamplers);
        cmdbuf.bindVtxBuffer(0, dkMemBlockGetGpuAddr(backend.pool_data) + kArenaOffset +
                                     (uint32_t)r.staging * kArenaBytes, kArenaBytes);
    }
    r.target = NULL;
    r.bound_target = NULL;
    /* the draws before this pass (the HD video's, the present's) bind their own blend and textures:
     * nothing cached from the last pass holds, else the subtitles draw unblended -- a black bar */
    r.blend_known = 0;
    r.bound_handle = -1;
    r.framebuffer_w = khdays_present_width();
    r.framebuffer_h = khdays_present_height();
    bind_target();
    r.arena_at = 0;
    r.arena_full = 0;
    /* the pictures the passes before could not stage, as much of them as this pass's staging takes */
    drain_pending();

    /* the screens, in the PC window.c "redraw" order: the lists over the game's own pages, the
     * shop before the camp (whose black comes over it), the camp with the Menu Overhaul's pages
     * drawn inside it, a mod's own screen and the movies' pause last (the PC draws the settings
     * menu here; the Switch has no menu but its ini) */
    {
        const unsigned before = backend.quads;
        int glove = 0;
        glove |= khdays_save_screen_draw(&r);
        glove |= khdays_cine_screen_draw(&r);
        khdays_day_screen_draw(&r);
        glove |= khdays_room_screen_draw(&r);
        khdays_select_screen_draw(&r);
        glove |= khdays_shop_screen_draw(&r);
        glove |= khdays_camp_screen_draw(&r);
        glove |= khdays_shop_screen_draw_over(&r);
        khdays_mod_screen_draw(&r);
        {
            int row, can_skip;
            /* kh2_pause off: never ready, so the game draws its own DS pause. A movie's menu (the
             * Menu Overhaul's START over a video) has no DS pause, so it is drawn regardless */
            if (khdays_switch_settings()->kh2_pause || khdays_movie_pause_menu(&row, &can_skip)) {
                khdays_movie_pause_draw(&r);
            }
        }
        movie_over_draw(); /* the HD video's subtitles and its DS-look pause over it */
        if (backend.quads != before) {
            ++backend.drew;
        }
        (void)glove; /* the PC keeps it for the pause's picture decision; the game's own pause is
                        the DS's here until its KH2 look is ported (host_stubs.c) */
    }

    /* the list the present submits continues on the framebuffer, whole and unclipped */
    if (r.target != NULL) {
        r.target = NULL;
        bind_target();
    }
    if (r.clip_on) {
        r.clip_on = 0;
        bind_clip();
    }
    if (backend.passes % 120 == 0) {
        if (backend.drew != 0 || backend.draws != 0) {
            log_present("screens: %u of %u passes drew, %u draws (%u quads), the arena at %u of %u KB, "
                        "%u KB of pictures kept for later passes",
                        backend.drew, backend.passes, backend.draws, backend.quads, backend.arena_peak >> 10,
                        kArenaBytes >> 10, backend.upload_kept);
        }
        backend.passes = backend.drew = backend.draws = backend.quads = 0;
        backend.arena_peak = 0;
        backend.upload_kept = 0;
    }
}

/* ---- The SDL the screens call --------------------------------------------------------------------- */

extern "C" {

static int texel_kind(SDL_PixelFormat format)
{
    return format == SDL_PIXELFORMAT_ARGB8888   ? KHDAYS_TEXELS_ARGB
           : format == SDL_PIXELFORMAT_XRGB8888 ? KHDAYS_TEXELS_XRGB
                                                : KHDAYS_TEXELS_RGBA;
}

SDL_BlendMode SDL_ComposeCustomBlendMode(SDL_BlendFactor src_color, SDL_BlendFactor dst_color,
                                         SDL_BlendOperation color_op, SDL_BlendFactor src_alpha,
                                         SDL_BlendFactor dst_alpha, SDL_BlendOperation alpha_op)
{
    for (unsigned k = 0; k < custom_blend_count; ++k) {
        const CustomBlend &c = custom_blends[k];
        if (c.src_color == src_color && c.dst_color == dst_color && c.src_alpha == src_alpha &&
            c.dst_alpha == dst_alpha && c.color_op == color_op && c.alpha_op == alpha_op) {
            return 0x8000u | k;
        }
    }
    if (custom_blend_count >= kCustomBlends) {
        return SDL_BLENDMODE_INVALID;
    }
    custom_blends[custom_blend_count] = {src_color, dst_color, src_alpha, dst_alpha,
                                          color_op, alpha_op};
    return 0x8000u | custom_blend_count++;
}

SDL_Texture *SDL_CreateTexture(SDL_Renderer *renderer, SDL_PixelFormat format,
                               SDL_TextureAccess access, int w, int h)
{
    (void)renderer;
    (void)access; /* every image is made a render target too: the screens' composed cards */
    if (backend.state <= 0) {
        return NULL;
    }
    SDL_Texture *t = screens_make_texture(NULL, w, h);
    if (t != NULL) {
        t->kind = texel_kind(format);
    }
    return t;
}

SDL_Texture *SDL_CreateTextureFromSurface(SDL_Renderer *renderer, SDL_Surface *surface)
{
    (void)renderer;
    if (backend.state <= 0 || surface == NULL) {
        return NULL;
    }
    SDL_Texture *t = screens_make_texture(NULL, surface->w, surface->h);
    if (t != NULL) {
        t->kind = texel_kind(surface->format);
        SDL_UpdateTexture(t, NULL, surface->pixels, (int)surface->pitch);
    }
    return t;
}

int SDL_UpdateTexture(SDL_Texture *texture, const void *rect, const void *pixels, int pitch)
{
    (void)rect; /* the screens update whole textures */
    if (texture == NULL || pixels == NULL || backend.state <= 0) {
        return -1;
    }
    if (texture->kind != KHDAYS_TEXELS_RGBA) {
        /* the shop's list, the Files and Panels pages' DS screens: 0xAARRGGBB words, red and blue swapped without this */
        uint8_t *const rgba = (uint8_t *)malloc((size_t)texture->w * (size_t)texture->h * 4u);
        if (rgba == NULL) {
            return -1;
        }
        khdays_texels_rgba(rgba, (const uint8_t *)pixels, texture->w, texture->h, pitch, texture->kind);
        const int ok = upload_texture(texture, rgba, texture->w * 4);
        free(rgba);
        return ok ? 0 : -1;
    }
    return upload_texture(texture, pixels, pitch) ? 0 : -1;
}

/* On: the pictures given to khdays_screens_ahead_take are kept and go up a little a pass (the title's, for the pages
 * after it). Returns whether any is still to go up. */
int khdays_screens_ahead(int on)
{
    if (on >= 0) {
        backend.ahead = on;
    }
    return !backend.pending.empty();
}

/* `pixels` (malloc's, RGBA, w * 4 a row) are the texture's from now on: 1, or 0 when nothing is made ahead now. */
int khdays_screens_ahead_take(SDL_Texture *texture, uint8_t *pixels)
{
    if (!backend.ahead || texture == NULL || texture->kind != KHDAYS_TEXELS_RGBA || texture->filled) {
        return 0;
    }
    forget_pending(texture);
    backend.pending.push_back(PendingUpload{texture, pixels, texture->w * 4, 0u, 1});
    texture->waiting = 1;
    return 1;
}

/* Whether a texture's first picture is still on its way (more than a pass's staging): a page that would draw it holds. */
int khdays_screens_pictures_waiting(void)
{
    for (const PendingUpload &p : backend.pending) {
        if (p.texture->waiting) {
            backend.hurry = 1;
            return 1;
        }
    }
    return 0;
}

void SDL_DestroyTexture(SDL_Texture *texture)
{
    if (texture == NULL || texture == backend.white) {
        return; /* the backend's own pixel is kept for the run */
    }
    if (r.target == texture) {
        r.target = NULL;
        bind_target();
    }
    r.bound_handle = -1; /* the slot's handle may have been the one bound */
    forget_pending(texture); /* its kept picture, if a pass could not stage it */
    backend.descriptor_used[texture->descriptor] = 0;
    if (khdays_switch_settings()->screens_join) {
        release_place(backend.images[(size_t)texture->block], texture->offset, texture->bytes);
    } else {
        backend.images[(size_t)texture->block].freed.push_back({texture->offset, texture->bytes}); /* the old way */
    }
    free(texture);
}


int SDL_SetTextureBlendMode(SDL_Texture *texture, SDL_BlendMode mode)
{
    if (texture == NULL) {
        return -1;
    }
    texture->blend = mode;
    return 0;
}

int SDL_SetTextureScaleMode(SDL_Texture *texture, SDL_ScaleMode mode)
{
    if (texture == NULL) {
        return -1;
    }
    texture->scale = mode == SDL_SCALEMODE_LINEAR ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST;
    return 0; /* SDL_SCALEMODE_PIXELART takes the nearest sampler: the pieces are 1:1 in the atlas */
}

int SDL_SetTextureAlphaMod(SDL_Texture *texture, Uint8 alpha)
{
    return SDL_SetTextureAlphaModFloat(texture, (float)alpha / 255.0f);
}

int SDL_SetTextureAlphaModFloat(SDL_Texture *texture, float alpha)
{
    if (texture == NULL) {
        return -1;
    }
    texture->alpha_mod = alpha;
    return 0;
}

int SDL_SetTextureColorMod(SDL_Texture *texture, Uint8 cr, Uint8 cg, Uint8 cb)
{
    return SDL_SetTextureColorModFloat(texture, (float)cr / 255.0f, (float)cg / 255.0f,
                                        (float)cb / 255.0f);
}

int SDL_SetTextureColorModFloat(SDL_Texture *texture, float cr, float cg, float cb)
{
    if (texture == NULL) {
        return -1;
    }
    texture->color_mod[0] = cr;
    texture->color_mod[1] = cg;
    texture->color_mod[2] = cb;
    return 0;
}

SDL_bool SDL_GetTextureSize(SDL_Texture *texture, float *w, float *h)
{
    if (texture == NULL) {
        return SDL_FALSE;
    }
    if (w != NULL) {
        *w = (float)texture->w;
    }
    if (h != NULL) {
        *h = (float)texture->h;
    }
    return SDL_TRUE;
}

void SDL_SetRenderDrawBlendMode(SDL_Renderer *renderer, SDL_BlendMode mode)
{
    (void)renderer;
    r.blend = mode;
}

SDL_bool SDL_GetRenderDrawBlendMode(SDL_Renderer *renderer, SDL_BlendMode *mode)
{
    (void)renderer;
    if (mode != NULL) {
        *mode = r.blend;
    }
    return SDL_TRUE;
}

void SDL_SetRenderDrawColor(SDL_Renderer *renderer, Uint8 cr, Uint8 cg, Uint8 cb, Uint8 ca)
{
    (void)renderer;
    r.draw_color[0] = (float)cr / 255.0f;
    r.draw_color[1] = (float)cg / 255.0f;
    r.draw_color[2] = (float)cb / 255.0f;
    r.draw_color[3] = (float)ca / 255.0f;
}

void SDL_SetRenderDrawColorFloat(SDL_Renderer *renderer, float cr, float cg, float cb, float ca)
{
    (void)renderer;
    r.draw_color[0] = cr;
    r.draw_color[1] = cg;
    r.draw_color[2] = cb;
    r.draw_color[3] = ca;
}

SDL_bool SDL_GetRenderDrawColor(SDL_Renderer *renderer, Uint8 *out_r, Uint8 *out_g, Uint8 *out_b,
                                Uint8 *out_a)
{
    (void)renderer;
    if (out_r != NULL) {
        *out_r = (Uint8)(r.draw_color[0] * 255.0f + 0.5f);
    }
    if (out_g != NULL) {
        *out_g = (Uint8)(r.draw_color[1] * 255.0f + 0.5f);
    }
    if (out_b != NULL) {
        *out_b = (Uint8)(r.draw_color[2] * 255.0f + 0.5f);
    }
    if (out_a != NULL) {
        *out_a = (Uint8)(r.draw_color[3] * 255.0f + 0.5f);
    }
    return SDL_TRUE;
}

void SDL_SetRenderLogicalPresentation(SDL_Renderer *renderer, int w, int h,
                                      SDL_RendererLogicalPresentation mode)
{
    (void)renderer;
    r.logical_w = w;
    r.logical_h = h;
    r.logical_mode = mode;
}

void SDL_GetRenderLogicalPresentation(SDL_Renderer *renderer, int *w, int *h,
                                      SDL_RendererLogicalPresentation *mode)
{
    (void)renderer;
    if (w != NULL) {
        *w = r.logical_w;
    }
    if (h != NULL) {
        *h = r.logical_h;
    }
    if (mode != NULL) {
        *mode = (SDL_RendererLogicalPresentation)r.logical_mode;
    }
}

SDL_bool SDL_SetRenderClipRect(SDL_Renderer *renderer, const SDL_Rect *rect)
{
    (void)renderer;
    if (rect != NULL) {
        r.clip = *rect;
        r.clip_on = 1;
    } else {
        r.clip_on = 0;
    }
    return SDL_TRUE;
}

SDL_bool SDL_GetRenderClipRect(SDL_Renderer *renderer, SDL_Rect *rect)
{
    (void)renderer;
    if (rect != NULL) {
        *rect = r.clip_on ? r.clip : SDL_Rect{0, 0, r.target_w, r.target_h};
    }
    return SDL_TRUE;
}

SDL_bool SDL_RenderClipEnabled(SDL_Renderer *renderer)
{
    (void)renderer;
    return r.clip_on ? SDL_TRUE : SDL_FALSE;
}

SDL_bool SDL_SetRenderTarget(SDL_Renderer *renderer, SDL_Texture *texture)
{
    (void)renderer;
    if (texture != NULL && (backend.state <= 0 || texture->descriptor < 0)) {
        return SDL_FALSE;
    }
    r.target = texture;
    if (texture != NULL) {
        texture->filled = 1;
    }
    bind_target();
    return SDL_TRUE;
}

SDL_Texture *SDL_GetRenderTarget(SDL_Renderer *renderer)
{
    (void)renderer;
    return r.target;
}

SDL_bool SDL_GetCurrentRenderOutputSize(SDL_Renderer *renderer, int *w, int *h)
{
    (void)renderer;
    if (w != NULL) {
        *w = r.target_w;
    }
    if (h != NULL) {
        *h = r.target_h;
    }
    return SDL_TRUE;
}

SDL_Window *SDL_GetRenderWindow(SDL_Renderer *renderer)
{
    (void)renderer;
    return NULL; /* no window to name: the text input's own (room_screen) takes none */
}

void SDL_SetRenderTextureAddressMode(SDL_Renderer *renderer, SDL_TextureAddressMode modeX,
                                    SDL_TextureAddressMode modeY)
{
    (void)renderer;
    r.address = modeX == SDL_TEXTURE_ADDRESS_WRAP && modeY == SDL_TEXTURE_ADDRESS_WRAP
                    ? SDL_TEXTURE_ADDRESS_WRAP
                    : SDL_TEXTURE_ADDRESS_AUTO;
    r.bound_handle = -1; /* the sampler's half of the handle changed with it */
}

SDL_bool SDL_RenderCoordinatesFromWindow(SDL_Renderer *renderer, float window_x, float window_y,
                                          float *x, float *y)
{
    (void)renderer;
    if (r.logical_mode == SDL_LOGICAL_PRESENTATION_LETTERBOX && r.logical_w > 0 &&
        r.logical_h > 0) {
        const float s = fminf((float)r.target_w / (float)r.logical_w,
                              (float)r.target_h / (float)r.logical_h);
        const float ox = ((float)r.target_w - (float)r.logical_w * s) / 2.0f;
        const float oy = ((float)r.target_h - (float)r.logical_h * s) / 2.0f;
        *x = (window_x - ox) / s;
        *y = (window_y - oy) / s;
    } else {
        *x = window_x;
        *y = window_y;
    }
    return SDL_TRUE;
}

void SDL_StartTextInput(SDL_Window *window)
{
    (void)window; /* the console's own keyboard is the game's (roomlist takes its DS input) */
}

void SDL_StopTextInput(SDL_Window *window)
{
    (void)window;
}

const char *SDL_GetScancodeName(SDL_Scancode scancode)
{
    (void)scancode;
    return ""; /* the DS's own words name the inputs (host_stubs.c's khdays_pad_input_name) */
}

/* ---- The draws ----------------------------------------------------------------------------------- */

/* One quad, its corners in rendering coordinates (the logical presentation's), its four places
 * in the texture and its colour; the state binds happen in emit. */
static SDL_bool render_quad(SDL_Texture *t, float u0, float v0, float u1, float v1, float x0,
                            float y0, float x1, float y1, uint32_t blend, const float colour[4])
{
    OverlayVertex *v;
    if (backend.state <= 0 || t == NULL || t->descriptor < 0) {
        return SDL_FALSE;
    }
    v = arena_take(6);
    if (v == NULL) {
        return SDL_FALSE;
    }
    float px0, py0, px1, py1;
    to_pixels(x0, y0, &px0, &py0);
    to_pixels(x1, y1, &px1, &py1);
    float cx0, cy0, cx1, cy1;
    clip_corners(px0, py0, px1, py1, &cx0, &cy0, &cx1, &cy1);
    const uint8_t c[4] = {(uint8_t)(colour[0] * 255.0f + 0.5f), (uint8_t)(colour[1] * 255.0f + 0.5f),
                          (uint8_t)(colour[2] * 255.0f + 0.5f),
                          (uint8_t)(colour[3] * 255.0f + 0.5f)};
    v[0] = OverlayVertex{cx0, cy0, u0, v0, c[0], c[1], c[2], c[3]};
    v[1] = OverlayVertex{cx1, cy0, u1, v0, c[0], c[1], c[2], c[3]};
    v[2] = OverlayVertex{cx0, cy1, u0, v1, c[0], c[1], c[2], c[3]};
    v[3] = OverlayVertex{cx1, cy0, u1, v0, c[0], c[1], c[2], c[3]};
    v[4] = OverlayVertex{cx1, cy1, u1, v1, c[0], c[1], c[2], c[3]};
    v[5] = OverlayVertex{cx0, cy1, u0, v1, c[0], c[1], c[2], c[3]};
    emit(6, texture_handle(t), blend);
    return SDL_TRUE;
}

int SDL_RenderClear(SDL_Renderer *renderer)
{
    (void)renderer;
    if (backend.state <= 0) {
        return -1;
    }
    /* the whole target in the draw colour, no blend: what a clear is (dkCmdBufClear leaks) */
    render_quad(backend.white, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, (float)r.target_w,
                (float)r.target_h, SDL_BLENDMODE_NONE, r.draw_color);
    return 0;
}

SDL_bool SDL_RenderFillRect(SDL_Renderer *renderer, const SDL_FRect *rect)
{
    (void)renderer;
    SDL_FRect all;
    if (rect == NULL) {
        all = SDL_FRect{0.0f, 0.0f, (float)r.target_w, (float)r.target_h};
        rect = &all;
    }
    return render_quad(backend.white, 0.0f, 0.0f, 1.0f, 1.0f, rect->x, rect->y, rect->x + rect->w,
                       rect->y + rect->h, r.blend, r.draw_color);
}

SDL_bool SDL_RenderTexture(SDL_Renderer *renderer, SDL_Texture *texture, const SDL_FRect *srcrect,
                           const SDL_FRect *dstrect)
{
    (void)renderer;
    SDL_FRect all;
    float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
    const float colour[4] = {texture != NULL ? texture->color_mod[0] : 1.0f,
                             texture != NULL ? texture->color_mod[1] : 1.0f,
                             texture != NULL ? texture->color_mod[2] : 1.0f,
                             texture != NULL ? texture->alpha_mod : 1.0f};
    if (texture == NULL || backend.state <= 0) {
        return SDL_FALSE;
    }
    if (texture->waiting) {
        backend.hurry = 1;
        return SDL_TRUE; /* not whole yet: nothing, never the memory's old content */
    }
    if (srcrect != NULL) {
        u0 = srcrect->x / (float)texture->w;
        v0 = srcrect->y / (float)texture->h;
        u1 = (srcrect->x + srcrect->w) / (float)texture->w;
        v1 = (srcrect->y + srcrect->h) / (float)texture->h;
    }
    if (dstrect == NULL) {
        all = SDL_FRect{0.0f, 0.0f, (float)r.target_w, (float)r.target_h};
        dstrect = &all;
    }
    return render_quad(texture, u0, v0, u1, v1, dstrect->x, dstrect->y, dstrect->x + dstrect->w,
                       dstrect->y + dstrect->h, texture->blend, colour);
}

SDL_bool SDL_RenderTextureRotated(SDL_Renderer *renderer, SDL_Texture *texture,
                                  const SDL_FRect *srcrect, const SDL_FRect *dstrect, double angle,
                                  const SDL_FPoint *center, SDL_FlipMode flip)
{
    (void)center;
    if (angle != 0.0) {
        /* no screen turns a piece today (day_screen and the overhaul flip at 0); the plain quad
         * keeps the piece drawn while the log says what was refused */
        static int said;
        if (!said) {
            said = 1;
            log_present("screens: a rotated piece (angle %.1f) drawn unrotated", angle);
        }
    }
    if (texture != NULL && texture->waiting) {
        backend.hurry = 1;
        return SDL_TRUE; /* as SDL_RenderTexture's */
    }
    float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
    if (texture != NULL && srcrect != NULL) {
        u0 = srcrect->x / (float)texture->w;
        v0 = srcrect->y / (float)texture->h;
        u1 = (srcrect->x + srcrect->w) / (float)texture->w;
        v1 = (srcrect->y + srcrect->h) / (float)texture->h;
    }
    /* each axis on its own: SDL_FlipMode is a bit mask, and both at once (the day card's right end)
     * is a half turn -- testing for equality left that case unflipped, the card's line stepped */
    if (flip & SDL_FLIP_HORIZONTAL) {
        const float u = u0;
        u0 = u1;
        u1 = u;
    }
    if (flip & SDL_FLIP_VERTICAL) {
        const float v = v0;
        v0 = v1;
        v1 = v;
    }
    SDL_FRect all;
    if (dstrect == NULL) {
        all = SDL_FRect{0.0f, 0.0f, (float)r.target_w, (float)r.target_h};
        dstrect = &all;
    }
    const float colour[4] = {texture != NULL ? texture->color_mod[0] : 1.0f,
                             texture != NULL ? texture->color_mod[1] : 1.0f,
                             texture != NULL ? texture->color_mod[2] : 1.0f,
                             texture != NULL ? texture->alpha_mod : 1.0f};
    return render_quad(texture, u0, v0, u1, v1, dstrect->x, dstrect->y, dstrect->x + dstrect->w,
                       dstrect->y + dstrect->h, texture != NULL ? texture->blend : r.blend, colour);
}

SDL_bool SDL_RenderGeometry(SDL_Renderer *renderer, SDL_Texture *texture,
                            const SDL_Vertex *vertices, int num_vertices, const int *indices,
                            int num_indices)
{
    (void)renderer;
    if (backend.state <= 0 || vertices == NULL || num_vertices <= 0) {
        return SDL_FALSE;
    }
    if (texture == NULL) {
        texture = backend.white; /* the untextured ovals and bands */
    }
    if (texture->descriptor < 0 || indices == NULL || num_indices <= 0) {
        return SDL_FALSE; /* every caller passes indices (the ovals' fans, the glyphs' quads) */
    }
    if (texture->waiting) {
        backend.hurry = 1;
        return SDL_TRUE; /* as SDL_RenderTexture's */
    }
    /* the indices expanded into triangles on the CPU, the vertices' colours kept whole */
    for (int k = 0; k + 2 < num_indices; k += 3) {
        OverlayVertex *out = arena_take(3);
        if (out == NULL) {
            return SDL_FALSE;
        }
        for (int i = 0; i < 3; ++i) {
            const SDL_Vertex &in = vertices[indices[k + i]];
            float px, py;
            to_pixels(in.position.x, in.position.y, &px, &py);
            out[i] = OverlayVertex{px / (float)r.target_w * 2.0f - 1.0f,
                                   1.0f - py / (float)r.target_h * 2.0f, in.tex_coord.x,
                                   in.tex_coord.y, (uint8_t)(in.color.r * 255.0f + 0.5f),
                                   (uint8_t)(in.color.g * 255.0f + 0.5f),
                                   (uint8_t)(in.color.b * 255.0f + 0.5f),
                                   (uint8_t)(in.color.a * 255.0f + 0.5f)};
        }
        emit(3, texture_handle(texture), texture != backend.white ? texture->blend : r.blend);
    }
    return SDL_TRUE;
}

SDL_Surface *SDL_RenderReadPixels(SDL_Renderer *renderer, const SDL_Rect *rect)
{
    (void)renderer;
    (void)rect;
    /* a readback needs its own queue round trip (the target is on the GPU, the list not yet run):
     * the two callers -- the enemy viewer's page and the shop's takeover snapshot -- take the
     * NULL and their own fallbacks, said once so the log says which piece it was */
    static int said;
    if (!said) {
        said = 1;
        log_present("screens: a pixel readback asked and refused (the enemy viewer's page and the "
                    "shop's snapshot take their fallbacks)");
    }
    return NULL;
}

/* ---- Surfaces and IO ----------------------------------------------------------------------------- */

SDL_Surface *SDL_CreateSurface(int w, int h, SDL_PixelFormat format)
{
    SDL_Surface *surface = (SDL_Surface *)calloc(1, sizeof(*surface));
    if (surface == NULL || w <= 0 || h <= 0) {
        free(surface);
        return NULL;
    }
    surface->format = format;
    surface->w = w;
    surface->h = h;
    surface->pitch = (intptr_t)w * 4;
    surface->pixels = calloc((size_t)w * (size_t)h, 4u);
    if (surface->pixels == NULL) {
        free(surface);
        return NULL;
    }
    surface->reserved = surface->pixels; /* owned */
    return surface;
}

SDL_Surface *SDL_CreateSurfaceFrom(int w, int h, SDL_PixelFormat format, void *pixels, int pitch)
{
    SDL_Surface *surface = (SDL_Surface *)calloc(1, sizeof(*surface));
    if (surface == NULL || w <= 0 || h <= 0 || pixels == NULL) {
        free(surface);
        return NULL;
    }
    surface->format = format;
    surface->w = w;
    surface->h = h;
    surface->pitch = pitch;
    surface->pixels = pixels; /* wrapped, not owned */
    return surface;
}

void SDL_DestroySurface(SDL_Surface *surface)
{
    if (surface == NULL) {
        return;
    }
    if (surface->reserved != NULL) {
        free(surface->reserved);
    }
    free(surface);
}

/* One surface's pixels as RGBA rows (the textures' own format); the formats the screens hold. */
static void surface_rgba(const SDL_Surface *surface, uint8_t *out)
{
    khdays_texels_rgba(out, (const uint8_t *)surface->pixels, surface->w, surface->h, (int)surface->pitch, texel_kind(surface->format));
}

SDL_Surface *SDL_ConvertSurface(SDL_Surface *surface, SDL_PixelFormat format)
{
    if (surface == NULL) {
        return NULL;
    }
    if (format == surface->format) {
        SDL_Surface *out = SDL_CreateSurface(surface->w, surface->h, format);
        if (out != NULL) {
            memcpy(out->pixels, surface->pixels, (size_t)surface->h * (size_t)surface->pitch);
        }
        return out;
    }
    SDL_Surface *out = SDL_CreateSurface(surface->w, surface->h, format);
    if (out == NULL) {
        return NULL;
    }
    if (format == SDL_PIXELFORMAT_RGBA32) {
        surface_rgba(surface, (uint8_t *)out->pixels);
        return out;
    }
    { /* ARGB8888 or XRGB8888: through the RGBA rows, then swizzled */
        const int n = surface->w * surface->h;
        uint8_t *rgba = (uint8_t *)malloc((size_t)n * 4u);
        if (rgba == NULL) {
            SDL_DestroySurface(out);
            return NULL;
        }
        surface_rgba(surface, rgba);
        uint8_t *to = (uint8_t *)out->pixels;
        for (int k = 0; k < n; ++k) {
            to[k * 4u + 0u] = rgba[k * 4u + 2u];
            to[k * 4u + 1u] = rgba[k * 4u + 1u];
            to[k * 4u + 2u] = rgba[k * 4u + 0u];
            to[k * 4u + 3u] = format == SDL_PIXELFORMAT_XRGB8888 ? 255u : rgba[k * 4u + 3u];
        }
        free(rgba);
    }
    return out;
}

SDL_Surface *SDL_ScaleSurface(SDL_Surface *surface, int w, int h, SDL_ScaleMode scale_mode)
{
    (void)scale_mode; /* the one caller shrinks a page; the box average is sharp enough */
    if (surface == NULL || w <= 0 || h <= 0) {
        return NULL;
    }
    SDL_Surface *out = SDL_CreateSurface(w, h, surface->format);
    if (out == NULL) {
        return NULL;
    }
    { /* a box average of the source's whole pixels -- SDL's own shrink for down scales */
        const int sw = surface->w, sh = surface->h;
        uint8_t *rgba = (uint8_t *)malloc((size_t)sw * (size_t)sh * 4u);
        if (rgba == NULL) {
            SDL_DestroySurface(out);
            return NULL;
        }
        surface_rgba(surface, rgba);
        uint8_t *to = (uint8_t *)out->pixels;
        for (int y = 0; y < h; ++y) {
            const int y0 = (int)((int64_t)y * sh / h), y1 = (int)((int64_t)(y + 1) * sh / h);
            const int rows = y1 > y0 ? y1 - y0 : 1;
            for (int x = 0; x < w; ++x) {
                const int x0 = (int)((int64_t)x * sw / w), x1 = (int)((int64_t)(x + 1) * sw / w);
                const int cols = x1 > x0 ? x1 - x0 : 1;
                uint32_t cr = 0, cg = 0, cb = 0, ca = 0;
                for (int yy = y0; yy < y0 + rows; ++yy) {
                    for (int xx = x0; xx < x0 + cols; ++xx) {
                        const uint8_t *p = rgba + ((size_t)yy * sw + (size_t)xx) * 4u;
                        cr += p[0], cg += p[1], cb += p[2], ca += p[3];
                    }
                }
                const uint32_t n = (uint32_t)rows * (uint32_t)cols;
                to[((size_t)y * w + (size_t)x) * 4u + 0u] = (uint8_t)(cr / n);
                to[((size_t)y * w + (size_t)x) * 4u + 1u] = (uint8_t)(cg / n);
                to[((size_t)y * w + (size_t)x) * 4u + 2u] = (uint8_t)(cb / n);
                to[((size_t)y * w + (size_t)x) * 4u + 3u] = (uint8_t)(ca / n);
            }
        }
        free(rgba);
    }
    return out;
}

/* ---- The IO streams ------------------------------------------------------------------------------ */

struct SDL_IOStream {
    FILE *file;
    const uint8_t *mem;
    size_t size, at;
};

SDL_IOStream *SDL_IOFromFile(const char *file, const char *mode)
{
    SDL_IOStream *io = (SDL_IOStream *)calloc(1, sizeof(*io));
    if (io == NULL) {
        return NULL;
    }
    io->file = fopen(file, mode);
    if (io->file == NULL) {
        free(io);
        return NULL;
    }
    fseek(io->file, 0, SEEK_END);
    {
        const long length = ftell(io->file);
        fseek(io->file, 0, SEEK_SET);
        io->size = length > 0 ? (size_t)length : 0;
    }
    return io;
}

SDL_IOStream *SDL_IOFromConstMem(const void *mem, size_t size)
{
    SDL_IOStream *io = (SDL_IOStream *)calloc(1, sizeof(*io));
    if (io == NULL || mem == NULL) {
        free(io);
        return NULL;
    }
    io->mem = (const uint8_t *)mem;
    io->size = size;
    return io;
}

Sint64 SDL_GetIOSize(SDL_IOStream *io)
{
    return io != NULL ? (Sint64)io->size : -1;
}

SDL_bool SDL_SeekIO(SDL_IOStream *io, Sint64 offset, int whence)
{
    if (io == NULL) {
        return SDL_FALSE;
    }
    if (io->file != NULL) {
        return fseek(io->file, (long)offset, whence == SDL_IO_SEEK_SET ? SEEK_SET : SEEK_CUR) == 0
                   ? SDL_TRUE
                   : SDL_FALSE;
    }
    if (whence == SDL_IO_SEEK_SET) {
        io->at = (size_t)(offset < 0 ? 0 : offset);
    } else {
        io->at += (size_t)(offset < 0 ? 0 : offset);
    }
    return SDL_TRUE;
}

size_t SDL_ReadIO(SDL_IOStream *io, void *ptr, size_t size)
{
    if (io == NULL || ptr == NULL || size == 0) {
        return 0;
    }
    if (io->file != NULL) {
        return fread(ptr, 1, size, io->file);
    }
    if (io->at >= io->size) {
        return 0;
    }
    const size_t n = io->at + size <= io->size ? size : io->size - io->at;
    memcpy(ptr, io->mem + io->at, n);
    io->at += n;
    return n;
}

SDL_bool SDL_CloseIO(SDL_IOStream *io)
{
    if (io == NULL) {
        return SDL_FALSE;
    }
    if (io->file != NULL) {
        fclose(io->file);
    }
    free(io);
    return SDL_TRUE;
}

SDL_Surface *SDL_LoadPNG_IO(SDL_IOStream *src, SDL_bool close_src)
{
    SDL_Surface *surface = NULL;
    uint8_t *png;
    if (src == NULL || src->size == 0) {
        if (close_src) {
            SDL_CloseIO(src);
        }
        return NULL;
    }
    png = (uint8_t *)malloc(src->size);
    if (png != NULL && SDL_ReadIO(src, png, src->size) == src->size) {
        int w = 0, h = 0;
        const char *error = NULL;
        uint8_t *rgba = khdays_png_read_memory(png, (int)src->size, &w, &h, &error);
        if (rgba != NULL) {
            surface = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32, rgba, w * 4);
            if (surface != NULL) {
                surface->reserved = rgba; /* owned: freed with the surface */
            } else {
                khdays_png_free(rgba);
            }
        } else if (error != NULL) {
            log_present("screens: a PNG would not read: %s", error);
        }
    }
    free(png);
    if (close_src) {
        SDL_CloseIO(src);
    }
    return surface;
}

/* ---- The small helpers ---------------------------------------------------------------------------- */

char *SDL_iconv_string(const char *tocode, const char *fromcode, const char *text, size_t len)
{
    /* the one conversion the screens ask (the chapters' names): UTF-8 to UTF-16LE, NUL-ended */
    if (strcmp(tocode, "UTF-16LE") == 0 && strcmp(fromcode, "UTF-8") == 0) {
        size_t out = 0;
        char *buffer;
        if (len == 0) {
            len = strlen(text);
        }
        buffer = (char *)calloc(len * 2u + 2u, 1u);
        if (buffer == NULL) {
            return NULL;
        }
        for (size_t k = 0; k < len;) {
            unsigned code = (unsigned char)text[k];
            size_t extra = code >= 0xF0u ? 4u : code >= 0xE0u ? 3u : code >= 0xC0u ? 2u : 1u;
            if (k + extra > len) {
                break;
            }
            if (extra == 1) {
                code &= 0x7Fu;
            } else if (extra == 2) {
                code = (code & 0x1Fu) << 6 | ((unsigned char)text[k + 1] & 0x3Fu);
            } else if (extra == 3) {
                code = (code & 0xFu) << 12 | ((unsigned char)text[k + 1] & 0x3Fu) << 6 |
                       ((unsigned char)text[k + 2] & 0x3Fu);
            } else {
                code = (code & 0x7u) << 18 | ((unsigned char)text[k + 1] & 0x3Fu) << 12 |
                       ((unsigned char)text[k + 2] & 0x3Fu) << 6 |
                       ((unsigned char)text[k + 3] & 0x3Fu);
            }
            k += extra;
            if (code > 0xFFFFu) {
                code -= 0x10000u;
                buffer[out++] = (char)((code & 0x3FFu) | 0xD800u);
                buffer[out++] = (char)(((code >> 10) & 0x3FFu) | 0xDC00u);
            } else {
                buffer[out++] = (char)(code & 0xFFu);
                buffer[out++] = (char)(code >> 8);
            }
        }
        return buffer;
    }
    return SDL_strdup(text); /* anything else: a copy, as iconv's own last resort */
}

void SDL_LockSpinlock(int *spinlock)
{
    for (;;) {
        int expected = 0;
        if (__atomic_compare_exchange_n(spinlock, &expected, 1, 0, __ATOMIC_ACQUIRE,
                                        __ATOMIC_ACQUIRE)) {
            return;
        }
    }
}

void SDL_UnlockSpinlock(int *spinlock)
{
    __atomic_store_n(spinlock, 0, __ATOMIC_RELEASE);
}

int SDL_sscanf(const char *text, const char *fmt, ...)
{
    va_list args;
    int out;
    va_start(args, fmt);
    out = vsscanf(text, fmt, args);
    va_end(args);
    return out;
}

void *SDL_malloc(size_t size)
{
    return malloc(size);
}

void *SDL_realloc(void *mem, size_t size)
{
    return realloc(mem, size);
}

char *SDL_strdup(const char *text)
{
    const size_t length = strlen(text) + 1u;
    char *copy = (char *)SDL_malloc(length);
    if (copy != NULL) {
        memcpy(copy, text, length);
    }
    return copy;
}

size_t SDL_strlen(const char *text)
{
    return strlen(text);
}

int SDL_strncmp(const char *a, const char *b, size_t length)
{
    return strncmp(a, b, length);
}

char *SDL_strtok_r(char *text, const char *delim, char **rest)
{
    return strtok_r(text, delim, rest);
}

float SDL_fabsf(float x)
{
    return fabsf(x);
}

double SDL_fabs(double x)
{
    return fabs(x);
}

double SDL_floor(double x)
{
    return floor(x);
}

float SDL_cosf(float x)
{
    return cosf(x);
}

float SDL_sinf(float x)
{
    return sinf(x);
}

float SDL_roundf(float x)
{
    return roundf(x);
}

float SDL_floorf(float x)
{
    return floorf(x);
}

float SDL_ceilf(float x)
{
    return ceilf(x);
}

int SDL_min(int a, int b)
{
    return a < b ? a : b;
}

int SDL_max(int a, int b)
{
    return a > b ? a : b;
}

} /* extern "C" */
