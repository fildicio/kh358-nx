/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The one-screen picture on the Switch's GPU: onescreen.hlsl (made GLSL by scripts/gen-switch-compute.py) reads
 * the two engines' 2D as compose2d_deko3d.c leaves it, finishes raster3d_deko3d.c's 3D itself (its targets left
 * unfinished), and draws the situation's shapes, keys, pieces and backdrop -- gfx_render.c's one-screen pass --
 * at N times the DS's size, into one of two pictures the present (khdays_present_one_gpu) samples. The CPU's
 * pass (onescreen_switch.c) at the DS's size, the picture then stretched, is what this replaces.
 *
 * Its own compute queue on the present's device. Its sources are written by the CPU and by the other queues
 * only after khdays_onescreen_nx_idle (the CPU waits for the last picture); the present's queue waits for a
 * picture's fence on the GPU, and this queue for the present's before it draws into that picture again. */
#include "onescreen_deko3d.h"

#include <switch.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hd_deko3d.h"
#include "overlap_switch.h"
#include "onescreen_comp_dksh.h"
#include "onescreen_lean_comp_dksh.h"
#include "onescreen_walk_comp_dksh.h"
#include "onescreen_rest_comp_dksh.h"
#include "onescreen_lean_na_comp_dksh.h"
#include "onescreen_walk_na_comp_dksh.h"
#include "onescreen_rest_na_comp_dksh.h"
#include "pic_buckets.h"
#include "pic_tilebox.h"
#include "pic_fast.h"
#include "pic_overlay.h"
#include "pic_piece.h"
#include "compose2d_deko3d.h"
#include "onescreen_ovrec_comp_dksh.h"
#include "onescreen_ovrep_comp_dksh.h"
#include "onescreen_piece_comp_dksh.h"
#include "picquad_frag_dksh.h"
#include "picquad_vert_dksh.h"
#include "picquads_vert_dksh.h"
#include "picquads_frag_dksh.h"
#include "picquads_bright_comp_dksh.h"
#include "switch_sys.h"
#include "../../gfx/onescreen_raster.h"

DkDevice khdays_present_device(void); /* present_deko3d.cpp's */
void log_present(const char *format, ...);
extern int khdays_switch_pic_fast_on(void); /* compose2d_deko3d.c: lever_turn's bit 0 (pic_fast ab) */
extern int khdays_switch_pic_slim_anim_on(void); /* ... and pic_slim_anim's (PICSLIM ab) */
extern int khdays_switch_pic_full_fast_on(void); /* ... and pic_full_fast's (PICFULL ab) */
extern int khdays_switch_pic_li_probe(void);     /* PICPROBE: 2 = the li tiles by the generated binary */
extern int khdays_switch_picture_fast_on(void); /* ... and picture_fast's (PICFAST ab) */
extern int khdays_switch_pic_raster_on(void);  /* ... and pic_raster's (PICRASTER ab) */
extern int khdays_switch_pic_overlay_on(void); /* ... and pic_overlay's (PICOVERLAY ab) */
extern int khdays_switch_pic_piece_on(void); /* ... and pic_piece_lean's (PICPIECE ab) */
extern int khdays_switch_pic_quads_on(void);   /* ... and pic_quads' (PICQUADS ab) */
DkMemBlock khdays_nx_make_code_block(DkDevice device, uint32_t bytes, uint32_t shaders, uint32_t flags);
void khdays_nx_shader_publish(DkCmdBuf cmd, DkMemBlock code);
int khdays_nx_load_shader_stage(DkMemBlock code, const unsigned char *dksh, unsigned size, DkShader *shader,
                                uint32_t *code_at, int stage);
int khdays_nx_load_shader(DkMemBlock code, const unsigned char *dksh, unsigned size, DkShader *shader,
                          uint32_t *code_at);           /* raster3d_deko3d.c's */
DkMemBlock khdays_nx_make_block(DkDevice device, uint32_t size, uint32_t flags);
void khdays_nx_free_block(DkMemBlock block);

#define MAX_COLUMNS 768 /* gpu2d.h KHDAYS_GPU2D_MAX_COLUMNS */
#define H 192
#define PIECE_BYTES 128u /* ui/composition.h KhdaysPiece */
#define KO_WORDS 20      /* gfx/onescreen.h's words a shape */
#define CMD_BYTES 0x10000u
#define DUMMY_BYTES 0x100u
#define WAIT_NS 100000000ll
#define GPU_TICKS_PER_MS 614400.0
/* pic_fold / pic_buckets ab's turns flip where idle below counts 300 pictures (KHDAYS_PIC_TURN): keep
 * them together. (pic_fast's ab turns with lever_turn's bit 0 instead -- its gate, the ab lesson.) */
_Static_assert(KHDAYS_PIC_TURN == 300, "idle turns at 300 pictures; pic_fast.h's KHDAYS_PIC_TURN must match");

#define ALIGN(v, a) (((v) + (a) - 1u) & ~((a) - 1u))

/* pic_quads.h (gfx/pic_quads.h) compiles against gfx/onescreen.h's KO_ words -- here spelled out (the
 * draw needs no walk): KOQ_WORD/KOQ_FLOAT read the picture's own shapes (khdays_quads_words, set before
 * every qualify). The KOF_ bits must match gfx/onescreen.h's exactly (pic_quads_test's fuzz proves the
 * classification); the later local copies in this file are the same values (benign redefinitions). */
static const uint32_t *khdays_quads_words;
static float khdays_quads_float(uint32_t word)
{
    float f;
    memcpy(&f, &word, sizeof(f));
    return f;
}
#define KOQ_WORD(i, w) (khdays_quads_words[(i)*KO_WORDS + (w)])
#define KOQ_FLOAT(i, w) khdays_quads_float(KOQ_WORD(i, w))
#define KOB_OWN 4u
#define KO_FLAGS 0
#define KO_IMAGE_GROUP 15
#define KO_IMAGE_ALPHA 19
#define KOF_LOWER 0x1u
#define KOF_MIRROR_X 0x4u
#define KOF_MIRROR_Y 0x8u
#define KOF_REPEAT_X 0x40u
#define KOF_REPEAT_Y 0x80u
#define KOF_FORCE 0x100u
#define KOF_ROUND 0x400u
#define KOF_WEIGHT 0x800u
#define KOF_SEE_THROUGH 0x2000u
#define KOF_DIM 0x4000u
#define KOF_3D 0x8000u
#define KOF_IMAGE 0x10000u
#define KOF_NATIVE_FADE 0x20000u
#include "../../gfx/pic_quads.h"

/* The fixed pool's pieces, by offset. */
enum {
    AT_PARAMS = 0,
    AT_DESCRIPTORS = 0x100, /* onescreen.comp's eight images, then hd_2d_text's two textures */
    AT_DUMMY = AT_DESCRIPTORS + 0x200,
    AT_SAMPLERS = AT_DUMMY + 0x100, /* hd_2d_text's one sampler (read by texelFetch: its filter unused) */
    AT_PARAMS_FLAT = 0x500,         /* pic_fold: the lean/walk dispatches' copy of AT_PARAMS with no backdrop
                                     * to sample (an animated picture's ground is the flat Params.backdrop) */
    AT_PARAMS_SLIM = 0x600,         /* pic_fast: the generated shader's rest dispatch copy of AT_PARAMS with
                                     * split_full past the slim's sub-bucket (its tiles start after it) */
    AT_PARAMS_LI = 0x800,           /* pic_full_fast: the li dispatch's copy of AT_PARAMS (or AT_PARAMS_FLAT's) with
                                     * split_full past the slim's sub-bucket (the li tiles start after it) */
    AT_PARAMS_OVREC = 0x900,        /* pic_overlay: the record dispatch's copy of AT_PARAMS (split_full: its list) */
    AT_PARAMS_OVREP = 0xa00,        /* ... and the replay dispatch's */
    AT_PARAMS_PIECE = 0xb00,        /* pic_piece_lean: the piece dispatch's copy of AT_PARAMS (split_lean: its list) */
    AT_PARAMS_OVTRY = 0xc00,        /* pic_overlay_images: the trial dispatch's (split_full: its run of the rest list) */
    AT_QUAD_BASE = 0x700,           /* pic_raster: the quad draw's Base uniform -- the records' first word
                                     * in the lists buffer (picquad.vert.glsl) */
    AT_CMD = 0x1000,
    FIXED_BYTES = AT_CMD + CMD_BYTES,
};
#define DESCRIPTORS 8
#define TEXT_TEXTURES 2 /* hd_2d_text: the upper's and the lower's text drawn apart at N, descriptors 8 and 9 */

static struct {
    int state; /* 0 not tried, 1 ready, -1 given up */
    DkDevice device;
    DkQueue queue;
    DkCmdBuf cmdbuf;
    DkMemBlock code, fixed, stamps, pictures, dummies, lists, backdrop_block, backdrop_staging;
    uint32_t lists_bytes, backdrop_bytes, staging_bytes;
    DkShader shader, lean, walk, rest;
    DkShader lean_na, walk_na, rest_na; /* picture_fast: the three with the 3D attribute texel read only when needed */
    int na_ready;                       /* ... all three loaded */
    int lean_ready; /* onescreen_lean.comp loaded (hd_pic_split) */
    int walk_ready; /* onescreen_walk.comp loaded (hd_pic_walk) */
    int rest_ready; /* onescreen_rest.comp loaded (pic_fast) */
    DkImage picture[2], dummy_word, dummy_rgba, backdrop;
    int largest; /* the pictures' scale */
    DkFence made[2], shown[2];
    int shown_signalled[2]; /* the present signalled the slot's `shown` (khdays_onescreen_nx_shown) */
    int slot;               /* the last picture's; -1 none in flight */
    int next;               /* the slot the next picture goes to */
    int waited;             /* idle waited the last picture's fence: the stamps then one frame's own */
    /* the backdrop on the GPU: the picture it was made from, sampled as gfx_render.c's backdrop_on_card */
    const uint8_t *backdrop_of;
    int backdrop_w, backdrop_h;
    uint32_t backdrop_sample;
    uint64_t ticks;
    uint32_t pictures_timed;
    uint32_t fold_pics; /* pic_fold: pictures the fold actually took (the log's state it ran at) */
    uint64_t split_tiles, split_lean_tiles; /* the timed pictures' tiles, and of them the plain ones */
    uint64_t split_walk_tiles;              /* hd_pic_walk: and the walked ones */
    uint64_t split_slim_tiles;              /* pic_fast: of the rest, the slim shader's (the generated's the rest) */
    uint32_t flag_block[KHDAYS_PIC_FLAG_BITS]; /* pic_fast rule (3): rest tiles the generated drew, per blocking bit */
    uint32_t flag_drew[KHDAYS_PIC_FLAG_BITS];  /* ... and the slim's tiles' allowed bits: what it actually drew */
    /* pic_slim_anim step 0's pic_block: line (docs/ai-tasks/pic-slim-anim.md): rest tiles blocked from the
     * slim per reason -- a tile counts under every reason that blocks it, anim_only under the animated rule
     * alone (the tiles pic_slim_anim would hand the slim: the prize) */
    uint64_t block_animated, block_anim_only, block_pieces, block_lower, block_image, block_flag;
    uint64_t sanim_win_ticks; /* PICSLIM ab: the pic_slim_anim window's own GPU ticks (its pictures') */
    uint32_t sanim_win_pics;  /* ... and how many pictures those windows waited */
    uint64_t sanim_win_slim;  /* ... and their rest tiles the slim shader drew */
    uint64_t why[KHDAYS_PIC_WHY_COUNT];     /* pic_buckets: the pictures the split drew or left out, with why */
    int split_turn;                         /* hd_pic_split ab: this turn's 300 pictures split (1) or not */
    int fast_turn;                          /* hd_pic_fast ab: this turn's 300 pictures fast (1) or not */
    int pic_turn;                           /* pic_fold / pic_buckets ab: this turn's 300 pictures on (1) */
    uint64_t fast_win_ticks;                /* PIC2 ab: the pic_fast window's own GPU ticks (its pictures') */
    uint32_t fast_win_pics;                 /* ... how many pictures the window timed ... */
    uint64_t fast_win_slim;                 /* ... and their rest tiles the slim shader drew */
    DkShader quad_vert, quad_frag; /* pic_raster: picquad.vert/frag, the lean tiles' quads */
    int quad_ready;                /* ... they loaded (pic_raster) */
    uint32_t *raster_scratch;      /* ... the records' build's marks (one word a shape) */
    uint32_t raster_scratch_room;
    uint64_t raster_win_ticks;  /* PICRASTER ab: the pic_raster window's own GPU ticks (its pictures') */
    uint32_t raster_win_pics;   /* ... how many pictures the window timed ... */
    uint64_t raster_win_quads;  /* ... their quads ... */
    uint64_t raster_win_tiles;  /* ... and their tiles the compute dispatches drew over the quads */
    DkShader quads_vert, quads_frag, quads_bright; /* pic_quads: picquads.vert/frag + the brightness pass */
    int quads_ready;                                /* ... they loaded (pic_quads) */
    int quads_last;    /* the picture just drawn ran by quads (1) or by the compute walk (0): the window's ms */
    uint32_t quads_win_tried;    /* PICQUADS ab: the window's pictures the setting took on ... */
    uint32_t quads_win_frames;   /* ... of those, the ones the quads drew ... */
    uint32_t quads_win_reason[12]; /* ... and why the rest kept the compute pass */
    uint32_t quads_yield;       /* pictures left that pic_overlay keeps (its replay measured faster: pic_quads = on) */
    int quads_streak;           /* the probe's verdicts in one run (+: quads faster, -: overlay faster): the
                                 * yield's hysteresis -- the producer flips only on two verdicts in a row, then
                                 * sticks (quads_yield's 300 pictures). Restarted at every window
                                 * (khdays_onescreen_nx_quads_log): the decision is per scene/window, never
                                 * frame-by-frame */
    uint32_t quads_wait;        /* the last yield's length: doubled at each lost probe, 300 to 4800 */
    uint32_t quads_kept_slow;   /* pictures in a row the kept way was slower than quads_lost_ms */
    double quads_lost_ms;       /* the quads' mean at the probe they lost */
    uint64_t quads_probe_ticks; /* the quads pictures' GPU ticks since the last verdict ... */
    uint32_t quads_probe_pics;  /* ... and how many (the verdict every 60) */
    uint64_t quads_ms_ticks[2]; /* every picture's GPU ticks, by the way it drew (the pic_quads line's pair) */
    uint32_t quads_ms_pics[2];
    /* picture_fast: one window's numbers (the 300 pictures, or an ab window), reset by pfast_say */
    struct {
        uint32_t drawn, drawn_na;       /* pictures drawn, and of them by the _na shaders */
        uint32_t timed, timed_na;       /* pictures whose stamps were read, and of them _na ones */
        uint64_t ticks, ticks_na;       /* their GPU ticks (all, and the _na ones') */
        uint64_t bucket_ticks[5];       /* lean, walk, slim, full, li: the stamps between the dispatches */
        uint64_t bucket_tiles[5];       /* ... and the tiles each drew */
        uint64_t ground_tiles;          /* of the lean tiles, those showing the ground alone */
    } pf;
    /* pic_full_fast: one window's numbers (the 300 pictures, or an ab window), reset by pfull_say */
    struct {
        uint32_t timed, drawn;    /* pictures whose stamps were read, and pictures drawn */
        uint64_t ticks;           /* their GPU ticks */
        uint64_t bucket_ticks[5]; /* lean, walk, slim, full, li: the stamps between the dispatches */
        uint64_t bucket_tiles[5]; /* ... and the tiles each drew */
    } pl;
    uint32_t pf_mask;  /* the stamps the last picture took (bit k: bucket k's end; bit 5: they are read), 0: none */
    int pf_na;         /* ... and it was drawn by the _na shaders */
    int said_bins;
    /* pic_overlay (pic_overlay.h): the record and replay shaders, the overlay buffer (8 bytes a picture texel),
     * which tiles hold a recorded overlay, and one window's census */
    DkShader ovrec, ovrep;
    int ov_ready; /* both shaders loaded */
    DkMemBlock ov_block;
    /* pic_piece_lean (pic_piece.h): onescreen_piece.comp, and one window's census of the animated pictures */
    DkShader piece;
    int piece_ready;
    int pp_last; /* the last picture drawn: 0 an animated picture in an off window, 1 in an on one, 2 not animated */
    struct {
        uint32_t pics_on, pics_off, timed[2], no_split;
        uint64_t tiles, drawn, fb[KHDAYS_PPF_COUNT];
        uint64_t ticks[2];
        double last_ms[2]; /* the latest window's mean animated picture ms, off [0] and on [1] */
    } pp;
    uint32_t ov_bytes, ov_want; /* the buffer's size, and the size the last plan asked for */
    /* pic_overlay_images' own check (pic_overlay.h): image tiles recorded under the proven drawing, then compared */
    int ov_try;                         /* KHDAYS_OV_TRY_* */
    int ov_try_pending;                 /* a picture with a trial is on the GPU: `ov_try_want` is its */
    uint32_t ov_try_at, ov_try_tiles;   /* this picture's trial: its first entry in the split's words, its tiles */
    uint32_t ov_try_n;                  /* the texels to compare, of ov_try_want */
    uint32_t ov_try_skip, ov_try_checked, ov_try_wrong, ov_try_pics;
    struct {
        uint32_t at, want[2];
    } ov_try_want[KHDAYS_OV_TRY_TEXELS];
    KhdaysOv ov;
    uint32_t ov_scale; /* the picture's N the overlay was recorded at (a change forgets it: FSR3D, docking) */
    int f3_on; /* fsr3d: the picture about to be drawn is in an fsr3d-on window */
    struct {
        uint64_t ticks[2];
        unsigned timed[2];
    } f3;
    int ov_last_on; /* the last picture drawn was in an overlay-on window (its stamps then count there) */
    struct {
        uint32_t pics_on, pics_off, timed[2];
        uint64_t tiles, replayed, recorded;
        uint64_t fb[KHDAYS_OVF_COUNT], dirty[KHDAYS_OVD_COUNT];
        uint64_t ticks[2];
        double last_ms[2]; /* the latest window's mean picture ms, off [0] and on [1] (an ab line shows both) */
    } po;
} nx = {.slot = -1};

/* The flag histogram's "name count, name count, ..." for the pic_flags: line (tiles a picture). The names
 * are the flag bits in pic_fast.h's KHDAYS_PIC_FLAG_BITS order (port/gfx/onescreen.h's KOF_*). */
static const char *const flag_names[KHDAYS_PIC_FLAG_BITS] = {
    "lower",     "unnamed2",  "mirror_x", "mirror_y",   "unnamed10", "unnamed20", "repeat_x", "repeat_y",
    "force",     "unnamed200", "round",   "weight",     "unnamed1000", "see_through", "dim",   "3d",
    "image",     "native_fade",
};

static void flag_hist_s(char *out, size_t room, const uint32_t *hist)
{
    size_t at = 0;
    out[0] = '\0';
    for (uint32_t b = 0u; b < KHDAYS_PIC_FLAG_BITS && at + 1u < room; ++b) {
        if (hist[b] != 0u) {
            at += (size_t)snprintf(out + at, room - at, "%s%s %.1f", at != 0u ? " " : "",
                                   flag_names[b], (double)hist[b] / 300.0);
        }
    }
    if (out[0] == '\0') {
        snprintf(out, room, "-");
    }
}

static void give_up(const char *why)
{
    nx.state = -1;
    log_present("hd: %s: the CPU's picture from now on", why);
}

static int image_layout(DkImageLayout *layout, DkImageFormat format, uint32_t w, uint32_t h)
{
    DkImageLayoutMaker maker;
    dkImageLayoutMakerDefaults(&maker, nx.device);
    maker.flags = DkImageFlags_UsageLoadStore;
    maker.format = format;
    maker.dimensions[0] = w;
    maker.dimensions[1] = h;
    dkImageLayoutInitialize(layout, &maker);
    return 1;
}

/* pic_raster's pictures: the quads render into them and the compute passes load and store them (gl2d's
 * own images' flags, gl2d_switch.c) */
static int image_layout_target(DkImageLayout *layout, DkImageFormat format, uint32_t w, uint32_t h)
{
    DkImageLayoutMaker maker;
    dkImageLayoutMakerDefaults(&maker, nx.device);
    maker.flags = DkImageFlags_UsageRender | DkImageFlags_UsageLoadStore;
    maker.format = format;
    maker.dimensions[0] = w;
    maker.dimensions[1] = h;
    dkImageLayoutInitialize(layout, &maker);
    return 1;
}

static uint32_t layout_bytes(const DkImageLayout *layout)
{
    return ALIGN((uint32_t)dkImageLayoutGetSize(layout), dkImageLayoutGetAlignment(layout));
}

static int open_nx(int largest)
{
    DkQueueMaker queue;
    DkCmdBufMaker cmdbuf;
    DkImageLayout picture, word, rgba;
    uint32_t code_at = 0, picture_bytes, word_bytes, rgba_bytes;
    nx.device = khdays_present_device();
    if (nx.device == NULL) {
        return 0;
    }
    dkQueueMakerDefaults(&queue, nx.device);
    /* pic_raster's quads need the graphics pipe and picquad.frag's scratch; pic_quads' its own (picquads.frag);
     * off, the queue is today's exactly (the architect's review: off must be byte-identical) */
    const int raster_queue = khdays_switch_settings()->pic_raster != 0 || khdays_switch_settings()->pic_quads != 0;
    queue.flags = (raster_queue ? DkQueueFlags_Graphics : 0) | DkQueueFlags_Compute | DkQueueFlags_MediumPrio;
    queue.perWarpScratchMemorySize = (raster_queue ? 16 : 8) * DK_PER_WARP_SCRATCH_MEM_ALIGNMENT; /* onescreen.comp's
        2 KB, with room (16: picquad.frag's finish, the lean's algebra compiled for the graphics pipe) */
    nx.queue = dkQueueCreate(&queue);
    dkCmdBufMakerDefaults(&cmdbuf, nx.device);
    nx.cmdbuf = dkCmdBufCreate(&cmdbuf);
    const int walk = khdays_switch_settings()->hd_pic_walk;
    const int pic_fast = khdays_switch_settings()->pic_fast;
    const int pic_raster = khdays_switch_settings()->pic_raster;
    nx.code = khdays_nx_make_code_block(nx.device,
                                   onescreen_comp_dksh_size + onescreen_lean_comp_dksh_size +
                                       (walk ? onescreen_walk_comp_dksh_size : 0u) + 3u * DK_SHADER_CODE_ALIGNMENT +
                                       (pic_fast ? onescreen_rest_comp_dksh_size + DK_SHADER_CODE_ALIGNMENT : 0u) +
                                       (khdays_switch_settings()->picture_fast
                                            ? onescreen_lean_na_comp_dksh_size + onescreen_walk_na_comp_dksh_size +
                                                  onescreen_rest_na_comp_dksh_size + 3u * DK_SHADER_CODE_ALIGNMENT
                                            : 0u) +
                                       (khdays_switch_settings()->pic_overlay
                                            ? onescreen_ovrec_comp_dksh_size + onescreen_ovrep_comp_dksh_size +
                                                  2u * DK_SHADER_CODE_ALIGNMENT
                                            : 0u) +
                                       (khdays_switch_settings()->pic_piece_lean
                                            ? onescreen_piece_comp_dksh_size + DK_SHADER_CODE_ALIGNMENT
                                            : 0u) +
                                       (pic_raster ? picquad_vert_dksh_size + picquad_frag_dksh_size +
                                                         2u * DK_SHADER_CODE_ALIGNMENT
                                                   : 0u) +
                                       (khdays_switch_settings()->pic_quads
                                            ? picquads_vert_dksh_size + picquads_frag_dksh_size +
                                                  picquads_bright_comp_dksh_size + 3u * DK_SHADER_CODE_ALIGNMENT
                                            : 0u),
                                   16,
                                   DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code);
    nx.fixed = khdays_nx_make_block(nx.device, FIXED_BYTES, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    nx.stamps = khdays_nx_make_block(nx.device, 0x100, DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuUncached);
    if (nx.queue == NULL || nx.cmdbuf == NULL || nx.code == NULL || nx.fixed == NULL || nx.stamps == NULL ||
        !khdays_nx_load_shader(nx.code, onescreen_comp_dksh, onescreen_comp_dksh_size, &nx.shader, &code_at)) {
        return 0;
    }
    nx.lean_ready = khdays_nx_load_shader(nx.code, onescreen_lean_comp_dksh, onescreen_lean_comp_dksh_size, &nx.lean,
                                          &code_at);
    log_present("hd: the plain tiles' shader (onescreen_lean.comp, %u bytes) %s", onescreen_lean_comp_dksh_size,
                nx.lean_ready ? "ready" : "would not load: no split");
    if (walk) {
        nx.walk_ready = khdays_nx_load_shader(nx.code, onescreen_walk_comp_dksh, onescreen_walk_comp_dksh_size, &nx.walk,
                                              &code_at);
        log_present("hd: hd_pic_walk's shader (onescreen_walk.comp, %u bytes) %s", onescreen_walk_comp_dksh_size,
                    nx.walk_ready ? "ready" : "would not load: no walk");
    }
    if (pic_fast) {
        nx.rest_ready = khdays_nx_load_shader(nx.code, onescreen_rest_comp_dksh, onescreen_rest_comp_dksh_size, &nx.rest,
                                              &code_at);
        log_present("hd: pic_fast's shader (onescreen_rest.comp, %u bytes) %s", onescreen_rest_comp_dksh_size,
                    nx.rest_ready ? "ready" : "would not load: onescreen.comp draws the rest tiles");
    }
    if (khdays_switch_settings()->picture_fast) {
        nx.na_ready =
            khdays_nx_load_shader(nx.code, onescreen_lean_na_comp_dksh, onescreen_lean_na_comp_dksh_size, &nx.lean_na,
                                  &code_at) &&
            khdays_nx_load_shader(nx.code, onescreen_walk_na_comp_dksh, onescreen_walk_na_comp_dksh_size, &nx.walk_na,
                                  &code_at) &&
            khdays_nx_load_shader(nx.code, onescreen_rest_na_comp_dksh, onescreen_rest_na_comp_dksh_size, &nx.rest_na,
                                  &code_at);
        log_present("hd: picture_fast's shaders (onescreen_lean_na.comp %u, walk_na %u, rest_na %u bytes) %s",
                    onescreen_lean_na_comp_dksh_size, onescreen_walk_na_comp_dksh_size,
                    onescreen_rest_na_comp_dksh_size, nx.na_ready ? "ready" : "would not load: the plain shaders draw");
    }
    if (khdays_switch_settings()->pic_overlay) {
        nx.ov_ready =
            khdays_nx_load_shader(nx.code, onescreen_ovrec_comp_dksh, onescreen_ovrec_comp_dksh_size, &nx.ovrec,
                                  &code_at) &&
            khdays_nx_load_shader(nx.code, onescreen_ovrep_comp_dksh, onescreen_ovrep_comp_dksh_size, &nx.ovrep,
                                  &code_at);
        log_present("hd: pic_overlay's shaders (onescreen_ovrec.comp %u, onescreen_ovrep.comp %u bytes) %s",
                    onescreen_ovrec_comp_dksh_size, onescreen_ovrep_comp_dksh_size,
                    nx.ov_ready ? "ready" : "would not load: every tile is walked");
    }
    if (khdays_switch_settings()->pic_piece_lean) {
        nx.piece_ready = khdays_nx_load_shader(nx.code, onescreen_piece_comp_dksh, onescreen_piece_comp_dksh_size,
                                               &nx.piece, &code_at);
        log_present("hd: pic_piece_lean's shader (onescreen_piece.comp, %u bytes) %s", onescreen_piece_comp_dksh_size,
                    nx.piece_ready ? "ready" : "would not load: the generated shader draws the pieces' tiles");
    }
    if (pic_raster) {
        nx.quad_ready =
            khdays_nx_load_shader(nx.code, picquad_vert_dksh, picquad_vert_dksh_size, &nx.quad_vert, &code_at) &&
            khdays_nx_load_shader(nx.code, picquad_frag_dksh, picquad_frag_dksh_size, &nx.quad_frag, &code_at);
        log_present("hd: pic_raster's shaders (picquad.vert %u, picquad.frag %u bytes) %s", picquad_vert_dksh_size,
                    picquad_frag_dksh_size, nx.quad_ready ? "ready" : "would not load: the lean compute draws");
    }
    if (khdays_switch_settings()->pic_quads != 0) {
        nx.quads_ready = khdays_nx_load_shader(nx.code, picquads_vert_dksh, picquads_vert_dksh_size, &nx.quads_vert,
                                               &code_at) &&
                         khdays_nx_load_shader(nx.code, picquads_frag_dksh, picquads_frag_dksh_size, &nx.quads_frag,
                                               &code_at) &&
                         khdays_nx_load_shader(nx.code, picquads_bright_comp_dksh, picquads_bright_comp_dksh_size,
                                               &nx.quads_bright, &code_at);
        log_present("hd: pic_quads' shaders (picquads.vert %u, picquads.frag %u, picquads_bright.comp %u bytes) %s",
                    picquads_vert_dksh_size, picquads_frag_dksh_size, picquads_bright_comp_dksh_size,
                    nx.quads_ready ? "ready" : "would not load: the compute walk draws");
    }
    memset(dkMemBlockGetCpuAddr(nx.fixed), 0, AT_CMD);
    {
        DkSampler sampler;
        dkSamplerDefaults(&sampler);
        dkSamplerDescriptorInitialize(
            (DkSamplerDescriptor *)((uint8_t *)dkMemBlockGetCpuAddr(nx.fixed) + AT_SAMPLERS), &sampler);
    }

    /* the two pictures at the largest scale asked; the stand-ins for a missing 3D, HUD or backdrop */
    (raster_queue ? image_layout_target : image_layout)(&picture, DkImageFormat_RGBA8_Unorm,
                                                        (uint32_t)(MAX_COLUMNS * largest),
                        (uint32_t)(H * largest));
    image_layout(&word, DkImageFormat_R32_Uint, 8, 8);
    image_layout(&rgba, DkImageFormat_RGBA8_Unorm, 8, 8);
    picture_bytes = layout_bytes(&picture);
    word_bytes = layout_bytes(&word);
    rgba_bytes = layout_bytes(&rgba);
    nx.pictures = khdays_nx_make_block(nx.device, 2 * picture_bytes, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
    nx.dummies = khdays_nx_make_block(nx.device, word_bytes + rgba_bytes,
                                      DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
    if (nx.pictures == NULL || nx.dummies == NULL) {
        return 0;
    }
    dkImageInitialize(&nx.picture[0], &picture, nx.pictures, 0);
    dkImageInitialize(&nx.picture[1], &picture, nx.pictures, picture_bytes);
    dkImageInitialize(&nx.dummy_word, &word, nx.dummies, 0);
    dkImageInitialize(&nx.dummy_rgba, &rgba, nx.dummies, word_bytes);
    nx.largest = largest;
    log_present("hd: the GPU draws the picture (onescreen.comp, %u bytes of code), up to %dx: 2 x %u KB",
                onescreen_comp_dksh_size, largest, picture_bytes / 1024u);
    return 1;
}

/* A block grown to hold `bytes` (made again, larger, when not): the GPU is done with the old one. */
static int room(DkMemBlock *block, uint32_t *have, uint32_t bytes, uint32_t flags)
{
    if (bytes <= *have) {
        return 1;
    }
    if (*block != NULL) {
        khdays_nx_free_block(*block);
    }
    *have = ALIGN(bytes + bytes / 2, DK_MEMBLOCK_ALIGNMENT);
    *block = khdays_nx_make_block(nx.device, *have, flags);
    if (*block == NULL) {
        *have = 0;
        return 0;
    }
    return 1;
}

/* gfx_render.c's backdrop_on_card: 64 texels spread over the picture (FNV-1a), with its address and size,
 * say whether the GPU's copy is still it. */
static uint32_t backdrop_sample(const KhdaysOneScreenDraw *one)
{
    const uint32_t texels = (uint32_t)one->backdrop_w * (uint32_t)one->backdrop_h;
    uint32_t sample = 2166136261u;
    for (uint32_t k = 0; k < 64; ++k) {
        uint32_t texel;
        memcpy(&texel, one->backdrop + (size_t)((uint64_t)(texels - 1u) * k / 63u) * 4u, 4);
        sample = (sample ^ texel) * 16777619u;
    }
    return sample;
}

/* The backdrop's image, its texels staged for the list to copy when it changed (*upload). NULL: none. */
static const DkImage *backdrop_image(const KhdaysOneScreenDraw *one, int *upload)
{
    DkImageLayout layout;
    uint32_t sample, bytes;
    *upload = 0;
    if (one->backdrop == NULL || one->backdrop_w <= 0 || one->backdrop_h <= 0) {
        return NULL;
    }
    sample = backdrop_sample(one);
    if (nx.backdrop_of == one->backdrop && nx.backdrop_w == one->backdrop_w && nx.backdrop_h == one->backdrop_h &&
        nx.backdrop_sample == sample) {
        return &nx.backdrop;
    }
    nx.backdrop_of = NULL;
    image_layout(&layout, DkImageFormat_RGBA8_Unorm, (uint32_t)one->backdrop_w, (uint32_t)one->backdrop_h);
    bytes = (uint32_t)one->backdrop_w * (uint32_t)one->backdrop_h * 4u;
    if (!room(&nx.backdrop_block, &nx.backdrop_bytes, layout_bytes(&layout),
              DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image) ||
        !room(&nx.backdrop_staging, &nx.staging_bytes, bytes,
              DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached)) {
        return NULL;
    }
    dkImageInitialize(&nx.backdrop, &layout, nx.backdrop_block, 0);
    memcpy(dkMemBlockGetCpuAddr(nx.backdrop_staging), one->backdrop, bytes);
    nx.backdrop_of = one->backdrop;
    nx.backdrop_w = one->backdrop_w;
    nx.backdrop_h = one->backdrop_h;
    nx.backdrop_sample = sample;
    *upload = 1;
    return &nx.backdrop;
}

static void describe(int index, const DkImage *image)
{
    DkImageView view;
    dkImageViewDefaults(&view, image);
    dkImageDescriptorInitialize(
        (DkImageDescriptor *)((uint8_t *)dkMemBlockGetCpuAddr(nx.fixed) + AT_DESCRIPTORS +
                              (uint32_t)index * DK_IMAGE_DESCRIPTOR_ALIGNMENT),
        &view, index < DESCRIPTORS, false); /* the images loaded and stored; past them, textures */
}

static void pfast_say(const char *label);
static void pfull_say(const char *label);
static void ov_say(void);
static void pp_say(void);

/* FSR3D: the window the next picture is drawn in, and the window's picture GPU ms mean (on, off), cleared */
void khdays_onescreen_nx_fsr3d_window(int on)
{
    nx.f3_on = on != 0;
}

void khdays_onescreen_nx_fsr3d_take(double *ms_on, double *ms_off)
{
    const double ms = 1.0 / GPU_TICKS_PER_MS;
    *ms_on = nx.f3.timed[1] != 0u ? (double)nx.f3.ticks[1] * ms / (double)nx.f3.timed[1] : 0.0;
    *ms_off = nx.f3.timed[0] != 0u ? (double)nx.f3.ticks[0] * ms / (double)nx.f3.timed[0] : 0.0;
    memset(&nx.f3, 0, sizeof(nx.f3));
}

/* pic_overlay_images: the picture is made; what the record shader stored for its trial texels, against the images' own */
static void ov_try_read(void)
{
    const uint32_t *got = nx.ov_block != NULL ? (const uint32_t *)dkMemBlockGetCpuAddr(nx.ov_block) : NULL;
    nx.ov_try_pending = 0;
    if (got == NULL || nx.ov_try != KHDAYS_OV_TRY_UNTESTED) {
        return;
    }
    for (uint32_t k = 0; k < nx.ov_try_n; ++k) {
        const uint32_t at = nx.ov_try_want[k].at;
        if ((at + 1u) * 8u > nx.ov_bytes) {
            continue;
        }
        ++nx.ov_try_checked;
        if (got[at * 2u] != nx.ov_try_want[k].want[0] || (got[at * 2u + 1u] & KHDAYS_OV_TRY_MASK) != nx.ov_try_want[k].want[1]) {
            if (nx.ov_try_wrong++ < 6u) {
                log_present("pic_overlay_images: texel %u: the GPU stored %08x %08x, its image says %08x %08x", at,
                            got[at * 2u], got[at * 2u + 1u], nx.ov_try_want[k].want[0], nx.ov_try_want[k].want[1]);
            }
        }
    }
    ++nx.ov_try_pics;
    nx.ov_try = khdays_ov_try_verdict(nx.ov_try_checked, nx.ov_try_wrong);
    if (nx.ov_try != KHDAYS_OV_TRY_UNTESTED) {
        log_present("pic_overlay_images: checked on this console: %u of %u texels right (%u pictures): %s",
                    nx.ov_try_checked - nx.ov_try_wrong, nx.ov_try_checked, nx.ov_try_pics,
                    nx.ov_try == KHDAYS_OV_TRY_GOOD ? "image tiles are recorded and replayed"
                                                    : "NOT used, image tiles drawn as before");
    } else if (nx.ov_try_pics == 3000u) {
        log_present("pic_overlay_images: still unchecked after 3000 pictures (%u texels): image tiles drawn as before",
                    nx.ov_try_checked);
    }
}

int khdays_onescreen_nx_idle(void)
{
    const int slot = nx.slot;
    if (nx.state <= 0 || slot < 0) {
        return nx.state >= 0;
    }
    nx.slot = -1;
    if (dkFenceWait(&nx.made[slot], WAIT_NS) != DkResult_Success) {
        /* slow (the 3D before it at N) ends in the grace; a GPU that hung does not */
        if (dkFenceWait(&nx.made[slot], 2000000000ll) != DkResult_Success) {
            const uint64_t *stamp = (const uint64_t *)dkMemBlockGetCpuAddr(nx.stamps);
            armDCacheFlush((void *)stamp, 32);
            log_present("hd: hung; the pass reached: start %d, end %d", stamp[1] != 0, stamp[3] != 0);
            give_up("the GPU did not make the picture in 2 seconds (hung)");
            return 0;
        }
        log_present("hd: the picture took over 100 ms (the GPU slow, not hung)");
    }
    if (nx.ov_try_pending) {
        ov_try_read();
    }
    {
        /* the GPU's own time ({value, timestamp} reports, 614.4 MHz ticks) */
        const uint64_t *stamp = (const uint64_t *)dkMemBlockGetCpuAddr(nx.stamps);
        armDCacheFlush((void *)stamp, 32);
        nx.waited = 1; /* the stamps now the waited picture's own, until one is drawn again */
        khdays_overlap_settled(); /* gpu_overlap: nothing in flight reads the HD buffer or the 2D's and 3D's images */
        nx.ticks += stamp[3] - stamp[1];
        if (!nx.quads_last) { /* a quads picture is no overlay picture: its time is the pic_quads line's */
            nx.po.ticks[nx.ov_last_on] += stamp[3] - stamp[1]; /* pic_overlay: the window it ran in */
            ++nx.po.timed[nx.ov_last_on];
            if (nx.quads_yield != 0u) { /* the scene changed: 30 pictures in a row slower than the quads were */
                const double kept = (double)(stamp[3] - stamp[1]) / GPU_TICKS_PER_MS;
                nx.quads_kept_slow = kept > nx.quads_lost_ms ? nx.quads_kept_slow + 1u : 0u;
                if (nx.quads_kept_slow >= 30u) {
                    nx.quads_yield = 0u;
                    nx.quads_wait = 0u;
                    nx.quads_kept_slow = 0u;
                }
            }
        } else if (khdays_switch_settings()->pic_quads == 1 && khdays_switch_settings()->pic_overlay != 0) {
            /* pic_quads = on beside pic_overlay: the overlay's replay (gameplay picture 9.4 -> 2.6 ms measured)
             * must not be given away. Every 60 quads pictures their mean is held against the overlay's own
             * mean (the pictures it timed, else the measured 2.6 ms). The verdicts run in streaks
             * (quads_streak): only two slower verdicts IN A ROW hand the next 300 pictures to the overlay
             * (one noisy probe -- a scene's first frames, a texture upload -- must not flip the producer),
             * and the streak restarts at every window line: the decision is per scene/window and then the
             * producer sticks. ab never yields: it is the honest comparison. */
            nx.quads_probe_ticks += stamp[3] - stamp[1];
            if (++nx.quads_probe_pics == 60u) {
                const double ms = (double)nx.quads_probe_ticks / GPU_TICKS_PER_MS / 60.0;
                const double ref = nx.po.timed[1] != 0u
                                       ? (double)nx.po.ticks[1] / GPU_TICKS_PER_MS / (double)nx.po.timed[1]
                                       : 2.6;
                nx.quads_streak = ms > ref ? (nx.quads_streak < 0 ? nx.quads_streak - 1 : -1)
                                           : (nx.quads_streak > 0 ? nx.quads_streak + 1 : 1);
                if (nx.quads_streak <= -2) {
                    /* lost again: the next probe later (300, 600 ... 4800 pictures), not 120 slow pictures in each
                     * 420; the wait ends early when the kept way slows (below) */
                    nx.quads_wait = nx.quads_wait == 0u ? 300u : nx.quads_wait < 4800u ? nx.quads_wait * 2u : 4800u;
                    nx.quads_yield = nx.quads_wait;
                    nx.quads_lost_ms = ms;
                    nx.quads_kept_slow = 0u;
                    nx.quads_streak = 0;
                }
                if (nx.quads_streak > 0) {
                    nx.quads_wait = 0u; /* the quads won: a later loss starts from the short wait */
                }
                nx.quads_probe_ticks = 0u;
                nx.quads_probe_pics = 0u;
            }
        }
        nx.f3.ticks[nx.f3_on] += stamp[3] - stamp[1]; /* fsr3d: the window it ran in */
        ++nx.f3.timed[nx.f3_on];
        if (nx.pp_last < 2) {
            nx.pp.ticks[nx.pp_last] += stamp[3] - stamp[1]; /* pic_piece_lean: an animated picture, the window it ran in */
            ++nx.pp.timed[nx.pp_last];
        }
        if (nx.pf_mask != 0u) {
            /* picture_fast: the stamps between the dispatches (bucket k ended at stamp[5 + 2k]); a stamp not
             * after the one before it (the front end reached it early) leaves that bucket 0 and the next
             * one carries the time, so the sum never exceeds the whole */
            uint64_t prev = stamp[1];
            armDCacheFlush((void *)stamp, 0x80);
            for (uint32_t k = 0; k < 5u; ++k) {
                const uint64_t at = stamp[5 + 2u * k];
                if ((nx.pf_mask & (1u << k)) != 0u && at >= prev && at != 0u) {
                    nx.pf.bucket_ticks[k] += at - prev;
                    nx.pl.bucket_ticks[k] += at - prev;
                    prev = at;
                }
            }
            ++nx.pl.timed;
            nx.pl.ticks += stamp[3] - stamp[1];
            ++nx.pf.timed;
            nx.pf.ticks += stamp[3] - stamp[1];
            if (nx.pf_na) {
                ++nx.pf.timed_na;
                nx.pf.ticks_na += stamp[3] - stamp[1];
            }
            nx.pf_mask = 0u;
        }
        nx.fast_win_ticks += stamp[3] - stamp[1]; /* PIC2 ab: the pic_fast window's own */
        ++nx.fast_win_pics;
        nx.sanim_win_ticks += stamp[3] - stamp[1]; /* PICSLIM ab: the pic_slim_anim window's own */
        ++nx.sanim_win_pics;
        nx.raster_win_ticks += stamp[3] - stamp[1]; /* PICRASTER ab: the pic_raster window's own */
        ++nx.raster_win_pics;
        nx.quads_ms_ticks[nx.quads_last != 0] += stamp[3] - stamp[1]; /* PICQUADS: by the way it drew */
        ++nx.quads_ms_pics[nx.quads_last != 0];
        if (++nx.pictures_timed == 300) {
            const int split = khdays_switch_settings()->hd_pic_split;
            const int fast = khdays_switch_settings()->hd_pic_fast;
            const int fold = khdays_switch_settings()->pic_fold;
            const int buckets = khdays_switch_settings()->pic_buckets;
            const char *const fast_mode = fast == 2 ? (nx.fast_turn ? "ab: on" : "ab: off") : fast ? "on" : "off";
            const int picfast = khdays_switch_settings()->pic_fast;
            const char *const picfast_mode =
                picfast == 2 ? "ab (the pic_fast windows below name each mode)" : picfast ? "on" : "off";
            const char *const picfast_note = picfast != 0 && !nx.rest_ready ? " (its shader would not load)" : "";
            char fold_s[40] = "", bucket_s[384] = "";
            const int sanim = khdays_switch_settings()->pic_slim_anim;
            char sanim_s[56] = "";
            if (sanim != 0) {
                snprintf(sanim_s, sizeof(sanim_s), ", pic_slim_anim %s",
                         sanim == 2 ? "ab (its windows below name each mode)" : "on");
            }
            if (fold != 0) {
                snprintf(fold_s, sizeof(fold_s), ", pic_fold %s",
                         khdays_pic_fold_says(fold, nx.pic_turn, nx.fold_pics));
            }
            if (khdays_pic_buckets_active(buckets, nx.pic_turn)) {
                snprintf(bucket_s, sizeof(bucket_s),
                         "; buckets: lean %.0f walk %.0f rest %.0f tiles a picture (slim %.0f of them), %llu split,"
                         " %llu unsplit (off %llu, no lean %llu, no lists %llu, animated %llu)",
                         (double)nx.split_lean_tiles / 300.0, (double)nx.split_walk_tiles / 300.0,
                         (double)(nx.split_tiles - nx.split_lean_tiles - nx.split_walk_tiles) / 300.0,
                         (double)nx.split_slim_tiles / 300.0,
                         (unsigned long long)nx.why[KHDAYS_PIC_WHY_SPLIT],
                         (unsigned long long)(nx.why[KHDAYS_PIC_WHY_OFF] + nx.why[KHDAYS_PIC_WHY_NO_LEAN] +
                                              nx.why[KHDAYS_PIC_WHY_NO_LISTS] + nx.why[KHDAYS_PIC_WHY_ANIMATED]),
                         (unsigned long long)nx.why[KHDAYS_PIC_WHY_OFF],
                         (unsigned long long)nx.why[KHDAYS_PIC_WHY_NO_LEAN],
                         (unsigned long long)nx.why[KHDAYS_PIC_WHY_NO_LISTS],
                         (unsigned long long)nx.why[KHDAYS_PIC_WHY_ANIMATED]);
            }
            if (picfast != 0 && split != 0) {
                char block_s[256], drew_s[256];
                flag_hist_s(block_s, sizeof(block_s), nx.flag_block);
                flag_hist_s(drew_s, sizeof(drew_s), nx.flag_drew);
                log_present("pic_flags (tiles a picture): blocked to the generated: %s; the slim drew: %s",
                            block_s, drew_s);
            }
            {
                /* pic_slim_anim step 0's measure (default ON): per reason what kept rest tiles off the slim
                 * (a tile counts under every reason that blocks it; animated-only: the animated rule alone
                 * -- the tiles pic_slim_anim would hand the slim, the prize one hardware run should name) */
                log_present("pic_block (tiles a picture): animated %.0f (animated-only %.0f: the pic_slim_anim "
                            "prize), pieces %.0f, lower %.0f, image %.0f, flag %.0f",
                            (double)nx.block_animated / 300.0, (double)nx.block_anim_only / 300.0,
                            (double)nx.block_pieces / 300.0, (double)nx.block_lower / 300.0,
                            (double)nx.block_image / 300.0, (double)nx.block_flag / 300.0);
            }
            if (split == 0) {
                log_present("pic: the GPU's own time for the picture %.2f ms each (pic_fast %s%s, hd_pic_fast %s%s%s)%s",
                            nx.ticks / GPU_TICKS_PER_MS / 300.0, picfast_mode, picfast_note, fast_mode, fold_s,
                            sanim_s, bucket_s);
            } else {
                log_present("pic: the GPU's own time for the picture %.2f ms each (pic_fast %s%s, hd_pic_split %s,"
                            " %.0f%% plain tiles, hd_pic_fast %s, hd_pic_walk %s: %.0f%% walked tiles%s%s)%s",
                            nx.ticks / GPU_TICKS_PER_MS / 300.0, picfast_mode, picfast_note,
                            split == 2 ? (nx.split_turn ? "ab: on" : "ab: off") : "on",
                            nx.split_tiles != 0 ? 100.0 * (double)nx.split_lean_tiles / (double)nx.split_tiles : 0.0,
                            fast_mode, nx.walk_ready ? "on" : "off",
                            nx.split_tiles != 0 ? 100.0 * (double)nx.split_walk_tiles / (double)nx.split_tiles : 0.0,
                            fold_s, sanim_s, bucket_s);
            }
            if (khdays_switch_settings()->pic_overlay != 0) {
                ov_say();
            }
            if (khdays_switch_settings()->pic_piece_lean != 0) {
                pp_say();
            }
            if (khdays_switch_settings()->picture_fast == 1) {
                pfast_say("on"); /* the 300 pictures' own window (ab: compose2d's turn boundary prints it) */
            }
            if (khdays_switch_settings()->pic_full_fast == 1) {
                pfull_say("on"); /* PICFULL: the same (ab: compose2d's turn boundary prints it) */
            }
            nx.pic_turn = khdays_pic_next_turn(nx.pic_turn, nx.pictures_timed);
            nx.split_turn ^= 1;
            nx.fast_turn ^= 1;
            nx.fold_pics = 0;
            nx.split_tiles = 0;
            nx.split_lean_tiles = 0;
            nx.split_walk_tiles = 0;
            nx.split_slim_tiles = 0;
            memset(nx.flag_block, 0, sizeof(nx.flag_block));
            memset(nx.flag_drew, 0, sizeof(nx.flag_drew));
            nx.block_animated = nx.block_anim_only = nx.block_pieces = 0;
            nx.block_lower = nx.block_image = nx.block_flag = 0;
            memset(nx.why, 0, sizeof(nx.why));
            nx.ticks = 0;
            nx.pictures_timed = 0;
        }
    }
    return 1;
}

/* PICFAST: the window's line -- the picture's GPU ms by pass (the stamps between the dispatches: lean,
 * walk, slim rest, generated rest), the tiles each drew and how many of the lean tiles show the ground
 * alone, how often the _na shaders drew (the fast path), and the GPU ms of the pictures by path. The
 * counters cover the pictures waited since the line before (a window's last one or two may land in the next
 * -- the noise floor). Bucket ms are the time between the dispatches' own stamps, which the front end may
 * reach before the work before it ends: read them as a split of the total, not exact. */
static void pfast_say(const char *label)
{
    const double ms = 1.0 / GPU_TICKS_PER_MS;
    const double t = nx.pf.timed != 0u ? 1.0 / (double)nx.pf.timed : 0.0;
    const double d = nx.pf.drawn != 0u ? 1.0 / (double)nx.pf.drawn : 0.0;
    const uint32_t plain = nx.pf.timed - nx.pf.timed_na;
    log_present("picture_fast %s: picture %.2f ms each (%u timed; lean %.2f walk %.2f slim %.2f full %.2f ms), "
                "tiles a picture: lean %.0f (ground only %.0f) walk %.0f slim %.0f full %.0f; the fast path drew %u "
                "of %u pictures (%.2f ms each; the others %.2f ms)%s",
                label, (double)nx.pf.ticks * ms * t, nx.pf.timed, (double)nx.pf.bucket_ticks[0] * ms * t,
                (double)nx.pf.bucket_ticks[1] * ms * t, (double)nx.pf.bucket_ticks[2] * ms * t,
                (double)nx.pf.bucket_ticks[3] * ms * t, (double)nx.pf.bucket_tiles[0] * d,
                (double)nx.pf.ground_tiles * d, (double)nx.pf.bucket_tiles[1] * d, (double)nx.pf.bucket_tiles[2] * d,
                (double)nx.pf.bucket_tiles[3] * d, nx.pf.drawn_na, nx.pf.drawn,
                nx.pf.timed_na != 0u ? (double)nx.pf.ticks_na * ms / (double)nx.pf.timed_na : 0.0,
                plain != 0u ? (double)(nx.pf.ticks - nx.pf.ticks_na) * ms / (double)plain : 0.0,
                khdays_switch_settings()->picture_fast != 0 && !nx.na_ready ? " (its shaders would not load)" : "");
    memset(&nx.pf, 0, sizeof(nx.pf));
}

/* PICOVERLAY: the 300-picture line -- the tiles replayed and recorded of all the picture's tiles, the picture's GPU ms
 * in the overlay-on windows against the off ones (an ab run shows both: each is its latest window's mean), why tiles
 * could not be overlay tiles (fallbacks, tiles a picture) and why recorded ones were recorded. */
static void ov_say(void)
{
    static const char *const fb_names[KHDAYS_OVF_COUNT] = {"-",         "no_split",   "animated", "over2d",
                                                           "pieces",    "flags",      "unreadable", "no_shader",
                                                           "no_memory", "unknown_2d"};
    static const char *const dirty_names[KHDAYS_OVD_COUNT] = {"-", "first", "global", "shapes", "2d_rect", "2d_whole"};
    const double ms = 1.0 / GPU_TICKS_PER_MS;
    const double pics = (double)(nx.po.pics_on + nx.po.pics_off);
    const double d = pics != 0.0 ? 1.0 / pics : 0.0;
    const double all = nx.po.tiles != 0u ? 100.0 / (double)nx.po.tiles : 0.0;
    char fb[200], dirty[120];
    size_t at = 0;
    fb[0] = dirty[0] = '\0';
    for (int k = 1; k < KHDAYS_OVF_COUNT && at + 1u < sizeof(fb); ++k) {
        if (nx.po.fb[k] != 0u) {
            at += (size_t)snprintf(fb + at, sizeof(fb) - at, "%s%s %.1f", at != 0u ? ", " : "", fb_names[k],
                                   (double)nx.po.fb[k] * d);
        }
    }
    if (fb[0] == '\0') {
        snprintf(fb, sizeof(fb), "none");
    }
    at = 0;
    for (int k = 1; k < KHDAYS_OVD_COUNT && at + 1u < sizeof(dirty); ++k) {
        if (nx.po.dirty[k] != 0u) {
            at += (size_t)snprintf(dirty + at, sizeof(dirty) - at, "%s%s %.1f", at != 0u ? ", " : "", dirty_names[k],
                                   (double)nx.po.dirty[k] * d);
        }
    }
    if (dirty[0] == '\0') {
        snprintf(dirty, sizeof(dirty), "none");
    }
    for (int m = 0; m < 2; ++m) {
        if (nx.po.timed[m] != 0u) {
            nx.po.last_ms[m] = (double)nx.po.ticks[m] * ms / (double)nx.po.timed[m];
        }
    }
    log_present("pic_overlay: %s window, tiles replayed %.1f%% / recorded %.1f%% (%u pictures on, %u off), picture "
                "GPU ms mean %.2f (window on) vs %.2f (off); fallbacks (tiles a picture): %s; recorded because: %s%s",
                nx.po.pics_on >= nx.po.pics_off ? "on" : "off", (double)nx.po.replayed * all,
                (double)nx.po.recorded * all, nx.po.pics_on, nx.po.pics_off, nx.po.last_ms[1], nx.po.last_ms[0], fb,
                dirty, nx.ov_ready ? "" : " (its shaders would not load)");
    memset(nx.po.fb, 0, sizeof(nx.po.fb));
    memset(nx.po.dirty, 0, sizeof(nx.po.dirty));
    memset(nx.po.ticks, 0, sizeof(nx.po.ticks));
    nx.po.pics_on = nx.po.pics_off = 0u;
    nx.po.timed[0] = nx.po.timed[1] = 0u;
    nx.po.tiles = nx.po.replayed = nx.po.recorded = 0u;
}

/* PICPIECE: the 300-picture line -- of the animated pictures' tiles a piece reaches (a picture), those the piece pass drew
 * and why the others stayed the generated shader's (no_split: pictures with no tile lists at all, the whole picture the
 * unsplit pass's), and the animated pictures' GPU ms in the on windows against the off ones (an ab run shows both: each
 * is its latest window's mean). */
static void pp_say(void)
{
    static const char *const fb_names[KHDAYS_PPF_COUNT] = {"-", "off", "no_shader", "not_animated", "no_piece", "shapes"};
    const double ms = 1.0 / GPU_TICKS_PER_MS;
    const double pics = (double)(nx.pp.pics_on + nx.pp.pics_off);
    const double d = pics != 0.0 ? 1.0 / pics : 0.0;
    char fb[160];
    size_t at = 0;
    fb[0] = '\0';
    for (int k = KHDAYS_PPF_NO_SHADER; k < KHDAYS_PPF_COUNT && at + 1u < sizeof(fb); ++k) {
        if (k != KHDAYS_PPF_NOT_ANIM && k != KHDAYS_PPF_NO_PIECE && nx.pp.fb[k] != 0u) {
            at += (size_t)snprintf(fb + at, sizeof(fb) - at, "%s%s %.1f", at != 0u ? ", " : "", fb_names[k],
                                   (double)nx.pp.fb[k] * d);
        }
    }
    if (nx.pp.no_split != 0u) {
        at += (size_t)snprintf(fb + at, sizeof(fb) - at, "%sno_split %.1f", at != 0u ? ", " : "",
                               (double)nx.pp.no_split * d);
    }
    if (fb[0] == '\0') {
        snprintf(fb, sizeof(fb), "none");
    }
    for (int m = 0; m < 2; ++m) {
        if (nx.pp.timed[m] != 0u) {
            nx.pp.last_ms[m] = (double)nx.pp.ticks[m] * ms / (double)nx.pp.timed[m];
        }
    }
    log_present("pic_piece_lean: %s window, %u animated pictures on, %u off; tiles a picture drawn by the piece pass "
                "%.1f of %.1f; animated picture GPU ms mean %.2f (window on) vs %.2f (off); kept by the generated "
                "shader: %s%s",
                nx.pp.pics_on >= nx.pp.pics_off ? "on" : "off", nx.pp.pics_on, nx.pp.pics_off,
                (double)nx.pp.drawn * d, (double)nx.pp.tiles * d, nx.pp.last_ms[1], nx.pp.last_ms[0], fb,
                nx.piece_ready ? "" : " (its shader would not load)");
    memset(&nx.pp.fb, 0, sizeof(nx.pp.fb));
    memset(nx.pp.ticks, 0, sizeof(nx.pp.ticks));
    nx.pp.pics_on = nx.pp.pics_off = 0u;
    nx.pp.timed[0] = nx.pp.timed[1] = 0u;
    nx.pp.no_split = 0u;
    nx.pp.tiles = nx.pp.drawn = 0u;
}

/* PICFULL: pic_full_fast's window line -- the picture's GPU ms by pass (the stamps picture_fast's pass
 * takes between the dispatches: lean, walk, slim rest, generated rest, and the li dispatch last) and the
 * tiles each drew, so the saving shows as full's tiles and ms moving to li's (the same picture's total
 * falling). The same noise floor as pfast_say's. */
static void pfull_say(const char *label)
{
    const double ms = 1.0 / GPU_TICKS_PER_MS;
    const double t = nx.pl.timed != 0u ? 1.0 / (double)nx.pl.timed : 0.0;
    const double d = nx.pl.drawn != 0u ? 1.0 / (double)nx.pl.drawn : 0.0;
    log_present("pic_full_fast %s: picture %.2f ms each (%u timed; lean %.2f walk %.2f slim %.2f full %.2f "
                "li %.2f ms), tiles a picture: lean %.0f walk %.0f slim %.0f full %.0f li %.0f%s",
                label, (double)nx.pl.ticks * ms * t, nx.pl.timed, (double)nx.pl.bucket_ticks[0] * ms * t,
                (double)nx.pl.bucket_ticks[1] * ms * t, (double)nx.pl.bucket_ticks[2] * ms * t,
                (double)nx.pl.bucket_ticks[3] * ms * t, (double)nx.pl.bucket_ticks[4] * ms * t,
                (double)nx.pl.bucket_tiles[0] * d, (double)nx.pl.bucket_tiles[1] * d,
                (double)nx.pl.bucket_tiles[2] * d, (double)nx.pl.bucket_tiles[3] * d,
                (double)nx.pl.bucket_tiles[4] * d, nx.rest_ready ? "" : " (the slim shader would not load)");
    memset(&nx.pl, 0, sizeof(nx.pl));
}

/* PICFULL: the ab line compose2d_deko3d.c prints at the ++lever_turn boundary, right after the flip --
 * `label` names the window that JUST ran (pic_fast.h's khdays_pic_fast_ab_says). */
void khdays_onescreen_nx_pfull_log(const char *label)
{
    pfull_say(label);
}

/* PICFAST: the ab line compose2d_deko3d.c prints at the ++lever_turn boundary, right after the flip --
 * `label` names the window that JUST ran (pic_fast.h's khdays_pic_fast_ab_says). */
void khdays_onescreen_nx_pfast_log(const char *label)
{
    pfast_say(label);
}

/* PIC2: the ab line compose2d_deko3d.c prints at the ++lever_turn boundary, right after the flip --
 * `label` names the window that JUST ran (pic_fast.h's khdays_pic_fast_ab_says). What the window's
 * pictures cost on the GPU (the stamps' own time, the pic: line's measure) and how many of their rest
 * tiles the slim shader drew: the ab pair's whole comparison. The counters cover the pictures waited
 * since the line before (a window's last one or two may land in the next -- the noise floor). */
void khdays_onescreen_nx_fast_log(const char *label)
{
    log_present("pic_fast %s: the picture %.2f ms each (%u pictures), the slim drew %.0f of the rest "
                "tiles a picture",
                label,
                nx.fast_win_pics != 0u ? (double)nx.fast_win_ticks / GPU_TICKS_PER_MS / (double)nx.fast_win_pics
                                       : 0.0,
                nx.fast_win_pics, nx.fast_win_pics != 0u ? (double)nx.fast_win_slim / (double)nx.fast_win_pics : 0.0);
    nx.fast_win_ticks = 0;
    nx.fast_win_pics = 0u;
    nx.fast_win_slim = 0;
}

/* PICSLIM: the pic_slim_anim ab line compose2d_deko3d.c prints at the ++lever_turn boundary, right after
 * the flip -- `label` names the window that JUST ran (pic_fast.h's khdays_pic_fast_ab_says). The same
 * measures as the pic_fast line above, but this lever's own windows' counters (both ab levers may run). */
void khdays_onescreen_nx_sanim_log(const char *label)
{
    log_present("pic_slim_anim %s: the picture %.2f ms each (%u pictures), the slim drew %.0f of the rest "
                "tiles a picture",
                label,
                nx.sanim_win_pics != 0u ? (double)nx.sanim_win_ticks / GPU_TICKS_PER_MS / (double)nx.sanim_win_pics
                                        : 0.0,
                nx.sanim_win_pics,
                nx.sanim_win_pics != 0u ? (double)nx.sanim_win_slim / (double)nx.sanim_win_pics : 0.0);
    nx.sanim_win_ticks = 0;
    nx.sanim_win_pics = 0u;
    nx.sanim_win_slim = 0;
}

/* PICRASTER: the pic_raster ab line compose2d_deko3d.c prints at the ++lever_turn boundary, right after
 * the flip -- `label` names the window that JUST ran (pic_fast.h's khdays_pic_fast_ab_says). What the
 * window's pictures cost on the GPU (the stamps' own time), how many quads their lean tiles drew and how
 * many tiles the compute passes drew over the quads: the ab pair's whole comparison. The counters cover
 * the pictures waited since the line before (a window's last one or two may land in the next -- the noise
 * floor). */
void khdays_onescreen_nx_raster_log(const char *label)
{
    log_present("pic_raster %s: picture %.2f ms, quads %.0f, compute tiles %.0f", label,
                nx.raster_win_pics != 0u ? (double)nx.raster_win_ticks / GPU_TICKS_PER_MS / (double)nx.raster_win_pics
                                         : 0.0,
                nx.raster_win_pics != 0u ? (double)nx.raster_win_quads / (double)nx.raster_win_pics : 0.0,
                nx.raster_win_pics != 0u ? (double)nx.raster_win_tiles / (double)nx.raster_win_pics : 0.0);
    nx.raster_win_ticks = 0;
    nx.raster_win_pics = 0u;
    nx.raster_win_quads = 0;
    nx.raster_win_tiles = 0;
}

/* PICQUADS: the pic_quads line compose2d_deko3d.c prints at the ++lever_turn boundary, right after the flip
 * -- `label` names the window that JUST ran (pic_fast.h's khdays_pic_fast_ab_says): how many of its pictures
 * the quads drew, why the rest kept the compute pass, and the pictures' GPU ms by the way they drew (the
 * ab pair's comparison; the means cover every picture since the setting took on). */
void khdays_onescreen_nx_quads_log(const char *label)
{
    char why[192];
    size_t at = 0;
    int reason;
    why[0] = '\0';
    for (reason = 1; reason <= KHDAYS_QUADS_OVERLAY; ++reason) {
        if (nx.quads_win_reason[reason] != 0u && at + 32u < sizeof(why)) {
            at += (size_t)snprintf(why + at, sizeof(why) - at, "%s%s %u", at != 0u ? ", " : "",
                                   khdays_pic_quads_reason_name(reason), nx.quads_win_reason[reason]);
        }
    }
    log_present("pic_quads %s window, frames by quads %u of %u, fallbacks by reason %s, picture GPU ms mean "
                "%.2f (on) vs %.2f (off)",
                label, nx.quads_win_frames, nx.quads_win_tried, at != 0u ? why : "none",
                nx.quads_ms_pics[1] != 0u
                    ? (double)nx.quads_ms_ticks[1] / GPU_TICKS_PER_MS / (double)nx.quads_ms_pics[1]
                    : 0.0,
                nx.quads_ms_pics[0] != 0u
                    ? (double)nx.quads_ms_ticks[0] / GPU_TICKS_PER_MS / (double)nx.quads_ms_pics[0]
                    : 0.0);
    nx.quads_win_frames = nx.quads_win_tried = 0u;
    memset(nx.quads_win_reason, 0, sizeof(nx.quads_win_reason));
    nx.quads_streak = 0; /* the yield's verdicts are per window: a new scene decides for itself */
}

/* FSRMASK: 1 when the picture just drawn carries the picture pass's marks in its alpha byte. Every
 * picture path writes them now -- the compute passes and picquad's quads always did, pic_quads' quads
 * since REPORT-quadsfsr.md (the alpha blend's per-run factors) -- so the present's masked grow can
 * always trust the byte */
int khdays_onescreen_nx_picture_marks(void)
{
    return 1;
}

/* The picture waited last's own stamps (idle's wait read them): its GPU start and end (614.4 MHz ticks), for
 * onescreen_switch.c's timeline of the frame's three passes. 0: no picture waited since one was drawn, so
 * the stamps are not one frame's. */
int khdays_onescreen_nx_stamp(uint64_t *start, uint64_t *end)
{
    const uint64_t *stamp;
    if (nx.state <= 0 || !nx.waited) {
        return 0;
    }
    stamp = (const uint64_t *)dkMemBlockGetCpuAddr(nx.stamps);
    armDCacheFlush((void *)stamp, 32);
    if (stamp[1] == 0 || stamp[3] < stamp[1]) {
        return 0;
    }
    *start = stamp[1];
    *end = stamp[3];
    return 1;
}

/* hd_cull cpu (params->cull 2): onescreen.hlsl's tile lists made here, without its barriers. Each tile is 8 x 8 DS
 * dots; it lists in order the shapes, then the pieces, that can reach a texel middle in it (list_tile's tests,
 * with a margin: a list may hold more, never less). Words: each tile's first shape entry and the end, each tile's
 * first piece entry and the end (from the first word), then the entries. Returns the words; 0: no memory. */
#define BIN 8
_Static_assert(BIN == KHDAYS_PIC_BIN, "pic_tilebox.h's tile side");
#define KO_FLAGS 0          /* gfx/onescreen.h's */
#define KO_DST_X1 5
#define KOF_REPEAT_X 0x40u
#define KOF_REPEAT_Y 0x80u
#define BIN_ROWS (H / BIN)
static uint32_t *bins;
static uint32_t bins_room;
static uint16_t (*bin_box)[4];
static int bin_box_room;
static uint32_t bin_count[2][(MAX_COLUMNS + BIN - 1) / BIN * BIN_ROWS];

static uint32_t bin_tiles(const KhdaysOneScreenNxParams *params, const KhdaysOneScreenDraw *one, int tiles_x)
{
    const int tiles = tiles_x * BIN_ROWS;
    const int shapes = one->shapes != NULL ? one->shape_count : 0;
    const int pieced = params->backdrop_w != 0u && params->animated != 0u && one->pieces != NULL;
    const int pieces = pieced ? one->piece_count : 0;
    const float margin = 1.0f / 64.0f, n = (float)params->scale;
    const uint32_t *words = (const uint32_t *)one->shapes;
    uint32_t total = 0, need, at;
    if (shapes + pieces > bin_box_room) {
        uint16_t(*grown)[4] = (uint16_t(*)[4])realloc(bin_box, (size_t)(shapes + pieces) * 2u * sizeof(*bin_box));
        if (grown == NULL) {
            return 0;
        }
        bin_box = grown;
        bin_box_room = (shapes + pieces) * 2;
    }
    memset(bin_count, 0, sizeof(bin_count));
    for (int i = 0; i < shapes + pieces; ++i) {
        int x0, x1, y0, y1;
        const int piece = i >= shapes;
        if (!piece) {
            khdays_pic_shape_box(words + (size_t)i * KO_WORDS, tiles_x, BIN_ROWS, margin, &x0, &x1, &y0, &y1);
        } else {
            /* a piece's rectangle in the backdrop's texels: in DS dots, texel = dot x N */
            const uint8_t *p = (const uint8_t *)one->pieces + (size_t)(i - shapes) * PIECE_BYTES;
            float r[4];
            memcpy(r, p, sizeof(r));
            khdays_pic_piece_box(r, params->backdrop_scale, params->backdrop_x, params->backdrop_y, n, tiles_x,
                                 BIN_ROWS, margin, &x0, &x1, &y0, &y1);
        }
        if (x1 < x0 || y1 < y0 || !(params->backdrop_scale > 0.0f || !piece)) {
            bin_box[i][0] = 1;
            bin_box[i][1] = 0;
            if (piece && !(params->backdrop_scale > 0.0f)) {
                return 0; /* no scale to place it by: the shader's own lists */
            }
            continue;
        }
        bin_box[i][0] = (uint16_t)x0;
        bin_box[i][1] = (uint16_t)x1;
        bin_box[i][2] = (uint16_t)y0;
        bin_box[i][3] = (uint16_t)y1;
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                ++bin_count[piece][y * tiles_x + x];
            }
        }
    }
    for (int t = 0; t < tiles; ++t) {
        total += bin_count[0][t] + bin_count[1][t];
    }
    need = 2u * ((uint32_t)tiles + 1u) + total;
    if (need > bins_room) {
        uint32_t *grown = (uint32_t *)realloc(bins, (size_t)need * 2u * sizeof(uint32_t));
        if (grown == NULL) {
            return 0;
        }
        bins = grown;
        bins_room = need * 2u;
    }
    at = 2u * ((uint32_t)tiles + 1u);
    for (int k = 0; k < 2; ++k) {
        uint32_t *starts = bins + (size_t)k * ((uint32_t)tiles + 1u);
        for (int t = 0; t < tiles; ++t) {
            starts[t] = at;
            at += bin_count[k][t];
            bin_count[k][t] = starts[t]; /* now each tile's cursor */
        }
        starts[tiles] = at;
    }
    for (int i = 0; i < shapes + pieces; ++i) {
        const int piece = i >= shapes;
        if (bin_box[i][0] > bin_box[i][1]) {
            continue;
        }
        for (int y = bin_box[i][2]; y <= bin_box[i][3]; ++y) {
            for (int x = bin_box[i][0]; x <= bin_box[i][1]; ++x) {
                bins[bin_count[piece][y * tiles_x + x]++] = (uint32_t)(piece ? i - shapes : i);
            }
        }
    }
    return need;
}

/* hd_pic_split: bin_tiles' tiles in lists (x | y << 16 each), the plain ones first -- no shape, or one shape of
 * the lean class (onescreen.hlsl's test: no flag but KOF_LOWER, no keys, not shrunk; with over2d 0) -- for
 * onescreen_lean.comp, then the rest for onescreen.comp. Returns the words (tiles), *lean the plain ones.
 * `walk` (hd_pic_walk): between them the tiles whose every listed shape is of KO_WALK_FLAGS' class -- the field
 * HUD's shrunk, keyed, faded shapes -- for onescreen_walk.comp (ko_pixel_walk), *walked of them; a plain tile
 * stays the lean shader's. pic_fast: of the rest, the tiles only the generated shader can draw -- a piece can
 * reach them, the picture animates (pic_slim_anim: unless its lever lets the slim draw those piece-free),
 * or a listed shape carries any flag bit (pic_fast.h's three rules) -- stay its sub-bucket after them; the
 * slim onescreen_rest.comp takes the rest of the rest. */
#define KOF_LOWER 0x1u
#define KOF_IMAGE 0x10000u /* gfx/onescreen.h's: the slim drew image tiles as nothing (11 Dec hardware) */
#define KOF_3D 0x8000u     /* gfx/onescreen.h's: the 3D finish, outside the fuzz */
/* hd_pic_walk: gfx/onescreen.h's KO_WALK_FLAGS (lower, mirror x/y, force, weight, dim) */
#define KO_WALK_FLAGS (0x1u | 0x4u | 0x8u | 0x100u | 0x800u | 0x4000u)
#define KO_KEY_COUNT 15
#define KO_SCALE_X 16
static uint32_t *split_words;
static uint32_t split_room;
static uint32_t *piece_words; /* pic_piece_lean: the piece pass's tiles, gathered here, then the last words of the lists */
static uint32_t piece_room;
static uint32_t split_ground; /* picture_fast: split_tiles' plain tiles showing the ground alone */

static uint32_t split_tiles(const KhdaysOneScreenNxParams *params, const KhdaysOneScreenDraw *one, int tiles_x,
                            int walk, int slim_anim, int li_on, uint32_t *lean, uint32_t *walked, uint32_t *slim,
                            uint32_t *li, uint32_t *full, int *slim_needs_full, int piece_active, uint32_t *piece)
{
    const uint32_t tiles = (uint32_t)tiles_x * BIN_ROWS;
    /* pic_fast.h's rule (2): the picture animates -- every rest tile of it is the generated shader's */
    const int animated = params->backdrop_w != 0u && params->animated != 0u;
    const uint32_t *words = (const uint32_t *)one->shapes;
    uint32_t front = 0, back = tiles, middle = 0, high = tiles * 2u, lin = 0;
    if (tiles * 3u > split_room) {
        /* the walked and slim-rest tiles gathered past the lists' room, then moved between the plain ones and
         * the rest's piece tiles */
        uint32_t *grown = (uint32_t *)realloc(split_words, (size_t)tiles * 3u * sizeof(uint32_t));
        if (grown == NULL) {
            return 0;
        }
        split_words = grown;
        split_room = tiles * 3u;
    }
    uint32_t pin = 0;
    if (piece_active && tiles > piece_room) {
        uint32_t *grown = (uint32_t *)realloc(piece_words, (size_t)tiles * sizeof(uint32_t));
        if (grown == NULL) {
            piece_active = 0;
        } else {
            piece_words = grown;
            piece_room = tiles;
        }
    }
    *slim_needs_full = 0;
    split_ground = 0;
    for (uint32_t t = 0; t < tiles; ++t) {
        const uint32_t count = bins[t + 1u] - bins[t];
        const uint32_t place = (t % (uint32_t)tiles_x) | ((t / (uint32_t)tiles_x) << 16);
        int plain = count == 0u, walks = 0;
        if (count == 1u && params->over2d == 0u && words != NULL) {
            const uint32_t *s = words + (size_t)bins[bins[t]] * KO_WORDS;
            float sx, sy;
            memcpy(&sx, s + KO_SCALE_X, 4);
            memcpy(&sy, s + KO_SCALE_X + 1, 4);
            plain = (s[KO_FLAGS] & ~KOF_LOWER) == 0u && s[KO_KEY_COUNT] == 0u && sx >= 1.0f && sy >= 1.0f;
        }
        if (!plain && walk && count != 0u && words != NULL) {
            /* hd_pic_walk: any count of KO_WALK_FLAGS' shapes, keyed or shrunk, any over2d */
            walks = 1;
            for (uint32_t k = bins[t]; k < bins[t + 1u] && walks; ++k) {
                walks = (words[(size_t)bins[k] * KO_WORDS + KO_FLAGS] & ~KO_WALK_FLAGS) == 0u;
            }
        }
        /* the bucket from the tile's shapes' class and what the generated shader must draw over it (pic_fold:
         * a tile any piece can reach is the generated shader's -- only it walks pieces); the plain ones from
         * the front, the walked and slim-rest ones staged past the lists' room, the generated rest from the
         * back: within a slice the order is reversed or staged, which no texel sees */
        const uint32_t placed = khdays_pic_placed(bins, tiles, t);
        if (khdays_pic_ground_only(count, placed)) {
            ++split_ground;
        }
        if (animated && placed != 0u) {
            /* pic_piece_lean (pic_piece.h): a tile a piece reaches that holds no shape, or one lean shape, is the
             * piece pass's (onescreen_piece.comp), in a list of its own after the others' */
            const int why = khdays_pic_piece_tile(piece_active, nx.piece_ready, animated, placed, plain);
            if (piece_active) {
                ++nx.pp.tiles;
                if (why == KHDAYS_PPF_OK) {
                    ++nx.pp.drawn;
                } else {
                    ++nx.pp.fb[why];
                }
            }
            if (why == KHDAYS_PPF_OK) {
                piece_words[pin++] = place;
                continue;
            }
        }
        switch (khdays_pic_bucket(placed, plain, walks)) {
        case KHDAYS_PIC_BUCKET_LEAN:
            split_words[front++] = place;
            break;
        case KHDAYS_PIC_BUCKET_WALK:
            split_words[tiles + middle++] = place;
            break;
        default: {
            /* pic_fast's rule (3) (pic_fast.h): a flag bit outside the slim's allow-list on a listed shape --
             * KOF_LOWER's lower-screen source, KOF_3D's windows, an unnamed one -- and the tile is the
             * generated shader's: when unsure, the proven shader draws it. The histograms (the pic_flags:
             * line) say per bit what still blocks and what the slim drew */
            uint32_t tile_flags = 0;
            for (uint32_t k = bins[t]; words != NULL && k < bins[t + 1u]; ++k) {
                tile_flags |= words[(size_t)bins[k] * KO_WORDS + KO_FLAGS];
            }
            int flagged = khdays_pic_rest_flagged(tile_flags);
            if (count != 0u && words == NULL) {
                flagged = 1; /* the list is unreadable: unsure, so the generated shader draws the tile */
            }
            /* pic_slim_anim step 0's measure (default ON, cheap): why this rest tile is not the slim's --
             * every reason that blocks it (the pic_block: line, docs/ai-tasks/pic-slim-anim.md); anim_only
             * is the animated rule alone, the tiles pic_slim_anim would take */
            const uint32_t blocked = khdays_pic_rest_blockers(tile_flags);
            if (animated) {
                ++nx.block_animated;
                if (placed == 0u && !flagged) {
                    ++nx.block_anim_only;
                }
            }
            if (placed != 0u) {
                ++nx.block_pieces;
            }
            if ((tile_flags & KOF_LOWER) != 0u) {
                ++nx.block_lower;
            }
            if ((tile_flags & KOF_IMAGE) != 0u) {
                ++nx.block_image;
            }
            if ((blocked & ~(uint32_t)(KOF_LOWER | KOF_IMAGE)) != 0u || (count != 0u && words == NULL)) {
                ++nx.block_flag; /* KOF_3D or an unnamed bit, or a list unreadable: unsure */
            }
            /* pic_fast's three rest sub-buckets (pic_fast.h): a tile the generated shader must draw -- a piece
             * reaches it, the picture animates (its ground is the flat word and the piece windows; pic_slim_anim
             * lifts that term for the slim, whose flat params copy draws the flat word ground), or a listed
             * shape is flagged -- is its sub-bucket, the rest the slim's; the slim's guard fact checked from
             * the picture, the pieces and the flags themselves, not from where they were routed */
            const int animated_blocks = animated && !slim_anim;
            const int unreadable = count != 0u && words == NULL;
            if (khdays_pic_rest_full_anim(placed, animated, flagged, slim_anim)) {
                if (khdays_pic_li_tile(li_on, placed, animated_blocks, unreadable, tile_flags)) {
                    /* pic_full_fast (pic_fast.h): blocked only by KOF_LOWER (not KOF_IMAGE, 15 Dec), no piece, not an
                     * animated picture's the slim may not draw: the slim's walk draws it in its own dispatch
                     * (staged past the slim's, moved before the generated tiles below); the guard fact is
                     * re-derived from the tile itself, as the slim's */
                    if (khdays_pic_li_needs_full(placed, animated_blocks, unreadable, tile_flags)) {
                        *slim_needs_full = 1;
                    }
                    khdays_pic_flag_hist(nx.flag_drew, tile_flags & (uint32_t)KHDAYS_PIC_LI_FLAGS);
                    split_words[tiles * 2u + lin++] = place;
                    break;
                }
                if (flagged) {
                    khdays_pic_flag_hist(nx.flag_block, khdays_pic_rest_blockers(tile_flags));
                }
                split_words[--back] = place;
            } else {
                if (placed != 0u || (animated && !slim_anim) || flagged) {
                    *slim_needs_full = 1;
                }
                khdays_pic_flag_hist(nx.flag_drew, tile_flags & (uint32_t)KHDAYS_PIC_SLIM_FLAGS);
                split_words[--high] = place;
            }
            break;
        }
        }
    }
    memcpy(split_words + front, split_words + tiles, middle * sizeof(uint32_t));
    memcpy(split_words + front + middle, split_words + high, (tiles * 2u - high) * sizeof(uint32_t));
    memcpy(split_words + front + middle + (tiles * 2u - high), split_words + tiles * 2u, lin * sizeof(uint32_t));
    if (pin != 0u) {
        /* the generated tiles (at the back) move down to follow the others; the piece pass's take the last words */
        memmove(split_words + front + middle + (tiles * 2u - high) + lin, split_words + back,
                (tiles - back) * sizeof(uint32_t));
        memcpy(split_words + tiles - pin, piece_words, pin * sizeof(uint32_t));
    }
    *piece = pin;
    *lean = front;
    *walked = middle;
    *slim = tiles * 2u - high;
    *li = lin;
    *full = tiles - back;
    return tiles;
}

/* pic_overlay (pic_overlay.h): the rest tiles of the split's lists (split_words, lean | walk | slim | li | full) that
 * may be overlay tiles are taken out of their sub-bucket and put after them in two lists, the dirty ones to RECORD
 * (onescreen_ovrec.comp) and the clean ones to REPLAY (onescreen_ovrep.comp). The sub-buckets keep their order
 * and shrink (*walk, *slim, *li, *full: the walk class's tiles are overlay tiles too -- their shapes' flags are the
 * li class's); the words stay the same in all (the rest of the lists' words are shifted left).
 * Nothing the pass remembers is changed here: ov_commit does it once the picture is handed to the GPU.
 * Returns 1 when the plan was made. */
static struct {
    uint32_t t, reads;
    uint64_t sig;
} *ov_rec_info;
static uint32_t *ov_rec_list, *ov_rep_list;
static uint32_t ov_list_room;
static uint64_t *ov_shape_sig;
static uint32_t ov_shape_room;
static uint32_t ov_rec_count, ov_serial[2];
static const KhdaysOvRing *ov_ring[2]; /* the upper and the lower screen's 2D: what each compose of it wrote */

static int ov_serial_of(const DkImage *image, uint32_t *serial, const KhdaysOvRing **ring)
{
    for (int e = 0; e < 2; ++e) {
        const DkImage *known = khdays_compose2d_nx_image(e);
        if (known != NULL && known == image) {
            *serial = khdays_compose2d_nx_serial(e);
            *ring = khdays_compose2d_nx_ring(e);
            return 1;
        }
    }
    return 0;
}

static uint32_t f2u(float f)
{
    uint32_t u;
    memcpy(&u, &f, 4);
    return u;
}

/* pic_overlay_images' check: what this tile's texels must be stored as, a quarter of them, where the images say it */
static void ov_try_tile(const KhdaysOneScreenNxParams *params, const KhdaysOneScreenDraw *one, uint32_t entry,
                        const uint32_t *list, uint32_t count)
{
    const uint32_t side = 8u * params->scale, x0 = (entry & 0xffffu) * side, y0 = (entry >> 16) * side;
    for (uint32_t y = y0 + 1u; y < y0 + side && y < params->height; y += 2u) {
        for (uint32_t x = x0 + 1u; x < x0 + side && x < params->width; x += 2u) {
            if (nx.ov_try_n >= KHDAYS_OV_TRY_TEXELS) {
                return;
            }
            if (khdays_ov_expect(one->shapes, list, count, ((float)x + 0.5f) / (float)params->scale,
                                 ((float)y + 0.5f) / (float)params->scale, khdays_hd_nx_texel,
                                 nx.ov_try_want[nx.ov_try_n].want)) {
                nx.ov_try_want[nx.ov_try_n++].at = y * params->width + x;
            }
        }
    }
}

static void ov_plan(const KhdaysOneScreenNxParams *params, const KhdaysOneScreenDraw *one, int tiles_x, int animated,
                    uint32_t text_bits, const DkImage *upper2d, const DkImage *lower2d, uint32_t lean, uint32_t *walk,
                    uint32_t *slim, uint32_t *li, uint32_t *full, uint32_t *rec_n, uint32_t *rep_n)
{
    const uint32_t tiles = (uint32_t)tiles_x * BIN_ROWS;
    const int active = khdays_ov_active(khdays_switch_settings()->pic_overlay, khdays_switch_pic_overlay_on());
    const uint32_t shapes = (uint32_t)(one->shapes != NULL ? one->shape_count : 0);
    const uint32_t key_total = (uint32_t)(one->keys != NULL ? one->key_count : 0);
    /* image tiles only once this console was seen to record them right (ov_try_read) */
    const int images = khdays_switch_settings()->pic_overlay_images && nx.ov_try == KHDAYS_OV_TRY_GOOD;
    const int trying = khdays_switch_settings()->pic_overlay_images && nx.ov_try == KHDAYS_OV_TRY_UNTESTED &&
                       !nx.ov_try_pending;
    uint32_t try_skipped = 0u;
    KhdaysOvFrame frame;
    int frame_why = KHDAYS_OVF_OK;
    uint32_t sizes[4] = {*walk, *slim, *li, *full}, kept[4] = {0, 0, 0, 0};
    uint32_t rd = lean, wr = lean, rec = 0, rep = 0;
    uint32_t global_words[24];
    const uint32_t need = params->width * params->height * 8u;
    *rec_n = *rep_n = 0u;
    nx.ov_try_tiles = 0u;
    if (trying) {
        nx.ov_try_n = 0u;
    }
    nx.ov_last_on = active;
    if (nx.ov_scale != params->scale) {
        khdays_ov_forget(&nx.ov); /* a picture of another size: no tile recorded at the old one stays to replay */
        nx.ov_scale = params->scale;
    }
    if (active) {
        ++nx.po.pics_on;
    } else {
        ++nx.po.pics_off;
        khdays_ov_forget(&nx.ov); /* a window off: nothing recorded stays one to replay */
        return;
    }
    nx.po.tiles += tiles;
    if (!nx.ov_ready) {
        frame_why = KHDAYS_OVF_NO_SHADER;
    } else if (need > nx.ov_bytes) {
        nx.ov_want = need; /* made (grown) once the GPU is idle: this picture walks as before */
        frame_why = KHDAYS_OVF_NO_MEMORY;
    } else if (!ov_serial_of(upper2d, &ov_serial[0], &ov_ring[0]) || !ov_serial_of(lower2d, &ov_serial[1], &ov_ring[1])) {
        frame_why = KHDAYS_OVF_UNKNOWN_2D;
    } else if (tiles > ov_list_room) {
        uint32_t *a = (uint32_t *)realloc(ov_rec_list, (size_t)tiles * sizeof(uint32_t));
        uint32_t *b = (uint32_t *)realloc(ov_rep_list, (size_t)tiles * sizeof(uint32_t));
        void *c = realloc(ov_rec_info, (size_t)tiles * sizeof(*ov_rec_info));
        if (a != NULL) {
            ov_rec_list = a;
        }
        if (b != NULL) {
            ov_rep_list = b;
        }
        if (c != NULL) {
            ov_rec_info = c;
        }
        if (a == NULL || b == NULL || c == NULL) {
            frame_why = KHDAYS_OVF_NO_MEMORY;
        } else {
            ov_list_room = tiles;
        }
    }
    if (frame_why == KHDAYS_OVF_OK && shapes > ov_shape_room) {
        uint64_t *g = (uint64_t *)realloc(ov_shape_sig, (size_t)shapes * sizeof(uint64_t));
        if (g == NULL) {
            frame_why = KHDAYS_OVF_NO_MEMORY;
        } else {
            ov_shape_sig = g;
            ov_shape_room = shapes;
        }
    }
    if (frame_why != KHDAYS_OVF_OK) {
        nx.po.fb[frame_why] += *walk + *slim + *li + *full;
        khdays_ov_forget(&nx.ov); /* what it holds may not be what the buffer holds */
        return;
    }
    /* the inputs but the 3D's that are the picture's own (the header's global_sig) */
    {
        uint32_t n = 0;
        global_words[n++] = params->scale;
        global_words[n++] = params->width;
        global_words[n++] = params->height;
        global_words[n++] = params->frame;
        global_words[n++] = params->rule;
        global_words[n++] = params->masters;
        global_words[n++] = params->backdrop;
        global_words[n++] = params->a_upper;
        global_words[n++] = params->backdrop_w;
        global_words[n++] = params->backdrop_h;
        global_words[n++] = f2u(params->backdrop_scale);
        global_words[n++] = f2u(params->backdrop_x);
        global_words[n++] = f2u(params->backdrop_y);
        global_words[n++] = params->animated;
        global_words[n++] = params->piece_count;
        global_words[n++] = params->scale2d;
        global_words[n++] = text_bits;
        global_words[n++] = params->hide3d;
        global_words[n++] = khdays_hd_nx_layout();
        global_words[n++] = (uint32_t)tiles_x;
        if (!khdays_ov_begin(&nx.ov, tiles, khdays_ov_global_sig(global_words, n))) {
            nx.po.fb[KHDAYS_OVF_NO_MEMORY] += *walk + *slim + *li + *full;
            return;
        }
    }
    frame.split = 1;
    frame.animated = animated;
    frame.over2d = params->over2d != 0u;
    for (uint32_t i = 0; i < shapes; ++i) {
        const uint32_t *words = one->shapes + (size_t)i * KO_WORDS;
        ov_shape_sig[i] = khdays_ov_shape_sig(words, one->keys, key_total);
        if (images && (words[KO_FLAGS] & KHDAYS_OV_KOF_IMAGE) != 0u) {
            const uint32_t id = words[KHDAYS_OV_KO_KEYS]; /* its picture's: new pixels record its tiles again */
            ov_shape_sig[i] = khdays_ov_image_sig(ov_shape_sig[i], khdays_hd_nx_first(id), khdays_hd_nx_fills(id));
        }
    }
    ov_rec_count = 0u;
    for (int b = 0; b < 4; ++b) {
        for (uint32_t j = 0; j < sizes[b]; ++j) {
            const uint32_t entry = split_words[rd++];
            const uint32_t t = (entry & 0xffffu) + (entry >> 16) * (uint32_t)tiles_x;
            const uint32_t first = bins[t], end = bins[t + 1u];
            const uint32_t placed = khdays_pic_placed(bins, tiles, t);
            uint32_t tile_flags = 0u, reads = 0u, try_flags = 0u;
            uint64_t sig;
            int readable = one->shapes != NULL, why;
            for (uint32_t k = first; k < end && readable; ++k) {
                const uint32_t shape = bins[k];
                if (shape >= shapes || ov_shape_sig[shape] == 0u) {
                    readable = 0;
                    break;
                }
                const uint32_t flags = one->shapes[(size_t)shape * KO_WORDS + KO_FLAGS];
                tile_flags |= khdays_ov_class_flags(flags, images);
                try_flags |= khdays_ov_class_flags(flags, 1);
                if ((flags & KHDAYS_OV_KOF_IMAGE) == 0u) {
                    reads |= (flags & KHDAYS_OV_KOF_LOWER) != 0u ? 2u : 1u;
                }
            }
            sig = readable ? khdays_ov_tile_sig(ov_shape_sig, bins + first, end - first) : 0u;
            readable = sig != 0u;
            why = khdays_ov_tile_class(&frame, end - first, placed, tile_flags, readable);
            if (why != KHDAYS_OVF_OK) {
                ++nx.po.fb[why];
                if (trying && why == KHDAYS_OVF_FLAGS && b == 3 && nx.ov_try_tiles < KHDAYS_OV_TRY_TILES &&
                    (nx.ov_try_tiles == 0u || nx.ov_try_at + nx.ov_try_tiles == wr) &&
                    khdays_ov_tile_class(&frame, end - first, placed, try_flags, readable) == KHDAYS_OVF_OK) {
                    /* a run of the generated shader's own list: recorded before it draws them, only to be read */
                    if (nx.ov_try_tiles != 0u || try_skipped++ >= nx.ov_try_skip) {
                        if (nx.ov_try_tiles++ == 0u) {
                            nx.ov_try_at = wr;
                        }
                        ov_try_tile(params, one, entry, bins + first, end - first);
                    }
                }
                split_words[wr++] = entry;
                ++kept[b];
                continue;
            }
            {
                /* the 2D this tile reads, as DS dots of each screen: only where a compose wrote there is it dirty */
                int box[2][4];
                khdays_ov_tile_box(one->shapes, bins + first, end - first, entry & 0xffffu, entry >> 16, box);
                why = khdays_ov_tile_verdict(&nx.ov, t, sig, reads, ov_ring, box);
            }
            if (why == KHDAYS_OVD_CLEAN) {
                ov_rep_list[rep++] = entry;
            } else {
                ++nx.po.dirty[why];
                ov_rec_info[rec].t = t;
                ov_rec_info[rec].reads = reads;
                ov_rec_info[rec].sig = sig;
                ov_rec_list[rec++] = entry;
            }
        }
    }
    if (trying) {
        /* another run next time; past the last of them, the first again */
        nx.ov_try_skip = nx.ov_try_tiles != 0u ? nx.ov_try_skip + 5u : 0u;
    }
    *walk = kept[0];
    *slim = kept[1];
    *li = kept[2];
    *full = kept[3];
    memcpy(split_words + wr, ov_rec_list, rec * sizeof(uint32_t));
    memcpy(split_words + wr + rec, ov_rep_list, rep * sizeof(uint32_t));
    *rec_n = rec;
    *rep_n = rep;
    ov_rec_count = rec;
    nx.po.recorded += rec;
    nx.po.replayed += rep;
}

/* The picture was handed to the GPU: the tiles it records now hold the overlay it recorded them from. */
static void ov_commit(void)
{
    for (uint32_t k = 0; k < ov_rec_count; ++k) {
        khdays_ov_tile_recorded(&nx.ov, ov_rec_info[k].t, ov_rec_info[k].sig, ov_rec_info[k].reads, ov_serial);
    }
    ov_rec_count = 0u;
}

int khdays_onescreen_nx_draw(const KhdaysOneScreenNxParams *params, const KhdaysOneScreenDraw *one,
                             const DkImage *upper2d, const DkImage *lower2d, const DkImage *color3d,
                             const DkImage *attr3d, const DkImage *upper_text, const DkImage *lower_text,
                             DkFence *after2d, DkFence *after3d, int largest, KhdaysOneScreenNxPicture *out)
{
    const uint32_t only_shape_bytes = (uint32_t)(one->shapes != NULL ? one->shape_count : 0) * KO_WORDS * 4u;
    const int tiles_x = (int)((params->width / (params->scale > 0 ? params->scale : 1u) + BIN - 1) / BIN);
    /* PICQUADS (settings.ini pic_quads, gfx/pic_quads.h, DESIGN.md): this picture's WHOLE pass as quads --
     * ground, every shape, the image layer and the brightness rule in the walk's priority order
     * (picquads.vert/frag) -- or today's whole compute walk, never a mix. The frame qualifies when every
     * shape is class (a)/(b) (pic_quads.h's shared classification, tools/tests/pic_quads_test.c's proof),
     * the shaders are in and it is not the tutorial's or the movies' scene (one->no_quads). Quads frames
     * need no tile lists: the split below is their only CPU work saved */
    const int quads_set = khdays_switch_settings()->pic_quads;
    const int quads_turn = quads_set == 1 || (quads_set == 2 && khdays_switch_pic_quads_on());
    const uint32_t quads_count = one->shapes != NULL ? one->shape_count : 0u;
    uint32_t quads_reason = KHDAYS_QUADS_OK;
    uint32_t quads_config = 1u; /* the records' config word: bit 0 folds the brightness rule per fragment */
    int quads_frame = 0, quads_rule_pass = 0;
    if (quads_turn) {
        ++nx.quads_win_tried;
        if (nx.quads_yield != 0u) {
            --nx.quads_yield; /* pic_overlay's replay measured faster (idle's probe): it draws */
            quads_reason = KHDAYS_QUADS_OVERLAY;
        } else if (one->shape_count != 0u && one->shapes == NULL) {
            quads_reason = KHDAYS_QUADS_UNREADABLE;
        } else if (one->no_quads) {
            quads_reason = KHDAYS_QUADS_NO_SCENE;
        } else if (!nx.quads_ready) {
            quads_reason = KHDAYS_QUADS_NO_SHADERS;
        } else {
            uint32_t i, images = 0u;
            khdays_quads_words = (const uint32_t *)one->shapes;
            quads_reason = khdays_pic_quads_qualify(quads_count, params->rule, params->over2d, params->piece_count,
                                                    params->animated);
            if (quads_reason == KHDAYS_QUADS_OK) {
                const uint32_t upper_master = params->masters & 0xffffu, lower_master = params->masters >> 16u;
                /* the brightness rule with images goes in one final pass (DESIGN.md 4): folded per fragment
                 * without them (quads_config's bit 0), and skipped where every master it can pick is the
                 * identity (ko_bright's mode 0 -- port/gfx/onescreen.h) */
                const uint32_t rule = params->rule;
                for (i = 0u; i < quads_count; ++i) {
                    images += (KOQ_WORD(i, KO_FLAGS) & KOF_IMAGE) != 0u ? 1u : 0u;
                }
                if (images != 0u) {
                    quads_config = 0u;
                    quads_rule_pass =
                        rule == 3u   ? (((upper_master >> 14) & 3u) != 0u || ((lower_master >> 14) & 3u) != 0u)
                        : rule == 2u ? (((lower_master >> 14) & 3u) != 0u)
                        : rule == 1u ? (((upper_master >> 14) & 3u) != 0u)
                                     : (((lower_master >> 14) & 3u) == 2u || ((upper_master >> 14) & 3u) != 0u);
                }
                quads_frame = 1;
            }
        }
        if (quads_frame == 0) {
            ++nx.quads_win_reason[quads_reason];
        }
    }
    /* hd_cull cpu: the tile lists after the shapes, in their buffer */
    const uint32_t bin_words =
        !quads_frame && params->cull == 2u && tiles_x >= 1 && tiles_x * BIN <= MAX_COLUMNS + BIN - 1
            ? bin_tiles(params, one, tiles_x)
            : 0u;
    /* hd_pic_split: the plain tiles by their own small shader (the first picture, before it loads, unsplit);
     * pic_fold: an animated picture's tiles fold into the buckets too (a tile any piece can reach the
     * generated shader's, the rest by their class) */
    const int split_mode = khdays_switch_settings()->hd_pic_split;
    const int split_on = split_mode == 1 || (split_mode == 2 && nx.split_turn);
    const int split_animated = params->backdrop_w != 0u && params->animated != 0u;
    const int fold = khdays_pic_fold_active(khdays_switch_settings()->pic_fold, nx.pic_turn);
    /* pic_slim_anim (pic_fast.h): rule (2) lifted this picture -- only while the slim shader is in play
     * (pic_fast's own way), so with pic_fast or pic_slim_anim off the classification is byte-identical */
    const int slim_anim =
        khdays_pic_fast_active(khdays_switch_settings()->pic_fast, khdays_switch_pic_fast_on(), nx.rest_ready) &&
        khdays_pic_slim_anim_active(khdays_switch_settings()->pic_slim_anim, khdays_switch_pic_slim_anim_on());
    uint32_t split_lean = 0, split_walk = 0, split_slim = 0, split_rest_full = 0, split_li = 0;
    /* picture_fast: this picture's way (its ab turn's) and the stamps it takes between the dispatches */
    const int pf_na = khdays_switch_settings()->picture_fast != 0 && khdays_switch_picture_fast_on() && nx.na_ready;
    /* the stamps are taken for picture_fast's line and pic_full_fast's (PICFULL: its li dispatch's stamp) */
    const int pf_set = khdays_switch_settings()->picture_fast != 0 || khdays_switch_settings()->pic_full_fast != 0;
    uint32_t pf_mask = pf_set != 0 ? 32u : 0u; /* bit 5: this picture's stamps are read; bits 0..4 the dispatches' */
    /* pic_full_fast (pic_fast.h): the li class's way this picture -- only while the slim shader is in play */
    const int li_on = khdays_pic_full_fast_active(
        khdays_switch_settings()->pic_full_fast, khdays_switch_pic_full_fast_on(),
        khdays_pic_fast_active(khdays_switch_settings()->pic_fast, khdays_switch_pic_fast_on(), nx.rest_ready));
    int rest_needs_full = 0;
    /* pic_piece_lean: this picture's way (an animated one only; its window's, for the log's ms) */
    const int piece_set = khdays_switch_settings()->pic_piece_lean != 0 && split_animated;
    const int piece_on = piece_set && khdays_pic_piece_active(khdays_switch_settings()->pic_piece_lean,
                                                              khdays_switch_pic_piece_on());
    uint32_t split_piece = 0u;
    const uint32_t split_words_n =
        !quads_frame && nx.lean_ready && bin_words != 0u && split_on && (!split_animated || fold)
            ? split_tiles(params, one, tiles_x, nx.walk_ready, slim_anim, li_on, &split_lean, &split_walk,
                          &split_slim, &split_li, &split_rest_full, &rest_needs_full, piece_on, &split_piece)
            : 0u;
    nx.pp_last = piece_set ? (piece_on ? 1 : 0) : 2;
    if (piece_set) {
        if (piece_on) {
            ++nx.pp.pics_on;
        } else {
            ++nx.pp.pics_off;
        }
        if (piece_on && split_words_n == 0u) {
            ++nx.pp.no_split;
        }
    }
    /* pic_overlay: the rest tiles that may be overlay tiles leave their sub-buckets for the record and replay lists
     * after them (the words in all stay the same) */
    uint32_t ov_rec_n = 0u, ov_rep_n = 0u;
    if (khdays_switch_settings()->pic_overlay != 0 && !quads_frame) {
        /* (a quads frame leaves the overlay alone: what it holds is keyed on its own inputs' serials and
         * signatures, nothing the quads draw changes, so the next walked frame replays or records as ever) */
        if (split_words_n != 0u) {
            ov_plan(params, one, tiles_x, split_animated, (upper_text != NULL ? 1u : 0u) | (lower_text != NULL ? 2u : 0u),
                    upper2d, lower2d, split_lean, &split_walk, &split_slim, &split_li, &split_rest_full, &ov_rec_n,
                    &ov_rep_n);
        } else {
            /* no split lists: no tile can be an overlay tile (every tile is the unsplit pass's) */
            const uint32_t all = (uint32_t)tiles_x * BIN_ROWS;
            const int on = khdays_ov_active(khdays_switch_settings()->pic_overlay, khdays_switch_pic_overlay_on());
            nx.ov_last_on = on;
            if (on) {
                ++nx.po.pics_on;
                nx.po.tiles += all;
                nx.po.fb[KHDAYS_OVF_NO_SPLIT] += all;
            } else {
                ++nx.po.pics_off;
            }
            khdays_ov_forget(&nx.ov);
        }
    }
    /* pic_fast: the slim rest shader's way this picture (pic_fast.h) -- never the tiles the generated shader
     * must draw (a piece reaches them, the picture animates, or a listed shape carries any flag bit) */
    const int pic_slim =
        split_words_n != 0u &&
        khdays_pic_fast_slim(
            khdays_pic_fast_active(khdays_switch_settings()->pic_fast, khdays_switch_pic_fast_on(),
                                   nx.rest_ready),
            rest_needs_full);
    /* pic_full_fast: the li tiles the slim's walk draws in their own dispatch (only with the slim in play;
     * else the generated shader draws the whole rest, li tiles among them, as before) */
    const uint32_t li_n = pic_slim ? split_li : 0u;
    if (fold && split_animated && split_words_n != 0u) {
        ++nx.fold_pics; /* pic_fold's log truth (fbb24989): pictures the fold actually took -- its tag below
                         * says the state it ran at, not the ab knob's */
    }
    /* PICRASTER (settings.ini pic_raster, port/gfx/onescreen_raster.h): the lean tiles' quads this picture
     * -- record 0's ground quad writes the whole picture first, each lean tile's plain shape one quad over
     * it; the walk and rest tiles' compute dispatches draw over them after (their whole tiles), so a quad
     * reaching into a tile the quads do not own is overwritten there. Only with the split's lists (a lean
     * tile to draw), the shaders loaded, and never the tutorial's or the movies' scenes (one->no_quads) */
    const int raster_set = khdays_switch_settings()->pic_raster;
    int raster_on = split_words_n != 0u && nx.quad_ready && !one->no_quads && !quads_frame &&
                    (raster_set == 1 || (raster_set == 2 && khdays_switch_pic_raster_on()));
    uint32_t quads_n = 0u;
    const uint32_t records_at = only_shape_bytes / 4u + bin_words + split_words_n;
    const uint32_t shape_bytes = only_shape_bytes + (bin_words + split_words_n) * 4u +
                                 (raster_on ? (1u + split_lean) * 4u : 0u) +
                                 (quads_frame ? (quads_count + 2u) * 4u : 0u);
    const uint32_t key_bytes = (uint32_t)(one->keys != NULL ? one->key_count : 0) * 4u;
    const uint32_t piece_bytes = (uint32_t)(one->pieces != NULL ? one->piece_count : 0) * PIECE_BYTES;
    const uint32_t keys_at = ALIGN(shape_bytes, 0x100u), pieces_at = ALIGN(keys_at + key_bytes, 0x100u);
    const uint32_t lists_bytes = pieces_at + piece_bytes + 4u;
    const DkImage *backdrop;
    int slot, upload;
    if (nx.state < 0 || upper2d == NULL || lower2d == NULL || params->scale < 1 ||
        params->width > (uint32_t)MAX_COLUMNS * params->scale || params->height != H * params->scale) {
        return 0;
    }
    if (nx.state == 0) {
        if (!open_nx(largest)) {
            give_up("the GPU's picture would not set up");
            return 0;
        }
        nx.state = 1;
    }
    if ((int)params->scale > nx.largest) {
        return 0; /* the pictures are smaller (largest is said at the first call) */
    }
    if (!khdays_onescreen_nx_idle()) {
        return 0;
    }
    if (!room(&nx.lists, &nx.lists_bytes, lists_bytes, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached)) {
        return 0;
    }
    if (nx.ov_want > nx.ov_bytes) {
        /* pic_overlay: the buffer made (or grown) with the GPU idle; the tiles it held are forgotten */
        khdays_ov_forget(&nx.ov);
        room(&nx.ov_block, &nx.ov_bytes, nx.ov_want, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
        nx.ov_want = 0u;
    }
    {
        uint8_t *lists = (uint8_t *)dkMemBlockGetCpuAddr(nx.lists);
        if (only_shape_bytes != 0) {
            memcpy(lists, one->shapes, only_shape_bytes);
        }
        if (bin_words != 0) {
            memcpy(lists + only_shape_bytes, bins, bin_words * 4u);
        }
        if (split_words_n != 0) {
            memcpy(lists + only_shape_bytes + bin_words * 4u, split_words, split_words_n * 4u);
        }
        if (key_bytes != 0) {
            memcpy(lists + keys_at, one->keys, key_bytes);
        }
        if (piece_bytes != 0) {
            memcpy(lists + pieces_at, one->pieces, piece_bytes);
        }
        if (raster_on) {
            /* the quad records after the split's words (the shapes' SSBO covers them): the ground, then
             * each lean tile's plain shape once, the shape list backwards (onescreen_raster.h) */
            const uint32_t marks = (uint32_t)(one->shapes != NULL ? one->shape_count : 0);
            if (marks > nx.raster_scratch_room) {
                uint32_t *grown = (uint32_t *)realloc(nx.raster_scratch, (size_t)marks * sizeof(uint32_t));
                if (grown == NULL) {
                    raster_on = 0;
                } else {
                    nx.raster_scratch = grown;
                    nx.raster_scratch_room = marks;
                }
            }
            if (raster_on) {
                quads_n = khdays_onescreen_raster_records(bins, (uint32_t)tiles_x, split_words, split_lean, marks,
                                                          nx.raster_scratch,
                                                          (uint32_t *)(lists + records_at * 4u), 1u + split_lean);
                if (quads_n == 0u) {
                    raster_on = 0; /* no records: the lean compute draws, as before */
                }
            }
        }
        if (quads_frame) {
            /* PICQUADS: the draw's record stream after the shapes (picquads.vert.glsl): the config word,
             * then the ground and the shape list backwards (gfx/pic_quads.h, the walk's priority order) */
            uint32_t *words = (uint32_t *)(lists + records_at * 4u);
            words[0] = quads_config;
            if (khdays_pic_quads_records(quads_count, words + 1, quads_count + 1u) != quads_count + 1u) {
                ++nx.quads_win_reason[KHDAYS_QUADS_NO_MEMORY];
                quads_frame = 0; /* no records: the unsplit compute pass draws, as before */
            } else {
                ++nx.quads_win_frames;
            }
        }
    }
    backdrop = backdrop_image(one, &upload);
    slot = nx.next;
    nx.next ^= 1;
    {
        KhdaysOneScreenNxParams *to = (KhdaysOneScreenNxParams *)((uint8_t *)dkMemBlockGetCpuAddr(nx.fixed) + AT_PARAMS);
        memcpy(to, params, sizeof(*params));
        /* cull 2 without lists (no memory): the shader's own (1) hung, so all */
        to->cull = params->cull == 2u ? (bin_words != 0 ? 2u : 0u) : params->cull;
        to->lists = only_shape_bytes / 4u;
        to->list_tiles_x = (uint32_t)tiles_x;
        to->text = (upper_text != NULL ? 1u : 0u) | (lower_text != NULL ? 2u : 0u);
        {
            /* hd_pic_fast: ko_pixel_fast's lazy ground (gfx/onescreen.h); ab: this turn's way */
            const int fast = khdays_switch_settings()->hd_pic_fast;
            to->fast = fast == 2 ? (uint32_t)nx.fast_turn : (uint32_t)(fast != 0);
        }
        to->split_lean = split_words_n != 0 ? only_shape_bytes / 4u + bin_words : 0u;
        to->split_full = split_words_n != 0 ? only_shape_bytes / 4u + bin_words + split_lean + split_walk : 0u;
        to->walk = split_walk != 0u ? only_shape_bytes / 4u + bin_words + split_lean : 0u;
        if (raster_on || quads_frame) {
            /* the quad draw's Base uniform: the records' first word (picquad.vert.glsl, picquads.vert.glsl --
             * pic_quads' stream leads with the config word there, the records after it) */
            *(uint32_t *)((uint8_t *)dkMemBlockGetCpuAddr(nx.fixed) + AT_QUAD_BASE) = records_at;
        }
        if (pic_slim && (split_slim != 0u || li_n != 0u) && split_rest_full != 0u) {
            /* pic_fast's mixed rest: the generated shader's sub-bucket starts past the slim's (and the li's) */
            KhdaysOneScreenNxParams *shift =
                (KhdaysOneScreenNxParams *)((uint8_t *)dkMemBlockGetCpuAddr(nx.fixed) + AT_PARAMS_SLIM);
            memcpy(shift, to, sizeof(*to));
            shift->split_full += split_slim + li_n;
        }
        if (split_words_n != 0) {
            nx.split_tiles += split_words_n;
            nx.split_lean_tiles += split_lean;
            nx.split_walk_tiles += split_walk;
            nx.split_slim_tiles += pic_slim ? split_slim : 0u;
            if (pf_set != 0) {
                nx.pf.bucket_tiles[0] += split_lean;
                nx.pf.bucket_tiles[1] += split_walk;
                nx.pf.bucket_tiles[2] += pic_slim ? split_slim : 0u;
                nx.pf.bucket_tiles[3] += split_words_n - split_piece - ov_rec_n - ov_rep_n - split_lean - split_walk - (pic_slim ? split_slim : 0u) - li_n;
                nx.pf.bucket_tiles[4] += li_n;
                nx.pf.ground_tiles += split_ground;
                nx.pl.bucket_tiles[0] += split_lean;
                nx.pl.bucket_tiles[1] += split_walk;
                nx.pl.bucket_tiles[2] += pic_slim ? split_slim : 0u;
                nx.pl.bucket_tiles[3] += split_words_n - split_piece - ov_rec_n - ov_rep_n - split_lean - split_walk - (pic_slim ? split_slim : 0u) - li_n;
                nx.pl.bucket_tiles[4] += li_n;
            }
            nx.fast_win_slim += pic_slim ? split_slim : 0u; /* PIC2 ab: the window's own truth */
            nx.sanim_win_slim += pic_slim ? split_slim : 0u; /* PICSLIM ab: the window's own truth */
            if (raster_on) {
                nx.raster_win_quads += quads_n;                    /* PICRASTER ab: the window's own truth */
                nx.raster_win_tiles += split_words_n - split_lean; /* the tiles the compute drew over the quads */
            }
            ++nx.why[KHDAYS_PIC_WHY_SPLIT];
        } else {
            ++nx.why[khdays_pic_split_why(nx.lean_ready, bin_words != 0u, split_on, split_animated)];
        }
        if (split_words_n != 0 && split_animated) {
            /* pic_fold: the lean/walk dispatches below read this copy (no backdrop to sample): the animated
             * ground is the flat Params.backdrop word their backdrop_at returns when backdrop_w is 0 */
            KhdaysOneScreenNxParams *flat =
                (KhdaysOneScreenNxParams *)((uint8_t *)dkMemBlockGetCpuAddr(nx.fixed) + AT_PARAMS_FLAT);
            memcpy(flat, to, sizeof(*to));
            flat->backdrop_w = 0u;
        }
        if (li_n != 0u) {
            /* pic_full_fast: the li dispatch's params -- the slim's own (the flat ground copy of a folded
             * animated picture, pic_slim_anim's lift being the only way such a tile reaches this class), its
             * list starting past the slim's sub-bucket */
            KhdaysOneScreenNxParams *li_p =
                (KhdaysOneScreenNxParams *)((uint8_t *)dkMemBlockGetCpuAddr(nx.fixed) + AT_PARAMS_LI);
            memcpy(li_p, split_animated != 0 ? (const void *)((uint8_t *)dkMemBlockGetCpuAddr(nx.fixed) + AT_PARAMS_FLAT)
                                             : (const void *)to,
                   sizeof(*to));
            li_p->split_full += split_slim;
        }
        if (ov_rec_n != 0u || ov_rep_n != 0u) {
            /* pic_overlay: the record and replay dispatches' params -- the same, their list past the core's */
            const uint32_t base = only_shape_bytes / 4u + bin_words, core = split_words_n - split_piece - ov_rec_n - ov_rep_n;
            KhdaysOneScreenNxParams *rec_p =
                (KhdaysOneScreenNxParams *)((uint8_t *)dkMemBlockGetCpuAddr(nx.fixed) + AT_PARAMS_OVREC);
            KhdaysOneScreenNxParams *rep_p =
                (KhdaysOneScreenNxParams *)((uint8_t *)dkMemBlockGetCpuAddr(nx.fixed) + AT_PARAMS_OVREP);
            memcpy(rec_p, to, sizeof(*to));
            memcpy(rep_p, to, sizeof(*to));
            rec_p->split_full = base + core;
            rep_p->split_full = base + core + ov_rec_n;
        }
        if (split_piece != 0u) {
            /* pic_piece_lean: the piece dispatch's params -- the real ones (the animated ground is its own walk), its
             * list the last words */
            KhdaysOneScreenNxParams *piece_p =
                (KhdaysOneScreenNxParams *)((uint8_t *)dkMemBlockGetCpuAddr(nx.fixed) + AT_PARAMS_PIECE);
            memcpy(piece_p, to, sizeof(*to));
            piece_p->split_lean = only_shape_bytes / 4u + bin_words + split_words_n - split_piece;
        }
        if (params->cull == 2u && !nx.said_bins) {
            nx.said_bins = 1;
            log_present("hd: the CPU lists the picture's tiles (hd_cull cpu): %u words, %d tiles a row", bin_words,
                        tiles_x);
        }
    }
    describe(0, color3d != NULL ? color3d : &nx.dummy_word);
    describe(1, attr3d != NULL ? attr3d : &nx.dummy_word);
    describe(2, upper2d);
    describe(3, lower2d);
    describe(4, &nx.picture[slot]);
    describe(5, backdrop != NULL ? backdrop : &nx.dummy_rgba);
    describe(6, &nx.dummy_word);
    describe(7, &nx.dummy_word);
    describe(DESCRIPTORS, upper_text != NULL ? upper_text : &nx.dummy_rgba);
    describe(DESCRIPTORS + 1, lower_text != NULL ? lower_text : &nx.dummy_rgba);

    dkCmdBufClear(nx.cmdbuf);
    dkCmdBufAddMemory(nx.cmdbuf, nx.fixed, AT_CMD, CMD_BYTES);
    khdays_nx_shader_publish(nx.cmdbuf, nx.code); /* shader_harden: the cache invalidated before the first use */
    if (upload) {
        DkImageView view;
        const DkCopyBuf src = {dkMemBlockGetGpuAddr(nx.backdrop_staging), 0, 0};
        const DkImageRect rect = {0, 0, 0, (uint32_t)one->backdrop_w, (uint32_t)one->backdrop_h, 1};
        dkImageViewDefaults(&view, &nx.backdrop);
        dkCmdBufCopyBufferToImage(nx.cmdbuf, &src, &view, &rect, 0);
    }
    {
        const DkGpuAddr fixed_gpu = dkMemBlockGetGpuAddr(nx.fixed), lists_gpu = dkMemBlockGetGpuAddr(nx.lists);
        const DkGpuAddr stamps_gpu = dkMemBlockGetGpuAddr(nx.stamps);
        const DkBufExtents dummy = {fixed_gpu + AT_DUMMY, DUMMY_BYTES};
        const DkBufExtents hd = khdays_hd_nx_buffer();
        const DkBufExtents ov_ext = nx.ov_bytes != 0u && nx.ov_block != NULL
                                        ? (DkBufExtents){dkMemBlockGetGpuAddr(nx.ov_block), nx.ov_bytes}
                                        : dummy;
        const DkBufExtents buffers[5] = {
            shape_bytes != 0 ? (DkBufExtents){lists_gpu, shape_bytes} : dummy,
            key_bytes != 0 ? (DkBufExtents){lists_gpu + keys_at, key_bytes} : dummy,
            piece_bytes != 0 ? (DkBufExtents){lists_gpu + pieces_at, piece_bytes} : dummy,
            hd.size != 0 ? hd : dummy,
            ov_ext, /* pic_overlay's overlay (binding 4; the other shaders declare none) */
        };
        const DkBufExtents uniforms = {fixed_gpu + AT_PARAMS, 0x100};
        const DkShader *shaders[] = {&nx.shader};
        DkResHandle images[DESCRIPTORS];
        for (uint32_t i = 0; i < DESCRIPTORS; ++i) {
            images[i] = dkMakeImageHandle(i);
        }
        dkCmdBufBarrier(nx.cmdbuf, upload ? DkBarrier_Full : DkBarrier_None,
                        DkInvalidateFlags_Shader | DkInvalidateFlags_Descriptors | DkInvalidateFlags_Image |
                            DkInvalidateFlags_L2Cache);
        dkCmdBufReportCounter(nx.cmdbuf, DkCounter_Timestamp, stamps_gpu);
        dkCmdBufBindImageDescriptorSet(nx.cmdbuf, fixed_gpu + AT_DESCRIPTORS, DESCRIPTORS + TEXT_TEXTURES);
        dkCmdBufBindSamplerDescriptorSet(nx.cmdbuf, fixed_gpu + AT_SAMPLERS, 1);
        dkCmdBufBindShaders(nx.cmdbuf, DkStageFlag_Compute, shaders, 1);
        dkCmdBufBindStorageBuffers(nx.cmdbuf, DkStage_Compute, 0, buffers, 5);
        dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Compute, 0, &uniforms, 1);
        dkCmdBufBindImages(nx.cmdbuf, DkStage_Compute, 0, images, DESCRIPTORS);
        {
            const DkResHandle text[TEXT_TEXTURES] = {dkMakeTextureHandle(DESCRIPTORS, 0),
                                                     dkMakeTextureHandle(DESCRIPTORS + 1, 0)};
            dkCmdBufBindTextures(nx.cmdbuf, DkStage_Compute, 0, text, TEXT_TEXTURES);
        }
        if (raster_on) {
            /* PICRASTER: the picture's quads into the picture the compute passes write -- the ground over
             * the whole picture, then each lean tile's plain shape (the records at AT_QUAD_BASE's word).
             * quads2d's draw block (compose2d_deko3d.c) for the state: the vertex stage finds the quads
             * itself (gl_VertexID), its attrib and buffer a dummy; blend off -- a shape's fragment IS its
             * texel where it shows and discards where it does not, so what an earlier-drawn quad wrote
             * stands (onescreen_raster.h). The folded animated picture's flat ground copy (AT_PARAMS_FLAT,
             * the lean dispatch's own) is the quads' params too */
            DkImageView view;
            DkImageView const *targets[1];
            DkRasterizerState raster;
            DkDepthStencilState depth;
            DkColorState color;
            DkBlendState blend;
            DkColorWriteState write;
            DkViewport viewport;
            DkScissor scissor;
            const DkShader *quad_sh[2] = {&nx.quad_vert, &nx.quad_frag};
            const DkBufExtents shapes_in = {lists_gpu, shape_bytes};
            const DkBufExtents quad_base = {fixed_gpu + AT_QUAD_BASE, 4u};
            const DkBufExtents flat_u = {fixed_gpu + AT_PARAMS_FLAT, 0x100};
            const DkBufExtents *quad_u = split_animated != 0 ? &flat_u : &uniforms;
            const DkVtxAttribState attrib = {0, 0, 0, DkVtxAttribSize_4x32, DkVtxAttribType_Float, 0};
            const DkVtxBufferState vbuf = {16, 0};
            dkImageViewDefaults(&view, &nx.picture[slot]);
            targets[0] = &view;
            dkCmdBufBindRenderTargets(nx.cmdbuf, targets, 1, NULL);
            dkRasterizerStateDefaults(&raster);
            raster.cullMode = DkFace_None; /* the quads wound either way: cull nothing */
            dkCmdBufBindRasterizerState(nx.cmdbuf, &raster);
            memset(&depth, 0, sizeof(depth)); /* no depth target: every test off */
            dkCmdBufBindDepthStencilState(nx.cmdbuf, &depth);
            dkColorStateDefaults(&color);
            dkCmdBufBindColorState(nx.cmdbuf, &color);
            dkCmdBufBindShaders(nx.cmdbuf, DkStageFlag_GraphicsMask, quad_sh, 2);
            dkCmdBufBindVtxBuffers(nx.cmdbuf, 0, &shapes_in, 1);
            dkCmdBufBindVtxAttribState(nx.cmdbuf, &attrib, 1);
            dkCmdBufBindVtxBufferState(nx.cmdbuf, &vbuf, 1);
            dkCmdBufBindStorageBuffers(nx.cmdbuf, DkStage_Vertex, 0, &shapes_in, 1);
            dkCmdBufBindStorageBuffers(nx.cmdbuf, DkStage_Fragment, 0, &shapes_in, 1);
            dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Vertex, 0, &quad_base, 1);
            dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Vertex, 1, quad_u, 1);
            dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Fragment, 0, quad_u, 1);
            dkCmdBufBindImages(nx.cmdbuf, DkStage_Fragment, 0, images, DESCRIPTORS);
            {
                const DkResHandle quad_text[TEXT_TEXTURES] = {dkMakeTextureHandle(DESCRIPTORS, 0),
                                                              dkMakeTextureHandle(DESCRIPTORS + 1, 0)};
                dkCmdBufBindTextures(nx.cmdbuf, DkStage_Fragment, 0, quad_text, TEXT_TEXTURES);
            }
            dkBlendStateDefaults(&blend); /* replace, never blend: the fragment writes its texel whole */
            dkCmdBufBindBlendStates(nx.cmdbuf, 0, &blend, 1);
            dkColorWriteStateDefaults(&write);
            dkColorWriteStateSetMask(&write, 0, DkColorMask_RGBA);
            dkCmdBufBindColorWriteState(nx.cmdbuf, &write);
            viewport.x = 0.0f;
            viewport.y = 0.0f;
            viewport.width = (float)params->width;
            viewport.height = (float)params->height;
            viewport.near = 0.0f;
            viewport.far = 1.0f;
            dkCmdBufSetViewports(nx.cmdbuf, 0, &viewport, 1);
            scissor.x = 0;
            scissor.y = 0;
            scissor.width = params->width;
            scissor.height = params->height;
            dkCmdBufSetScissors(nx.cmdbuf, 0, &scissor, 1);
            dkCmdBufDraw(nx.cmdbuf, DkPrimitive_Triangles, 6u * quads_n, 1u, 0u, 0u);
            /* the 29 Nov lesson (compose2d_deko3d.c's bands, its note): the render target comes off the
             * 3D engine and the draws' texels are handed over with the TILED barrier before the compute
             * dispatches imageStore their tiles on top of the quads' */
            dkCmdBufBindRenderTargets(nx.cmdbuf, NULL, 0, NULL);
            dkCmdBufBarrier(nx.cmdbuf, DkBarrier_Tiles, DkInvalidateFlags_Image);
        }
        if (quads_frame) {
            /* PICQUADS: the whole picture as quads -- the ground record's whole-picture quad first, then
             * each shape's and each image's own, the shape list backwards (picquads.vert/frag: replace or
             * discard leaves the walk's first shape shown standing; an image's premultiplied fragment blends
             * over what is under it -- the framebuffer's over IS the walk's image stack, DESIGN.md 3).
             * quads2d's draw block (compose2d_deko3d.c) for the state; and FSRMASK's marks (REPORT-
             * quadsfsr.md): the picture's alpha byte IS the mark -- a replace run (the ground's and a
             * shape's fragments) writes it whole from the fragment (alpha ONE/ZERO), an image run clears
             * it where the image covers (alpha ZERO/ZERO), exactly ko_pixel_at's KO_MARK3D rule. The
             * state is per RUN of one record class: the stream interleaves images and shapes (a
             * backwards list), each run its own draw, in stream order -- the ROP applies the draws in
             * order, so the marks fall out of the same replace/erase mechanics as the colour */
            DkImageView view;
            DkImageView const *targets[1];
            DkRasterizerState raster;
            DkDepthStencilState depth;
            DkColorState color;
            DkBlendState blend, over;
            DkColorWriteState write;
            DkViewport viewport;
            DkScissor scissor;
            const DkShader *quads_sh[2] = {&nx.quads_vert, &nx.quads_frag};
            const DkBufExtents quads_in = {lists_gpu, shape_bytes};
            const DkBufExtents quads_base = {fixed_gpu + AT_QUAD_BASE, 4u};
            const DkVtxAttribState attrib = {0, 0, 0, DkVtxAttribSize_4x32, DkVtxAttribType_Float, 0};
            const DkVtxBufferState vbuf = {16, 0};
            dkImageViewDefaults(&view, &nx.picture[slot]);
            targets[0] = &view;
            dkCmdBufBindRenderTargets(nx.cmdbuf, targets, 1, NULL);
            dkRasterizerStateDefaults(&raster);
            raster.cullMode = DkFace_None; /* the quads wound either way: cull nothing -- the default-cull
                                             trap (gl2d_switch.c's clear quad note): dkRasterizerStateDefaults
                                             culls back faces and these quads wind back, so every fragment
                                             was dropped silently */
            dkCmdBufBindRasterizerState(nx.cmdbuf, &raster);
            memset(&depth, 0, sizeof(depth)); /* no depth target: every test off (the defaults would test
                                                 LESS against nothing) */
            dkCmdBufBindDepthStencilState(nx.cmdbuf, &depth);
            dkColorStateDefaults(&color);
            dkColorStateSetBlendEnable(&color, 0, true); /* an image's over IS the walk's image stack:
                                                            the factors below need the blend actually on */
            dkCmdBufBindColorState(nx.cmdbuf, &color);
            dkBlendStateDefaults(&blend); /* a replace run's (the ground's and a shape's): the fragment's
                                          * texel whole and its mark with it -- alpha ONE/ZERO writes the
                                          * fragment's mark byte over whatever ran before */
            dkBlendStateSetFactors(&blend, DkBlendFactor_One, DkBlendFactor_Zero, DkBlendFactor_One,
                                   DkBlendFactor_Zero);
            dkBlendStateDefaults(&over); /* an image run's: the walk's image stack (ONE, INV_SRC_ALPHA,
                                          * premultiplied) and the mark cleared where the image covers --
                                          * alpha ZERO/ZERO, and fragments with nothing at the texel
                                          * discard (picquads.frag) so what is under keeps its mark */
            dkBlendStateSetFactors(&over, DkBlendFactor_One, DkBlendFactor_InvSrcAlpha, DkBlendFactor_Zero,
                                   DkBlendFactor_Zero);
            dkColorWriteStateDefaults(&write);
            dkColorWriteStateSetMask(&write, 0, DkColorMask_RGBA);
            dkCmdBufBindColorWriteState(nx.cmdbuf, &write);
            dkCmdBufBindShaders(nx.cmdbuf, DkStageFlag_GraphicsMask, quads_sh, 2);
            dkCmdBufBindVtxBuffers(nx.cmdbuf, 0, &quads_in, 1);
            dkCmdBufBindVtxAttribState(nx.cmdbuf, &attrib, 1);
            dkCmdBufBindVtxBufferState(nx.cmdbuf, &vbuf, 1);
            dkCmdBufBindStorageBuffers(nx.cmdbuf, DkStage_Vertex, 0, &quads_in, 1);
            dkCmdBufBindStorageBuffers(nx.cmdbuf, DkStage_Fragment, 0, buffers, 5); /* shapes, keys, ... hd */
            dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Vertex, 0, &quads_base, 1);
            dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Vertex, 1, &uniforms, 1);
            dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Fragment, 0, &uniforms, 1);
            dkCmdBufBindImages(nx.cmdbuf, DkStage_Fragment, 0, images, DESCRIPTORS);
            {
                const DkResHandle text[TEXT_TEXTURES] = {dkMakeTextureHandle(DESCRIPTORS, 0),
                                                         dkMakeTextureHandle(DESCRIPTORS + 1, 0)};
                dkCmdBufBindTextures(nx.cmdbuf, DkStage_Fragment, 0, text, TEXT_TEXTURES);
            }
            viewport.x = 0.0f;
            viewport.y = 0.0f;
            viewport.width = (float)params->width;
            viewport.height = (float)params->height;
            viewport.near = 0.0f;
            viewport.far = 1.0f;
            dkCmdBufSetViewports(nx.cmdbuf, 0, &viewport, 1);
            scissor.x = 0;
            scissor.y = 0;
            scissor.width = params->width;
            scissor.height = params->height;
            dkCmdBufSetScissors(nx.cmdbuf, 0, &scissor, 1);
            {
                /* the records' runs by class (the two blend states above): one draw a run, in stream
                 * order -- gl_VertexID rides the firstVertex offset (picquads.vert.glsl's record
                 * lookup), and the class is the shape's own KOF_IMAGE (record 0 is the ground) */
                const uint32_t *qw = (const uint32_t *)one->shapes;
                uint32_t run = 0u;
                int bound = -1;
                while (run < quads_count + 1u) {
                    const int is_image =
                        run != 0u && (qw[(quads_count - run) * KO_WORDS + KO_FLAGS] & KOF_IMAGE) != 0u;
                    uint32_t end = run + 1u;
                    while (end < quads_count + 1u &&
                           (((qw[(quads_count - end) * KO_WORDS + KO_FLAGS] & KOF_IMAGE) != 0u) ? 1 : 0) ==
                               is_image) {
                        ++end;
                    }
                    if (bound != is_image) {
                        dkCmdBufBindBlendStates(nx.cmdbuf, 0, is_image != 0 ? &over : &blend, 1);
                        bound = is_image;
                    }
                    dkCmdBufDraw(nx.cmdbuf, DkPrimitive_Triangles, 6u * (end - run), 1u, 6u * run, 0u);
                    run = end;
                }
            }
            dkCmdBufBindRenderTargets(nx.cmdbuf, NULL, 0, NULL);
            dkCmdBufBarrier(nx.cmdbuf, DkBarrier_Tiles, DkInvalidateFlags_Image);
            if (quads_rule_pass != 0) {
                /* DESIGN.md 4: the brightness rule after the image stack (the mix does not commute), one
                 * cheap pass; identity masters: skipped */
                const DkShader *bright_shaders[] = {&nx.quads_bright};
                dkCmdBufBindShaders(nx.cmdbuf, DkStageFlag_Compute, bright_shaders, 1);
                dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Compute, 0, &uniforms, 1);
                dkCmdBufBindImages(nx.cmdbuf, DkStage_Compute, 0, images, DESCRIPTORS);
                dkCmdBufDispatchCompute(nx.cmdbuf, (params->width + 7u) / 8u, (params->height + 7u) / 8u, 1);
            }
        } else if (split_words_n != 0) {
            /* each tile 8N x 8N texels, (N, N) groups of 8 x 8; both write their own tiles, so no barrier between */
            const DkShader *lean_shaders[] = {pf_na ? &nx.lean_na : &nx.lean};
            const int flat = split_animated != 0; /* pic_fold's folded picture: see AT_PARAMS_FLAT */
            if (nx.ov_try_tiles != 0u) {
                /* pic_overlay_images' check: these tiles are the generated shader's below, which writes every texel
                 * of them again after the barrier; only the overlay buffer keeps what this pass did */
                const DkBufExtents try_u = {fixed_gpu + AT_PARAMS_OVTRY, 0x100};
                const DkShader *try_shaders[] = {&nx.ovrec};
                KhdaysOneScreenNxParams *try_p =
                    (KhdaysOneScreenNxParams *)((uint8_t *)dkMemBlockGetCpuAddr(nx.fixed) + AT_PARAMS_OVTRY);
                memcpy(try_p, (uint8_t *)dkMemBlockGetCpuAddr(nx.fixed) + AT_PARAMS, sizeof(*try_p));
                try_p->split_full = only_shape_bytes / 4u + bin_words + nx.ov_try_at;
                dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Compute, 0, &try_u, 1);
                dkCmdBufBindShaders(nx.cmdbuf, DkStageFlag_Compute, try_shaders, 1);
                dkCmdBufDispatchCompute(nx.cmdbuf, params->scale, params->scale, nx.ov_try_tiles);
                dkCmdBufBarrier(nx.cmdbuf, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_L2Cache);
                dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Compute, 0, &uniforms, 1);
                nx.ov_try_pending = 1;
            }
            if (flat) {
                const DkBufExtents flat_u = {fixed_gpu + AT_PARAMS_FLAT, 0x100};
                dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Compute, 0, &flat_u, 1);
            }
            if (split_lean != 0 && !raster_on) {
                /* pic_raster on: the quads drew these tiles above (raster_on), never both */
                dkCmdBufBindShaders(nx.cmdbuf, DkStageFlag_Compute, lean_shaders, 1);
                dkCmdBufDispatchCompute(nx.cmdbuf, params->scale, params->scale, split_lean);
                if (pf_set != 0) {
                    dkCmdBufReportCounter(nx.cmdbuf, DkCounter_Timestamp, stamps_gpu + 32u);
                    pf_mask |= 1u;
                }
            }
            if (split_walk != 0) {
                const DkShader *walk_shaders[] = {pf_na ? &nx.walk_na : &nx.walk};
                dkCmdBufBindShaders(nx.cmdbuf, DkStageFlag_Compute, walk_shaders, 1);
                dkCmdBufDispatchCompute(nx.cmdbuf, params->scale, params->scale, split_walk);
                if (pf_set != 0) {
                    dkCmdBufReportCounter(nx.cmdbuf, DkCounter_Timestamp, stamps_gpu + 48u);
                    pf_mask |= 2u;
                }
            }
            if (split_words_n - split_piece - ov_rec_n - ov_rep_n > split_lean + split_walk) {
                const uint32_t rest_n = split_words_n - split_piece - ov_rec_n - ov_rep_n - split_lean - split_walk;
                /* pic_slim_anim: the slim's tiles of an animated picture draw with the flat ground copy
                 * (AT_PARAMS_FLAT, bound for the lean/walk dispatches above): the flat word their
                 * backdrop_at returns is the animated ground on their piece-free tiles; the generated
                 * rest sub-bucket keeps the real params (AT_PARAMS_SLIM's copy) for its piece walk */
                const int slim_flat = flat && slim_anim && pic_slim && split_slim != 0u;
                if (flat && !slim_flat) {
                    dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Compute, 0, &uniforms, 1);
                }
                /* pic_fast: the slim draws the piece-free rest sub-bucket (its list at split_full), the
                 * generated shader the tiles a piece can reach past them (AT_PARAMS_SLIM's shifted
                 * split_full); pic_fast off or the guard blocking the slim: the generated shader draws both
                 * sub-buckets whole, as before */
                if (pic_slim && (split_slim != 0u || li_n != 0u)) {
                    const DkShader *rest_shaders[] = {pf_na ? &nx.rest_na : &nx.rest};
                    if (split_slim != 0u) {
                        if (slim_flat) {
                            const DkBufExtents flat_u = {fixed_gpu + AT_PARAMS_FLAT, 0x100};
                            dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Compute, 0, &flat_u, 1);
                        }
                        dkCmdBufBindShaders(nx.cmdbuf, DkStageFlag_Compute, rest_shaders, 1);
                        dkCmdBufDispatchCompute(nx.cmdbuf, params->scale, params->scale, split_slim);
                        if (pf_set != 0) {
                            dkCmdBufReportCounter(nx.cmdbuf, DkCounter_Timestamp, stamps_gpu + 64u);
                            pf_mask |= 4u;
                        }
                    }
                    if (split_rest_full != 0u) {
                        const DkBufExtents slim_u = {fixed_gpu + AT_PARAMS_SLIM, 0x100};
                        dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Compute, 0, &slim_u, 1);
                        dkCmdBufBindShaders(nx.cmdbuf, DkStageFlag_Compute, shaders, 1);
                        dkCmdBufDispatchCompute(nx.cmdbuf, params->scale, params->scale, split_rest_full);
                        if (pf_set != 0) {
                            dkCmdBufReportCounter(nx.cmdbuf, DkCounter_Timestamp, stamps_gpu + 80u);
                            pf_mask |= 8u;
                        }
                    }
                    if (li_n != 0u) {
                        /* pic_full_fast: the li tiles (past the slim's) by the slim's walk, last, so its
                         * stamp follows full's in the chain */
                        const DkBufExtents li_u = {fixed_gpu + AT_PARAMS_LI, 0x100};
                        dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Compute, 0, &li_u, 1);
                        dkCmdBufBindShaders(nx.cmdbuf, DkStageFlag_Compute,
                                            khdays_switch_pic_li_probe() == 2 ? shaders : rest_shaders, 1);
                        dkCmdBufDispatchCompute(nx.cmdbuf, params->scale, params->scale, li_n);
                        if (pf_set != 0) {
                            dkCmdBufReportCounter(nx.cmdbuf, DkCounter_Timestamp, stamps_gpu + 96u);
                            pf_mask |= 16u;
                        }
                    }
                } else {
                    dkCmdBufBindShaders(nx.cmdbuf, DkStageFlag_Compute, shaders, 1);
                    dkCmdBufDispatchCompute(nx.cmdbuf, params->scale, params->scale, rest_n);
                    if (pf_set != 0) {
                        dkCmdBufReportCounter(nx.cmdbuf, DkCounter_Timestamp, stamps_gpu + 80u);
                        pf_mask |= 8u;
                    }
                }
            }
            if (split_piece != 0u) {
                /* pic_piece_lean: the animated picture's lean tiles a piece reaches, the plain pass with the pieces'
                 * ground (they write their own tiles: no barrier between) */
                const DkBufExtents piece_u = {fixed_gpu + AT_PARAMS_PIECE, 0x100};
                const DkShader *piece_shaders[] = {&nx.piece};
                dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Compute, 0, &piece_u, 1);
                dkCmdBufBindShaders(nx.cmdbuf, DkStageFlag_Compute, piece_shaders, 1);
                dkCmdBufDispatchCompute(nx.cmdbuf, params->scale, params->scale, split_piece);
            }
            if (ov_rec_n != 0u || ov_rep_n != 0u) {
                /* pic_overlay: the dirty tiles walked and recorded, the clean ones replayed over the 3D (they
                 * write their own tiles: no barrier between) */
                if (ov_rec_n != 0u) {
                    const DkBufExtents rec_u = {fixed_gpu + AT_PARAMS_OVREC, 0x100};
                    const DkShader *rec_shaders[] = {&nx.ovrec};
                    dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Compute, 0, &rec_u, 1);
                    dkCmdBufBindShaders(nx.cmdbuf, DkStageFlag_Compute, rec_shaders, 1);
                    dkCmdBufDispatchCompute(nx.cmdbuf, params->scale, params->scale, ov_rec_n);
                }
                if (ov_rep_n != 0u) {
                    const DkBufExtents rep_u = {fixed_gpu + AT_PARAMS_OVREP, 0x100};
                    const DkShader *rep_shaders[] = {&nx.ovrep};
                    dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Compute, 0, &rep_u, 1);
                    dkCmdBufBindShaders(nx.cmdbuf, DkStageFlag_Compute, rep_shaders, 1);
                    dkCmdBufDispatchCompute(nx.cmdbuf, params->scale, params->scale, ov_rep_n);
                }
            }
        } else {
            dkCmdBufDispatchCompute(nx.cmdbuf, (params->width + 7u) / 8u, (params->height + 7u) / 8u, 1);
        }
        dkCmdBufBarrier(nx.cmdbuf, DkBarrier_Full, DkInvalidateFlags_L2Cache);
        dkCmdBufReportCounter(nx.cmdbuf, DkCounter_Timestamp, stamps_gpu + 16u);
    }
    if (nx.shown_signalled[slot]) {
        dkQueueWaitFence(nx.queue, &nx.shown[slot]); /* the present is done reading this picture */
    }
    /* the 2D's and the 3D's queues finished (the GPU waits, the window thread goes on) */
    if (after2d != NULL) {
        dkQueueWaitFence(nx.queue, after2d);
    }
    if (after3d != NULL) {
        dkQueueWaitFence(nx.queue, after3d);
    }
    nx.waited = 0;
    memset(dkMemBlockGetCpuAddr(nx.stamps), 0, pf_set != 0 ? 0x80 : 32);
    armDCacheFlush(dkMemBlockGetCpuAddr(nx.stamps), pf_set != 0 ? 0x80 : 32);
    nx.pf_mask = pf_mask;
    nx.pf_na = pf_na;
    if (pf_set != 0) {
        ++nx.pf.drawn;
        ++nx.pl.drawn;
        nx.pf.drawn_na += pf_na ? 1u : 0u;
    }
    dkQueueSubmitCommands(nx.queue, dkCmdBufFinishList(nx.cmdbuf));
    ov_commit(); /* pic_overlay: the tiles recorded now are the ones the GPU records */
    dkQueueSignalFence(nx.queue, &nx.made[slot], true);
    dkQueueFlush(nx.queue);
    nx.slot = slot;
    nx.quads_last = quads_frame; /* PICQUADS: the way this picture drew, the window's ms pair */
    out->image = &nx.picture[slot];
    out->width = MAX_COLUMNS * nx.largest;
    out->height = H * nx.largest;
    out->slot = slot;
    out->ready = &nx.made[slot];
    out->done = &nx.shown[slot];
    return 1;
}

void khdays_onescreen_nx_shown(int slot)
{
    if (slot == 0 || slot == 1) {
        nx.shown_signalled[slot] = 1;
    }
}

int khdays_onescreen_nx_given_up(void)
{
    return nx.state < 0;
}
