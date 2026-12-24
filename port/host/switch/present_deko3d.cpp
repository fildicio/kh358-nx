/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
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
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <pthread.h>

#include "../render/two_screens.h"
#include "screens_deko3d.h"
#include "switch_sys.h"
#include "frame_gen_switch.h"
#include "present_vert_dksh.h"
#include "present_frag_dksh.h"
#include "present_easu_frag_dksh.h"
#include "present_fsr_mask_frag_dksh.h"
#include "present_movie_frag_dksh.h"

/* runtime/mods/textures.c: its replacement blocks must still be the zeroes BSS left them when
 * the display comes up -- one console run met junk in the first at its first texture, so the
 * boot log says what it sees here, before the game's own code has run. */
extern "C" const void *khdays_textures_blocks_probe(int k);
extern "C" int khdays_switch_fsr_mask_on(void);        /* compose2d_deko3d.c: fsr_mask's own way this frame (ab) */
extern "C" int khdays_onescreen_nx_picture_marks(void); /* onescreen_deko3d.c: the picture pass marked its texels */

/* host/switch/window_switch.c: the one-screen mode (khdays_present_frame_side's overlay gate) */
extern "C" int khdays_present_one_picture(void);
/* runtime/menus/savelist.c: the title's load list is the port's page to draw whole */
extern "C" int khdays_savelist_title_load_page(void);
/* runtime/menus/savelist.c: that list in the picture being presented -- the page or, while the
 * page cannot draw, a black cover over the game's own DS list (title-load-flash2) */
extern "C" int khdays_savelist_title_load_in_picture(void);
extern "C" int khdays_overhaul_camp_ahead_due(void); /* overhaul_camp_screen.c */

namespace {

constexpr unsigned NumFramebuffers = 2;
constexpr unsigned NumStaging = 3; /* the GPU may still be reading one while another is filled */
constexpr unsigned ScreenW = 256, ScreenH = 192;
constexpr unsigned PictureMaxW = 768; /* the one-screen picture's widest (KHDAYS_GPU2D_MAX_COLUMNS) */
constexpr unsigned MovieMaxW = 1280, MovieMaxH = 720; /* the HD videos are all 720p (movie_hd_switch.c) */
constexpr unsigned ScreenBytes = ScreenW * ScreenH * 4;
/* a staging slot holds either the two screens (or the one picture) or a movie's NV12 frame: its
 * luma rows `pitch` bytes apart (up to a little past the width) and chroma half height, so 2 bytes
 * a pixel leaves room for any pitch the decoder keeps */
constexpr unsigned StagingBytes = MovieMaxW * MovieMaxH * 2;
constexpr unsigned PerFrameCmdSize = 0x80000; /* a frame's own list: the picture's draws and the overlay screens' too. 20 Dec, hardware: 128 KB ran out in Mission Mode's character select (its rounded panels are many scissored draws) and deko3d aborted (2359-0003, requestCmdMem); 512 KB */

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
    dk::UniqueMemBlock stamps;      /* the GPU's timestamps for present_one_gpu's draws */
    dk::Image framebuffers[NumFramebuffers];
    DkCmdList framebuffer_lists[NumFramebuffers];
    dk::UniqueSwapchain swapchain;
    dk::Image screens[2]; /* the DS's two screens, 256x192 BGRA8 */
    dk::Image picture;   /* the one-screen picture, up to PictureMaxW x 192 BGRA8 */
    dk::Image backdrop;   /* 1x1 black, behind them */
    dk::Image movie_luma, movie_chroma; /* the HD video's NV12 planes (khdays_present_movie), kept */
    dk::Fence fences[NumStaging] = {};
    dk::Shader vertex, fragment;
    dk::Shader easu; /* settings.ini upscale = fsr: FSR 1's EASU grows the GPU's picture */
    dk::Shader fsr_mask; /* settings.ini fsr_mask: EASU (+light RCAS) on the 3D's marked texels, bilinear on the rest */
    dk::Shader movie_frag; /* the HD video's: its NV12 planes to RGB, its fade (present_movie.frag) */
    bool easu_said = false;
    uint32_t width = 1280, height = 720;
    bool big = false; /* hd_picture: 1080p framebuffers, cropped to 720p handheld (follow_mode) */
    const DkImage *gpu_pictures[5] = {}; /* what descriptors 4, 5 and 8 view (4 and 5: khdays_present_one_gpu's, 8: frame_gen's) */
    /* the HD video on screen now (khdays_present_movie): its kept picture's shape and the overlays'
     * clock (screens_deko3d.cpp draws its subtitles and pause over it) */
    bool movie_on = false;
    int movie_w = 0, movie_h = 0;
    float movie_level = 1.0f;
    double movie_time = 0.0, movie_fps = 0.0;
    unsigned staging_next = 0;
    unsigned frames = 0; /* presented; every so often one line of it reaches the SD */
    uint64_t stage_total[4], stage_max[4]; /* each stage's cost, since the SD's last report of it */
    double draw_ms = 0.0;     /* the GPU's own time for present_one_gpu's draws (its timestamp reports, 614.4 MHz ticks) */
    unsigned draw_timed = 0;  /* the draws of it that could be read, both stamps: since the last report */
    uint64_t stamp_read[NumStaging] = {}; /* each slot's start stamp, the last one read: the slot's CPU paths leave
                                           * the stamps of its last GPU draw in place */
    /* FSRMASK: the picture draw's GPU ms by the way it grew (the fsr_mask line's on vs off pair), and each
     * staging slot's way -- the stamps are read a staging ring after the draw that wrote them */
    double grow_ms[2] = {};
    unsigned grow_n[2] = {};
    unsigned grow_masked[NumStaging] = {};
    bool fsr_mask_said = false;
    bool ready = false;
};

Present present;

/* present60 (job 8): the last finished one-screen picture kept, re-shown on each display VBlank no new picture
 * reached (khdays_present_again) -- frame doubling, so the swapchain and pacing run at 60 with no visual change.
 * The GPU path keeps only where its picture is (the image, its slot and its `done` fence: the one-screen pass
 * waits on that fence before drawing into the slot again, so a re-present re-signals it); the CPU path, its
 * pixels. The two-screen and video paths drop the kept picture: they are never re-shown. */
enum { KeptNone, KeptCpu, KeptGpu };
static uint8_t present_kept[PictureMaxW * ScreenH * 4];
static struct {
    int kind;
    int columns;
    const DkImage *image;
    int image_w, image_h, slot, scale;
    DkFence *ready, *done;
    bool pending; /* a new GPU picture waiting for the next display VBlank */
    bool clip_on;
    float clip[4];
    bool again; /* a re-present in progress: what it shows is not a new picture to keep */
    uint64_t last_tick; /* the last present's, of any kind */
    bool vsync_tried, vsync_ok;
    Event vsync;
    unsigned vblanks, real, repeats, skipped;
    unsigned busy; /* VBlanks put off: the GPU still held every staging area */
    bool busy_noted;
    unsigned waited; /* presents whose CPU waited for the GPU to free a staging area */
    double longest_ms;
} p60;

/* frame_gen (frame_gen_switch.h): the real picture owed a showing (its generated frame took the gap
 * slot, its `done` fence waits for the gap that shows it) and whether a gap ran since the last real
 * (the game slower than the display: a frame to fill between two reals) */
static DkFence *fg_owed_done;
static int fg_gap;

/* The staging area's last list is over before the CPU writes its commands, stamps and overlay again. The queue's
 * own waitFence only makes the GPU wait: the CPU then rewrote a list still queued behind a slow picture (present60's
 * flicker in heavy scenes, the stamps' "(N read)" under 120). */
static void staging_wait(unsigned staging)
{
    if (present.fences[staging].wait(0) != DkResult_Success) {
        ++p60.waited;
        present.fences[staging].wait();
    }
}

/* Any present: the gap since the one before (the pacing log's longest), and a real picture counted. */
static void p60_note_present(void)
{
    const uint64_t now = armGetSystemTick();
    if (p60.last_tick != 0) {
        const double gap = (double)armTicksToNs(now - p60.last_tick) / 1.0e6;
        if (gap > p60.longest_ms) {
            p60.longest_ms = gap;
        }
    }
    p60.last_tick = now;
    if (!p60.again) {
        ++p60.real;
    }
}

/* Whether a line reached the card's file that the card has not been told of. */
static std::atomic<bool> log_dirty{false};

/* The lines of present.log and the card. The SD is the one place this port's words reliably
 * reach: a release deko3d drops the DK_WARNING lines that carry a GPU fault's reason, and the game
 * run from its shortcut has no console for stderr either. A line used to open the file, write
 * itself and close it on its caller's thread -- the game's thread mid-frame, the window's between
 * two presents -- and each was a wait as long as the card took (24 Nov: a line a second asked of
 * the game's thread in the new game, the file system committed twice a second under it). Now a
 * line only lands in the ring below, and the committer's thread (window_switch.c) writes the ring
 * to the file and tells the card: no thread that runs the game or the screen waits on the card.
 * Until that thread is up -- and if it never comes -- a line writes itself, as every line did. */
namespace {

constexpr unsigned kLogLines = 96;  /* lines that may wait; past these the oldest gives way */
constexpr unsigned kLogBytes = 512; /* a line's room, its end mark included (hd_deko3d.c's stats line is ~470) */
constexpr uint64_t kCommitNs = 450000000ull; /* the card is told at most twice a second */
char log_ring[kLogLines][kLogBytes];
char log_take[kLogLines][kLogBytes]; /* the writer's copy of the waiting lines */
unsigned log_next;  /* the next line's slot */
unsigned log_count; /* lines waiting, the oldest first */
unsigned log_dropped;
pthread_mutex_t log_lock = PTHREAD_MUTEX_INITIALIZER;      /* the ring's */
pthread_mutex_t log_file_lock = PTHREAD_MUTEX_INITIALIZER; /* the file's, and the card's */
bool log_async = false; /* the committer's thread is up: a line waits for it */
FILE *log_file = nullptr; /* open from the first line to the session's end */
uint64_t log_committed_at = 0;

/* One line to the file. */
void log_line(const char *line)
{
    if (log_file == nullptr) {
        log_file = fopen("sdmc:/switch/khdays/present.log", "a");
        if (log_file == nullptr) {
            static bool told;
            if (!told) {
                told = true;
                fprintf(stderr, "present: present.log would not open on the card\n");
            }
            return;
        }
    }
    fputs(line, log_file);
    fputc('\n', log_file);
    log_dirty.store(true);
}

} // namespace

/* extern "C" that the portable C files can report through it too. */
extern "C" void log_present(const char *format, ...)
{
    va_list args;

    va_start(args, format);
    vfprintf(stderr, format, args);
    va_end(args);
    fputc('\n', stderr);

    if (!log_async) {
        if (FILE *log = fopen("sdmc:/switch/khdays/present.log", "a")) {
            va_start(args, format);
            vfprintf(log, format, args);
            va_end(args);
            fputc('\n', log);
            fclose(log);
            log_dirty.store(true);
        }
        return;
    }
    va_start(args, format);
    pthread_mutex_lock(&log_lock);
    vsnprintf(log_ring[log_next], kLogBytes, format, args);
    va_end(args);
    log_next = (log_next + 1) % kLogLines;
    if (log_count < kLogLines) {
        ++log_count;
    } else {
        ++log_dropped; /* the oldest line's slot is the one this took */
    }
    pthread_mutex_unlock(&log_lock);
}

/* A step of the start-up, on the card before the step runs: a start that stops at a black screen (25 Dec) names where.
 * The lines before the committer's thread are written but not committed, so a frozen start lost its last ones. */
extern "C" void khdays_boot_step(const char *step)
{
    static uint64_t began, last;
    const uint64_t now = armGetSystemTick();
    if (began == 0) {
        began = last = now;
    }
    log_present("boot: %s (%.2f s in, the step before took %.2f s)", step, armTicksToNs(now - began) / 1e9,
                armTicksToNs(now - last) / 1e9);
    khdays_present_log_commit(1);
    last = armGetSystemTick();
}

/* The committer's thread is up (window_switch.c): from now a line waits for it. */
extern "C" void khdays_present_log_async(int on)
{
    log_async = on != 0;
}

/* The waiting lines to the file, and the card told of them (fsdevCommitDevice: the console keeps
 * what was written in its cache until something commits the file system -- a game that freezes and
 * is switched off by its button takes the whole session's log with it otherwise). The lines go to
 * the file each call; the card is told when `force` is not 0, or at most twice a second otherwise,
 * so the game's own reads of the card wait on a commit as seldom as may be. Returns 1 when the
 * card was told. */
extern "C" int khdays_present_log_commit(int force)
{
    unsigned taken = 0, dropped = 0;
    int committed = 0;

    pthread_mutex_lock(&log_file_lock);
    pthread_mutex_lock(&log_lock);
    for (; taken < log_count; ++taken) {
        memcpy(log_take[taken], log_ring[(log_next + kLogLines - log_count + taken) % kLogLines], kLogBytes);
    }
    log_count = 0;
    dropped = log_dropped;
    log_dropped = 0;
    pthread_mutex_unlock(&log_lock);
    for (unsigned i = 0; i < taken; ++i) {
        log_line(log_take[i]);
    }
    if (dropped != 0) {
        char line[kLogBytes];
        snprintf(line, sizeof(line), "present: %u lines came faster than the card and were dropped", dropped);
        log_line(line);
    }
    if (log_file != nullptr) {
        fflush(log_file);
    }
    if (log_dirty.load() && (force || armTicksToNs(armGetSystemTick() - log_committed_at) >= kCommitNs)) {
        log_committed_at = armGetSystemTick();
        log_dirty.store(false);
        if (fsdevCommitDevice("sdmc") != 0) {
            static bool told;
            if (!told) {
                told = true;
                log_line("present: the card's file system would not commit present.log");
                if (log_file != nullptr) {
                    fflush(log_file);
                }
            }
        }
        committed = 1;
    }
    pthread_mutex_unlock(&log_file_lock);
    return committed;
}

/* Everything the data pool holds, by its offset in it. */
constexpr uint32_t kStagingOffset = 0;
constexpr uint32_t kVerticesOffset = kStagingOffset + NumStaging * StagingBytes;
/* the vertices, one block per staging slot: the GPU may still be drawing one frame's (frame_gen's
 * generated frame waits behind its compute) while the next frame's UVs are written */
constexpr uint32_t kVertexBlock = (sizeof(Vertex) * 18 + 0x1f) & ~0x1fu;
constexpr uint32_t kDescriptorsOffset = kVerticesOffset + NumStaging * kVertexBlock;
/* the screens, the backdrop, the picture, then the GPU's two pictures, the movie's luma and chroma,
 * and frame_gen's generated frame (slot 4: kept for the run like the pictures, so its descriptor is
 * written once); the samplers: nearest, linear */
constexpr uint32_t kDescriptors = 9;
constexpr uint32_t kSamplerOffset = kDescriptorsOffset + kDescriptors * DK_IMAGE_DESCRIPTOR_ALIGNMENT;
/* EASU's uniforms (present_easu.frag.glsl): the picture's used texels, pushed in each frame's list */
constexpr uint32_t kUniformOffset =
    (kSamplerOffset + 2 * DK_SAMPLER_DESCRIPTOR_ALIGNMENT + DK_UNIFORM_BUF_ALIGNMENT - 1) & ~(DK_UNIFORM_BUF_ALIGNMENT - 1);
constexpr uint32_t kUniformSize = DK_UNIFORM_BUF_ALIGNMENT;
/* the HD video's fade (present_movie.frag.glsl), one per staging slot: the GPU may still be reading
 * one frame's while the next is recorded */
constexpr uint32_t kMovieUniformOffset = kUniformOffset + kUniformSize;
constexpr uint32_t kMovieUniformSize = DK_UNIFORM_BUF_ALIGNMENT;
/* the GPU's own time for present_one_gpu's draws (khdays_present_one_gpu): {value, timestamp} reports, a start and an
 * end for each staging slot's command memory, in the stamps block below (GPU-uncached, as the others' stamps: the CPU
 * reads them once that slot's fence is signalled) */
constexpr uint32_t kStampBytes = 32;
constexpr uint32_t kCmdmemStaticOffset = (kMovieUniformOffset + NumStaging * kMovieUniformSize + 0xfff) & ~0xfffu;
constexpr uint32_t kCmdmemFrameOffset = kCmdmemStaticOffset + PerFrameCmdSize;
constexpr uint32_t kDataPoolSize = kCmdmemFrameOffset + NumStaging * PerFrameCmdSize;

/* The two screens shown side by side (the one-screen rule's SIDE_BY_SIDE: a menu on both), not stacked. */
int side_by_side;

/* The picture's pieces in display pixels: the DS's pair, kept whole and centred. */
void picture_rects(float rects[3][4])
{
    const KhdaysTwoScreensLayout layout = khdays_two_screens_layout(side_by_side, 256, 256.0f, 256.0f);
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

/* The one-screen picture's piece in display pixels: its `columns` x 192 content kept whole and
 * centred (the image holds up to PictureMaxW columns; the quad samples only the content's). */
void picture_one_rect(float rect[4], int columns)
{
    const float scale = present.width / (float)columns < present.height / (float)ScreenH
                            ? present.width / (float)columns
                            : present.height / (float)ScreenH;
    rect[0] = ((float)present.width - columns * scale) / 2.0f;
    rect[1] = ((float)present.height - ScreenH * scale) / 2.0f;
    rect[2] = columns * scale;
    rect[3] = ScreenH * scale;
}

} // namespace

/* The last presented frame's own shape: 0 while (and after) the two screens were presented, else the
 * one-screen picture's columns. The touch panel's window rect (khdays_present_screen_rect) hangs
 * off it, so it must say what is actually on the window now. */
static int one_columns;

int khdays_present_width(void)
{
    return (int)present.width;
}

int khdays_present_height(void)
{
    return (int)present.height;
}

/* The device, for raster3d_deko3d.c's own queue (NULL before khdays_present_init). */
extern "C" DkDevice khdays_present_device(void)
{
    return present.device;
}

/* The mem: report's gpu pools (memory_switch.c's consumers line, evidence/PLAN.md's step 0): what
 * the named deko3d memory blocks hold together -- the swapchain's images, the staging/vertices/
 * descriptors/commands, the two .dksh modules and the GPU timestamps. The HD texture
 * replacements and the pictures' own blocks are not here (they have no counter yet). */
extern "C" unsigned long long khdays_present_pools_bytes(void)
{
    unsigned long long bytes = 0;
    if (present.pool_images)
        bytes += present.pool_images.getSize();
    if (present.pool_data)
        bytes += present.pool_data.getSize();
    if (present.pool_code)
        bytes += present.pool_code.getSize();
    if (present.stamps)
        bytes += present.stamps.getSize();
    return bytes;
}

/* FSRMASK: the picture draws' GPU ms by the way they grew since the last take (the fsr_mask window line's
 * on vs off pair), each mean's count with it; cleared for the next window. */
extern "C" void khdays_present_fsr_mask_take(double *on_ms, double *off_ms, unsigned *on_n, unsigned *off_n)
{
    *on_ms = present.grow_ms[1];
    *off_ms = present.grow_ms[0];
    *on_n = present.grow_n[1];
    *off_n = present.grow_n[0];
    present.grow_ms[0] = present.grow_ms[1] = 0.0;
    present.grow_n[0] = present.grow_n[1] = 0u;
}

void khdays_present_screen_rect(int screen, int *x, int *y, int *w, int *h)
{
    /* One screen: the window holds the composed picture, not the two screens, and the touch panel
     * maps through this (window_switch.c): what the player can tap is the picture's middle 256 of
     * its `columns` -- the DS's own width, where the rule draws the screens' 2D (the sides are the
     * 3D's widened columns). The rect of that slice, in display pixels. */
    if (one_columns > 0) {
        float rect[4];
        picture_one_rect(rect, one_columns);
        rect[0] += rect[2] * (float)(one_columns - ScreenW) / (2.0f * (float)one_columns);
        rect[2] *= (float)ScreenW / (float)one_columns;
        *x = (int)rect[0];
        *y = (int)rect[1];
        *w = (int)rect[2];
        *h = (int)rect[3];
        return;
    }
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

/* With the 1080p framebuffers (hd_picture): the console's mode followed, docked showing all of them and
 * handheld their top-left 1280x720 (the swapchain's crop), everything drawn in that part. */
static void follow_mode(void)
{
    static bool cropped;
    if (!present.big) {
        return;
    }
    const bool docked = appletGetOperationMode() == AppletOperationMode_Console;
    const uint32_t w = docked ? 1920u : 1280u, h = docked ? 1080u : 720u;
    if (cropped && w == present.width && h == present.height) {
        return;
    }
    present.swapchain.setCrop(0, 0, (int32_t)w, (int32_t)h);
    present.width = w;
    present.height = h;
    cropped = true;
    log_present("present: %s, the picture drawn at %ux%u", docked ? "docked" : "handheld", w, h);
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

    /* stdout kept on the card, a line at a time: deko3d_patched's own words go there (a gpfifo append or
     * a channel kickoff retried, the per-second gpfifo counts -- third-party/deko3d/PATCHES.md); nothing
     * else in the port prints to stdout but the KH2 AI tools. */
    if (FILE *kept = freopen("sdmc:/switch/khdays/logs/stdout.log", "w", stdout)) {
        setvbuf(stdout, nullptr, _IOLBF, 1024);
    }
    present.device = dk::DeviceMaker{}.create();
    /* frame_gen dispatches its compute passes on this queue: a graphics-only queue has no compute engine set up */
    present.queue = dk::QueueMaker{present.device}
                        .setFlags(khdays_switch_settings()->present60 && khdays_switch_settings()->frame_gen
                                      ? DkQueueFlags_Graphics | DkQueueFlags_Compute
                                      : DkQueueFlags_Graphics)
                        .create();
    present.cmdbuf = dk::CmdBufMaker{present.device}.create();
    present.static_cmdbuf = dk::CmdBufMaker{present.device}.create();
    if (khdays_switch_settings()->hd_picture && R_SUCCEEDED(nwindowSetDimensions(window, 1920, 1080))) {
        /* docked's own 1080p: the framebuffers that big, handheld showing their top-left 720p (follow_mode) */
        present.big = true;
        width = 1920;
        height = 1080;
    } else if (R_FAILED(nwindowGetDimensions(window, &width, &height)) || width == 0 || height == 0) {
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
    /* The GPU's timestamps for present_one_gpu's draws: one 32-byte pair per staging slot. As the others' stamps
     * (onescreen's nx.stamps): the GPU writes them uncached, the CPU reads them after its fence. */
    present.stamps = dk::MemBlockMaker{present.device, DK_MEMBLOCK_ALIGNMENT}
                         .setFlags(DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuUncached)
                         .create();
    /* The static lists' command memory is never given back and never cleared (a clear destroys
     * the lists a cmdbuf made), so it has its own slice of the data pool. */
    present.static_cmdbuf.addMemory(present.pool_data, kCmdmemStaticOffset, PerFrameCmdSize);
    if (!load_shader(present_vert_dksh, present_vert_dksh_size, present.vertex, code_offset) ||
        !load_shader(present_frag_dksh, present_frag_dksh_size, present.fragment, code_offset) ||
        !load_shader(present_easu_frag_dksh, present_easu_frag_dksh_size, present.easu, code_offset) ||
        !load_shader(present_fsr_mask_frag_dksh, present_fsr_mask_frag_dksh_size, present.fsr_mask, code_offset) ||
        !load_shader(present_movie_frag_dksh, present_movie_frag_dksh_size, present.movie_frag, code_offset)) {
        fprintf(stderr, "present: a shader module would not load\n");
        return 0;
    }

    /* the image pool: the two screens, the one-screen picture, the backdrop, then the swapchain's
     * images, each at its layout's own size and alignment. The pool is made after every layout is
     * known and sized for all of it: the window's framebuffers are the most of it (7.4 MB handheld,
     * 16.6 MB docked), and a pool too small aborts in dkImageInitialize when the images run off its
     * end. */
    dk::ImageLayout layout_screen, layout_picture, layout_backdrop, layout_framebuffer;
    dk::ImageLayout layout_movie_luma, layout_movie_chroma;
    {
        dk::ImageLayoutMaker{present.device}
            .setFormat(DkImageFormat_BGRA8_Unorm)
            .setDimensions(ScreenW, ScreenH)
            .initialize(layout_screen);
        dk::ImageLayoutMaker{present.device}
            .setFormat(DkImageFormat_BGRA8_Unorm)
            .setDimensions(PictureMaxW, ScreenH)
            .initialize(layout_picture);
        dk::ImageLayoutMaker{present.device}
            .setFormat(DkImageFormat_BGRA8_Unorm)
            .setDimensions(1, 1)
            .initialize(layout_backdrop);
        /* the HD video's NV12 planes (khdays_present_movie): the luma at the videos' own 1280x720
         * (all are 720p), the chroma half each way (RG8: two bytes a texel) */
        dk::ImageLayoutMaker{present.device}
            .setFormat(DkImageFormat_R8_Unorm)
            .setDimensions(MovieMaxW, MovieMaxH)
            .initialize(layout_movie_luma);
        dk::ImageLayoutMaker{present.device}
            .setFormat(DkImageFormat_RG8_Unorm)
            .setDimensions(MovieMaxW / 2, MovieMaxH / 2)
            .initialize(layout_movie_chroma);
        dk::ImageLayoutMaker{present.device}
            .setFlags(DkImageFlags_UsageRender | DkImageFlags_UsagePresent | DkImageFlags_HwCompression)
            .setFormat(DkImageFormat_RGBA8_Unorm)
            .setDimensions(width, height)
            .initialize(layout_framebuffer);
    }
    uint32_t at = 0;
    const auto place = [&at](const dk::ImageLayout &layout) {
        at = (at + layout.getAlignment() - 1) & ~(layout.getAlignment() - 1);
        const uint32_t offset = at;
        at += (uint32_t)layout.getSize();
        return offset;
    };
    const uint32_t screens_at[2] = {place(layout_screen), place(layout_screen)};
    const uint32_t picture_at = place(layout_picture);
    const uint32_t backdrop_at = place(layout_backdrop);
    const uint32_t movie_luma_at = place(layout_movie_luma);
    const uint32_t movie_chroma_at = place(layout_movie_chroma);
    uint32_t framebuffers_at[NumFramebuffers];
    for (unsigned i = 0; i < NumFramebuffers; ++i) {
        framebuffers_at[i] = place(layout_framebuffer);
    }
    present.pool_images = dk::MemBlockMaker{present.device,
                                            (at + DK_MEMBLOCK_ALIGNMENT - 1) & ~(DK_MEMBLOCK_ALIGNMENT - 1)}
                              .setFlags(DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image)
                              .create();

    /* the two screens, the one-screen picture and the backdrop, sampled */
    for (int s = 0; s < 2; ++s) {
        present.screens[s].initialize(layout_screen, present.pool_images, screens_at[s]);
    }
    present.picture.initialize(layout_picture, present.pool_images, picture_at);
    present.backdrop.initialize(layout_backdrop, present.pool_images, backdrop_at);
    present.movie_luma.initialize(layout_movie_luma, present.pool_images, movie_luma_at);
    present.movie_chroma.initialize(layout_movie_chroma, present.pool_images, movie_chroma_at);

    /* the swapchain's images, each with a list that binds it */
    {
        const DkImage *images[NumFramebuffers];
        for (unsigned i = 0; i < NumFramebuffers; ++i) {
            present.framebuffers[i].initialize(layout_framebuffer, present.pool_images, framebuffers_at[i]);
            dk::ImageView color_target{present.framebuffers[i]};
            present.static_cmdbuf.bindRenderTargets(&color_target);
            present.framebuffer_lists[i] = present.static_cmdbuf.finishList();
            images[i] = &present.framebuffers[i];
        }
        present.swapchain =
            dk::SwapchainMaker{present.device, nwindowGetDefault(), images, NumFramebuffers}.create();
    }

    /* the descriptors: the two screens, the backdrop, the one-screen picture, one sampler */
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
        {
            dk::ImageView view{present.picture};
            ((dk::ImageDescriptor *)at)->initialize(view, false, false);
            at += DK_IMAGE_DESCRIPTOR_ALIGNMENT;
        }
        /* the HD video's NV12 planes (khdays_present_movie): descriptors 6 and 7 (4 and 5 are the
         * GPU pictures', written the same lazy way in khdays_present_one_gpu) */
        at = (uint8_t *)present.pool_data.getCpuAddr() + kDescriptorsOffset + 6 * DK_IMAGE_DESCRIPTOR_ALIGNMENT;
        {
            dk::ImageView view{present.movie_luma};
            ((dk::ImageDescriptor *)at)->initialize(view, false, false);
            at += DK_IMAGE_DESCRIPTOR_ALIGNMENT;
        }
        {
            dk::ImageView view{present.movie_chroma};
            ((dk::ImageDescriptor *)at)->initialize(view, false, false);
            at += DK_IMAGE_DESCRIPTOR_ALIGNMENT;
        }
        /* Nearest: everything drawn here is DS-resolution texels stretched to the window, and linear
         * only smears them (24 Nov's verdict: "everything looks blurry"). Crisp pixels instead. */
        sampler.setFilter(DkFilter_Nearest, DkFilter_Nearest);
        sampler.setWrapMode(DkWrapMode_ClampToEdge, DkWrapMode_ClampToEdge, DkWrapMode_ClampToEdge);
        sampler_descriptor = (dk::SamplerDescriptor *)((uint8_t *)present.pool_data.getCpuAddr() + kSamplerOffset);
        sampler_descriptor->initialize(sampler);
        /* the GPU's picture, already near the display's size: linear evens out the last step to it */
        sampler.setFilter(DkFilter_Linear, DkFilter_Linear);
        ((dk::SamplerDescriptor *)((uint8_t *)present.pool_data.getCpuAddr() + kSamplerOffset +
                                   DK_SAMPLER_DESCRIPTOR_ALIGNMENT))
            ->initialize(sampler);
    }

    /* the vertices, the backdrop's black pixel, then both are made real on the GPU */
    for (unsigned i = 0; i < NumStaging; ++i) {
        vertices = (Vertex *)((uint8_t *)present.pool_data.getCpuAddr() + kVerticesOffset + i * kVertexBlock);
        build_vertices(vertices);
    }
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
    /* The staging upload's source address must be asked for as the whole 64 bits a GPU address
     * is (a truncated one reads another page, and the queue faults); the pools' addresses here
     * show what the console's own allocator handed out, truncation or not. */
    log_present("present: %ux%u, gpu: data 0x%llx, images 0x%llx, code 0x%llx",
                present.width, present.height,
                (unsigned long long)present.pool_data.getGpuAddr(),
                (unsigned long long)present.pool_images.getGpuAddr(),
                (unsigned long long)present.pool_code.getGpuAddr());
    log_present("present: blocks0 %p, blocks1 %p", khdays_textures_blocks_probe(0),
                khdays_textures_blocks_probe(1));
    present.ready = true;
    return 1;
}

void khdays_present_stop(void)
{
    if (!present.ready) {
        return;
    }
    present.queue.waitIdle();
    if (p60.vsync_ok) {
        eventClose(&p60.vsync); /* only the event: the display stays open for __nx_win_exit to close (job 1) */
        p60.vsync_ok = false;
    }
}

void khdays_present_frame(const void *upper, const void *lower)
{
    khdays_present_frame_side(upper, lower, 0);
}

void khdays_present_frame_side(const void *upper, const void *lower, int side)
{
    const unsigned staging = present.staging_next;
    uint8_t *slot;
    int image;
    if (!present.ready) {
        return;
    }
    side_by_side = side != 0;
    follow_mode();
    p60.kind = KeptNone; /* the two screens: nothing for present60 to re-show */
    p60.pending = false;
    p60_note_present();
    one_columns = 0; /* the two screens again: their rects are what the touch panel maps through */
    present.movie_on = false; /* no video on screen: the overlays' hook draws nothing over this */
    /* a fault's own report is the next present's abort, which would take this line with it --
     * asked for here, it is on the SD first */
    if (present.queue.isInErrorState()) {
        log_present("present: the queue is in its error state at frame %u", present.frames);
    }
    present.staging_next = (staging + 1) % NumStaging;
    uint64_t stage_tick = armGetSystemTick();
    uint64_t stage_ns[4]; /* fence, acquire, build, put: the window thread's cost of a frame */
    /* the GPU is past this slot's last use, or has never touched it (the fences start signalled) */
    staging_wait(staging);
    /* the quads at the display's size now (khdays_present_one rewrites the first two), in this slot's
     * block once the GPU is past its last use */
    build_vertices((Vertex *)((uint8_t *)present.pool_data.getCpuAddr() + kVerticesOffset + staging * kVertexBlock));
    stage_ns[0] = armTicksToNs(armGetSystemTick() - stage_tick);
    stage_tick = armGetSystemTick();
    slot = (uint8_t *)present.pool_data.getCpuAddr() + kStagingOffset + staging * StagingBytes;
    memcpy(slot, upper, ScreenBytes);
    memcpy(slot + ScreenBytes, lower, ScreenBytes);

    image = present.queue.acquireImage(present.swapchain);
    stage_ns[1] = armTicksToNs(armGetSystemTick() - stage_tick);
    stage_tick = armGetSystemTick();
    present.queue.submitCommands(present.framebuffer_lists[image]);

    present.cmdbuf.clear();
    present.cmdbuf.addMemory(present.pool_data, kCmdmemFrameOffset + staging * PerFrameCmdSize,
                             PerFrameCmdSize);
    {
        /* the wrapper's defaults cull back faces with front faces counter-clockwise, and this
         * picture's quads are wound clockwise in clip space -- with every draw culled, the
         * freshly zeroed swapchain image presents as pure black. Culling off, as imgui-deko3d
         * sets it for its own mixed winding. */
        dk::RasterizerState rasterizer{};
        rasterizer.setCullMode(DkFace_None);
        dk::ColorState color{};
        dk::ColorWriteState color_write{};
        const DkResHandle backdrop_handle = dkMakeTextureHandle(2, 0);
        const DkResHandle screen_handles[2] = {dkMakeTextureHandle(0, 0), dkMakeTextureHandle(1, 0)};
        const DkGpuAddr staging_gpu = present.pool_data.getGpuAddr() + kStagingOffset +
                                       staging * StagingBytes;
        const DkShader *const shaders[2] = {&present.vertex, &present.fragment};
        dk::ImageView upper_view{present.screens[0]};
        dk::ImageView lower_view{present.screens[1]};
        present.cmdbuf.setViewports(0, {{0.0f, 0.0f, (float)present.width, (float)present.height, 0.0f, 1.0f}});
        present.cmdbuf.setScissors(0, {{0, 0, present.width, present.height}});
        present.cmdbuf.bindShaders(DkStageFlag_GraphicsMask, {2, shaders});
        present.cmdbuf.bindRasterizerState(rasterizer);
        present.cmdbuf.bindColorState(color);
        present.cmdbuf.bindColorWriteState(color_write);
        present.cmdbuf.bindVtxBuffer(0, present.pool_data.getGpuAddr() + kVerticesOffset + staging * kVertexBlock,
                                     sizeof(Vertex) * 18);
        present.cmdbuf.bindVtxAttribState({2, kVertexAttribs});
        present.cmdbuf.bindVtxBufferState({1, kVertexBuffers});
        present.cmdbuf.bindImageDescriptorSet(present.pool_data.getGpuAddr() + kDescriptorsOffset, 3);
        present.cmdbuf.bindSamplerDescriptorSet(present.pool_data.getGpuAddr() + kSamplerOffset, 1);

        /* the backdrop over what the last frame left (nothing here clears: deko3d 0.5.0's
         * dkCmdBufClear leaks control memory) */
        present.cmdbuf.bindTextures(DkStage_Fragment, 0, {1, &backdrop_handle});
        present.cmdbuf.draw(DkPrimitive_Triangles, 6, 1, 0, 0);

        /* both screens uploaded, then drawn, the upper first as the DS has them. Each quad binds its
         * own texture at the shader's one binding, 0 -- bound together at 0 and 1, the lower's
         * handle sat where the fragment shader never samples it, and both panes showed engine A's
         * screen (the two-uppers run of 23 Nov 2026) */
        present.cmdbuf.copyBufferToImage({staging_gpu, ScreenW * 4, ScreenH},
                                         upper_view, {0, 0, 0, ScreenW, ScreenH, 1}, 0);
        present.cmdbuf.copyBufferToImage({staging_gpu + ScreenBytes, ScreenW * 4, ScreenH},
                                         lower_view, {0, 0, 0, ScreenW, ScreenH, 1}, 0);
        present.cmdbuf.barrier(DkBarrier_Full, DkInvalidateFlags_Image);
        present.cmdbuf.bindTextures(DkStage_Fragment, 0, {1, &screen_handles[0]});
        present.cmdbuf.draw(DkPrimitive_Triangles, 6, 1, 6, 0);
        present.cmdbuf.bindTextures(DkStage_Fragment, 0, {1, &screen_handles[1]});
        present.cmdbuf.draw(DkPrimitive_Triangles, 6, 1, 12, 0);

        /* the port's title load list draws whole over the two screens (the save page's load look):
         * the overlay pass over this present too, only while that list is up (which needs
         * hd_save_list on) and the one-screen mode is on -- every other two-screen present is
         * exactly as before (TITLELOAD_REPORT.md). While the list is in the picture but the page
         * cannot draw yet, the pass draws a black cover over the game's own DS list instead
         * (title-load-flash2): the pass runs for the cover too. */
        if (khdays_present_one_picture() &&
            (khdays_savelist_title_load_page() || khdays_savelist_title_load_in_picture() ||
             khdays_overhaul_camp_ahead_due())) { /* the title making the page's textures ahead: nothing drawn */
            khdays_screens_overlay(present.device, present.queue, present.cmdbuf,
                                   present.framebuffers[image], staging);
        }
        present.queue.submitCommands(present.cmdbuf.finishList());
    }
    stage_ns[2] = armTicksToNs(armGetSystemTick() - stage_tick);
    stage_tick = armGetSystemTick();
    present.queue.signalFence(present.fences[staging], true); /* a signal alone does not submit */
    present.queue.flush();
    present.queue.presentImage(present.swapchain, image);
    stage_ns[3] = armTicksToNs(armGetSystemTick() - stage_tick);
    for (int i = 0; i < 4; ++i) {
        present.stage_total[i] += stage_ns[i];
        if (stage_ns[i] > present.stage_max[i]) {
            present.stage_max[i] = stage_ns[i];
        }
    }
    if (++present.frames % 120 == 0) {
        /* where the window thread's time went since the last line (each stage's average and its
         * worst, milliseconds) -- a present that takes a few of those is the screen's stall, and
         * whether the frame had anything in it: every 16th pixel of each screen that is not black,
         * a sampled count of the whole (all-black is zero, a lit title is thousands) */
        unsigned upper_lit = 0, lower_lit = 0;
        for (unsigned i = 0; i < ScreenW * ScreenH; i += 16) {
            upper_lit += ((const uint32_t *)upper)[i] != 0;
            lower_lit += ((const uint32_t *)lower)[i] != 0;
        }
        log_present("present: %u frames, fence %.1f(%.0f) acquire %.1f(%.0f) build %.1f(%.0f) "
                    "put %.1f(%.0f) ms, lit %u+%u",
                    present.frames,
                    present.stage_total[0] / 3.0e8, present.stage_max[0] / 1.0e6,
                    present.stage_total[1] / 3.0e8, present.stage_max[1] / 1.0e6,
                    present.stage_total[2] / 3.0e8, present.stage_max[2] / 1.0e6,
                    present.stage_total[3] / 3.0e8, present.stage_max[3] / 1.0e6,
                    upper_lit, lower_lit);
        for (int i = 0; i < 4; ++i) {
            present.stage_total[i] = present.stage_max[i] = 0;
        }
    }
}

/* The one-screen picture (onescreen_switch.c composes it): `columns` x 192 of 0x00RRGGBB rows,
 * copied and drawn as one quad over the backdrop, kept whole and centred. The image holds up to
 * PictureMaxW columns; the upload fills only the frame's own, and the quad samples no more than
 * were filled. Everything else is khdays_present_frame's: the staging cycle, the same lists and
 * states, the same fence-then-flush. */
void khdays_present_one(const void *picture, int columns)
{
    const unsigned staging = present.staging_next;
    uint8_t *slot;
    int image;
    uint64_t stage_tick = armGetSystemTick();
    uint64_t stage_ns[4];
    if (!present.ready || columns <= 0 || (unsigned)columns > PictureMaxW) {
        return;
    }
    follow_mode();
    one_columns = columns; /* the picture is what the window holds: its middle 256 is the tap target */
    if (!p60.again) {
        /* a new CPU picture: kept only while present60 can re-show it (the copy costs the window thread) */
        p60.kind = KeptNone;
        p60.pending = false; /* shown now: a GPU picture still waiting is older */
        if (khdays_switch_settings()->present60) {
            memcpy(present_kept, picture, (size_t)columns * ScreenH * 4);
            p60.columns = columns;
            p60.kind = KeptCpu;
        }
    }
    p60_note_present();
    present.movie_on = false;
    if (present.queue.isInErrorState()) {
        log_present("present: the queue is in its error state at frame %u", present.frames);
    }
    present.staging_next = (staging + 1) % NumStaging;
    staging_wait(staging);
    stage_ns[0] = armTicksToNs(armGetSystemTick() - stage_tick);
    stage_tick = armGetSystemTick();
    slot = (uint8_t *)present.pool_data.getCpuAddr() + kStagingOffset + staging * StagingBytes;
    memcpy(slot, picture, (size_t)columns * ScreenH * 4);

    image = present.queue.acquireImage(present.swapchain);
    stage_ns[1] = armTicksToNs(armGetSystemTick() - stage_tick);
    stage_tick = armGetSystemTick();
    present.queue.submitCommands(present.framebuffer_lists[image]);

    present.cmdbuf.clear();
    present.cmdbuf.addMemory(present.pool_data, kCmdmemFrameOffset + staging * PerFrameCmdSize,
                             PerFrameCmdSize);
    {
        dk::RasterizerState rasterizer{};
        rasterizer.setCullMode(DkFace_None);
        dk::ColorState color{};
        dk::ColorWriteState color_write{};
        const DkShader *shaders[2] = {&present.vertex, &present.fragment};
        const DkResHandle backdrop_handle = dkMakeTextureHandle(2, 0);
        const DkResHandle picture_handle = dkMakeTextureHandle(3, 0);
        dk::ImageView picture_view{present.picture};
        Vertex *vertices = (Vertex *)((uint8_t *)present.pool_data.getCpuAddr() + kVerticesOffset + staging * kVertexBlock);
        float rect[4];
        const float u1 = (float)columns / (float)PictureMaxW;
        float px0, py0, px1, py1, x0, y0, x1, y1;
        picture_one_rect(rect, columns);
        present.cmdbuf.setViewports(0, {{0.0f, 0.0f, (float)present.width, (float)present.height, 0.0f, 1.0f}});
        present.cmdbuf.setScissors(0, {{0, 0, present.width, present.height}});
        present.cmdbuf.bindShaders(DkStageFlag_GraphicsMask, {2, shaders});
        present.cmdbuf.bindVtxAttribState({2, kVertexAttribs});
        present.cmdbuf.bindVtxBufferState({1, kVertexBuffers});
        present.cmdbuf.bindImageDescriptorSet(present.pool_data.getGpuAddr() + kDescriptorsOffset, 4);
        present.cmdbuf.bindSamplerDescriptorSet(present.pool_data.getGpuAddr() + kSamplerOffset, 1);

        /* the backdrop over what the last frame left (full-screen, offset 0), then the picture
         * over it (offset 6), each quad its own six corners */
        present.cmdbuf.bindTextures(DkStage_Fragment, 0, {1, &backdrop_handle});
        vertices[0] = Vertex{-1.0f, -1.0f, 0.0f, 0.0f};
        vertices[1] = Vertex{1.0f, -1.0f, 1.0f, 0.0f};
        vertices[2] = Vertex{-1.0f, 1.0f, 0.0f, 1.0f};
        vertices[3] = Vertex{1.0f, -1.0f, 1.0f, 0.0f};
        vertices[4] = Vertex{1.0f, 1.0f, 1.0f, 1.0f};
        vertices[5] = Vertex{-1.0f, 1.0f, 0.0f, 1.0f};
        present.cmdbuf.draw(DkPrimitive_Triangles, 6, 1, 0, 0);

        px0 = rect[0];
        py0 = rect[1];
        px1 = rect[0] + rect[2];
        py1 = rect[1] + rect[3];
        x0 = px0 / present.width * 2.0f - 1.0f;
        y0 = 1.0f - py0 / present.height * 2.0f;
        x1 = px1 / present.width * 2.0f - 1.0f;
        y1 = 1.0f - py1 / present.height * 2.0f;
        vertices[6] = Vertex{x0, y0, 0.0f, 0.0f};
        vertices[7] = Vertex{x1, y0, u1, 0.0f};
        vertices[8] = Vertex{x0, y1, 0.0f, 1.0f};
        vertices[9] = Vertex{x1, y0, u1, 0.0f};
        vertices[10] = Vertex{x1, y1, u1, 1.0f};
        vertices[11] = Vertex{x0, y1, 0.0f, 1.0f};

        present.cmdbuf.copyBufferToImage({present.pool_data.getGpuAddr() + kStagingOffset + staging * StagingBytes,
                                          (uint32_t)columns * 4, ScreenH},
                                         picture_view, {0, 0, 0, (uint32_t)columns, ScreenH, 1}, 0);
        present.cmdbuf.barrier(DkBarrier_Full, DkInvalidateFlags_Image);
        present.cmdbuf.bindTextures(DkStage_Fragment, 0, {1, &picture_handle});
        present.cmdbuf.draw(DkPrimitive_Triangles, 6, 1, 6, 0);

        /* the overlay screens here too, as the GPU picture's path draws them: a paused game's still
         * pictures come this way, and without it the KH2 pause never showed (the DS one hidden for it) */
        khdays_screens_overlay(present.device, present.queue, present.cmdbuf,
                               present.framebuffers[image], staging);
        present.queue.submitCommands(present.cmdbuf.finishList());
    }
    stage_ns[2] = armTicksToNs(armGetSystemTick() - stage_tick);
    stage_tick = armGetSystemTick();
    present.queue.signalFence(present.fences[staging], true); /* a signal alone does not submit */
    present.queue.flush();
    present.queue.presentImage(present.swapchain, image);
    stage_ns[3] = armTicksToNs(armGetSystemTick() - stage_tick);
    for (int i = 0; i < 4; ++i) {
        present.stage_total[i] += stage_ns[i];
        if (stage_ns[i] > present.stage_max[i]) {
            present.stage_max[i] = stage_ns[i];
        }
    }
    if (++present.frames % 120 == 0) {
        unsigned lit = 0;
        for (unsigned i = 0; i < (unsigned)columns * ScreenH; i += 16) {
            lit += ((const uint32_t *)picture)[i] != 0;
        }
        log_present("present: %u frames, fence %.1f(%.0f) acquire %.1f(%.0f) build %.1f(%.0f) "
                    "put %.1f(%.0f) ms, one %u lit",
                    present.frames,
                    present.stage_total[0] / 3.0e8, present.stage_max[0] / 1.0e6,
                    present.stage_total[1] / 3.0e8, present.stage_max[1] / 1.0e6,
                    present.stage_total[2] / 3.0e8, present.stage_max[2] / 1.0e6,
                    present.stage_total[3] / 3.0e8, present.stage_max[3] / 1.0e6,
                    lit);
        for (int i = 0; i < 4; ++i) {
            present.stage_total[i] = present.stage_max[i] = 0;
        }
    }
}

static int present_gpu_now(const DkImage *image, int image_w, int image_h, int slot, int columns, int scale,
                           DkFence *ready, DkFence *done, const float clip[4]);

/* Our own libnx default-window init, overriding libnx's weak default_window.o -- __nx_win_init, __nx_win_exit and
 * nwindowGetDefault (all three, or the linker pulls default_window.o for the rest and you get duplicate symbols).
 * It is libnx's nx/source/display/default_window.c copied exactly, with one addition: the ViDisplay it opens is kept
 * where khdays_present_again can reach it. Why this exists (job 1): libnx opens the "Default" display here at
 * startup whenever nwindowGetDefault is referenced (deko3d's swapchain calls it), so by the time khdays_present_again
 * runs the display is already open and a second viOpenDefaultDisplay fails -- present60 fell back to the clock. Taking
 * the vsync event on the display we open here is the fix. Behaviour is unchanged for everything else. */
static ViDisplay p60_viDisplay;
static ViLayer p60_viLayer;
static NWindow p60_defaultWin;

extern "C" NWindow *nwindowGetDefault(void)
{
    return &p60_defaultWin;
}

extern "C" void __nx_win_init(void)
{
    Result rc = viInitialize(ViServiceType_Default);
    if (R_SUCCEEDED(rc)) {
        rc = viOpenDefaultDisplay(&p60_viDisplay);
        if (R_SUCCEEDED(rc)) {
            rc = viCreateLayer(&p60_viDisplay, &p60_viLayer);
            if (R_SUCCEEDED(rc)) {
                rc = viSetLayerScalingMode(&p60_viLayer, ViScalingMode_FitToLayer);
                if (R_SUCCEEDED(rc)) {
                    rc = nwindowCreateFromLayer(&p60_defaultWin, &p60_viLayer);
                    if (R_SUCCEEDED(rc))
                        nwindowSetDimensions(&p60_defaultWin, 1280, 720);
                }
                if (R_FAILED(rc))
                    viCloseLayer(&p60_viLayer);
            }
            if (R_FAILED(rc))
                viCloseDisplay(&p60_viDisplay);
        }
        if (R_FAILED(rc))
            viExit();
    }
    if (R_FAILED(rc))
        diagAbortWithResult(MAKERESULT(Module_Libnx, LibnxError_BadGfxInit));
}

extern "C" void __nx_win_exit(void)
{
    nwindowClose(&p60_defaultWin);
    viCloseLayer(&p60_viLayer);
    viCloseDisplay(&p60_viDisplay);
    viExit();
}

/* present60 (job 8): called by the window thread on every pass. On each display VBlank (the console's own vsync
 * event; a 16.7 ms clock only if it cannot be had) exactly one picture is presented: the pending new one, else
 * the last one again (frame doubling, no compose, ~0.25 ms of GPU). One per VBlank keeps the swapchain from
 * filling, so no present waits and no real picture is pushed a VBlank late behind a repeat. 1 when it presented. */
int khdays_present_again(void)
{
    const uint64_t now = armGetSystemTick();
    int shown = 0;
    if (!present.ready) {
        return 0;
    }
    if (!p60.vsync_tried) {
        Result rc_event;
        p60.vsync_tried = true;
        /* The display __nx_win_init opened (above): libnx already holds "Default", so a second viOpenDefaultDisplay
         * fails. Take its vsync event on the display we opened at startup instead (job 1). */
        rc_event = viGetDisplayVsyncEvent(&p60_viDisplay, &p60.vsync);
        if (R_SUCCEEDED(rc_event)) {
            p60.vsync_ok = true;
        }
        log_present(p60.vsync_ok ? "present60: paced by the display's vsync event"
                                 : "present60: no display vsync event (event 0x%x): paced by the clock",
                    (unsigned)rc_event);
    }
    if (p60.vsync_ok) {
        if (R_FAILED(eventWait(&p60.vsync, 0))) {
            return 0; /* no VBlank since the last look */
        }
    } else if (p60.last_tick != 0 && armTicksToNs(now - p60.last_tick) < 16666667ull) {
        return 0;
    }
    if (present.fences[present.staging_next].wait(0) != DkResult_Success) {
        /* the GPU is behind (a slow picture): this VBlank kept for the next look rather than the window thread
         * blocked; a repeat queued now would only wait too */
        if (!p60.busy_noted) {
            p60.busy_noted = true;
            ++p60.busy;
        }
        return 0;
    }
    p60.busy_noted = false;
    if (p60.vsync_ok) {
        eventClear(&p60.vsync);
    }
    ++p60.vblanks;
    if (p60.pending) {
        int gen_shown = 0;
        p60.pending = false;
        if (khdays_frame_gen_active()) {
            /* frame_gen (frame_gen_switch.h): the real picture feeds the flow's history pair and, on
             * the vblanks the game left a gap to fill, one frame between the last two reals is
             * generated in the same list and shown in the gap's place. The real one is shown at the
             * next gap (the repeat slot below), so the screen keeps
             * [generated(N-1, N), real N, generated(N, N+1), real N+1, ...] in time order */
            /* the flow runs on the picture's content only (columns x scale by 192 x scale, from its
             * top-left), and the generated frame is exactly that size */
            const int content_w = p60.columns * p60.scale, content_h = (int)ScreenH * p60.scale;
            const DkImage *gen = khdays_frame_gen_real(p60.image, content_w, content_h, p60.ready, fg_gap != 0);
            fg_gap = 0;
            if (gen != nullptr &&
                present_gpu_now(gen, content_w, content_h, 4, p60.columns, p60.scale, nullptr,
                                nullptr, p60.clip_on ? p60.clip : nullptr)) {
                /* the picture itself is shown at the next gap: its `done` (the one-screen pass's
                 * slot release) waits for that showing, after the feed above on the queue */
                fg_owed_done = p60.done;
                gen_shown = 1;
                shown = 1;
            }
        } else {
            fg_gap = 0;
        }
        if (!gen_shown) {
            shown = present_gpu_now(p60.image, p60.image_w, p60.image_h, p60.slot, p60.columns, p60.scale, p60.ready,
                                    p60.done, p60.clip_on ? p60.clip : nullptr);
        }
    } else if (p60.kind == KeptGpu) {
        p60.again = true;
        if (present_gpu_now(p60.image, p60.image_w, p60.image_h, p60.slot, p60.columns, p60.scale, nullptr,
                            p60.done, p60.clip_on ? p60.clip : nullptr)) {
            if (fg_owed_done != nullptr) {
                /* the owed real frame's own showing (frame_gen showed its generated frame first):
                 * a real, not a repeat (p60_note_present saw `again`) */
                ++p60.real;
            } else {
                ++p60.repeats;
            }
            shown = 1;
            fg_owed_done = nullptr;
        }
        p60.again = false;
        fg_gap = 1;
    } else if (p60.kind == KeptCpu) {
        p60.again = true;
        khdays_present_one(present_kept, p60.columns);
        p60.again = false;
        ++p60.repeats;
        shown = 1;
        fg_gap = 1;
    } else {
        ++p60.skipped; /* nothing kept: the two screens, a video, or no picture yet */
        fg_gap = 1;
    }
    khdays_frame_gen_tally();
    if (p60.vblanks >= 300u) {
        log_present("present60: %u VBlanks: %u real, %u repeats, %u skipped, %u put off (GPU busy), %u CPU waits, "
                    "longest gap %.1f ms (%s)",
                    p60.vblanks, p60.real, p60.repeats, p60.skipped, p60.busy, p60.waited, p60.longest_ms,
                    p60.vsync_ok ? "vsync" : "clock");
        p60.vblanks = p60.real = p60.repeats = p60.skipped = p60.busy = p60.waited = 0;
        p60.longest_ms = 0.0;
    }
    return shown;
}

/* The GPU's one-screen picture (onescreen_deko3d.c): `columns` * `scale` x 192 * `scale` texels of `image`,
 * drawn as khdays_present_one draws its own once `ready` is signalled, filtered to the display's size; `done`
 * signalled when the draw has read it. `clip` (picture fractions x0, y0, x1, y1, or NULL): only that part
 * drawn, the rest left black (the room change's wipe). */
static int present_gpu_now(const DkImage *image, int image_w, int image_h, int slot, int columns, int scale,
                           DkFence *ready, DkFence *done, const float clip[4])
{
    const unsigned staging = present.staging_next;
    int target;
    uint64_t stage_tick = armGetSystemTick();
    uint64_t stage_ns[4];
    /* slot: the descriptor's picture index less 4 -- 0 and 1 the GPU pictures, 4 frame_gen's generated
     * frame (kept for the run: its descriptor is written once, like the pictures') */
    if (!present.ready || image == nullptr || slot < 0 || slot > 4 || (slot > 1 && slot != 4) ||
        columns <= 0 || (unsigned)columns > PictureMaxW || scale < 1) {
        return 0;
    }
    follow_mode();
    one_columns = columns;
    p60_note_present();
    present.movie_on = false;
    if (present.queue.isInErrorState()) {
        log_present("present: the queue is in its error state at frame %u", present.frames);
    }
    present.staging_next = (staging + 1) % NumStaging;
    staging_wait(staging);
    {
        /* the slot's last list is over: its stamps can be read (the CPU's own paths use the slots without writing
         * them: a start read already is the last GPU draw's here) */
        uint64_t *stamp = (uint64_t *)((uint8_t *)present.stamps.getCpuAddr() + staging * kStampBytes);
        armDCacheFlush(stamp, kStampBytes);
        if (stamp[1] != 0 && stamp[1] != present.stamp_read[staging] && stamp[3] >= stamp[1]) {
            present.draw_ms += (double)(stamp[3] - stamp[1]) / 614400.0;
            ++present.draw_timed;
            present.grow_ms[present.grow_masked[staging] != 0] += (double)(stamp[3] - stamp[1]) / 614400.0;
            ++present.grow_n[present.grow_masked[staging] != 0];
        }
        present.stamp_read[staging] = stamp[1];
    }
    if (present.gpu_pictures[slot] != image || slot == 4) {
        /* the slot's image is the same for the run: its descriptor written once -- frame_gen's (4) every
         * time, as its flow is remade at a new content size behind the same DkImage address (the old
         * one's presents are over: the remake waits the queue idle) */
        DkImageView view;
        dkImageViewDefaults(&view, image);
        dkImageDescriptorInitialize((DkImageDescriptor *)((uint8_t *)present.pool_data.getCpuAddr() +
                                                          kDescriptorsOffset +
                                                          (4u + (unsigned)slot) * DK_IMAGE_DESCRIPTOR_ALIGNMENT),
                                    &view, false, false);
        present.gpu_pictures[slot] = image;
    }
    stage_ns[0] = armTicksToNs(armGetSystemTick() - stage_tick);
    stage_tick = armGetSystemTick();
    target = present.queue.acquireImage(present.swapchain);
    stage_ns[1] = armTicksToNs(armGetSystemTick() - stage_tick);
    stage_tick = armGetSystemTick();
    present.queue.submitCommands(present.framebuffer_lists[target]);

    present.cmdbuf.clear();
    present.cmdbuf.addMemory(present.pool_data, kCmdmemFrameOffset + staging * PerFrameCmdSize, PerFrameCmdSize);
    {
        dk::RasterizerState rasterizer{};
        rasterizer.setCullMode(DkFace_None);
        dk::ColorState color{};
        dk::ColorWriteState color_write{};
        const DkShader *shaders[2] = {&present.vertex, &present.fragment};
        const DkResHandle backdrop_handle = dkMakeTextureHandle(2, 0);
        const DkResHandle picture_handle = dkMakeTextureHandle(4u + (unsigned)slot, 1);
        Vertex *vertices = (Vertex *)((uint8_t *)present.pool_data.getCpuAddr() + kVerticesOffset + staging * kVertexBlock);
        const float iw = (float)image_w, ih = (float)image_h;
        const float u1 = (float)(columns * scale) / iw, v1 = (float)(ScreenH * (unsigned)scale) / ih;
        float rect[4];
        picture_one_rect(rect, columns);
        present.cmdbuf.setViewports(0, {{0.0f, 0.0f, (float)present.width, (float)present.height, 0.0f, 1.0f}});
        present.cmdbuf.setScissors(0, {{0, 0, present.width, present.height}});
        present.cmdbuf.bindShaders(DkStageFlag_GraphicsMask, {2, shaders});
        present.cmdbuf.bindRasterizerState(rasterizer);
        present.cmdbuf.bindColorState(color);
        present.cmdbuf.bindColorWriteState(color_write);
        present.cmdbuf.bindVtxBuffer(0, present.pool_data.getGpuAddr() + kVerticesOffset + staging * kVertexBlock,
                                     sizeof(Vertex) * 18);
        present.cmdbuf.bindVtxAttribState({2, kVertexAttribs});
        present.cmdbuf.bindVtxBufferState({1, kVertexBuffers});
        present.cmdbuf.bindImageDescriptorSet(present.pool_data.getGpuAddr() + kDescriptorsOffset, kDescriptors);
        present.cmdbuf.bindSamplerDescriptorSet(present.pool_data.getGpuAddr() + kSamplerOffset, 2);

        present.cmdbuf.bindTextures(DkStage_Fragment, 0, {1, &backdrop_handle});
        vertices[0] = Vertex{-1.0f, -1.0f, 0.0f, 0.0f};
        vertices[1] = Vertex{1.0f, -1.0f, 1.0f, 0.0f};
        vertices[2] = Vertex{-1.0f, 1.0f, 0.0f, 1.0f};
        vertices[3] = Vertex{1.0f, -1.0f, 1.0f, 0.0f};
        vertices[4] = Vertex{1.0f, 1.0f, 1.0f, 1.0f};
        vertices[5] = Vertex{-1.0f, 1.0f, 0.0f, 1.0f};
        present.cmdbuf.draw(DkPrimitive_Triangles, 6, 1, 0, 0);

        {
            const float x0 = rect[0] / present.width * 2.0f - 1.0f;
            const float y0 = 1.0f - rect[1] / present.height * 2.0f;
            const float x1 = (rect[0] + rect[2]) / present.width * 2.0f - 1.0f;
            const float y1 = 1.0f - (rect[1] + rect[3]) / present.height * 2.0f;
            vertices[6] = Vertex{x0, y0, 0.0f, 0.0f};
            vertices[7] = Vertex{x1, y0, u1, 0.0f};
            vertices[8] = Vertex{x0, y1, 0.0f, v1};
            vertices[9] = Vertex{x1, y0, u1, 0.0f};
            vertices[10] = Vertex{x1, y1, u1, v1};
            vertices[11] = Vertex{x0, y1, 0.0f, v1};
        }
        if (clip != nullptr) {
            /* the wipe: the picture drawn only inside its quad, the backdrop's black beside it */
            const float cx0 = rect[0] + rect[2] * clip[0], cy0 = rect[1] + rect[3] * clip[1];
            const float cx1 = rect[0] + rect[2] * clip[2], cy1 = rect[1] + rect[3] * clip[3];
            const uint32_t sx = cx0 > 0.0f ? (uint32_t)cx0 : 0u, sy = cy0 > 0.0f ? (uint32_t)cy0 : 0u;
            const uint32_t ex = cx1 > (float)present.width ? present.width : cx1 > 0.0f ? (uint32_t)cx1 : 0u;
            const uint32_t ey = cy1 > (float)present.height ? present.height : cy1 > 0.0f ? (uint32_t)cy1 : 0u;
            present.cmdbuf.setScissors(0, {{sx, sy, ex > sx ? ex - sx : 0u, ey > sy ? ey - sy : 0u}});
        }
        if (ready != nullptr) {
            present.queue.submitCommands(present.cmdbuf.finishList());
            present.queue.waitFence(*ready); /* the picture made (onescreen's queue) */
        }
        present.cmdbuf.barrier(DkBarrier_None, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
        /* the GPU's own time for what follows (the backdrop's draw and the picture's): its start, its end after */
        present.cmdbuf.reportCounter(DkCounter_Timestamp, present.stamps.getGpuAddr() + staging * kStampBytes);
        present.cmdbuf.bindTextures(DkStage_Fragment, 0, {1, &picture_handle});
        /* FSRMASK first: the masked grow where the picture is grown (the upscale = fsr gate). The
         * picture carries the pass's marks in its alpha byte -- every picture pass writes them, the
         * pic_quads quads too since REPORT-quadsfsr.md (the old "a pic_quads picture does not: its
         * alpha is the over blend's" exclusion is gone) -- and frame_gen's generated frame is not a
         * picture pass (its alpha is LSFG's, not marks: slot 4 keeps the plain grow) */
        const int grown = rect[2] > (float)(columns * scale) + 0.5f;
        const int masked = grown && khdays_switch_fsr_mask_on() && slot != 4 &&
                           khdays_onescreen_nx_picture_marks() != 0;
        present.grow_masked[staging] = (unsigned)masked;
        if (masked) {
            const float size[4] = {(float)(columns * scale), (float)(ScreenH * (unsigned)scale), 0.0f, 0.0f};
            const DkShader *mask_shaders[2] = {&present.vertex, &present.fsr_mask};
            const DkGpuAddr uniforms = present.pool_data.getGpuAddr() + kUniformOffset;
            present.cmdbuf.bindShaders(DkStageFlag_GraphicsMask, {2, mask_shaders});
            present.cmdbuf.bindUniformBuffer(DkStage_Fragment, 0, uniforms, kUniformSize);
            present.cmdbuf.pushConstants(uniforms, kUniformSize, 0, sizeof(size), size);
            if (!present.fsr_mask_said) {
                present.fsr_mask_said = true;
                log_present("present: fsr_mask: EASU + a light RCAS grows the %ux%u picture's 3D to %.0fx%.0f, "
                            "the rest plain bilinear",
                            columns * scale, ScreenH * (unsigned)scale, rect[2], rect[3]);
            }
        } else if (khdays_switch_settings()->upscale == 1 && grown) {
            /* FSR 1's EASU, only where the picture is grown (hd_scale 3 or less): shrinking needs none */
            const float size[4] = {(float)(columns * scale), (float)(ScreenH * (unsigned)scale), 0.0f, 0.0f};
            const DkShader *easu_shaders[2] = {&present.vertex, &present.easu};
            const DkGpuAddr uniforms = present.pool_data.getGpuAddr() + kUniformOffset;
            present.cmdbuf.bindShaders(DkStageFlag_GraphicsMask, {2, easu_shaders});
            present.cmdbuf.bindUniformBuffer(DkStage_Fragment, 0, uniforms, kUniformSize);
            present.cmdbuf.pushConstants(uniforms, kUniformSize, 0, sizeof(size), size);
            if (!present.easu_said) {
                present.easu_said = true;
                log_present("present: upscale fsr: EASU grows the %ux%u picture to %.0fx%.0f",
                            columns * scale, ScreenH * (unsigned)scale, rect[2], rect[3]);
            }
        }
        present.cmdbuf.draw(DkPrimitive_Triangles, 6, 1, 6, 0);
        present.cmdbuf.reportCounter(DkCounter_Timestamp,
                                     present.stamps.getGpuAddr() + staging * kStampBytes + 16u);
        /* the port's overlay screens (screens_deko3d.cpp): the camp and its pages, the save and
         * shop lists, the day and chapter cards, drawn onto this same list over the picture, as
         * the PC's window draws them over its own. Recorded here -- between the picture's draw
         * and the submit -- so one list and one fence cover both; the pass leaves the framebuffer
         * bound again, its scissor whole. */
        khdays_screens_overlay(present.device, present.queue, present.cmdbuf,
                               present.framebuffers[target], staging);
        present.queue.submitCommands(present.cmdbuf.finishList());
    }
    if (done != nullptr) {
        present.queue.signalFence(*done, false);
    }
    stage_ns[2] = armTicksToNs(armGetSystemTick() - stage_tick);
    stage_tick = armGetSystemTick();
    present.queue.signalFence(present.fences[staging], true);
    present.queue.flush();
    present.queue.presentImage(present.swapchain, target);
    stage_ns[3] = armTicksToNs(armGetSystemTick() - stage_tick);
    for (int i = 0; i < 4; ++i) {
        present.stage_total[i] += stage_ns[i];
        if (stage_ns[i] > present.stage_max[i]) {
            present.stage_max[i] = stage_ns[i];
        }
    }
    if (++present.frames % 120 == 0) {
        log_present("present: %u frames, fence %.1f(%.0f) acquire %.1f(%.0f) build %.1f(%.0f) "
                    "put %.1f(%.0f) ms, the GPU's picture at %dx, its draws %.2f ms of the GPU's own time (%u read)",
                    present.frames, present.stage_total[0] / 3.0e8, present.stage_max[0] / 1.0e6,
                    present.stage_total[1] / 3.0e8, present.stage_max[1] / 1.0e6, present.stage_total[2] / 3.0e8,
                    present.stage_max[2] / 1.0e6, present.stage_total[3] / 3.0e8, present.stage_max[3] / 1.0e6,
                    scale, present.draw_timed != 0 ? present.draw_ms / (double)present.draw_timed : 0.0,
                    present.draw_timed);
        present.draw_ms = 0.0;
        present.draw_timed = 0;
        for (int i = 0; i < 4; ++i) {
            present.stage_total[i] = present.stage_max[i] = 0;
        }
    }
    return 1;
}

/* The GPU's one-screen picture handed over by onescreen_switch.c. Without present60 it is presented now. With
 * it, it is kept as the pending picture and the window thread's next display VBlank presents it
 * (khdays_present_again): one picture per VBlank, new or repeated, so a repeat never queues in front of a real
 * picture. Its slot stays safe: the one-screen pass draws into it again only after waiting on `done`, which the
 * slot's last present signalled -- and a newer picture there replaces the pending one. */
int khdays_present_one_gpu(const DkImage *image, int image_w, int image_h, int slot, int columns, int scale,
                           DkFence *ready, DkFence *done, const float clip[4])
{
    if (!present.ready || image == nullptr || slot < 0 || slot > 1 || columns <= 0 ||
        (unsigned)columns > PictureMaxW || scale < 1) {
        return 0;
    }
    if (khdays_switch_settings()->present60 && khdays_switch_settings()->frame_gen) {
        khdays_frame_gen_start(present.device, present.queue);
    }
    if (fg_owed_done != nullptr) {
        /* a newer picture before the owed one was shown (the game sped up): its feed read it ahead of
         * this signal on the queue, so the slot is the one-screen pass's again */
        present.queue.signalFence(*fg_owed_done, false);
        fg_owed_done = nullptr;
    }
    p60.kind = KeptGpu;
    p60.image = image;
    p60.image_w = image_w;
    p60.image_h = image_h;
    p60.slot = slot;
    p60.columns = columns;
    p60.scale = scale;
    p60.ready = ready;
    p60.done = done;
    p60.clip_on = clip != nullptr;
    if (clip != nullptr) {
        memcpy(p60.clip, clip, sizeof(p60.clip));
    }
    if (khdays_switch_settings()->present60) {
        p60.pending = true;
        return 1;
    }
    p60.pending = false;
    return present_gpu_now(image, image_w, image_h, slot, columns, scale, ready, done, clip);
}

/* The HD video in a movie's place (movie_hd_switch.c): its NV12 picture at `w` x `h`, the luma rows
 * `pitch` bytes apart (chroma half height, the same pitch), uploaded to the pool's kept images and
 * drawn as one quad letterboxed over the backdrop, its fade `level` (1 full, 0 black) in the
 * fragment stage (present_movie.frag.glsl: the PC's BT709 texture and darken() do the same).
 * Called with `luma` NULL it draws the kept picture again -- the last one stays on screen while the
 * game's movie finishes, as the PC's window keeps its texture. The overlay pass runs over it
 * (screens_deko3d.cpp): the video's subtitles and its pause panel, the PC window's draw_hd_movie
 * and draw_movie_pause. Everything else is khdays_present_one's: the staging cycle, the same lists
 * and states, the same fence-then-flush. */
int khdays_present_movie(const void *luma, const void *chroma, int w, int h, int pitch,
                         float level, double time, double fps)
{
    const unsigned staging = present.staging_next;
    int target;
    uint64_t stage_tick = armGetSystemTick();
    uint64_t stage_ns[4];
    if (!present.ready) {
        return 0;
    }
    if (luma != nullptr) {
        /* the newest picture: kept in the pool's images, drawn again by the calls with none */
        if (chroma == nullptr || w <= 0 || h <= 0 || (unsigned)w > MovieMaxW || (unsigned)h > MovieMaxH ||
            pitch < w || (uint64_t)pitch * (uint64_t)h * 3 / 2 > StagingBytes) {
            static bool said;
            if (!said) {
                said = true;
                log_present("present: the HD video's picture %dx%d pitch %d does not fit the pool", w, h, pitch);
            }
            return 0;
        }
        present.movie_w = w;
        present.movie_h = h;
        present.movie_level = level;
        present.movie_time = time;
        present.movie_fps = fps;
    } else if (present.movie_w == 0) {
        return 0; /* none shown yet: nothing kept to draw */
    }
    present.movie_on = true;
    p60.kind = KeptNone; /* the video paces itself: present60 re-shows no game picture over it */
    p60.pending = false;
    p60_note_present();
    one_columns = 0; /* no touch map: the video fills the window while its pause takes the pad */
    follow_mode();
    if (present.queue.isInErrorState()) {
        log_present("present: the queue is in its error state at frame %u", present.frames);
    }
    present.staging_next = (staging + 1) % NumStaging;
    staging_wait(staging);
    stage_ns[0] = armTicksToNs(armGetSystemTick() - stage_tick);
    stage_tick = armGetSystemTick();
    if (luma != nullptr) {
        uint8_t *slot = (uint8_t *)present.pool_data.getCpuAddr() + kStagingOffset + staging * StagingBytes;
        const size_t luma_bytes = (size_t)pitch * (size_t)h;
        memcpy(slot, luma, luma_bytes);
        memcpy(slot + luma_bytes, chroma, luma_bytes / 2); /* chroma: half the rows, the same pitch */
    }

    target = present.queue.acquireImage(present.swapchain);
    stage_ns[1] = armTicksToNs(armGetSystemTick() - stage_tick);
    stage_tick = armGetSystemTick();
    present.queue.submitCommands(present.framebuffer_lists[target]);

    present.cmdbuf.clear();
    present.cmdbuf.addMemory(present.pool_data, kCmdmemFrameOffset + staging * PerFrameCmdSize, PerFrameCmdSize);
    {
        dk::RasterizerState rasterizer{};
        rasterizer.setCullMode(DkFace_None);
        dk::ColorState color{};
        dk::ColorWriteState color_write{};
        const DkShader *backdrop_shaders[2] = {&present.vertex, &present.fragment};
        const DkShader *movie_shaders[2] = {&present.vertex, &present.movie_frag};
        const DkResHandle backdrop_handle = dkMakeTextureHandle(2, 0);
        const DkResHandle movie_handles[2] = {dkMakeTextureHandle(6, 1), dkMakeTextureHandle(7, 1)};
        Vertex *vertices = (Vertex *)((uint8_t *)present.pool_data.getCpuAddr() + kVerticesOffset + staging * kVertexBlock);
        const float iw = (float)present.movie_w, ih = (float)present.movie_h;
        /* the video kept whole and centred over the backdrop, as the one picture is */
        const float scale = present.width / iw < present.height / ih ? present.width / iw : present.height / ih;
        const float px0 = ((float)present.width - iw * scale) / 2.0f;
        const float py0 = ((float)present.height - ih * scale) / 2.0f;
        const float x0 = px0 / present.width * 2.0f - 1.0f;
        const float y0 = 1.0f - py0 / present.height * 2.0f;
        const float x1 = (px0 + iw * scale) / present.width * 2.0f - 1.0f;
        const float y1 = 1.0f - (py0 + ih * scale) / present.height * 2.0f;
        const float level[4] = {present.movie_level, 0.0f, 0.0f, 0.0f};
        const DkGpuAddr uniforms = present.pool_data.getGpuAddr() + kMovieUniformOffset +
                                   staging * kMovieUniformSize;
        present.cmdbuf.setViewports(0, {{0.0f, 0.0f, (float)present.width, (float)present.height, 0.0f, 1.0f}});
        present.cmdbuf.setScissors(0, {{0, 0, present.width, present.height}});
        present.cmdbuf.bindRasterizerState(rasterizer);
        present.cmdbuf.bindColorState(color);
        present.cmdbuf.bindColorWriteState(color_write);
        present.cmdbuf.bindVtxBuffer(0, present.pool_data.getGpuAddr() + kVerticesOffset + staging * kVertexBlock,
                                     sizeof(Vertex) * 18);
        present.cmdbuf.bindVtxAttribState({2, kVertexAttribs});
        present.cmdbuf.bindVtxBufferState({1, kVertexBuffers});
        present.cmdbuf.bindImageDescriptorSet(present.pool_data.getGpuAddr() + kDescriptorsOffset, kDescriptors);
        present.cmdbuf.bindSamplerDescriptorSet(present.pool_data.getGpuAddr() + kSamplerOffset, 2);

        /* the backdrop over what the last frame left, then the video over it (the bars stay black:
         * nothing here clears -- dkCmdBufClear leaks control memory in stock deko3d 0.5.0) */
        present.cmdbuf.bindShaders(DkStageFlag_GraphicsMask, {2, backdrop_shaders});
        present.cmdbuf.bindTextures(DkStage_Fragment, 0, {1, &backdrop_handle});
        vertices[0] = Vertex{-1.0f, -1.0f, 0.0f, 0.0f};
        vertices[1] = Vertex{1.0f, -1.0f, 1.0f, 0.0f};
        vertices[2] = Vertex{-1.0f, 1.0f, 0.0f, 1.0f};
        vertices[3] = Vertex{1.0f, -1.0f, 1.0f, 0.0f};
        vertices[4] = Vertex{1.0f, 1.0f, 1.0f, 1.0f};
        vertices[5] = Vertex{-1.0f, 1.0f, 0.0f, 1.0f};
        present.cmdbuf.draw(DkPrimitive_Triangles, 6, 1, 0, 0);

        vertices[6] = Vertex{x0, y0, 0.0f, 0.0f};
        vertices[7] = Vertex{x1, y0, 1.0f, 0.0f};
        vertices[8] = Vertex{x0, y1, 0.0f, 1.0f};
        vertices[9] = Vertex{x1, y0, 1.0f, 0.0f};
        vertices[10] = Vertex{x1, y1, 1.0f, 1.0f};
        vertices[11] = Vertex{x0, y1, 0.0f, 1.0f};
        if (luma != nullptr) {
            /* the picture's planes, uploaded and made visible before the draw reads them (the pitch
             * is the row stride DkCopyBuf wants in bytes) */
            const uint64_t luma_bytes = (uint64_t)pitch * (uint64_t)h;
            const DkGpuAddr staging_gpu = present.pool_data.getGpuAddr() + kStagingOffset + staging * StagingBytes;
            dk::ImageView luma_view{present.movie_luma};
            dk::ImageView chroma_view{present.movie_chroma};
            present.cmdbuf.copyBufferToImage({staging_gpu, (uint32_t)pitch, (uint32_t)h}, luma_view,
                                             {0, 0, 0, (uint32_t)w, (uint32_t)h, 1}, 0);
            present.cmdbuf.copyBufferToImage({staging_gpu + luma_bytes, (uint32_t)pitch, (uint32_t)(h / 2)},
                                             chroma_view, {0, 0, 0, (uint32_t)(w / 2), (uint32_t)(h / 2), 1}, 0);
            present.cmdbuf.barrier(DkBarrier_Full, DkInvalidateFlags_Image);
        }
        present.cmdbuf.bindShaders(DkStageFlag_GraphicsMask, {2, movie_shaders});
        present.cmdbuf.bindUniformBuffer(DkStage_Fragment, 0, uniforms, kMovieUniformSize);
        present.cmdbuf.pushConstants(uniforms, kMovieUniformSize, 0, sizeof(level), level);
        present.cmdbuf.bindTextures(DkStage_Fragment, 0, {2, movie_handles});
        present.cmdbuf.draw(DkPrimitive_Triangles, 6, 1, 6, 0);

        /* the port's overlay screens over the video (screens_deko3d.cpp): its subtitles and pause,
         * and the camp and the rest as ever. One list and one fence cover both */
        khdays_screens_overlay(present.device, present.queue, present.cmdbuf,
                               present.framebuffers[target], staging);
        present.queue.submitCommands(present.cmdbuf.finishList());
    }
    stage_ns[2] = armTicksToNs(armGetSystemTick() - stage_tick);
    stage_tick = armGetSystemTick();
    present.queue.signalFence(present.fences[staging], true); /* a signal alone does not submit */
    present.queue.flush();
    present.queue.presentImage(present.swapchain, target);
    stage_ns[3] = armTicksToNs(armGetSystemTick() - stage_tick);
    for (int i = 0; i < 4; ++i) {
        present.stage_total[i] += stage_ns[i];
        if (stage_ns[i] > present.stage_max[i]) {
            present.stage_max[i] = stage_ns[i];
        }
    }
    if (++present.frames % 120 == 0) {
        log_present("present: %u frames, fence %.1f(%.0f) acquire %.1f(%.0f) build %.1f(%.0f) "
                    "put %.1f(%.0f) ms, the HD video at %dx%d",
                    present.frames,
                    present.stage_total[0] / 3.0e8, present.stage_max[0] / 1.0e6,
                    present.stage_total[1] / 3.0e8, present.stage_max[1] / 1.0e6,
                    present.stage_total[2] / 3.0e8, present.stage_max[2] / 1.0e6,
                    present.stage_total[3] / 3.0e8, present.stage_max[3] / 1.0e6,
                    present.movie_w, present.movie_h);
        for (int i = 0; i < 4; ++i) {
            present.stage_total[i] = present.stage_max[i] = 0;
        }
    }
    return 1;
}

/* What khdays_present_movie shows now (screens_deko3d.cpp's overlays draw over it). */
int khdays_present_movie_state(double *time, double *fps, int *w, int *h, float *level)
{
    if (!present.movie_on) {
        return 0;
    }
    if (time != nullptr) {
        *time = present.movie_time;
    }
    if (fps != nullptr) {
        *fps = present.movie_fps;
    }
    if (w != nullptr) {
        *w = present.movie_w;
    }
    if (h != nullptr) {
        *h = present.movie_h;
    }
    if (level != nullptr) {
        *level = present.movie_level;
    }
    return 1;
}
