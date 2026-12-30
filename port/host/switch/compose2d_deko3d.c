/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The two engines' 2D on the Switch's GPU (Phase 3, step 2): the PC's own compose2d.hlsl (made GLSL for
 * uam by scripts/gen-switch-compute.py) composes each engine's screen in the split form the one-screen
 * pass reads (compose_cpu.c's khdays_gfx_compose_cpu_split: K in bits 0-23, 1 + F x 254 in 24-31), the
 * same as the CPU does: KDF_SPLIT | KDF_FINE, the DS's 256 columns (KD_WIDE 0), engine A's 3D the
 * package's own 256-wide layer3d (source3d 1). The upload follows host/render/gfx_render.c's: each
 * engine's description, then its palettes, its elements and the parts they leave out; each area of the
 * 2D memory in a buffer of its own, followed by its HD tiles' map (the package's hd2d: the mods' HD 2D,
 * which the HD picture's 2D, composed at its N, shows sharp).
 *
 * The elements' images are read from hd_deko3d.c's buffer (compose2d.hlsl's KD_EL_TEXEL), which
 * onescreen_switch.c fills before handing the frame.
 *
 * Asynchronous: khdays_compose2d_nx_submit hands both dispatches to a queue of their own and returns,
 * so the CPU draws the 3D meanwhile; khdays_compose2d_nx_wait waits on the fence (100 ms at most;
 * past that the GPU route is given up for the rest of the run). The GPU writes the images, which are
 * copied into memory the CPU reads cached, after invalidating its cache. A queue deko3d found in error
 * (a fault mid-compose) is handed nothing from then on: that next submit is what aborts the game
 * (queue_died). */
#include "compose2d_deko3d.h"
#include "wait_watch.h"
#include "pic_overlay.h"
#include "hw_compress.h"

#include <deko3d.h>
#include <switch.h>

#include <math.h> /* PARTIAL2D: floorf/ceilf, the quads' rects to dots */
#include <pthread.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "../../gfx/elements.h"
#include "../../gfx/frame.h"
#include "gl2d_switch.h" /* hd_2d_gl: the raster 2D backend's driver */
#include "dirty2d.h"       /* hd_2d_dirty: the dots a compose can change */
#include "pic_marks.h"
#include "shown2d.h"
#include "gpu2d_dirty.h"   /* gpu2d_dirty: the pictures' elements' rectangle */
#include "gpu2d_slice.h"   /* TAIL2D's gpu2d_slice: a whole compose's rows over 2 frames' bands */
#include "gpu2d_scroll.h"  /* gpu2d_scroll: a scroll-only change shifted into place, its strips composed */
#include "sprite_rects.h" /* SPRITES2D: a sprites-only change's old and new boxes as pure C */
#include "reuse_verdict.h" /* engine_same's verdict as pure C (PARTIAL2D's census and its host test) */
#include "raster2d.h"      /* RASTER2D's gpu2d_raster gate (PLAN2's census, asked every frame) */
#include "raster2d_deko3d.h" /* RASTER2D (settings.ini raster2d): the single-target 2D raster */
#include "pic_fast.h"      /* PIC2: the ab line's just-ran label (its truth, tested in pic_fast_test.c) */
#include "compose2d_comp_dksh.h"
#include "raster2d_comp_dksh.h"
#include "compose2d_tex_comp_dksh.h"
#include "compose2d_noel_comp_dksh.h"
#include "compose2d_noel_tex_comp_dksh.h"
#include "compose2d_plain_comp_dksh.h"
#include "compose2d_split_comp_dksh.h"
#include "compose2d_split_tex_comp_dksh.h"
#include "compose2d_split_rows_comp_dksh.h"
#include "compose2d_split_rows_tex_comp_dksh.h"
#include "compose2d_split_hoists_comp_dksh.h"
#include "compose2d_split_hoists_tex_comp_dksh.h"
#include "compose2d_split_hoists_rows_comp_dksh.h"
#include "compose2d_split_hoists_rows_tex_comp_dksh.h"
#include "compose2d_split_empty_comp_dksh.h"
#include "quads2d_fix_comp_dksh.h"
#include "quads2d_band_clear_comp_dksh.h"
#include "quads2d_frag_dksh.h"
#include "quads2d_vert_dksh.h"
#include "hd_deko3d.h"
#include "overlap_switch.h"
#include "switch_sys.h"
#include "bench_switch.h"

DkDevice khdays_present_device(void); /* present_deko3d.cpp's */
DkMemBlock khdays_nx_make_block(DkDevice device, uint32_t size, uint32_t flags);       /* raster3d_deko3d.c's */
int khdays_nx_load_shader(DkMemBlock code, const unsigned char *dksh, unsigned size, DkShader *shader,
                          uint32_t *code_at);
void log_present(const char *format, ...);
const DkShader *khdays_compose2d_quad_shader(int frag); /* gl2d_switch.c reads it: the proven pair */
/* RASTER2DPROBE (raster2d_probe.c): the slim tile shader's micro-benchmark -- its own list after
 * the fence signal, its stamps read at the wait (never a CPU wait in the frame's path) */
void khdays_raster2d_probe_record(DkDevice device, DkQueue queue, DkGpuAddr desc_set,
                                  uint32_t desc_count, DkGpuAddr smp_set, uint32_t smp_count,
                                  uint32_t vp_w, uint32_t vp_h);
void khdays_raster2d_probe_collect(void);

#define W 256
#define H 192
#define PAGE KHDAYS_FRAME_VRAM_PAGE
#define SCREEN_BYTES (W * H * 4u)
#define CMD_BYTES 0x10000u
#define DUMP_CMD_BYTES 0x1000u /* hd_2d_dump: the copy's own command slice, beside the compose's list */
/* compose2d.hlsl's passes (`part` bits 24-25): every output pixel, or each DS dot once (verdicts in `pre`) and
 * then the output pixels by them (docs/RENDERING.md, "The 2D once a DS dot"); from 3x, as gfx_render.c */
#define PASS_EACH 0u
#define PASS_DOTS 1u
#define PASS_READ 2u
#define ONCE_SCALE_LEAST 3 /* at 2x its pass at the DS size costs more than it saves (hd_2d_ab: 26 ms with it, 21 without) */
#define IMAGES 6 /* the dummy, the two screens, the two engines' verdicts, the bands' atlas */
#define HD_TEXELS IMAGES /* hd_2d_texcache: the HD block as a buffer texture, the descriptor after the images */
#define DESC_BYTES (KHDAYS_DESC_WORDS * 4u + 0x400u) /* the description, then the palettes */
#define ROW_WORDS (192u * 4u + 192u * 2u) /* hd_2d_rows: a row's 128 sprites in four words, then its first 64 elements in two */

/* hd_2d_ab: hd_2d_once and hd_2d_rows taken in turn, all four ways, a timing log line (300 frames) each */
static unsigned ab_turn;

static int rows_on(void)
{
    const KhdaysSwitchSettings *settings = khdays_switch_settings();
    return settings->hd_2d_ab ? (ab_turn & 2u) != 0 : settings->hd_2d_rows;
}

/* hd_2d_probe = ab: a part of the 2D left out this turn, to time what it costs. Done on the CPU (the
 * description and HD maps uploaded), so the shader stays the same. */
#define PROBE_NO_ELEMENTS 1u
#define PROBE_NO_HD_TILES 2u
#define PROBE_NO_SPRITES 3u
static unsigned probe_turn;
/* hd_2d_fast / hd_2d_texcache = ab: 300-frame turns, fast on in odd ones, texcache in turns 2-3 of each 4 */
static unsigned lever_turn;
extern volatile int khdays_hitch_vram_on; /* HITCHVRAM: runtime/core/vram.c's */
void khdays_vram_upload_stats(unsigned long long out[2], int reset);  /* the same */
void khdays_vram_remap_stats(unsigned long long out[13], int reset); /* runtime/core/vram.c's (its header pulls hal.h) */

static int fast_on(void)
{
    const int setting = khdays_switch_settings()->hd_2d_fast;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}

static int texcache_on(void)
{
    const int setting = khdays_switch_settings()->hd_2d_texcache;
    return setting == 2 ? (int)((lever_turn >> 1) & 1u) : setting;
}
static int split_on(void)
{
    /* hd_2d_split = ab: the specialised composes on in odd 300-frame turns, the one big compose in the
     * even ones, the gpu2d timings the measurement (fast_on's pattern) */
    const int setting = khdays_switch_settings()->hd_2d_split;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}
static int gpu2d_split_on(void)
{
    /* gpu2d_split = ab: the per-dot pixels pass and the elements' merged walk on in odd 300-frame
     * turns, today's per-pixel compose in the even ones (split_on's pattern), the gpu2d timeline
     * the measurement */
    const int setting = khdays_switch_settings()->gpu2d_split;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}
static int screen_rows_on(void)
{
    /* gpu2d_screen_rows = ab: the split compose's elements visited by their screen rows in odd
     * 300-frame turns, every element at every place in the even ones (gpu2d_split_on's pattern),
     * the gpu2d timeline the measurement. With gpu2d_split = ab the two turn together -- the pair
     * that measures the masks is gpu2d_split = on, gpu2d_screen_rows = ab (the gpu2d line tags
     * each window's mode) */
    const int setting = khdays_switch_settings()->gpu2d_screen_rows;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}
static int gpu2d_hoists_on(void)
{
    /* gpu2d_hoists = ab: the walks' per-dot plans captured once per dot in four 300-frame turns,
     * every place re-walking the dot in the four after them -- its own bit of lever_turn (bit 2), so
     * it never turns with gpu2d_screen_rows (bit 0) and the two are timed apart: with both = ab the
     * eight windows cover all four combinations, each window's mode in the gpu2d line. (Bit 1 is
     * hd_2d_texcache's, never ab alongside this.) The pair that measures the hoists is
     * gpu2d_split = on, gpu2d_hoists = ab */
    const int setting = khdays_switch_settings()->gpu2d_hoists;
    return setting == 2 ? (int)((lever_turn >> 2) & 1u) : setting;
}
static int gpu2d_empty_on(void)
{
    /* gpu2d_empty = ab: compose2d_split_empty in odd 300-frame turns, compose2d_split in the even ones
     * (gpu2d_split_on's bit 0: the variant only replaces the plain split compose, so hoists or screen rows
     * on -- or turning with it -- leave it unused). The pair that measures it is gpu2d_split = on,
     * gpu2d_empty = ab, gpu2d_hoists and gpu2d_screen_rows off; the gpu2d line tags each window */
    const int setting = khdays_switch_settings()->gpu2d_empty;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}
static int gl_on(void)
{
    /* hd_2d_gl = ab: the raster path in odd 300-frame turns, the per-pixel compose in the even ones,
     * the gpu2d timeline the measurement. The bands and the probe keep the compute (their frames'
     * elements draw twice over otherwise). = 8: the fault's own diagnosis -- the bisect ladder below
     * cycles itself and the log names the stage it died in */
    const int setting = khdays_switch_settings()->hd_2d_gl;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}
/* RASTER2D: raster2d = ab turns with lever_turn's bit 0 (every 300 composes), on the same flip as the other levers */
static int raster2d_on(void)
{
    const int setting = khdays_switch_settings()->raster2d;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}
/* FILECACHE: the cache's own way this frame, for the loads outside this file (rom.cpp reads it
 * before every card read): file_cache = ab turns with lever_turn's bit 0, the loads served kept
 * in one 300-frame window and straight off the SD in the next, so the log's file_cache windows
 * compare pair by pair. */
int khdays_switch_file_cache_on(void)
{
    const int setting = khdays_switch_settings()->file_cache;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}

/* DECODE_AHEAD: the lever's own way this frame, for the decode worker outside this file
 * (mods/decode_ahead.cpp reads it when a texture file loads): decode_ahead = ab turns with
 * lever_turn's bit 0 like file_cache above */
int khdays_switch_decode_ahead_on(void)
{
    const int setting = khdays_switch_settings()->decode_ahead;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}

/* RAM_PRELOAD: the primer's own way this frame (rom.cpp reads it before every game-file read):
 * ram_preload = ab turns with lever_turn's bit 0, the kept bytes answered in one 300-frame
 * window and the loads read on demand in the next, so the log's ram_preload windows compare
 * pair by pair. */
int khdays_switch_ram_preload_on(void)
{
    const int setting = khdays_switch_settings()->ram_preload;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}

/* LOAD_FREEZE: the read-ahead's way this frame (rom.cpp reads it before a game file's first fill):
 * load_freeze = ab turns with lever_turn's bit 0, the file read ahead whole in one 300-frame window
 * and read on demand in the next, so the log's load_freeze windows compare pair by pair. */
int khdays_switch_load_freeze_on(void)
{
    const int setting = khdays_switch_settings()->load_freeze;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}

/* The kept file bytes' way this frame (rom.cpp's serve gate before every game-file read):
 * ram_preload's lever when that setting is set (its ab pair supersedes file_cache's own turn --
 * the kept bytes are one store either way), else file_cache's own answer as before. With
 * ram_preload = off this is exactly khdays_switch_file_cache_on() and nothing changes. */
int khdays_switch_keep_reads_on(void)
{
    const int ram = khdays_switch_settings()->ram_preload;
    if (ram != 0) {
        return ram == 2 ? (int)(lever_turn & 1u) : 1;
    }
    return khdays_switch_file_cache_on();
}

int khdays_switch_cpu_trim_on(void)
{
    /* cpu_trim's way this frame (cpu_trim.h's rule, lever_turn's bit 0 like file_cache above) */
    const int setting = khdays_switch_settings()->cpu_trim;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}

/* CPU2: the mission panel's own way this frame, for the mark gate outside this file
 * (kh2_mission_panel.cpp reads it every frame): cpu2 = ab turns with lever_turn's bit 0, the marks
 * gated in one 300-frame window and left every frame in the next, so the log's cpu2 windows
 * compare pair by pair. */
int khdays_switch_cpu2_on(void)
{
    const int setting = khdays_switch_settings()->cpu2;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}

/* CUT3D: the cache's own way this frame, for the 3D and picture passes outside this file
 * (gpu3d_trim.c reads it before every pass): gpu3d_trim = ab turns with lever_turn's bit 0, the
 * passes reused in one 300-frame window and run in the next, so the log's gpu3d_trim windows
 * compare pair by pair. */
int khdays_switch_gpu3d_trim_on(void)
{
    const int setting = khdays_switch_settings()->gpu3d_trim;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}

/* PIC2: pic_fast's own way this frame, for the picture pass outside this file (onescreen_deko3d.c reads
 * it before every picture): pic_fast = ab turns with lever_turn's bit 0, the slim rest shader's tiles on
 * in one 300-compose window and the generated shader's in the next, so the log's pic_fast windows
 * compare pair by pair. */
int khdays_switch_pic_fast_on(void)
{
    const int setting = khdays_switch_settings()->pic_fast;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}

/* PICSLIM: pic_slim_anim's own way this frame, for the picture pass outside this file (onescreen_deko3d.c
 * reads it before every picture): pic_slim_anim = ab turns with lever_turn's bit 0 like pic_fast above, so
 * the log's pic_slim_anim windows compare pair by pair. */
int khdays_switch_pic_slim_anim_on(void)
{
    const int setting = khdays_switch_settings()->pic_slim_anim;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}

/* PICRASTER: pic_raster's own way this frame, for the picture pass outside this file (onescreen_deko3d.c
 * reads it before every picture): pic_raster = ab turns with lever_turn's bit 0 like pic_fast above, so
 * the log's pic_raster windows compare pair by pair. */
int khdays_switch_pic_raster_on(void)
{
    const int setting = khdays_switch_settings()->pic_raster;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}

/* PICFAST: picture_fast's own way this frame, for the picture pass outside this file (onescreen_deko3d.c
 * reads it before every picture): picture_fast = ab turns with lever_turn's bit 0 like pic_fast above, so
 * the log's picture_fast windows compare pair by pair. */
int khdays_switch_picture_fast_on(void)
{
    const int setting = khdays_switch_settings()->picture_fast;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}

/* PICOVERLAY: pic_overlay's own way this frame (onescreen_deko3d.c reads it before every picture): ab turns with
 * lever_turn's bit 0 like pic_fast above, so the log's pic_overlay windows compare pair by pair. */
int khdays_switch_pic_overlay_on(void)
{
    const int setting = khdays_switch_settings()->pic_overlay;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}

/* FSR3D: fsr3d's own way this frame (onescreen_switch.c reads it before every picture): ab turns with lever_turn's
 * bit 0 like pic_overlay above, so the log's fsr3d windows compare pair by pair. */
void khdays_fsr3d_window_say(void); /* onescreen_switch.c: the log line */
int khdays_switch_fsr3d_on(void)
{
    const int setting = khdays_switch_settings()->fsr3d;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}

/* PICPIECE: pic_piece_lean's own way this frame (onescreen_deko3d.c reads it before every picture): ab turns with
 * lever_turn's bit 0 like pic_overlay above, so the log's pic_piece_lean windows compare pair by pair. */
int khdays_switch_pic_piece_on(void)
{
    const int setting = khdays_switch_settings()->pic_piece_lean;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}

/* FSRMASK: fsr_mask's own way this frame (present_deko3d.cpp reads it before every grow): ab turns with lever_turn's
 * bit 0 like pic_overlay above, so the log's fsr_mask windows compare pair by pair. */
void khdays_fsr_mask_window_say(void); /* onescreen_switch.c: the log line */
int khdays_switch_fsr_mask_on(void)
{
    const int setting = khdays_switch_settings()->fsr_mask;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}

/* PICQUADS: pic_quads' own way this frame, for the picture pass outside this file (onescreen_deko3d.c
 * reads it before every picture): pic_quads = ab turns with lever_turn's bit 0 like pic_raster above, so
 * the log's pic_quads windows compare pair by pair. */
int khdays_switch_pic_quads_on(void)
{
    const int setting = khdays_switch_settings()->pic_quads;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}

/* PICDIRTY: raster2d_cells = ab turns with lever_turn's bit 0 like pic_overlay above */
static int khdays_switch_raster2d_cells_on(void)
{
    const int setting = khdays_switch_settings()->raster2d_cells;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}

/* PICOVERLAY: engine `e`'s ring of what each dispatched compose wrote (pic_overlay.h): the serial moves at every
 * compose and its entry names the DS rectangles written -- the whole screen unless the plan below knows better. A
 * reuse2d skip dispatches nothing and leaves the ring. */
static KhdaysOvRing ring2d[2];
/* PICDIRTY (raster2d_cells): the signatures of the cells each engine's image was last drawn from; ok 0: another path drew it last */
static struct {
    int ok;
    uint64_t sig[KHR2D_CELLS];
} cells_was[2];
/* raster2d_keep: the signatures of the cells each engine's image (nx.out) holds, the raster's own without the quads'; ok 0: not known */
static struct {
    int ok;
    uint32_t refresh;
    uint64_t sig[KHR2D_CELLS];
} kept_was[2];
static KhR2dCells r2_cells;
static int khdays_switch_raster2d_keep_on(void)
{
    const int setting = khdays_switch_settings()->raster2d_keep;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}
static uint32_t cells_told, cells_frames, cells_whole;
static double cells_ms;
const KhdaysOvRing *khdays_compose2d_nx_ring(int e)
{
    return &ring2d[e & 1];
}
uint32_t khdays_compose2d_nx_serial(int e)
{
    return ring2d[e & 1].serial;
}

/* PICFULL: pic_full_fast's own way this frame, for the picture pass outside this file (onescreen_deko3d.c
 * reads it before every picture): pic_full_fast = ab turns with lever_turn's bit 0 like pic_fast above, so
 * the log's pic_full_fast windows compare pair by pair. */
int khdays_switch_pic_full_fast_on(void)
{
    const int setting = khdays_switch_settings()->pic_full_fast;
    return setting == 3 ? 1 : setting == 2 ? (int)(lever_turn & 1u) : setting;
}

/* PICPROBE (pic_full_fast = probe, 3): the li tiles always split off, drawn in turn by the slim binary (1, odd
 * windows: what vanished on hardware) and by the generated binary through the same li list and params (2):
 * which half fails names the cause -- the slim's compiled code, or the li tiles' list/params. 0: not probing */
int khdays_switch_pic_li_probe(void)
{
    return khdays_switch_settings()->pic_full_fast == 3 ? ((lever_turn & 1u) ? 1 : 2) : 0;
}

/* CUT3D: the ab levers' shared flip (lever_turn's bit 0). Every ab lever turns on it, so the trim
 * guard keeps it as the window a kept snapshot belongs to: a flip says "different" (the draws'
 * modes change), the first frame of each window runs its pass again. */
int khdays_switch_ab_turn(void)
{
    return (int)(lever_turn & 1u);
}

int khdays_switch_hd_save_list_on(void)
{
    /* hd_save_list's way this frame (runtime/menus/savelist.c asks before it takes the save screens'
     * buttons; lever_turn's bit 0 like file_cache above): the port's HD save list, or the game's own
     * lists in pages */
    const int setting = khdays_switch_settings()->hd_save_list;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}

/* UIFIXES: the text-hitch and heart-counter fixes' own way this frame (ui/text.c's font cache,
 * sequence_switch.c's draw_3d_job memo): ui_fixes = ab turns with lever_turn's bit 0, one 300-frame
 * window with the fixes and one without, so the log's ui_fixes windows compare pair by pair. The
 * tutorial's panel and a movie keep today's behaviour (evidence/TASK.md's ghost lesson), so there
 * the answer is off whatever the lever says. */
int khdays_situation_tutorial_or_movie(void); /* ui/situation_take.c's */
int khdays_switch_ui_fixes_on(void)
{
    const int setting = khdays_switch_settings()->ui_fixes;
    if (khdays_situation_tutorial_or_movie())
        return 0;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}
static uint32_t probe_kind(void)
{
    if (khdays_bench_step() != NULL) {
        return (uint32_t)khdays_bench_step()->probe2d;
    }
    return khdays_switch_settings()->hd_2d_probe == 2 ? probe_turn & 3u : 0u;
}
static uint64_t element_sum[2]; /* the engines' elements over the timed frames */

/* Fix 4's question (HANDOFF.md "2D as GPU quads"): could an element be drawn as a quad over the composed
 * picture and look the same? QUAD_SAFE: direct colour, in a BG layer's slot that nothing shows over -- no
 * layer above but a text layer whose cells under the element are all left out or empty, no sprite at or above its
 * priority, no blend effect on it, no window, no master brightness. QUAD_INDEXED: the same, its texels
 * palette indices -- a quad too, the fragment reads the palette itself (quads2d.frag.glsl). The
 * sprite-slot ones are never quads: the compose shows them as it shows the sprites, from half their alpha.
 * What the compose's own KEPT elements hide over one is write_desc's question, answered beside this. */
enum { QUAD_SAFE, QUAD_SPRITE_SLOT, QUAD_INDEXED, QUAD_LAYER_ABOVE, QUAD_SPRITE_ABOVE, QUAD_BLEND, QUAD_WINDOW,
       QUAD_BRIGHTNESS, QUAD_KINDS };
static uint64_t quad_sum[QUAD_KINDS];
static double quads_drawn_sum, quads_kept_sum; /* hd_2d_quads: the quads drawn and elements kept a frame */
static uint32_t quads_frames;
static uint32_t quads_made[2], quads_kept[2]; /* this frame's, per engine (write_desc's) */
static uint64_t quad_keys[2][4096]; /* PICDIRTY: each quad's picture and its fills, in the list's order (QUADS_MAX of them fit) */

/* B2: the elements drawn into band images a frame, and each slot's range in the quads' list. The
 * rectangles are kept between the frames an engine actually composes (the draws run only then, the
 * description is written every frame), so the clear pass covers what the last one drew even when the
 * frames between reused its image. */
static uint64_t band_sum;
static uint32_t bands_made[2];
/* hd_2d_reuse: whether engine e's `pre` and `out` hold one compose's verdicts and pixels at `scale`, its out
 * written by nothing else (no quads drawn into it, not the raster path's, no dump echo), and how many
 * composes in a row kept pixels -- each REUSE_FULL_EVERY'th composes every dot, so a pixel wrongly kept
 * (only the first place's colour is compared) stays stale a few frames at most */
/* REUSE_FULL_EVERY is a setting now (gpu2d_full_every): khdays_dirty2d_full_every's live value */
static KhdaysDirty2dRun runs[2]; /* and hd_2d_dirty's: dirty2d.h's khdays_dirty2d_step */
static uint32_t reuse_sum[2], reuse_frames[2];
static uint32_t reuse2d_frames, reuse2d_reused; /* reuse2d: frames seen, and of them those with a wanted engine's compose skipped (its image reused) */
static int reuse2d_last; /* the last frame's: a wanted engine's compose skipped (onescreen_switch.c's tally) */
static uint32_t band_start[2][4], band_count[2][4];
static int band_used[2]; /* this frame's, per engine: any of its slots drawn into a band */

/* Two places' union, and whether one reaches over the other (write_desc's kept elements). */
typedef struct QuadRect {
    float x0, y0, x1, y1; /* x1 < x0: nothing in it yet */
} QuadRect;

/* B2: each slot's drawn rectangle kept for the next frame that composes (the draws run only then, the
 * description is written every frame), so its clear pass covers what the last one drew even when the
 * frames between reused its image. */
static QuadRect band_rect_last[2][4], band_rect_now[2][4];
static uint32_t band_rect_word[2][4][4]; /* B2: the head's rectangle words, the clear's uniforms (submit) */
static int band_was[2]; /* hd_2d_dump: the last waited compose's band_used, a 0->1 a scene's first banded frame */
static unsigned dump_seq, dump_gap, dump_done; /* hd_2d_dump: the files' numbers, the composes since one, the cap */
static int gl2d_dump_due; /* hd_2d_dump: the last submit had the raster path compose an engine -- its targets go to the card at the wait */

/* hd_2d census: why an engine's image could not be reused whole, the first failed test of engine_same
 * (engine A's from the test that leaves the 3D out, two_d_same), counted per 300 composes. WHY_STILL:
 * the compose ran only because a true whole was owed as the picture went still (nothing changed --
 * combo3 showed every "only its 3D" was one of these, so it is its own reason now, not WHY_3D).
 * The WHY_* enum and the verdict are reuse_verdict.h's (the host test's) */
static int same_why;
static int same_hd_only; /* gpu2d_dirty: WHY_HD the first and ONLY failed test (shape, pages, bands and
                          * the description all the same: only the elements' pictures changed) */
static uint32_t why_sum[2][WHYS];
/* PARTIAL2D's step 0 census: every failed test of the last engine_same, one bit per test (1u << WHY_*),
 * not only the first -- the caller saves it before any later engine_same call overwrites it. The mask's
 * combinations counted per 300 composes (why_all): "HD only" against "HD+pages" and so on, the classes
 * of recompose a partial compose could and could not serve. */
static uint32_t same_fail_all;
static uint16_t why_all[2][1u << 15];

/* hd_2d census: the dots pass's verdicts (`pre`) copied out on two composes running every CENSUS_EVERY,
 * counted at the wait -- how much of the 2D the pixels pass composes at each place, and how much of
 * that was the same as the compose before (its verdict and first-place colour): what a per-dot reuse
 * could save at most */
#define CENSUS_BYTES (2u * W * H * 4u)
#define CENSUS_EVERY 300u
enum { CEN_KEPT, CEN_SAME, CEN_NOTHING, CEN_EACH, CEN_EACH_UNCHANGED, CENS };
static DkMemBlock census;
static uint32_t census_tick, census_frames[2], census_pairs[2];
static int census_slot = -1;
static unsigned census_mask[2];
static uint64_t census_sum[2][CENS];
static unsigned last_gl;         /* the last submit's engines the raster path composed (bit 0 = e0, bit 1 = e1): a fault's summary */
static uint32_t last_elements[2]; /* ... and that submit's element counts, the frames' shape (queue_died) */

/* hd_2d_dump's writer: the files reach the card from a thread of their own. The card took near 0.7 s
 * a 590 KB file here, and one of a dump's three stalled for good (the picture stood still, and the game
 * with it: no abort, no crash report) -- not the thread that waits for the GPU's to spend. Each copy is
 * taken out of the staging at once (the next copy rewrites it); the queue keeps a few images, past those
 * they are not kept (present.log says which). What is still queued when the game ends is lost.
 * 12: a capture-mode frame is ~9 jobs of its own (params, pages, the two descs, mem, 3d, hd, the two
 * out BMPs) and the capture dumps only start on an idle writer, so 12 holds one whole frame with room. */
#define DUMP_KEPT 12u
typedef struct DumpJob {
    struct DumpJob *next;
    uint32_t w, h;
    uint32_t bytes; /* a file's own bytes (no BMP made of them): its size; 0 for a picture */
    char name[40];
    uint8_t pixels[]; /* RGBA8, the rows top-down; a file's own bytes when bytes is set */
} DumpJob;
static pthread_mutex_t dump_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t dump_wake = PTHREAD_COND_INITIALIZER;
static DumpJob *dump_head, *dump_tail;
static unsigned dump_kept;   /* the writer's images not yet on the card */
static int dump_hd_due = 1;  /* B2: an hd copy waits until the writer has emptied everything before
                              * this frame -- one a scene is all the replay needs, and a big copy
                              * queued among the small files is what made the writer drop them */
static unsigned dump_busy;  /* the writer picked a job (its own counter's complement, plainly read) */
static int dump_writer;      /* 0 not started, 1 up, -1 it would not: the files are written where the dump is */

static void quad_rect_add(QuadRect *u, float x0, float y0, float x1, float y1)
{
    if (u->x1 < u->x0) {
        u->x0 = x0;
        u->y0 = y0;
        u->x1 = x1;
        u->y1 = y1;
    } else {
        if (x0 < u->x0) {
            u->x0 = x0;
        }
        if (y0 < u->y0) {
            u->y0 = y0;
        }
        if (x1 > u->x1) {
            u->x1 = x1;
        }
        if (y1 > u->y1) {
            u->y1 = y1;
        }
    }
}

static int quad_rect_over(const QuadRect *u, float x0, float y0, float x1, float y1)
{
    return u->x1 >= u->x0 && u->x0 < x1 && u->x1 > x0 && u->y0 < y1 && u->y1 > y0;
}

/* The engine's layer memory as the package holds it (the compose's ABG/BBG area), for quad_kind's look
 * at the cells of a layer above: its bytes, the address mask kd_bg8 uses, its HD tiles' map. */
typedef struct QuadBg {
    const uint8_t *bytes;
    const uint32_t *hd;
    uint32_t mask;
} QuadBg;

/* Whether text layer `ob`'s cell at map dot (sx, sy) draws nothing: its tile all index 0 (kd_text's
 * transparent) and no HD tile in its place (that picture could draw where the DS's does not). */
static int text_cell_empty(const uint32_t *desc, uint32_t ob, uint32_t sx, uint32_t sy, const QuadBg *bg)
{
    const uint32_t kind = desc[ob + KDL_KIND], w = desc[ob + KDL_WIDTH];
    const uint32_t screen = desc[ob + KDL_MAP] + (sy >> 8) * (w > 256u ? 2u : 1u) * 0x800u + ((sy >> 3) & 31u) * 64u +
                            (sx >> 8) * 0x800u + ((sx >> 3) & 31u) * 2u;
    const uint32_t a = screen & bg->mask & ~1u;
    const uint32_t entry = (uint32_t)bg->bytes[a] | (uint32_t)bg->bytes[a + 1u] << 8;
    const uint32_t size = (kind & KDL_256COLOURS) ? 64u : 32u;
    const uint32_t at = desc[ob + KDL_CHARS] + (entry & 0x3ffu) * size;
    for (uint32_t i = 0; i < size; i += 32u) {
        if (bg->hd[((at + i) & bg->mask) >> 5] != 0u) {
            return 0;
        }
    }
    for (uint32_t i = 0; i < size; ++i) {
        if (bg->bytes[(at + i) & bg->mask] != 0u) {
            return 0;
        }
    }
    return 1;
}

/* Whether no cell of text layer `ob`'s map under element `r`'s place can show: each one left out (an
 * element stands for it) or empty (text_cell_empty), so the layer, though above and on, draws nothing
 * over the element. `left`: the engine's left-out bits as words, NULL when there are none; the cells as
 * kd_text has them, one look a cell. */
static int text_clear_under(const uint32_t *desc, const uint32_t *r, uint32_t ob, const uint32_t *left,
                            const QuadBg *bg)
{
    const uint32_t kind = desc[ob + KDL_KIND], w = desc[ob + KDL_WIDTH], h = desc[ob + KDL_HEIGHT];
    const uint32_t vofs = desc[ob + KDL_VOFS], hofs = desc[ob + KDL_HOFS];
    const uint32_t l = (ob - KD_LAYERS) / KD_LAYER_WORDS;
    const int any_left = left != NULL && desc[KD_LEFT_OUT] != 0u;
    float ex, ey, ew, eh;
    int x0, x1, y0, y1, x, y;
    if ((kind & KDL_MOSAIC) != 0u) {
        bg = NULL; /* a mosaic's dot can come from a cell past the place: only the left-out test holds */
    }
    if ((kind & 0xffu) != KDK_TEXT || (!any_left && bg == NULL)) {
        return 0;
    }
    memcpy(&ex, &r[KE_X], 4);
    memcpy(&ey, &r[KE_Y], 4);
    memcpy(&ew, &r[KE_W], 4);
    memcpy(&eh, &r[KE_H], 4);
    x0 = (int)ex; /* the dot columns and rows the place reaches, as kd_element_texel's first test has them */
    x1 = (int)(ex + ew);
    y0 = (int)ey;
    y1 = (int)(ey + eh);
    if ((float)x1 >= ex + ew) {
        --x1;
    }
    if ((float)y1 >= ey + eh) {
        --y1;
    }
    if (x0 < 0) {
        x0 = 0;
    }
    if (y0 < 0) {
        y0 = 0;
    }
    if (x1 > (int)W - 1) {
        x1 = (int)W - 1;
    }
    if (y1 > (int)H - 1) {
        y1 = (int)H - 1;
    }
    for (y = y0; y <= y1;) {
        const uint32_t sy = ((uint32_t)y + vofs) & (h - 1u), cy = sy >> 3;
        for (x = x0; x <= x1;) {
            const uint32_t sx = ((uint32_t)x + hofs) & (w - 1u);
            const uint32_t bit = l * KE_CELLS + cy * 64u + (sx >> 3);
            const int left_out = any_left && (left[bit >> 5] >> (bit & 31u) & 1u) != 0u;
            if (!left_out && (bg == NULL || !text_cell_empty(desc, ob, sx, sy, bg))) {
                return 0;
            }
            x += (int)(8u - (sx & 7u)); /* the next dot lies in the next cell */
        }
        y += (int)(8u - (sy & 7u)); /* the next row lies in the next cell row */
    }
    return 1;
}

/* Diagnostic: an element kept in the 2D because a layer above is on -- its place, its image's size (finer
 * than its place: a mod font's text) and the layer that blocks it, once for each place and blocker, 40 at
 * most a session. */
static void quad_blocked_note(const uint32_t *desc, const uint32_t *r, uint32_t b, uint32_t prio, uint32_t o,
                              uint32_t op)
{
    static uint32_t said[40];
    static unsigned said_n;
    float ex, ey, ew, eh;
    uint32_t key;
    if (said_n >= 40u) {
        return;
    }
    memcpy(&ex, &r[KE_X], 4);
    memcpy(&ey, &r[KE_Y], 4);
    memcpy(&ew, &r[KE_W], 4);
    memcpy(&eh, &r[KE_H], 4);
    key = ((uint32_t)(int)ex * 73856093u) ^ ((uint32_t)(int)ey * 19349663u) ^ ((uint32_t)(int)ew * 83492791u) ^
          (b << 28) ^ (o << 30) ^ ((desc[KD_FLAGS] & KDF_ENGINE_B) ? 0x8000000u : 0u);
    for (unsigned i = 0; i < said_n; ++i) {
        if (said[i] == key) {
            return;
        }
    }
    said[said_n++] = key;
    log_present("gpu2d: text kept in the 2D: engine %c BG%u (prio %u) at %.0f,%.0f %.0fx%.0f (image %ux%u%s), under BG%u (kind %u, "
                "prio %u, map +%u chars +%u%s%s)",
                (desc[KD_FLAGS] & KDF_ENGINE_B) ? 'B' : 'A', b, prio, ex, ey, ew, eh, r[KE_IW], r[KE_IH],
                (r[KE_SLOT] & KES_FINE) ? ", fine" : "", o,
                desc[KD_LAYERS + o * KD_LAYER_WORDS + KDL_KIND] & 0xffu, op,
                desc[KD_LAYERS + o * KD_LAYER_WORDS + KDL_MAP], desc[KD_LAYERS + o * KD_LAYER_WORDS + KDL_CHARS],
                (desc[KD_LAYERS + o * KD_LAYER_WORDS + KDL_KIND] & KDL_MOSAIC) ? ", mosaic" : "",
                desc[KD_LEFT_OUT] ? ", parts left out" : "");
}

static int quad_kind(const uint32_t *desc, const uint32_t *r, const uint32_t *left, const QuadBg *bg)
{
    const uint32_t slot = r[KE_SLOT], b = slot & KES_NUMBER_MASK, flags = desc[KD_FLAGS];
    const uint32_t prio = (desc[KD_LAYERS + b * KD_LAYER_WORDS + KDL_KIND] >> 8) & 3u;
    float ex, ey, ew, eh;
    if (slot & KES_SPRITES) {
        return QUAD_SPRITE_SLOT;
    }
    for (uint32_t o = 0; o < 4u; ++o) {
        const uint32_t ob = KD_LAYERS + o * KD_LAYER_WORDS, op = (desc[ob + KDL_KIND] >> 8) & 3u;
        if (o != b && (flags >> (KDF_BG_ON_SHIFT + o)) & 1u && (op < prio || (op == prio && o < b)) &&
            !text_clear_under(desc, r, ob, left, bg)) {
            quad_blocked_note(desc, r, b, prio, o, op);
            return QUAD_LAYER_ABOVE; /* a text layer whose cells under it are all left out or empty shows nothing over it */
        }
    }
    memcpy(&ex, &r[KE_X], 4);
    memcpy(&ey, &r[KE_Y], 4);
    memcpy(&ew, &r[KE_W], 4);
    memcpy(&eh, &r[KE_H], 4);
    for (uint32_t i = 0; (flags & KDF_OBJ_ON) && i < 128u; ++i) {
        const uint32_t base = KD_SPRITES + i * KD_SPRITE_WORDS, size = desc[base + KDS_SIZE], box = desc[base + KDS_BOX];
        const float sx = (float)(int32_t)desc[base + KDS_X], sy = (float)(box & 0xffu);
        if (!(size & KDS_SHOWN) || ((size >> KDS_PRIO_SHIFT) & 3u) > prio || ((size >> KDS_MODE_SHIFT) & 3u) == 2u) {
            continue;
        }
        if (sx < ex + ew && sx + (float)((box >> 8) & 0xffu) > ex && sy < ey + eh &&
            sy + (float)((box >> 16) & 0xffu) > ey) {
            return QUAD_SPRITE_ABOVE;
        }
    }
    if (((desc[KD_BLEND] >> 16) & 3u) != 0u && (desc[KD_BLEND] >> b) & 1u) {
        return QUAD_BLEND;
    }
    if ((flags >> KDF_WIN_ON_SHIFT) & 7u) {
        return QUAD_WINDOW;
    }
    if ((desc[KD_MASTER] & 31u) != 0u && ((desc[KD_MASTER] >> 14) & 3u) != 0u) {
        return QUAD_BRIGHTNESS;
    }
    if (!(slot & KES_DIRECT)) {
        return QUAD_INDEXED; /* a quad all the same: the fragment reads the palette itself */
    }
    return QUAD_SAFE;
}

static int once_on(void)
{
    const KhdaysSwitchSettings *settings = khdays_switch_settings();
    return settings->hd_2d_ab ? (ab_turn & 1u) != 0 : settings->hd_2d_once;
}
#define DESC_ROOM 0x40000u                           /* ... then the elements and the parts left out */
/* Fix 4, hd_2d_quads: the quads' own list at each description's end, where quads2d.vert.glsl reads it (its
 * count, the N as a float, then QUAD_WORDS words a quad -- the same words quads2d.frag.glsl and
 * quads2d_fix.comp.glsl read). Past anything write_desc lays out, inside DESC_ROOM. */
#define QUAD_AT 63488u
#define QUAD_HEAD 2u
#define QUAD_WORDS 9u
#define QUADS_MAX ((DESC_ROOM / 4u - QUAD_AT - QUAD_HEAD) / QUAD_WORDS)
/* PARTIAL2D (gpu2d_partial): the most one partial compose's rect list holds (gpu2d_dirty.h's
 * khdays_gpu2d_dirty_rects falls back to the whole screen past it), and per engine the quads' screen
 * rectangles of this frame and the compose before's -- the union needs both: a kept pixel under a
 * new quad keeps a blend the compose before baked in (double-blended) and one under a vanished quad
 * its ghost. Every quad and band record has one (their rects read from the list at QUAD_AT, words
 * 0-3), room for all the list can hold so none can be left out */
#define PARTIAL2D_RECTS 64
#define PARTIAL2D_QRECTS QUADS_MAX
/* B2 (the menus' elements under text as band images): the bands' head in the description -- the atlas'
 * N (0: none this frame), the four BG slots' blocks as nibbles (0xf: the slot keeps the walk), then
 * each slot's drawn rectangle in atlas texels, x1/y1 one past the last. The band records themselves
 * are the same list as the over-picture quads', past them: a band's draw is the same shaders reading
 * its slot's range of it, into its own block of the atlas (submit). The atlas is one image,
 * BAND_BLOCKS blocks of 256 x 192 at the largest N, the first four an engine's slots' own, so a
 * place an element left is covered however the frames' slots come and go. */
#define BAND_AT 32768u
#define BAND_HEAD 18u
#define BAND_BLOCKS 8u
#define BAND_MAX (QUADS_MAX / 5u) /* a slot's records; all four and the over-picture quads fit the list */
#define AT_COVER 0x800u /* the quads' Cover uniform, past the descriptors before the commands */
/* B2: the bands' own uniforms, past the Cover: each banded slot's drawn rectangle (the head's four words,
 * a clear's dispatch covers only it), then the draws' record bases -- the eight (engine, slot) band
 * ranges and a ninth word of zero for the over-picture quads' own draws. Written each submit.
 * Each one its own 0x100 page: a bound uniform's address must be DK_UNIFORM_BUF_ALIGNMENT (0x100)
 * aligned or deko3d's checkBuffers rejects it (DkResult_MisalignedData), and the GPU traps the
 * graphics constbuf write -- the old packed bases at 0x980 + i * 4 did exactly that: [b197:8e2],
 * the 29 Nov 20:22 dump's size-addr words 0x100, 5, 0x07ab098c = fixed + 0x98c = AT_BAND_BASE(3).
 * deko3d rounds a bind's size up to 0x100 itself, so one page holds one slot's whole rounded range. */
#define AT_BAND 0x900u
#define AT_BAND_RECT(e, s) (AT_BAND + ((e) * 4u + (s)) * 0x100u) /* eight used: e < 2 */
#define AT_BAND_BASE(i) (AT_BAND + 0x1000u + (i) * 0x100u) /* past all sixteen rect pages, so never one */
/* hd_2d_dirty: engine e's own uniforms in the eight unused rect pages (e >= 2): its dots pass over the
 * whole screen for the 3D (part bit 27), its dots pass over the rectangle, its pixels pass over it */
#define AT_DIRTY(e, k) (AT_BAND + 0x800u + ((e) * 3u + (k)) * 0x100u)
#define AT_SCROLL_PIX(e) (AT_BAND + 0xE00u + (uint32_t)(e) * 0x100u) /* gpu2d_scroll: the free pages past
 * AT_DIRTY's six, before AT_BAND_BASE: the second strip's pixels pass (its dots pass takes (e,0), so a
 * shifted compose and a dirty one never want the pages at once) */
#define WAIT_NS 100000000ll

#define ALIGN(v, a) (((v) + (a) - 1u) & ~((a) - 1u))

/* compose2d.hlsl's constant buffer, register for register (gfx_render.c's Compose2dParams) */
typedef struct Compose2dParams {
    uint32_t scale, width, height, source3d, disp3dcnt, swap_params, clear_color, clear_depth;
    uint32_t fog_color, fog_offset, fine, offset3d;
    uint32_t edge_colors[4];
    uint32_t fog_table[8];
    uint32_t scale3d, width3d, height3d, smooth3d;
    uint32_t hud3d, hud_width, hud_height;
    uint32_t part;
    uint32_t nx_flags; /* the Switch's own, past the PC's (gen-switch-compute.py's reuse_patch): bit 0 hd_2d_reuse */
} Compose2dParams;

/* The areas of the package's 2D memory, each in a buffer of its own (gfx_render.c's). */
enum { ABG, AOBJ, BBG, BOBJ, ABGEXT, AOBJEXT, BBGEXT, BOBJEXT, VRAM, AREAS };
static const struct {
    int first, pages;
} area[AREAS] = {
    {KHDAYS_2D_ABG, 32},    {KHDAYS_2D_AOBJ, 16},  {KHDAYS_2D_BBG, 8},     {KHDAYS_2D_BOBJ, 8}, {KHDAYS_2D_ABGEXT, 2},
    {KHDAYS_2D_AOBJEXT, 1}, {KHDAYS_2D_BBGEXT, 2}, {KHDAYS_2D_BOBJEXT, 1}, {KHDAYS_2D_VRAM, 8},
};

/* An area's buffer: its pages, then a word per 32 bytes of them (the HD tiles' map: the package's hd2d
 * for the engines' BG and OBJ areas, zero for the rest). The VRAM display's also has room past a bank shown from its last 32 KB (KD_VRAM16 reads
 * 96 KB from the bank's start), zero as well. */
static uint32_t area_bytes(int a)
{
    const uint32_t pages = (uint32_t)area[a].pages * PAGE;
    return ALIGN(pages + pages / 8u + (a == VRAM ? 0x10000u : 0u), 0x100u);
}

/* The fixed pool's pieces, by offset. */
enum {
    AT_PARAMS = 0, /* engine A's, then B's, 0x100 apart; then their PASS_DOTS's (hd_2d_once) */
    AT_DESCRIPTORS = 0x400,
    AT_SAMPLERS = 0x700, /* hd_2d_texcache's one sampler, past the descriptors (HD_TEXELS + 1 of them) */
    /* PARTIAL2D: the partial compose's per-rect uniform pages (one a rect's dispatch: its own origin
     * in `part`), dots and pixels apart, engine A's then B's -- PARTIAL2D_RECTS of each, past the
     * Cover and the bands' aligned pages (AT_BAND_BASE(8) ends at 0x2200) */
    AT_RECTS = 0x2200,
    AT_CMD = AT_RECTS + 4u * PARTIAL2D_RECTS * 0x100u,
    AT_DUMPCMD = AT_CMD + CMD_BYTES, /* hd_2d_dump: the copy's own list; the compose's stays as the GPU read it */
    AT_LAYER3D = AT_DUMPCMD + DUMP_CMD_BYTES,
    AT_DESC = AT_LAYER3D + SCREEN_BYTES, /* engine A's, then B's, DESC_ROOM apart */
    AT_AREAS = AT_DESC + 2 * DESC_ROOM,
};

/* PARTIAL2D: engine e's rect `k`'s uniform page for its dots (dots) or pixels pass */
#define AT_RECT(e, dots, k)                                                                                            \
    (AT_RECTS + (((uint32_t)(e) * 2u + ((dots) ? 1u : 0u)) * PARTIAL2D_RECTS + (uint32_t)(k)) * 0x100u)

static struct {
    int state; /* 0 not tried, 1 ready, -1 given up */
    int pending;
    int quads_broken; /* the quads' shaders would not load: the compose alone from then on */
    DkDevice device;
    DkQueue queue;
    DkCmdBuf cmdbuf;
    DkQueue dump_queue; /* hd_2d_dump: the copies on their own channel, the compose's can already be dead */
    DkCmdBuf dump_cmdbuf;
    DkMemBlock code, fixed, images, screens, dump; /* dump: hd_2d_dump's staging, one image's worth */
    DkShader compose, quad_vert, quad_frag, fix, band_clear;
    DkShader compose_tex; /* hd_2d_texcache: compose2d_tex, the HD texels through the texture cache */
    DkShader compose_noel, compose_noel_tex, compose_plain; /* hd_2d_split's specialised ones */
    DkShader compose_split, compose_split_tex; /* gpu2d_split: compose2d_split, the pixels pass per DS dot */
    DkShader compose_split_rows, compose_split_rows_tex; /* gpu2d_screen_rows: its screen-rows variant */
    DkShader compose_split_hoists, compose_split_hoists_tex; /* gpu2d_hoists: its per-dot-plans variant */
    DkShader compose_split_hoists_rows, compose_split_hoists_rows_tex; /* gpu2d_hoists + gpu2d_screen_rows */
    DkShader compose_split_empty; /* gpu2d_empty: clear reads leave the dot unmarked (hd_deko3d.c's summaries) */
    int texcache;         /* compose_tex loaded */
    int split;             /* the specialised composes loaded */
    int psplit;            /* compose_split loaded */
    int psplit_rows;       /* compose_split_rows loaded (gpu2d_screen_rows) */
    int psplit_hoists;     /* compose_split_hoists loaded (gpu2d_hoists) */
    int psplit_hoists_rows; /* compose_split_hoists_rows loaded (gpu2d_hoists + gpu2d_screen_rows) */
    int psplit_empty;      /* compose_split_empty loaded (gpu2d_empty) */
    uint32_t hd_made_for; /* the HD block's changes HD_TEXELS was made for (texels_ok) */
    int hd_texels_ok;     /* HD_TEXELS describes the current block */
    DkImage dummy, out[2], pre[2], bands;
    DkImage scroll; /* gpu2d_scroll: the shift's scratch (out's size): a copy's overlap is not ordered */
    DkFence fence;
    uint32_t area_at[AREAS], fixed_bytes;
    uint32_t version[KHDAYS_FRAME_2D_PAGES];
    uint32_t hd_version[KHDAYS_FRAME_HD2D_PAGES], hd_entries;
    uint8_t hd_used[KHDAYS_FRAME_HD2D_PAGES]; /* a map page with a tile replaced */
    int version_valid;
    int largest, scale; /* the images' N (made for), the pending composition's */
    unsigned dispatched; /* the engines the pending submit composes (0: both reused, no fence) */
    /* gpu2d_dirty's kind timings: bit 2e the engine's dots pass ran, 2e + 1 its pixels pass ran, 4 + e it
     * composed only a rectangle (use_dirty; else whole) -- the timestamp reports past the three of the
     * whole frame, read back with them */
    uint32_t kind_bits;
    /* hd_2d_text: the over-picture quads (the text) drawn apart at the picture's N, onescreen.comp reading
     * them over the 2D (scripts/gen-switch-compute.py's text_overlay); text_n: the N each holds (0: none) */
    DkMemBlock text_block;
    DkImage text[2];
    int text_n[2], text_next, text_broken;
} nx;

/* The fault map's steps: four reports ({value, timestamp}) past the frame's own in nx.screens, written as the GPU gets there. The CPU
 * clears them before each submit (nothing is in flight then), so after a fault the ones still 0 are the steps never reached. */
enum { STEP_BEGAN, STEP_RASTER_A, STEP_RASTER_B, STEP_ENDED, STEPS };
#define STEPS_AT 192u /* past the 176 bytes of reports, on a cache line of their own */
static DkGpuAddr step_gpu(uint32_t step)
{
    return dkMemBlockGetGpuAddr(nx.screens) + 2u * SCREEN_BYTES + STEPS_AT + step * 16u;
}
static uint64_t *steps_cpu(void)
{
    return (uint64_t *)((uint8_t *)dkMemBlockGetCpuAddr(nx.screens) + 2u * SCREEN_BYTES + STEPS_AT);
}
static void steps_clear(void)
{
    memset(steps_cpu(), 0, STEPS * 16u);
    armDCacheFlush(steps_cpu(), STEPS * 16u);
}

/* gl2d's canary debugging (gl2d_switch.c's clear_targets): the PROVEN quads2d vertex, for the
 * draw that splits gl2d's own shader content from the draw setup entirely. */
const DkShader *khdays_compose2d_quad_shader(int frag)
{
    return frag ? &nx.quad_frag : &nx.quad_vert;
}

/* What each engine's image was composed from: its description buffer, its pages' versions, the HD
 * pictures' changes (when it has elements) and engine A's layer3d -- all equal, the image is reused. */
#define PIC_SIGS 32768u /* gpu2d_follow: hd_deko3d.c's TABLE */
#define GPU2D_DIRTY_ELS 512u /* gpu2d_dirty: elements followed for the pictures' rectangle (past: whole) */
static struct {
    int valid, scale;
    uint32_t bytes, hd_changes, hd_layout, hd_entries; /* hd_entries: BGPART's guard (the pictures' count
                                                        * the BG HD words were kept at) */
    uint64_t hd_fills; /* its elements' images' fills (elements_fills) */
    uint64_t named_fills_sum; /* PARTIALFIX: the HD tiles' named pictures' fills summed (named_fills_sum) */
    uint32_t fills[GPU2D_DIRTY_ELS]; /* gpu2d_dirty: each element's picture's fills (khdays_hd_nx_fills) as
                                      * this compose drew it -- the ones that changed are next compose's
                                      * rectangle (khdays_gpu2d_dirty_rect's `was`) */
    uint32_t fills_n;               /* its elements as this compose drew them (more than GPU2D_DIRTY_ELS of
                                     * them: gpu2d_dirty_prepare falls back to the whole screen) */
    uint32_t pages[KHDAYS_FRAME_2D_PAGES];
    uint32_t hd_pages[KHDAYS_FRAME_HD2D_PAGES];
    uint8_t desc[DESC_ROOM];
    uint32_t quads, bands;          /* B2: the records the quads' list and the draws walked, and the
                                     * band head that names the atlas blocks: part of what the image
                                     * was made from, and past `bytes` -- engine_same must see them
                                     * or a "no bands" head published by a frame without element
                                     * records sticks while the frames after it band again (29 Nov:
                                     * the dialog's face and the tutorial panels invisible) */
    uint32_t band_head[BAND_HEAD];
} made[2];
static uint8_t built[DESC_ROOM];
_Static_assert(QUADS_MAX <= 4096u, "quad_keys holds every quad");
static uint32_t quad_copy[2][QUADS_MAX * QUAD_WORDS], quad_copy_n[2]; /* PICDIRTY: the quads each engine's image is drawn with (`built' is the next engine's) */

/* What engine e's cells are signed from: every input is the package's (the pages, the maps, the 3D's layer) or the description kept in
 * made[e]: the same bytes the GPU was given. */
static void cells_inputs(const KhdaysFramePackage *p, int e, KhR2dCellInput *in)
{
    const int b = e != 0;
    memset(in, 0, sizeof(*in));
    in->desc = (const uint32_t *)(const void *)made[e].desc;
    in->bg = p->mem2d + (size_t)area[b ? BBG : ABG].first * PAGE;
    in->obj = p->mem2d + (size_t)area[b ? BOBJ : AOBJ].first * PAGE;
    in->bgext = p->mem2d + (size_t)area[b ? BBGEXT : ABGEXT].first * PAGE;
    in->objext = p->mem2d + (size_t)area[b ? BOBJEXT : AOBJEXT].first * PAGE;
    in->bg_map = p->hd2d + (size_t)area[b ? BBG : ABG].first * KHDAYS_FRAME_HD2D_PAGE_WORDS;
    in->obj_map = p->hd2d + (size_t)area[b ? BOBJ : AOBJ].first * KHDAYS_FRAME_HD2D_PAGE_WORDS;
    if (khdays_hd_nx_block() != NULL) {
        in->hd = (const uint32_t *)dkMemBlockGetCpuAddr(khdays_hd_nx_block());
        in->hd_words = dkMemBlockGetSize(khdays_hd_nx_block()) / 4u;
    }
    in->l3d = e == 0 ? (const uint32_t *)(const void *)p->layer3d : NULL;
    in->fills = khdays_hd_nx_fills;
}

/* PICDIRTY: engine e's frame was just drawn by raster2d, its cells signed (`signed_', the raster's): which 8x8 cells differ from the image
 * before, told to the picture's ring. */
static void cells_tell(const KhdaysFramePackage *p, int e, int text_n, const uint64_t *signed_)
{
    static uint64_t sig[KHR2D_CELLS];
    const int b = e != 0;
    const uint64_t from = armGetSystemTick();
    const uint32_t *desc = (const uint32_t *)(const void *)made[e].desc;
    uint32_t cells[24] = {0}, told = 0u;
    uint64_t common = (uint64_t)(uint32_t)text_n;
    memcpy(sig, signed_, sizeof(sig));
    if (quad_copy_n[e] != 0u) { /* the quads drawn over it read the layers' palette and its extended ones */
        for (uint32_t k = 0; k < 128u; ++k) {
            common = (common ^ desc[KHDAYS_DESC_WORDS + k]) * 1099511628211ull;
        }
        for (int k = 0; k < area[b ? BBGEXT : ABGEXT].pages; ++k) {
            common = (common ^ p->mem2d_version[area[b ? BBGEXT : ABGEXT].first + k]) * 1099511628211ull;
        }
        khdays_r2d_quad_sigs(quad_copy[e], quad_copy_n[e], QUAD_WORDS, quad_keys[e], common, sig);
    }
    if (cells_was[e].ok) {
        for (uint32_t c = 0; c < KHR2D_CELLS; ++c) {
            if (sig[c] != cells_was[e].sig[c]) {
                cells[c / 32u] |= 1u << (c % 32u);
                ++told;
            }
        }
        khdays_ov_ring_cells(&ring2d[e], cells);
        cells_told += told;
        ++cells_frames;
    } else {
        ++cells_whole;
    }
    memcpy(cells_was[e].sig, sig, sizeof(sig));
    cells_was[e].ok = 1;
    cells_ms += (double)armTicksToNs(armGetSystemTick() - from) / 1e6;
}
static uint8_t layer3d_made[SCREEN_BYTES];
static int layer3d_valid;
static int whole_wanted; /* khdays_compose2d_nx_whole_a: the composition shows the lower screen whole (lower_whole) */
static int whole_a;      /* this submit's: engine A whole, its 3D in it -- it is the lower screen (p->upper != 0) */

/* hd_2d_quads (fix 4, HANDOFF.md "2D as GPU quads"): the elements that nothing of the compose can show
 * over leave it, drawn as the GPU's quads instead (write_desc, submit) -- the 2D is then composed once a
 * DS dot at 2x as well. The bench's "2D quads" row turns it on, its other rows off, as any step's own. */
static int quads_on(void)
{
    if (nx.quads_broken) {
        return 0;
    }
    if (khdays_bench_step() != NULL) {
        return khdays_bench_step()->quads;
    }
    return khdays_switch_settings()->hd_2d_quads;
}

/* B2 (hd_2d_bands): the compose's under-text elements as per-slot band images; off: they stay in the
 * compose's walk, the quads' over-picture elements alone as they were (the lever is the escape hatch
 * should the bands misbehave on the hardware, no rebuild needed) */
static int bands_on(void)
{
    return khdays_switch_settings()->hd_2d_bands;
}

void khdays_compose2d_nx_text_next(int n)
{
    nx.text_next = n;
}

const DkImage *khdays_compose2d_nx_text(int e, int n)
{
    return nx.state > 0 && (e == 0 || e == 1) && n > 0 && nx.text_n[e] == n ? &nx.text[e] : NULL;
}

/* hd_2d_text's two images at the largest N, made the first time they are wanted */
static int text_images(void)
{
    DkImageLayoutMaker maker;
    DkImageLayout layout;
    uint32_t align, bytes;
    if (nx.text_block != NULL || nx.text_broken) {
        return !nx.text_broken;
    }
    dkImageLayoutMakerDefaults(&maker, nx.device);
    /* drawn into by the quads, then read as a texture (hw_compress: compressed, no load/store or copy touches it) */
    maker.flags = khdays_hwc_flags(DkImageFlags_UsageRender, DkImageFlags_HwCompression,
                                   khdays_switch_settings()->hw_compress, HWC_RENDER_SAMPLED);
    maker.format = DkImageFormat_RGBA8_Unorm;
    maker.dimensions[0] = W * (uint32_t)nx.largest;
    maker.dimensions[1] = H * (uint32_t)nx.largest;
    dkImageLayoutInitialize(&layout, &maker);
    align = dkImageLayoutGetAlignment(&layout);
    bytes = ALIGN((uint32_t)dkImageLayoutGetSize(&layout), align);
    nx.text_block = khdays_nx_make_block(nx.device, 2 * bytes, DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
    if (nx.text_block == NULL) {
        nx.text_broken = 1;
        log_present("gpu2d: no memory for hd_2d_text's images (2 x %u KB): the text stays in the 2D", bytes / 1024u);
        return 0;
    }
    dkImageInitialize(&nx.text[0], &layout, nx.text_block, 0);
    dkImageInitialize(&nx.text[1], &layout, nx.text_block, bytes);
    log_present("gpu2d: the text drawn apart at the picture's N (hd_2d_text): 2 x %u KB", bytes / 1024u);
    return 1;
}

void khdays_compose2d_nx_largest(int scale)
{
    if (nx.state == 0 && scale > nx.largest) {
        nx.largest = scale;
    }
}

void khdays_compose2d_nx_whole_a(int on)
{
    whole_wanted = on;
}

static void give_up(const char *why)
{
    nx.state = -1;
    nx.pending = 0;
    log_present("gpu2d: %s; the CPU composes the 2D from now on", why);
}

static void queue_died(void); /* after dump_frame: the fault frame's images go to the card first */

/* hd_2d_texcache: descriptor HD_TEXELS made the HD block (all of it, as raster3d_deko3d.c's hd_texels), again
 * whenever it changes; its sampler at AT_SAMPLERS. 0: off, not loaded, or too big for a buffer texture (2^27
 * texels), and the compose reads them as a storage buffer. Called while the GPU reads nothing of the fixed pool. */
static int hd_texels_ready(void)
{
    const DkMemBlock block = khdays_hd_nx_block();
    if (!nx.texcache || block == NULL) {
        return 0;
    }
    if (khdays_hd_nx_changes() != nx.hd_made_for) {
        const uint32_t words = dkMemBlockGetSize(block) / 4u;
        nx.hd_made_for = khdays_hd_nx_changes();
        nx.hd_texels_ok = words > 0u && words <= (1u << 27);
        if (nx.hd_texels_ok) {
            uint8_t *fixed = (uint8_t *)dkMemBlockGetCpuAddr(nx.fixed);
            DkImageLayoutMaker maker;
            DkImageLayout layout;
            DkImage image;
            DkImageView view;
            DkSampler sampler;
            dkImageLayoutMakerDefaults(&maker, nx.device);
            maker.type = DkImageType_Buffer;
            maker.format = DkImageFormat_R32_Uint;
            maker.dimensions[0] = words;
            dkImageLayoutInitialize(&layout, &maker);
            dkImageInitialize(&image, &layout, block, 0);
            dkImageViewDefaults(&view, &image);
            dkImageDescriptorInitialize(
                (DkImageDescriptor *)(fixed + AT_DESCRIPTORS + HD_TEXELS * DK_IMAGE_DESCRIPTOR_ALIGNMENT), &view, false,
                false);
            dkSamplerDefaults(&sampler);
            dkSamplerDescriptorInitialize((DkSamplerDescriptor *)(fixed + AT_SAMPLERS), &sampler);
        }
        log_present("gpu2d: hd_2d_texcache: the HD texels through the texture cache %s (%u words)",
                    nx.hd_texels_ok ? "on" : "off, too many for a buffer texture", words);
    }
    return nx.hd_texels_ok;
}

static int open_nx(void)
{
    DkQueueMaker queue;
    DkCmdBufMaker cmdbuf;
    DkImageLayoutMaker maker;
    DkImageLayout dummy_layout, out_layout, pre_layout, band_layout;
    uint32_t code_at = 0, at = AT_AREAS, dummy_bytes, out_bytes, pre_bytes, band_bytes, align;
    const uint32_t *header = (const uint32_t *)compose2d_comp_dksh;
    /* the .dksh's program entry: its 6th word the scratch memory a warp needs (24 KB for compose2d) */
    const uint32_t *header_tex = (const uint32_t *)compose2d_tex_comp_dksh;
    uint32_t scratch = ((const uint32_t *)(compose2d_comp_dksh + header[4]))[5];
    if (khdays_switch_settings()->hd_2d_texcache) { /* the queue's scratch: the larger of the two */
        const uint32_t tex = ((const uint32_t *)(compose2d_tex_comp_dksh + header_tex[4]))[5];
        scratch = tex > scratch ? tex : scratch;
    }
    if (khdays_switch_settings()->hd_2d_split) { /* hd_2d_split's three: the queue must hold the largest */
        const uint32_t noel = ((const uint32_t *)(compose2d_noel_comp_dksh + ((const uint32_t *)compose2d_noel_comp_dksh)[4]))[5];
        const uint32_t noel_tex =
            ((const uint32_t *)(compose2d_noel_tex_comp_dksh + ((const uint32_t *)compose2d_noel_tex_comp_dksh)[4]))[5];
        const uint32_t plain = ((const uint32_t *)(compose2d_plain_comp_dksh + ((const uint32_t *)compose2d_plain_comp_dksh)[4]))[5];
        scratch = noel > scratch ? noel : scratch;
        scratch = noel_tex > scratch ? noel_tex : scratch;
        scratch = plain > scratch ? plain : scratch;
    }
    if (khdays_switch_settings()->gpu2d_split) { /* gpu2d_split's two: the queue must hold the largest */
        const uint32_t dot = ((const uint32_t *)(compose2d_split_comp_dksh +
                                                      ((const uint32_t *)compose2d_split_comp_dksh)[4]))[5];
        const uint32_t dot_tex = ((const uint32_t *)(compose2d_split_tex_comp_dksh +
                                                          ((const uint32_t *)compose2d_split_tex_comp_dksh)[4]))[5];
        scratch = dot > scratch ? dot : scratch;
        scratch = dot_tex > scratch ? dot_tex : scratch;
        if (khdays_switch_settings()->gpu2d_hoists) { /* gpu2d_hoists' four: their plans' registers */
            const uint32_t h0 = ((const uint32_t *)(compose2d_split_hoists_comp_dksh +
                                                        ((const uint32_t *)compose2d_split_hoists_comp_dksh)[4]))[5];
            const uint32_t h1 =
                ((const uint32_t *)(compose2d_split_hoists_tex_comp_dksh +
                                    ((const uint32_t *)compose2d_split_hoists_tex_comp_dksh)[4]))[5];
            const uint32_t h2 =
                ((const uint32_t *)(compose2d_split_hoists_rows_comp_dksh +
                                    ((const uint32_t *)compose2d_split_hoists_rows_comp_dksh)[4]))[5];
            const uint32_t h3 =
                ((const uint32_t *)(compose2d_split_hoists_rows_tex_comp_dksh +
                                    ((const uint32_t *)compose2d_split_hoists_rows_tex_comp_dksh)[4]))[5];
            scratch = h0 > scratch ? h0 : scratch;
            scratch = h1 > scratch ? h1 : scratch;
            scratch = h2 > scratch ? h2 : scratch;
            scratch = h3 > scratch ? h3 : scratch;
        }
        if (khdays_switch_settings()->gpu2d_empty) {
            const uint32_t e0 = ((const uint32_t *)(compose2d_split_empty_comp_dksh +
                                                        ((const uint32_t *)compose2d_split_empty_comp_dksh)[4]))[5];
            scratch = e0 > scratch ? e0 : scratch;
        }
    }
    { /* raster2d's compute pass runs on this queue too (its own code block; the scratch is this queue's) */
        const uint32_t r2 = ((const uint32_t *)(raster2d_comp_dksh + ((const uint32_t *)raster2d_comp_dksh)[4]))[5];
        scratch = r2 > scratch ? r2 : scratch;
    }
    nx.device = khdays_present_device();
    if (nx.device == NULL) {
        return 0;
    }
    for (int a = 0; a < AREAS; ++a) {
        nx.area_at[a] = at;
        at += area_bytes(a);
    }
    nx.fixed_bytes = at;
    dkQueueMakerDefaults(&queue, nx.device);
    /* the quads' draws need the graphics side as well (the header's own default flags are both at once) */
    queue.flags = DkQueueFlags_Graphics | DkQueueFlags_Compute | DkQueueFlags_MediumPrio;
    queue.perWarpScratchMemorySize = ALIGN(scratch, DK_PER_WARP_SCRATCH_MEM_ALIGNMENT);
    nx.queue = dkQueueCreate(&queue);
    dkCmdBufMakerDefaults(&cmdbuf, nx.device);
    nx.cmdbuf = dkCmdBufCreate(&cmdbuf);
    nx.code = khdays_nx_make_block(nx.device,
                                   compose2d_comp_dksh_size + quads2d_vert_dksh_size + quads2d_frag_dksh_size +
                                       quads2d_fix_comp_dksh_size + quads2d_band_clear_comp_dksh_size +
                                       (khdays_switch_settings()->hd_2d_texcache ? compose2d_tex_comp_dksh_size : 0u) +
                                       (khdays_switch_settings()->hd_2d_split
                                            ? compose2d_noel_comp_dksh_size + compose2d_noel_tex_comp_dksh_size +
                                                  compose2d_plain_comp_dksh_size
                                            : 0u) +
                                       (khdays_switch_settings()->gpu2d_split
                                            ? compose2d_split_comp_dksh_size +
                                                  (khdays_switch_settings()->hd_2d_texcache
                                                       ? compose2d_split_tex_comp_dksh_size
                                                       : 0u) +
                                                  (khdays_switch_settings()->gpu2d_screen_rows
                                                       ? compose2d_split_rows_comp_dksh_size +
                                                             (khdays_switch_settings()->hd_2d_texcache
                                                                  ? compose2d_split_rows_tex_comp_dksh_size
                                                                  : 0u)
                                                       : 0u) +
                                                  (khdays_switch_settings()->gpu2d_hoists
                                                       ? compose2d_split_hoists_comp_dksh_size +
                                                             (khdays_switch_settings()->hd_2d_texcache
                                                                  ? compose2d_split_hoists_tex_comp_dksh_size
                                                                  : 0u) +
                                                             (khdays_switch_settings()->gpu2d_screen_rows
                                                                  ? compose2d_split_hoists_rows_comp_dksh_size +
                                                                        (khdays_switch_settings()->hd_2d_texcache
                                                                             ? compose2d_split_hoists_rows_tex_comp_dksh_size
                                                                             : 0u)
                                                                  : 0u)
                                                       : 0u) +
                                                  (khdays_switch_settings()->gpu2d_empty
                                                       ? compose2d_split_empty_comp_dksh_size
                                                       : 0u)
                                            : 0u) +
                                       (khdays_switch_settings()->hd_2d_split ? 9u : 6u) * DK_SHADER_CODE_ALIGNMENT +
                                       (khdays_switch_settings()->gpu2d_split ? 9u : 0u) * DK_SHADER_CODE_ALIGNMENT,
                                   DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code);
    nx.fixed =
        khdays_nx_make_block(nx.device, nx.fixed_bytes, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    /* 48 bytes of the frame's three timestamp reports, then gpu2d_dirty's eight (a report is 16 bytes:
     * {value, timestamp}) */
    nx.screens = khdays_nx_make_block(nx.device, 2 * SCREEN_BYTES + STEPS_AT + STEPS * 16u,
                                      DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuUncached);
    if (nx.queue == NULL || nx.cmdbuf == NULL || nx.code == NULL || nx.fixed == NULL || nx.screens == NULL) {
        return 0;
    }
    if (!khdays_nx_load_shader(nx.code, compose2d_comp_dksh, compose2d_comp_dksh_size, &nx.compose, &code_at)) {
        return 0;
    }
    nx.hd_made_for = 0xffffffffu;
    if (khdays_switch_settings()->hd_2d_texcache) {
        nx.texcache = khdays_nx_load_shader(nx.code, compose2d_tex_comp_dksh, compose2d_tex_comp_dksh_size,
                                            &nx.compose_tex, &code_at);
        log_present("gpu2d: hd_2d_texcache: compose2d_tex %s (%u bytes of code)",
                    nx.texcache ? "loaded" : "would not load, plain reads", compose2d_tex_comp_dksh_size);
    }
    if (khdays_switch_settings()->hd_2d_split) { /* the smaller specialised composes (compose2d_noel.hlsl) */
        nx.split = khdays_nx_load_shader(nx.code, compose2d_noel_comp_dksh, compose2d_noel_comp_dksh_size,
                                          &nx.compose_noel, &code_at) &&
                   khdays_nx_load_shader(nx.code, compose2d_plain_comp_dksh, compose2d_plain_comp_dksh_size,
                                          &nx.compose_plain, &code_at);
        if (khdays_switch_settings()->hd_2d_texcache) {
            nx.split = khdays_nx_load_shader(nx.code, compose2d_noel_tex_comp_dksh, compose2d_noel_tex_comp_dksh_size,
                                             &nx.compose_noel_tex, &code_at) &&
                       nx.split;
        }
        log_present("gpu2d: hd_2d_split: the element-free engines by the smaller composes %s (%u / %u / %u bytes)",
                    nx.split ? "loaded" : "would not load, the one big compose", compose2d_noel_comp_dksh_size,
                    khdays_switch_settings()->hd_2d_texcache ? compose2d_noel_tex_comp_dksh_size : 0u,
                    compose2d_plain_comp_dksh_size);
    }
    if (khdays_switch_settings()->gpu2d_split) { /* gpu2d_split: the pixels pass composed one DS dot a
                                                    thread (compose2d_split.hlsl, its place loop) */
        nx.psplit = khdays_nx_load_shader(nx.code, compose2d_split_comp_dksh, compose2d_split_comp_dksh_size,
                                          &nx.compose_split, &code_at);
        if (khdays_switch_settings()->hd_2d_texcache) {
            nx.psplit = khdays_nx_load_shader(nx.code, compose2d_split_tex_comp_dksh,
                                              compose2d_split_tex_comp_dksh_size, &nx.compose_split_tex, &code_at) &&
                        nx.psplit;
        }
        if (khdays_switch_settings()->gpu2d_screen_rows) { /* gpu2d_screen_rows: the split compose's
                                                              screen-rows variant (compose2d_split_rows.hlsl) */
            nx.psplit_rows = khdays_nx_load_shader(nx.code, compose2d_split_rows_comp_dksh,
                                                   compose2d_split_rows_comp_dksh_size,
                                                   &nx.compose_split_rows, &code_at);
            if (khdays_switch_settings()->hd_2d_texcache) {
                nx.psplit_rows = khdays_nx_load_shader(nx.code, compose2d_split_rows_tex_comp_dksh,
                                                       compose2d_split_rows_tex_comp_dksh_size,
                                                       &nx.compose_split_rows_tex, &code_at) &&
                                 nx.psplit_rows;
            }
            log_present("gpu2d: gpu2d_screen_rows: the elements by their screen rows %s (%u / %u bytes)",
                        nx.psplit_rows ? "loaded" : "would not load, every element at every place",
                        compose2d_split_rows_comp_dksh_size,
                        khdays_switch_settings()->hd_2d_texcache ? compose2d_split_rows_tex_comp_dksh_size : 0u);
        }
        if (khdays_switch_settings()->gpu2d_hoists) { /* gpu2d_hoists: the walks' per-dot plans captured
                                                        once per dot (compose2d_split_hoists.hlsl) */
            nx.psplit_hoists = khdays_nx_load_shader(nx.code, compose2d_split_hoists_comp_dksh,
                                                     compose2d_split_hoists_comp_dksh_size,
                                                     &nx.compose_split_hoists, &code_at);
            if (khdays_switch_settings()->hd_2d_texcache) {
                nx.psplit_hoists = khdays_nx_load_shader(nx.code, compose2d_split_hoists_tex_comp_dksh,
                                                         compose2d_split_hoists_tex_comp_dksh_size,
                                                         &nx.compose_split_hoists_tex, &code_at) &&
                                   nx.psplit_hoists;
            }
            if (khdays_switch_settings()->gpu2d_screen_rows) {
                nx.psplit_hoists_rows = khdays_nx_load_shader(nx.code, compose2d_split_hoists_rows_comp_dksh,
                                                              compose2d_split_hoists_rows_comp_dksh_size,
                                                              &nx.compose_split_hoists_rows, &code_at);
                if (khdays_switch_settings()->hd_2d_texcache) {
                    nx.psplit_hoists_rows =
                        khdays_nx_load_shader(nx.code, compose2d_split_hoists_rows_tex_comp_dksh,
                                              compose2d_split_hoists_rows_tex_comp_dksh_size,
                                              &nx.compose_split_hoists_rows_tex, &code_at) &&
                        nx.psplit_hoists_rows;
                }
            }
            log_present("gpu2d: gpu2d_hoists: the walks' per-dot plans once per dot %s (%u / %u bytes)",
                        nx.psplit_hoists ? "loaded" : "would not load, every place re-walks the dot",
                        compose2d_split_hoists_comp_dksh_size,
                        khdays_switch_settings()->hd_2d_texcache ? compose2d_split_hoists_tex_comp_dksh_size : 0u);
        }
        if (khdays_switch_settings()->gpu2d_empty) { /* gpu2d_empty: clear HD reads leave the dot unmarked
                                                       (compose2d_split_empty.hlsl) */
            nx.psplit_empty = khdays_nx_load_shader(nx.code, compose2d_split_empty_comp_dksh,
                                                    compose2d_split_empty_comp_dksh_size,
                                                    &nx.compose_split_empty, &code_at);
            log_present("gpu2d: gpu2d_empty: a dot reading only clear HD texels composed once %s (%u bytes; "
                        "used without hd_2d_texcache, gpu2d_hoists and gpu2d_screen_rows only)",
                        nx.psplit_empty ? "loaded" : "would not load, every such dot at each place",
                        compose2d_split_empty_comp_dksh_size);
        }
        log_present("gpu2d: gpu2d_split: the pixels pass per DS dot, the elements' walks merged %s (%u / %u bytes)",
                    nx.psplit ? "loaded" : "would not load, today's per-pixel compose",
                    compose2d_split_comp_dksh_size,
                    khdays_switch_settings()->hd_2d_texcache ? compose2d_split_tex_comp_dksh_size : 0u);
    }
    if (!khdays_nx_load_shader(nx.code, quads2d_vert_dksh, quads2d_vert_dksh_size, &nx.quad_vert, &code_at) ||
        !khdays_nx_load_shader(nx.code, quads2d_frag_dksh, quads2d_frag_dksh_size, &nx.quad_frag, &code_at) ||
        !khdays_nx_load_shader(nx.code, quads2d_fix_comp_dksh, quads2d_fix_comp_dksh_size, &nx.fix, &code_at)) {
        nx.quads_broken = 1; /* the compose alone from then on: the elements stay in it, all else unchanged */
        log_present("gpu2d: the quads' shaders would not load; hd_2d_quads stays off");
    }
    if (!khdays_nx_load_shader(nx.code, quads2d_band_clear_comp_dksh, quads2d_band_clear_comp_dksh_size,
                               &nx.band_clear, &code_at)) {
        nx.quads_broken = 1; /* the bands cannot be cleared: without them all else stands as it was */
        log_present("gpu2d: the bands' clear would not load; hd_2d_quads stays off");
    }
    /* the two screens (rgba8: the word R | G << 8 | B << 16 | A << 24), and a small r32ui image for the
     * 3D's and the pass's images, which a split composition from layer3d (PASS_EACH) never reads */
    dkImageLayoutMakerDefaults(&maker, nx.device);
    maker.flags = DkImageFlags_UsageLoadStore;
    maker.format = DkImageFormat_R32_Uint;
    maker.dimensions[0] = 8;
    maker.dimensions[1] = 8;
    dkImageLayoutInitialize(&dummy_layout, &maker);
    maker.dimensions[0] = 2 * W; /* a DS dot's verdict, then its colour */
    maker.dimensions[1] = H;
    dkImageLayoutInitialize(&pre_layout, &maker);
    maker.format = DkImageFormat_RGBA8_Unorm;
    if (nx.largest < 1) {
        nx.largest = 1;
    }
    maker.dimensions[0] = W * (uint32_t)nx.largest;
    maker.dimensions[1] = H * (uint32_t)nx.largest;
    dkImageLayoutInitialize(&out_layout, &maker);
    /* B2: the bands' atlas, its blocks stacked */
    maker.dimensions[1] = BAND_BLOCKS * H * (uint32_t)nx.largest;
    dkImageLayoutInitialize(&band_layout, &maker);
    align = dkImageLayoutGetAlignment(&out_layout);
    align = dkImageLayoutGetAlignment(&dummy_layout) > align ? dkImageLayoutGetAlignment(&dummy_layout) : align;
    align = dkImageLayoutGetAlignment(&pre_layout) > align ? dkImageLayoutGetAlignment(&pre_layout) : align;
    align = dkImageLayoutGetAlignment(&band_layout) > align ? dkImageLayoutGetAlignment(&band_layout) : align;
    dummy_bytes = ALIGN((uint32_t)dkImageLayoutGetSize(&dummy_layout), align);
    out_bytes = ALIGN((uint32_t)dkImageLayoutGetSize(&out_layout), align);
    pre_bytes = ALIGN((uint32_t)dkImageLayoutGetSize(&pre_layout), align);
    band_bytes = ALIGN((uint32_t)dkImageLayoutGetSize(&band_layout), align);
    nx.images = khdays_nx_make_block(nx.device, dummy_bytes + 2 * out_bytes + 2 * pre_bytes + band_bytes + out_bytes,
                                     DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
    if (nx.images == NULL) {
        return 0;
    }
    dkImageInitialize(&nx.dummy, &dummy_layout, nx.images, 0);
    dkImageInitialize(&nx.out[0], &out_layout, nx.images, dummy_bytes);
    dkImageInitialize(&nx.out[1], &out_layout, nx.images, dummy_bytes + out_bytes);
    dkImageInitialize(&nx.pre[0], &pre_layout, nx.images, dummy_bytes + 2 * out_bytes);
    dkImageInitialize(&nx.pre[1], &pre_layout, nx.images, dummy_bytes + 2 * out_bytes + pre_bytes);
    dkImageInitialize(&nx.bands, &band_layout, nx.images, dummy_bytes + 2 * out_bytes + 2 * pre_bytes);
    dkImageInitialize(&nx.scroll, &out_layout, nx.images,
                      dummy_bytes + 2 * out_bytes + 2 * pre_bytes + band_bytes);
    {
        uint8_t *fixed = (uint8_t *)dkMemBlockGetCpuAddr(nx.fixed);
        const DkImage *image[IMAGES] = {&nx.dummy, &nx.out[0], &nx.out[1], &nx.pre[0], &nx.pre[1], &nx.bands};
        memset(fixed, 0, nx.fixed_bytes); /* the HD maps and the VRAM display's room stay zero */
        for (int i = 0; i < IMAGES; ++i) {
            DkImageView view;
            dkImageViewDefaults(&view, image[i]);
            dkImageDescriptorInitialize(
                (DkImageDescriptor *)(fixed + AT_DESCRIPTORS + i * DK_IMAGE_DESCRIPTOR_ALIGNMENT), &view, true, false);
        }
        /* the quads' Cover uniform (quads2d.frag.glsl): both its draws take the texel's own alpha out, the
         * split form's own 1 + F x 254 comes of the cover draw's constant 1/255 source factor (submit) */
        *(float *)(fixed + AT_COVER) = 1.0f;
    }
    census = khdays_nx_make_block(nx.device, 4u * CENSUS_BYTES, DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuUncached);
    if (khdays_switch_settings()->hd_2d_dump) {
        /* debug: the dump's staging, one image's worth (the largest out); a copy a file, no reuse trouble.
         * The copies go through a queue of the dump's own: a compose can fault the GPU mid-way (the crash
         * being chased leaves the picture half composed), and the dead compose queue only tells at its next
         * submit, which aborts the game -- a fresh channel still copies what the fault left in the images. */
        nx.dump = khdays_nx_make_block(nx.device, W * (uint32_t)nx.largest * H * (uint32_t)nx.largest * 4u,
                                       DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
        if (nx.dump != NULL) {
            dkQueueMakerDefaults(&queue, nx.device);
            nx.dump_queue = dkQueueCreate(&queue);
            dkCmdBufMakerDefaults(&cmdbuf, nx.device);
            nx.dump_cmdbuf = dkCmdBufCreate(&cmdbuf);
        }
        if (nx.dump != NULL && nx.dump_queue != NULL && nx.dump_cmdbuf != NULL) {
            log_present("gpu2d: hd_2d_dump on: a %u KB staging; every scene's first banded frame, every compose "
                        "over 50 ms and every frame whose queue failed written into logs/ as BMP files (a failed "
                        "queue's frame its command list too), by a "
                        "thread of their own",
                        (unsigned)(W * (uint32_t)nx.largest * H * (uint32_t)nx.largest * 4u / 1024u));
        } else {
            nx.dump = NULL; /* the trigger looks here: without a staging or a channel there are no dumps */
            log_present("gpu2d: hd_2d_dump: the staging or its queue would not set up; no dumps");
        }
    }
    return 1;
}

/* Engine `e`'s description buffer, built in `built`: the description as the CPU's split composes it, the
 * palettes, the elements, the parts left out. With hd_2d_quads the elements that nothing of the compose
 * can show over (quad_kind, and nothing kept above them) leave it for the GPU's quads, their own list at
 * the description's end, the lowest first; the rest keep the front of the records, and the description
 * says how many of them. Returns its bytes; 0: no room. */
static uint32_t write_desc(const KhdaysFramePackage *p, int e, int scale, int quads)
{
    uint8_t *const out = built;
    const uint32_t count = p->elements[e].records != NULL ? p->elements[e].count : 0u;
    const int left = p->desc2d[e][KD_LEFT_OUT] != 0, rows = rows_on(), scr = screen_rows_on();
    uint32_t n = 0, desc[KHDAYS_DESC_WORDS];
    if (DESC_BYTES + count * KE_WORDS * 4u + (left ? (KE_LEFT_CELL_WORDS + KE_LEFT_OBJ_WORDS) * 4u : 0u) +
            (rows || scr ? (ROW_WORDS + (scr ? 192u * 2u * (uint32_t)scale : 0u)) * 4u : 0u) >
        (quads ? QUAD_AT * 4u : DESC_ROOM)) {
        return 0; /* with the quads on, what the compose reads must stay clear of their list as well */
    }
    memcpy(desc, p->desc2d[e], sizeof(desc));
    desc[KD_FLAGS] |= KDF_FINE;
    if (e == 0 && whole_a) {
        /* the story's Panels page (onescreen.c's lower_whole), as gfx_render.c's whole_a: engine A -- the lower
         * screen -- composed WHOLE, its 3D in it from layer3d, not apart from it in the split form; without the
         * master brightness (the port's screen draws the game's fade itself). The pass then shows the card's
         * texels as they are (alpha 0, KOF_FORCE), the 3D not read again over the picture (hide3d all). */
        desc[KD_FLAGS] &= ~(uint32_t)KDF_SPLIT;
        desc[KD_MASTER] = 0;
        if (desc[KD_FLAGS] & KDF_BG0_IS_3D) {
            /* layer3d is the software 3D's DS colour (6 bits a channel), not 8-bit: read as KDF_FINE it came out
             * ~4x too dark (the locked slots' grey as black). gfx_render.c sets FINE only for an 8-bit 3D. */
            desc[KD_FLAGS] &= ~(uint32_t)KDF_FINE;
        }
    } else {
        desc[KD_FLAGS] |= KDF_SPLIT; /* onescreen_switch.c's compose_engine */
    }
    desc[KD_WIDE] = 0;                      /* the CPU's split reads the DS's 256 columns of layer3d */
    if (probe_kind() == PROBE_NO_ELEMENTS) {
        desc[KD_ELEMENTS] = 0;
    } else if (probe_kind() == PROBE_NO_SPRITES) {
        desc[KD_FLAGS] &= ~KDF_OBJ_ON;
    }
    memcpy(out, desc, sizeof(desc));
    if ((desc[KD_FLAGS] & KDF_SPLIT) != 0u) {
        /* the split form never reads the master brightness (compose.h's kd_pixel returns before it on every path) and
         * the picture's pass takes the game's fade from the package (onescreen_switch.c's op.masters): left in, each
         * step of a fade made both screens' images "changed" and composed them whole (~30 ms) to the same dots. The
         * CPU's compose has it 0 as well. `desc' itself keeps it: quad_kind's rule stays as it was. */
        ((uint32_t *)out)[KD_MASTER] = 0u;
    }
    n += KHDAYS_DESC_WORDS * 4u;
    memcpy(out + n, p->palette2d + 0x400 * e, 0x400);
    n += 0x400;
    quads_made[e] = 0;
    quads_kept[e] = count;
    band_used[e] = 0;
    if (quads) {
        float scale_f = (float)scale;
        uint32_t *const q = (uint32_t *)(out + QUAD_AT * 4u);
        q[0] = 0u;
        memcpy(&q[1], &scale_f, 4); /* the fix pass's own N, the pixels' DS places it walks */
        /* B2: the bands' head, filled once the records say what each slot draws (the map: every slot
         * walks until its block is named) */
        memset(out + BAND_AT * 4u, 0, BAND_HEAD * 4u);
        *(uint32_t *)(out + (BAND_AT + 1u) * 4u) = 0xffffffffu;
        bands_made[e] = 0;
        for (int s = 0; s < 4; ++s) {
            band_count[e][s] = 0;
        }
    }
    if (count != 0) {
        static uint32_t order[1024], quad_rec[QUADS_MAX][QUAD_WORDS], quad_id[QUADS_MAX];
        static uint64_t order_key[1024];
        uint32_t *records = (uint32_t *)(out + n);
        uint32_t left_words[KE_LEFT_CELL_WORDS];
        uint32_t kept = 0, quad_n = 0, band_total = 0;
        const uint32_t live = desc[KD_ELEMENTS];
        const uint32_t *kept_left = NULL;
        const int bg_area = (desc[KD_FLAGS] & KDF_ENGINE_B) ? BBG : ABG;
        const QuadBg bg = {p->mem2d + (size_t)area[bg_area].first * KHDAYS_FRAME_VRAM_PAGE,
                           p->hd2d + (size_t)area[bg_area].first * KHDAYS_FRAME_HD2D_PAGE_WORDS,
                           (desc[KD_FLAGS] & KDF_ENGINE_B) ? 0x1ffffu : 0x7ffffu}; /* kd_bg_mask's */
        QuadRect above[4], sprite_above[4];
        if (count > 1024u) {
            return 0; /* more elements than the port's own tables have room for: the CPU composes this one */
        }
        if (left) {
            memcpy(left_words, p->left_out_cells[e], sizeof(left_words));
            kept_left = left_words;
        }
        for (int i = 0; i < 4; ++i) {
            above[i].x0 = sprite_above[i].x0 = 0.0f;
            above[i].y0 = sprite_above[i].y0 = 0.0f;
            above[i].x1 = sprite_above[i].x1 = -1.0f;
            above[i].y1 = sprite_above[i].y1 = -1.0f;
        }
        /* B2: a BG slot takes a band image when every live record of it can be drawn apart -- no
         * one-screen picture record among them (its place can be past the split's 256 columns, which
         * the band's block does not hold) and none past the room -- else it keeps the walk for all of
         * its records, their places among each other kept whole. The sprite slots never take one: the
         * compose shows those from half their alpha, the draws do not. */
        static uint32_t band_rec[4][BAND_MAX][QUAD_WORDS];
        QuadRect band_rect[4];
        int slot_bandable[4] = {1, 1, 1, 1};
        int slot_room[4] = {(int)BAND_MAX, (int)BAND_MAX, (int)BAND_MAX, (int)BAND_MAX};
        const int bands = quads && scale > 1 && bands_on();
        for (int s = 0; s < 4; ++s) {
            band_rect[s].x0 = band_rect[s].y0 = 0.0f;
            band_rect[s].x1 = band_rect[s].y1 = -1.0f;
        }
        for (uint32_t k = 0u; k < count; ++k) {
            const uint32_t slot = p->elements[e].records[k * KE_WORDS + KE_SLOT];
            if ((slot & KES_SPRITES) != 0u || k >= live) {
                if ((slot & KES_SPRITES) == 0u && k >= live) {
                    slot_bandable[slot & KES_NUMBER_MASK] = 0; /* the walk's own keep it */
                }
                continue;
            }
            if ((slot & KES_PICTURE) != 0u) {
                slot_bandable[slot & KES_NUMBER_MASK] = 0;
            } else if (bands && --slot_room[slot & KES_NUMBER_MASK] < 0) {
                slot_bandable[slot & KES_NUMBER_MASK] = 0;
            }
        }
        /* the records in the DS's own top-to-bottom order (kd_top's: a priority's sprites first, then its
         * layers, the lower layer index above), so every kept element's place is known before what is
         * under it is judged; within a slot the records' own order already is that */
        for (uint32_t k = 0; k < count; ++k) {
            const uint32_t slot = p->elements[e].records[k * KE_WORDS + KE_SLOT];
            const uint32_t g =
                (slot & KES_SPRITES ? (slot & KES_NUMBER_MASK) * 16u + 1u
                                    : ((desc[KD_LAYERS + (slot & KES_NUMBER_MASK) * KD_LAYER_WORDS + KDL_KIND] >>
                                        8) &
                                       3u) * 16u + 2u + (slot & KES_NUMBER_MASK));
            const uint64_t key = ((uint64_t)g << 32) | k;
            uint32_t t = k;
            while (t != 0u && order_key[t - 1u] > key) {
                order_key[t] = order_key[t - 1u];
                order[t] = order[t - 1u];
                --t;
            }
            order_key[t] = key;
            order[t] = k;
        }
        for (uint32_t t = 0; t < count; ++t) {
            const uint32_t k = order[t];
            uint32_t r[KE_WORDS];
            float ex, ey, ew, eh;
            memcpy(r, p->elements[e].records + k * KE_WORDS, KE_WORDS * 4u);
            if (!khdays_hd_nx_holds(r[KE_IMAGE], r[KE_IW], r[KE_IH])) {
                r[KE_IW] = 0; /* its image not on the GPU (no texels): drawn transparent, not another's */
                r[KE_IH] = 0;
            }
            memcpy(&ex, &r[KE_X], 4);
            memcpy(&ey, &r[KE_Y], 4);
            memcpy(&ew, &r[KE_W], 4);
            memcpy(&eh, &r[KE_H], 4);
            const int kind = live != 0u ? quad_kind(desc, r, kept_left, &bg) : QUAD_LAYER_ABOVE;
            if (live != 0u) {
                ++quad_sum[kind];
            }
            if (quads && k < live && !(r[KE_SLOT] & (KES_SPRITES | KES_PICTURE)) && r[KE_IW] != 0u &&
                r[KE_IH] != 0u && ew > 0.0f && eh > 0.0f) {
                int blocked = kind != QUAD_SAFE && kind != QUAD_INDEXED;
                uint32_t b = 0, pb = 0;
                if (!blocked) {
                    /* what the compose still keeps and draws over this element's slot: the kept elements
                     * above it in the DS's order (the unions met so far -- its own slot's earlier ones
                     * too), and the sprite-slot ones from the priorities that reach it, a sprite winning
                     * the ties with the layers (kd_top) */
                    b = r[KE_SLOT] & KES_NUMBER_MASK;
                    pb = (desc[KD_LAYERS + b * KD_LAYER_WORDS + KDL_KIND] >> 8) & 3u;
                    for (uint32_t o = 0; o < 4u && !blocked; ++o) {
                        const uint32_t op = (desc[KD_LAYERS + o * KD_LAYER_WORDS + KDL_KIND] >> 8) & 3u;
                        if (op < pb || (op == pb && o <= b)) {
                            blocked = quad_rect_over(&above[o], ex, ey, ex + ew, ey + eh);
                        }
                    }
                    for (uint32_t s = 0; s <= pb && !blocked; ++s) {
                        blocked = quad_rect_over(&sprite_above[s], ex, ey, ex + ew, ey + eh);
                    }
                }
                if (!blocked && quad_n + band_total < QUADS_MAX) { /* the over-picture quads and the
                                                                       * bands share the list's room */
                    const float right = ex + ew, bottom = ey + eh;
                    const float fw = (float)r[KE_IW] / ew, fh = (float)r[KE_IH] / eh;
                    uint32_t *const qw = quad_rec[quad_n];
                    quad_id[quad_n] = r[KE_IMAGE];
                    memcpy(qw + 0, &ex, 4);
                    memcpy(qw + 1, &ey, 4);
                    memcpy(qw + 2, &right, 4);
                    memcpy(qw + 3, &bottom, 4);
                    memcpy(qw + 4, &fw, 4);
                    memcpy(qw + 5, &fh, 4);
                    qw[6] = r[KE_IW] | r[KE_IH] << 16;
                    qw[7] = khdays_hd_nx_first(r[KE_IMAGE]);
                    qw[8] = ((r[KE_SLOT] & KES_DIRECT) != 0u ? 1u : 0u) |
                            (((desc[KD_LAYERS + b * KD_LAYER_WORDS + KDL_KIND] >> KDL_EXT_SLOT_SHIFT) & 7u) << 1);
                    ++quad_n;
                    continue;
                }
                if (bands && blocked && k < live && (r[KE_SLOT] & KES_SPRITES) == 0u &&
                    slot_bandable[r[KE_SLOT] & KES_NUMBER_MASK] != 0 && r[KE_IW] != 0u && r[KE_IH] != 0u &&
                    ew > 0.0f && eh > 0.0f && quad_n + band_total < QUADS_MAX) {
                    /* B2: kept from the compose as a band record instead (submit draws each slot's
                     * range into its own block of the atlas, the compose reads that as the layer's
                     * colour), the same nine words the over-picture quads' list holds */
                    const uint32_t slot = r[KE_SLOT] & KES_NUMBER_MASK;
                    const float right = ex + ew, bottom = ey + eh;
                    const float fw = (float)r[KE_IW] / ew, fh = (float)r[KE_IH] / eh;
                    uint32_t *const bw = band_rec[slot][band_count[e][slot]];
                    memcpy(bw + 0, &ex, 4);
                    memcpy(bw + 1, &ey, 4);
                    memcpy(bw + 2, &right, 4);
                    memcpy(bw + 3, &bottom, 4);
                    memcpy(bw + 4, &fw, 4);
                    memcpy(bw + 5, &fh, 4);
                    bw[6] = r[KE_IW] | r[KE_IH] << 16;
                    bw[7] = khdays_hd_nx_first(r[KE_IMAGE]);
                    bw[8] = ((r[KE_SLOT] & KES_DIRECT) != 0u ? 1u : 0u) |
                            (((desc[KD_LAYERS + slot * KD_LAYER_WORDS + KDL_KIND] >> KDL_EXT_SLOT_SHIFT) & 7u) << 1) |
                            (khdays_switch_settings()->hd_2d_dump != 0 ? 0x80u : 0u); /* B2's canary: the
                             * bit is free (the kind's own bits are the low four, and only the
                             * fragment stage reads the word -- the vertex stage never does), and
                             * quads2d.frag.glsl answers it with a flat magenta, bisecting the
                             * pipeline at the record itself */
                    ++band_count[e][slot];
                    ++band_total;
                    quad_rect_add(&band_rect[slot], ex, ey, ex + ew, ey + eh);
                    continue;
                }
            }
            memcpy(records + kept * KE_WORDS, r, KE_WORDS * 4u);
            if ((r[KE_SLOT] & KES_SPRITES) != 0u) {
                quad_rect_add(&sprite_above[r[KE_SLOT] & KES_NUMBER_MASK], ex, ey, ex + ew, ey + eh);
            } else {
                quad_rect_add(&above[r[KE_SLOT] & KES_NUMBER_MASK], ex, ey, ex + ew, ey + eh);
            }
            ++kept;
        }
        if (quads) {
            quads_kept[e] = kept;
            desc[KD_ELEMENTS] = kept; /* the compose visits only what stayed in it */
            memcpy(out + KD_ELEMENTS * 4u, &kept, 4u);
        }
        n += kept * KE_WORDS * 4u;
        if (quads) {
            uint32_t *const q = (uint32_t *)(out + QUAD_AT * 4u);
            uint32_t at = 0u;
            q[0] = quad_n; /* the over-picture quads' own count: the fix and the skip pass read it */
            for (uint32_t k = 0u; k < quad_n; ++k) {
                /* the lowest first: the draws are plain src-over, so the later records and the lower
                 * slots must blend under the earlier ones, as kd_element_layer stacks them */
                memcpy(q + QUAD_HEAD + k * QUAD_WORDS, quad_rec[quad_n - 1u - k], QUAD_WORDS * 4u);
                quad_keys[e][k] = (uint64_t)quad_id[quad_n - 1u - k] << 32 | khdays_hd_nx_fills(quad_id[quad_n - 1u - k]);
                ++at;
            }
            quads_made[e] = quad_n;
            /* B2: the band records follow in the same list, each slot's own lowest first; the draws
             * read their range of it, the compose reads none of them (its bands are the atlas) */
            for (int s = 0; s < 4; ++s) {
                band_start[e][s] = at;
                for (uint32_t k = 0u; k < band_count[e][s]; ++k) {
                    memcpy(q + QUAD_HEAD + at * QUAD_WORDS, band_rec[s][band_count[e][s] - 1u - k],
                           QUAD_WORDS * 4u);
                    ++at;
                }
                bands_made[e] += band_count[e][s];
            }
            if (bands) {
                /* the head: the atlas' N, the slots' blocks (an engine's own four), each slot's drawn
                 * rectangle with the last composed frame's, so the clear pass takes what it left too;
                 * the compose guards its reads by the same rectangle, so the texels past one that
                 * shrank, stale until cleared, are never read */
                uint32_t *const bh = (uint32_t *)(out + BAND_AT * 4u);
                const uint32_t bn = (uint32_t)nx.largest;
                bh[0] = bn;
                for (int s = 0; s < 4; ++s) {
                    const uint32_t block = (uint32_t)(e * 4 + s);
                    QuadRect rect = band_rect[s];
                    if (band_count[e][s] == 0u) {
                        continue; /* the nibble stays unset: the slot's records, kept in the walk, compose */
                    }
                    bh[1] = (bh[1] & ~(0xfu << (4u * s))) | (block << (4u * s));
                    band_rect_now[e][s] = rect;
                    if (band_rect_last[e][s].x1 >= band_rect_last[e][s].x0) {
                        quad_rect_add(&rect, band_rect_last[e][s].x0, band_rect_last[e][s].y0,
                                      band_rect_last[e][s].x1, band_rect_last[e][s].y1);
                    }
                    if (rect.x1 < rect.x0) {
                        rect.x0 = rect.y0 = 0.0f;
                        rect.x1 = rect.y1 = -1.0f; /* nothing drawn nor left: an empty rectangle */
                    }
                    bh[2u + 4u * s] = rect.x0 <= 0.0f ? 0u : (uint32_t)(rect.x0 * (float)bn);
                    bh[3u + 4u * s] = (uint32_t)block * H * bn +
                                      (rect.y0 <= 0.0f ? 0u : (uint32_t)(rect.y0 * (float)bn));
                    bh[4u + 4u * s] = rect.x1 <= 0.0f ? 0u
                                       : rect.x1 >= 256.0f ? W * bn
                                                           : (uint32_t)(rect.x1 * (float)bn + 1.0f);
                    bh[5u + 4u * s] = (uint32_t)block * H * bn +
                                      (rect.y1 <= 0.0f ? 0u
                                       : rect.y1 >= 192.0f ? H * bn
                                                           : (uint32_t)(rect.y1 * (float)bn + 1.0f));
                    band_rect_word[e][s][0] = bh[2u + 4u * s]; /* the clear's uniform: only this is
                     * walked, not the atlas (the first build's whole-atlas clear jammed the GPU) */
                    band_rect_word[e][s][1] = bh[3u + 4u * s];
                    band_rect_word[e][s][2] = bh[4u + 4u * s];
                    band_rect_word[e][s][3] = bh[5u + 4u * s];
                }
                band_used[e] = bands_made[e] != 0u;
            }
        }
    }
    if (left) {
        memcpy(out + n, p->left_out_cells[e], KE_LEFT_CELL_WORDS * 4u);
        n += KE_LEFT_CELL_WORDS * 4u;
        memcpy(out + n, p->left_out_obj[e], KE_LEFT_OBJ_WORDS * 4u);
        n += KE_LEFT_OBJ_WORDS * 4u;
    }
    if (rows || scr) {
        /* hd_2d_rows: each row's sprites (compose.h's KD_SPRITE_ROW), as kd_sprites' first test picks them,
         * so a pixel visits those, not all 128 */
        uint32_t *const mask = (uint32_t *)(out + n);
        const uint32_t words = ROW_WORDS + (scr ? 192u * 2u * (uint32_t)scale : 0u);
        memset(mask, 0, words * 4u);
        if (rows) {
            for (uint32_t i = 0; i < 128u; ++i) {
                const uint32_t base = KD_SPRITES + i * KD_SPRITE_WORDS, box = desc[base + KDS_BOX];
                if (!(desc[base + KDS_SIZE] & KDS_SHOWN)) {
                    continue;
                }
                for (uint32_t d = 0; d < ((box >> 16) & 0xffu); ++d) {
                    const uint32_t row = ((box & 0xffu) + d) & 0xffu;
                    if (row < H) {
                        mask[row * 4u + (i >> 5)] |= 1u << (i & 31u);
                    }
                }
            }
            /* each row's elements (KD_ELEMENT_ROW), as kd_element_texel's first test picks them; one that never
             * shows split (a one-screen picture) or without texels left out */
            uint32_t *el = mask + 192u * 4u;
            const uint32_t *records = (const uint32_t *)(out + KHDAYS_DESC_WORDS * 4u + 0x400);
            const uint32_t listed = desc[KD_ELEMENTS] < 64u ? desc[KD_ELEMENTS] : 64u;
            for (uint32_t k = 0; k < listed; ++k) {
                const uint32_t *r = records + k * KE_WORDS;
                float ey, eh;
                memcpy(&ey, &r[KE_Y], 4);
                memcpy(&eh, &r[KE_H], 4);
                if ((r[KE_SLOT] & KES_PICTURE) || r[KE_IW] == 0u || r[KE_IH] == 0u) {
                    continue;
                }
                for (uint32_t row = 0; row < 192u; ++row) {
                    if (!((float)row + 1.0f <= ey || (float)row >= ey + eh)) {
                        el[row * 2u + (k >> 5)] |= 1u << (k & 31u);
                    }
                }
            }
        }
        if (scr) {
            /* gpu2d_screen_rows: each SCREEN row's elements (compose.h's KD_SCREEN_ROW), the row lists'
             * screen-side twin -- a place visits only the elements whose rows reach its output row. The
             * test is kd_element_texel's own place test on y (fy = row + (row in the dot + 0.5) / scale,
             * the same floats here and in the shader), evaluated per output row once here: a mask miss
             * is exactly what that test gives at the place, so the skip keeps the mark and the zero, bit
             * for bit (tools/tests/gpu2d_split_proof.c). Pictures and texel-less ones keep their bits:
             * the tests that zero them run before this one in kd_element_texel, and with no KDF_SPLIT a
             * picture draws for real. */
            uint32_t *const el = mask + ROW_WORDS;
            const uint32_t *const records = (const uint32_t *)(out + KHDAYS_DESC_WORDS * 4u + 0x400);
            const uint32_t listed = desc[KD_ELEMENTS] < 64u ? desc[KD_ELEMENTS] : 64u;
            for (uint32_t k = 0; k < listed; ++k) {
                const uint32_t *r = records + k * KE_WORDS;
                float ey, eh;
                memcpy(&ey, &r[KE_Y], 4);
                memcpy(&eh, &r[KE_H], 4);
                for (uint32_t srow = 0; srow < 192u * (uint32_t)scale; ++srow) {
                    const float fy = (float)(srow / (uint32_t)scale) +
                                     ((float)(srow % (uint32_t)scale) + 0.5f) / (float)scale;
                    if (!(fy < ey || fy >= ey + eh)) {
                        el[srow * 2u + (k >> 5)] |= 1u << (k & 31u);
                    }
                }
            }
        }
        n += words * 4u;
    }
    return n;
}

/* The engines' areas, each engine's own and the VRAM display both bind. */
static const int engine_areas[2][5] = {{ABG, AOBJ, ABGEXT, AOBJEXT, VRAM}, {BBG, BOBJ, BBGEXT, BOBJEXT, VRAM}};

/* Engine `e`'s elements' images and how often each was refilled: equal, with the same layout, their texels
 * are the same (a refill of a picture only another engine shows leaves this one's image alone). */
static uint64_t elements_fills(const KhdaysFramePackage *p, int e)
{
    uint64_t h = 1469598103934665603ull;
    const uint32_t *records = p->elements[e].records;
    for (uint32_t k = 0; records != NULL && k < p->elements[e].count; ++k) {
        const uint32_t image = records[k * KE_WORDS + KE_IMAGE];
        h = (h ^ image) * 1099511628211ull;
        h = (h ^ khdays_hd_nx_fills(image)) * 1099511628211ull;
    }
    return h;
}

/* Whether engine `e`'s image, composed from made[e], is what package `p` composes (its description
 * buffer already in `built`, `bytes` long). */
/* PARTIAL2D step 0 (census): every failed test counted, not only the first -- the failed ones collected
 * in the order the early returns ran them (first = same_why) and the verdict decided by the pure
 * function the host test checks (reuse_verdict.h). The result and same_why are exactly the early
 * returns': not reusable if ANY test failed. */
#define SAME_FAIL(why)                                                                                               \
    do {                                                                                                             \
        const int why_ = (why);                                                                                      \
        if ((mask & (1u << why_)) == 0u) {                                                                           \
            fails[nf++] = why_;                                                                                      \
            mask |= 1u << why_;                                                                                      \
        }                                                                                                            \
    } while (0)

static int engine_same(const KhdaysFramePackage *p, int e, uint32_t bytes, int layer3d_same, int scale)
{
    int fails[WHYS];
    int nf = 0;
    uint32_t mask = 0u;
    const int shape_ok = made[e].valid && made[e].scale == scale && made[e].bytes == bytes;
    if (!shape_ok) {
        SAME_FAIL(WHY_SHAPE);
    }
    if (e == 0 && !layer3d_same) {
        SAME_FAIL(WHY_3D);
    }
    int hd_used = p->desc2d[e][KD_ELEMENTS] != 0;
    for (int k = 0; k < 2; ++k) {
        const int a = engine_areas[e][k];
        for (int n = 0; n < area[a].pages; ++n) {
            hd_used |= nx.hd_used[area[a].first + n];
        }
    }
    /* the pictures moved: an element's image or an HD tile's may read others. gpu2d_dirty: the failure
     * does not return here -- the tests below still run (the census's first failed test stays WHY_HD),
     * and only if all of them pass is this the pictures' alone (same_hd_only, their rectangle then) */
    if (hd_used && (khdays_switch_settings()->hd_2d_precise
                        ? made[e].hd_layout != khdays_hd_nx_layout() || made[e].hd_fills != elements_fills(p, e)
                        : made[e].hd_changes != khdays_hd_nx_changes())) {
        SAME_FAIL(WHY_HD);
    }
    for (int k = 0; k < 5; ++k) {
        const int a = engine_areas[e][k];
        for (int n = 0; n < area[a].pages; ++n) {
            if (made[e].pages[area[a].first + n] != p->mem2d_version[area[a].first + n]) {
                SAME_FAIL(k == 0 ? WHY_BG_PAGES : k == 1 ? WHY_OBJ_PAGES : WHY_OTHER_PAGES);
            }
            if (a <= BOBJ && made[e].hd_pages[area[a].first + n] != p->hd2d_version[area[a].first + n]) {
                SAME_FAIL(WHY_HD_PAGES);
            }
        }
    }
    /* B2: the bands' state is part of what the image was made from, and it is past `bytes` -- the
     * front's memcmp alone cannot see it. A frame whose package has no element records for the
     * engine (write_desc's count == 0) still publishes a head, the "no bands" one, with the same
     * front bytes as a frame that bands everything (KD_ELEMENTS 0 both ways); without this test
     * the first such frame's head sticks, the compose after it reads no bands, and the banded
     * elements show from neither the walk (they left it) nor the atlas (the head names none).
     * The shape test failed (valid/scale/bytes differ): the desc's memcmp would compare `bytes`
     * bytes of a differently shaped image (feedback #2) -- the two tests are not evaluated then
     * (the census's mask leaves their bits out; they cannot make the image reusable anyway). */
    if (shape_ok) {
        if (made[e].quads != quads_made[e] || made[e].bands != bands_made[e] ||
            memcmp(made[e].band_head, built + BAND_AT * 4u, BAND_HEAD * 4u) != 0) {
            SAME_FAIL(WHY_BANDS);
        }
        if (memcmp(made[e].desc, built, bytes) != 0) {
            const uint32_t *was = (const uint32_t *)made[e].desc, *now = (const uint32_t *)built;
            uint32_t w = 0;
            while (w < bytes / 4u && was[w] == now[w]) {
                ++w;
            }
            SAME_FAIL(w < KD_LAYERS ? WHY_DESC_HEAD
                      : w < KD_WINY ? WHY_DESC_LAYERS
                      : w < KD_SPRITES ? WHY_DESC_WINDOWS
                      : w < KD_SPRITES + 128u * KD_SPRITE_WORDS ? WHY_DESC_SPRITES
                                                                : WHY_DESC_REST);
        }
    }
    /* the verdict (reuse_verdict.h, tools/tests/reuse_verdict_test.c): not reusable if ANY test
     * failed, why the first failure's, same_hd_only only when WHY_HD is the only one */
    const KhdaysReuseVerdict v = khdays_reuse_verdict(fails, nf);
    same_fail_all = v.fail_mask;
    same_why = v.why;
    same_hd_only = v.hd_only;
    return v.same;
}

/* hd_2d_dirty: per engine, the BG and sprite memories (and their HD tiles' maps) as its last compose read
 * them -- dirty2d.h's `was`, made[e].desc the description's -- and this frame's rectangle. The copies
 * follow made[e]'s page versions: a page whose version moved is copied after the rectangle is found. */
static struct {
    int mem_ok;         /* bg/obj hold made[e]'s pages */
    int sigs_ok;        /* and pic_marks its pictures (gpu2d_follow) */
    uint32_t entries;   /* khdays_hd_nx_entries() then: the HD tiles' words past it upload as none */
    uint8_t bg[0x80000u], obj[0x40000u];
    uint32_t bg_hd[0x80000u / 32u], obj_hd[0x40000u / 32u];
} snap[2];
static KhdaysPicMarks pic_marks[2]; /* gpu2d_follow: the pictures' signatures then (pic_marks.h) */
static int dirty_why[2];
static uint32_t follow_n, follow_saved, follow_other[4]; /* gpu2d_follow's count: rectangles found, of them the ones that
                                                          * were whole before it; still whole: ext palettes, quads, rest */
static uint32_t head_regs[KD_LAYERS + 2]; /* DIRTY2D_HEAD's first other register: 0-15 its own word, 16 a layer's, 17 past */
static KhdaysDirty2dRect dirty_rect[2];
static uint32_t dirty_frames[2], dirty_parts[2], dirty_whys[2][DIRTY2D_WHYS];
static uint32_t refreshes[2], idles[2]; /* the true whole composes owed: in place of bit 27's, at a still picture */
static uint64_t dirty_dots[2];

static int dirty_on(void)
{
    return khdays_switch_settings()->hd_2d_dirty;
}

static int gpu2d_dirty_on(void)
{
    /* gpu2d_dirty = ab: the pictures' rectangles on in odd 300-frame turns (the ab levers' turn bit 0),
     * the whole compose in the even ones -- each gpu2d window reads "on" or "off" and the pairs compare
     * (the gpu2d line tags the window's mode; the timeline is the measurement) */
    const int setting = khdays_switch_settings()->gpu2d_dirty;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}

static int gpu2d_dirty3d_on(void)
{
    /* gpu2d_dirty3d = ab: the 3D's rectangle bounding the 3D-only composes on in odd 300-frame turns
     * (gpu2d_dirty's pattern, its turn bit 0), the whole composes in the even ones */
    const int setting = khdays_switch_settings()->gpu2d_dirty3d;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}

/* TAIL2D's gpu2d_slice (gpu2d_slice.h): a whole 2D compose spread over 2 horizontal bands on
 * consecutive frames -- the whole-compose spike becomes two half dispatches. `slice_flight[e]` is the
 * half-composed image's state (1: band 0 landed, band 1 owed), khdays_gpu2d_slice_step its plan. A
 * slice starts only at a full-screen compose whose gates all pass (no whole_a, text, quads, bands, a
 * raster path, dump or probe, a true whole owed, a tutorial or a movie scene); an in-flight image
 * always completes this frame -- the next band while its inputs held (engine_same's verdict), else
 * today's whole compose -- and the picture is held to the last band (the hold below): a half image is
 * never shown and (made[e].valid's) never reused. */
enum { SLICE_BANDS = 2 };
static int slice_flight[2], slice_band[2];
static int slice_same[2];     /* engine_same's verdict, carried from the skip decision to the machine's call */
static uint32_t slice_gw[2], slice_gh[2]; /* this compose's dispatch: the band's rows (0: not this compose's) */
static int slice_win_out[2];  /* the in-flight image completes: the window's rects sit this compose out */
static uint32_t slice_started, slice_banded, slice_abandoned; /* the census's, per 300 frames */

static int gpu2d_slice_on(void)
{
    /* gpu2d_slice = ab: the bands on in odd 300-frame turns (the ab levers' turn bit 0), today's whole
     * composes in the even ones (gpu2d_dirty's pattern) */
    const int setting = khdays_switch_settings()->gpu2d_slice;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}

/* This submit will not dispatch engine e (the GPU can't compose this frame): the half image is never
 * reused -- the slice dropped, made[e] invalidated (a later compose remakes the image whole, from what
 * it is made of again) */
static void slice_give_up(int e)
{
    if (slice_flight[e] != 0) {
        slice_flight[e] = 0;
        ++slice_abandoned;
        made[e].valid = 0;
    }
}

/* gpu2d_dirty: engine e's rectangle of dots this compose must write again (gpu2d_dirty.h) -- the
 * elements whose pictures changed, at both places -- found before made[e] becomes this compose's (as
 * dirty_prepare). The log's: partial composes and their rectangles' dots, per 300-compose window. */
static int gpu_rect_ok[2];
static KhdaysGpu2dDirtyRect gpu_rect[2];
/* PARTIAL2D step 0's refusal census: a hd_candidate compose (only the elements' pictures changed) that
 * took no bounded partial compose, counted per standing reason (the log's gpu2d_dirty refused line).
 * gpu_rect_why[e] is gpu_dirty_prepare's outcome: 0 the rectangle found, 1 over 60% or an element it
 * cannot follow, 2 empty (the change has no visible dot), 3 not followed (precise off, the fills or
 * the layout not covered), 4 a tile-named picture refilled (PARTIALFIX: its dots no rectangle covers),
 * 5 held back by a PARTIALFIX bisect setting. */
enum { REF_QUADS, REF_BANDS, REF_OVER60, REF_EMPTY, REF_TILES, REF_HELD, REF_LEVER, REF_OTHER, REF_COUNT };
static uint32_t gpu_refused[REF_COUNT];
static int gpu_rect_why[2];
static int hd_candidate[2]; /* this compose: only the elements' pictures changed (engine_same's hd_only) */

/* PARTIAL2D (gpu2d_partial): the rect list's own state. `rect_list` is gpu_dirty_prepare's union for
 * this compose (the changed elements' runs of 8-dot groups and every quad's screen rectangle, this
 * frame's and the compose before's), `use_rects[e]` marks the compose that dispatches it (a fresh
 * mark every compose, as gpu_rect_ok's: a stale list would compose a picture that no longer
 * follows). `quads_prev` is the compose before's quads' (and bands') rects -- kept at made[e]'s
 * update whether the lever is on or not, so a turn's first partial compose has them. */
static int gpu2d_partial_on(void)
{
    /* gpu2d_partial = ab: the union's rects on in odd 300-frame turns (the ab levers' turn bit 0),
     * today's whole composes in the even ones (gpu2d_dirty's pattern) */
    const int setting = khdays_switch_settings()->gpu2d_partial;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}
/* PARTIALFIX's bisect settings: gpu2d_partial's parts each held back to the conservative whole
 * compose (the restricted part's path not taken at all), one part a setting -- so a regression on
 * hardware names its culprit in one run each. All three default off = byte-for-byte today (the
 * parts run as the lever leaves them); each = ab turns with the ab levers' own turn (bit 0), its
 * log line naming the window that just ran (gpu2d_partial's idiom). */
static int partial_quads_hold(void)
{
    /* the quads' rects in the dirty union held back: no bounded compose with quads or bands */
    const int setting = khdays_switch_settings()->gpu2d_partial_quads;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}
static int partial_hud_hold(void)
{
    /* the HUD pictures' rectangle-only part held back: no bounded partial at a pictures' change */
    const int setting = khdays_switch_settings()->gpu2d_partial_hud;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}
static int partial_b_hold(void)
{
    /* engine B's one-screen pieces window held back: the whole screen composes as before */
    const int setting = khdays_switch_settings()->gpu2d_partial_b;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}
static KhdaysGpu2dDirtyRect rect_list[2][PARTIAL2D_RECTS];
static uint32_t rect_n[2];
static int use_rects[2];
static KhdaysGpu2dDirtyRect quads_prev[2][PARTIAL2D_QRECTS];
static uint32_t quads_prev_n[2];

/* the quads' (and bands') screen rects a description's list holds (their records at QUAD_AT, each's
 * place in words 0-3: x0/y0/x1/y1 as floats, one past the last), floored/ceiled out to dots */
static void quads_rects_read(const uint32_t *words, uint32_t n, KhdaysGpu2dDirtyRect *out)
{
    for (uint32_t k = 0; k < n; ++k) {
        float r[4];
        memcpy(r, words + QUAD_AT + QUAD_HEAD + k * QUAD_WORDS, sizeof(r));
        out[k].x0 = (int)floorf(r[0]);
        out[k].y0 = (int)floorf(r[1]);
        out[k].x1 = (int)ceilf(r[2]);
        out[k].y1 = (int)ceilf(r[3]);
    }
}

/* PARTIAL2D step 3: engine B's one-screen window (khdays_compose2d_nx_b_pieces). The setter's window
 * is the NEXT submit's alone (consumed at its entry: a submit without a fresh one composes whole, as
 * before). `b_win_prev` is the window the image was last composed for -- a window change forces that
 * compose's whole window (the dots it brought in have no compose before to keep), and with it the
 * end of any skip: the image was not made for these dots. */
static KhdaysGpu2dDirtyRect b_win[PARTIAL2D_RECTS], b_win_prev[PARTIAL2D_RECTS];
static uint32_t b_win_n, b_win_prev_n;
static int b_win_ok, b_win_prev_ok, b_win_change;
static KhdaysGpu2dDirtyRect b_win_next[PARTIAL2D_RECTS];
static uint32_t b_win_next_n;
static int b_win_next_ok;
/* step 3's census, the log's gpu2d_partial pieces line */
static uint32_t b_win_composes, b_win_whole, b_win_forced, b_win_rects, b_win_dots;
/* step 5's ab line's counts, this 300-compose window's: of the engine composes that ran, those that
 * dispatched the lever's bounded rects (the union's list or the window's) and the dots they covered */
static uint32_t ab2_of, ab2_partial, ab2_dots;

/* BGPART (gpu2d_bgpart): a compose whose only change is the BG pages (reuse_verdict.h's
 * khdays_bgpart_verdict: fail_mask exactly WHY_BG_PAGES, not the tutorial or a movie scene) may join
 * the dirty union with the changed BG dots' rectangle (dirty_prepare's finder answer) beside the
 * quads'. `bg_candidate` is the verdict's, `bg_ok` the dispatch's decision (below). The census (step
 * 0) measures every candidate whatever the turn: how much of the BG actually changes when its pages
 * change (a few tiles or a whole page rewritten), per 300 composes. */
extern volatile int khdays_hitch_io; /* HITCH_IO: runtime/core/savequeue.c's, set at each turn for hitch_io = ab */
int khdays_save_stats_line(char *line, size_t room);
extern volatile int khdays_unpack_cache; /* UNPACK_CACHE: runtime/core/unpack_cache.c's, set at each turn for unpack_cache = ab */
int khdays_unpack_stats_line(char *line, unsigned int room);
extern volatile int khdays_hitch_text; /* hitch_text: ui/hitch_text.c's, set at each turn for hitch_text = ab */
static int hitch_text_on(void)
{
    const int setting = khdays_switch_settings()->hitch_text;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}
extern volatile int khdays_ui_blocky; /* BLOCKY: ui/elements.c's, set at each turn for gpu2d_blocky = ab */
static int gpu2d_blocky_on(void)
{
    const int setting = khdays_switch_settings()->gpu2d_blocky;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}

static int gpu2d_shown_on(void)
{
    /* gpu2d_shown = ab: engine B's shown-tiles window on in odd 300-frame turns (the ab levers' turn bit 0),
     * the whole screen in the even ones (gpu2d_bgpart's pattern) */
    const int setting = khdays_switch_settings()->gpu2d_shown;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}

static int gpu2d_bgpart_on(void)
{
    /* gpu2d_bgpart = ab: the BG rectangle's unions on in odd 300-frame turns (the ab levers' turn
     * bit 0), today's composes in the even ones (gpu2d_partial's pattern) */
    const int setting = khdays_switch_settings()->gpu2d_bgpart;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}
static int bg_candidate[2]; /* this compose: only the BG pages changed (khdays_bgpart_verdict) */
static int bg_why_not[2];   /* its verdict's decline (0 the rectangle may join the union) */
/* step 0's census, this 300-compose window's: the candidates' changed 32-byte units of BG memory,
 * the finder's rectangle in 8-dot groups and percent of screen, and why a candidate stayed whole */
static uint32_t bg_m_frames[2], bg_m_bounded[2], bg_m_empty[2], bg_m_whys[2][DIRTY2D_WHYS];
static uint64_t bg_m_units[2], bg_m_groups[2], bg_m_area[2];
/* step 3's ab line's counts: of the candidates, those the union's rects bounded, and their dots */
static uint32_t bg_of, bg_partial, bg_dots, bg_leak;
static int bg_rect_ok[2]; /* bgpart_prepare's answer this compose: the union's list is rect_list[e] */
static KhdaysGpu2dDirtyRect bg_rect[2]; /* the union list's bounding box (the step's bookkeeping) */
static int bg_snap_ok[2];               /* snap[e].bg kept by bgpart_prepare (hd_2d_dirty off): the baseline */

/* SPRITES2D (gpu2d_sprites): a compose whose only change is the sprites' description words
 * (sprite_rects.h's trigger) composes only the changed sprites' old and new boxes beside the quads'
 * rectangles. ab: on in odd 300-frame turns (lever_turn's bit 0), the whole compose in the even ones. */
static int gpu2d_sprites_on(void)
{
    const int setting = khdays_switch_settings()->gpu2d_sprites;
    return setting == 2 ? (int)(lever_turn & 1u) : setting;
}
int khdays_gpu2d_sprites_window(void) /* the tally line's label (onescreen_switch.c): 0 off, 1 on, 2 ab off-turn, 3 ab on-turn */
{
    const int setting = khdays_switch_settings()->gpu2d_sprites;
    return setting == 2 ? 2 + (int)(lever_turn & 1u) : setting;
}
static int spr_candidate[2]; /* this compose: only the sprites' words changed */
static int spr_rect_ok[2];   /* sprite_prepare's answer: the union's list is rect_list[e] */
static KhdaysGpu2dDirtyRect spr_rect[2];
static uint32_t spr_of, spr_partial, spr_dots, spr_leak; /* the ab line's, this window's */

/* the BG memory's changed 32-byte units between the compose before's snapshot (snap[e].bg) and this
 * package's -- step 0's "how much of the BG changes", the pages whose versions moved alone walked */
static uint64_t bg_changed_units(const KhdaysFramePackage *p, int e)
{
    const int bg_a = e ? BBG : ABG;
    uint64_t units = 0;
    for (int n = 0; n < area[bg_a].pages; ++n) {
        const int pg = area[bg_a].first + n;
        if (made[e].pages[pg] == p->mem2d_version[pg] && made[e].hd_pages[pg] == p->hd2d_version[pg]) {
            continue;
        }
        for (uint32_t u = 0; u < PAGE / 32u; ++u) {
            const uint8_t *was = snap[e].bg + (size_t)n * PAGE + u * 32u;
            const uint8_t *now = p->mem2d + (size_t)pg * PAGE + u * 32u;
            units += memcmp(was, now, 32u) != 0;
        }
    }
    return units;
}

void khdays_compose2d_nx_b_pieces(const float *x0, const float *x1, const float *y0, const float *y1,
                                  const int *group, int n, int whole)
{
    b_win_next_ok = 0;
    b_win_next_n = 0;
    /* PHOLE2 (13 Dec, the architect's): the window is OFF. Every hardware run's `gpu2d_partial pieces` line said
     * "mean 0.0 rects, mean 0% of screen": the window it set held no rect, so engine B -- the lower screen,
     * whose 2D the one-screen composition also shows through its own `lower` shapes, not only through the
     * HUD pieces this window was built from -- was composed NOWHERE on those submits. The INFORMATION panel
     * stuck and the mission gauge gone with gpu2d_partial on. The whole screen composes (the safe answer);
     * gpu2d_partial keeps its guarded rect list (gpu_dirty_prepare). */
    (void)x0;
    (void)x1;
    (void)y0;
    (void)y1;
    (void)group;
    if (1 || !gpu2d_partial_on() || whole || n <= 0 || partial_b_hold()) { /* PARTIALFIX's bisect: _b holds
                                                                      * engine B whole (as before) */
        return; /* the lower screen shown whole (or no pieces): the whole screen composes as before */
    }
    if (khdays_gpu2d_pieces_rects(x0, x1, y0, y1, group, n, b_win_next, PARTIAL2D_RECTS, &b_win_next_n) != 0) {
        return; /* a box not a number or no room: the whole screen (the safe answer) */
    }
    b_win_next_ok = 1;
}
/* gpu2d_shown (ONESCREEN): engine B's window from the one-screen pass's own shapes (shown2d.h) -- every 8 x 8
 * tile a shape's source rectangle (a dot wider each side) touches, as rects on the tiles' grid. The window
 * machinery is PARTIAL2D step 3's (b_win): a window that is not inside the one the image was last composed for
 * composes the whole new window (b_win_change), and a window's END (the next submit's whole screen) composes
 * whole -- an image made for a window holds only its dots (the PHOLE lesson). Falls to no window (the whole
 * screen, as before) when: the call says so (the guess path's composition is not this frame's), the scene is
 * the tutorial's or a movie's, a shape's numbers are not usable, no shape reads engine B, or the tiles cover
 * most of the screen (a window then costs about what the whole does). */
enum { SHOWN_WHY_ARG, SHOWN_WHY_SCENE, SHOWN_WHY_UNSURE, SHOWN_WHY_NONE, SHOWN_WHY_MOST, SHOWN_WHYS };
static uint32_t shown_whole[SHOWN_WHYS];
static uint32_t shown_bounded, shown_kept, shown_tiles, shown_bbox, shown_composed, shown_forced;
static uint32_t shown_ab_bounded, shown_ab_whole, shown_ab_tiles; /* the ab line's, this 300-frame window's */

void khdays_compose2d_nx_b_shown(const uint32_t *shapes, int shape_count, int upper, int whole, int scene_whole)
{
    KhdaysShown2dTiles tiles, prev_tiles;
    KhdaysGpu2dDirtyRect rects[PARTIAL2D_RECTS];
    uint32_t n = 0;
    int why = -1, readers = 0, count;
    b_win_next_ok = 0;
    b_win_next_n = 0;
    if (!gpu2d_shown_on()) {
        return;
    }
    if (whole || shapes == NULL) {
        why = SHOWN_WHY_ARG;
    } else if (scene_whole) {
        why = SHOWN_WHY_SCENE;
    } else {
        readers = khdays_shown2d_tiles(shapes, shape_count, upper != 0, 1, &tiles);
        if (readers < 0) {
            why = SHOWN_WHY_UNSURE;
        } else if (readers == 0) {
            why = SHOWN_WHY_NONE; /* never an empty window: nothing read is not "compose nothing" */
        } else if ((count = khdays_shown2d_count(&tiles)) == 0) {
            why = SHOWN_WHY_UNSURE;
        } else if (count * 100 >= SHOWN2D_TX * SHOWN2D_TY * 85) {
            why = SHOWN_WHY_MOST;
        }
    }
    if (why >= 0) {
        ++shown_whole[why];
        ++shown_ab_whole;
        return;
    }
    /* inside the window the image was last composed for: that window again (no change, so no forced compose) */
    if (b_win_prev_ok && b_win_prev_n != 0) {
        khdays_shown2d_from_rects(b_win_prev, b_win_prev_n, &prev_tiles);
        if (khdays_shown2d_subset(&tiles, &prev_tiles)) {
            memcpy(b_win_next, b_win_prev, b_win_prev_n * sizeof(b_win_next[0]));
            b_win_next_n = b_win_prev_n;
            b_win_next_ok = 1;
            ++shown_kept;
            ++shown_bounded;
            ++shown_ab_bounded;
            shown_tiles += (uint32_t)khdays_shown2d_count(&prev_tiles);
            shown_ab_tiles += (uint32_t)khdays_shown2d_count(&prev_tiles);
            return;
        }
    }
    shown_bbox += (uint32_t)khdays_shown2d_rects(&tiles, rects, PARTIAL2D_RECTS, &n);
    if (n == 0u) {
        ++shown_whole[SHOWN_WHY_UNSURE];
        ++shown_ab_whole;
        return;
    }
    memcpy(b_win_next, rects, n * sizeof(rects[0]));
    b_win_next_n = n;
    b_win_next_ok = 1;
    ++shown_bounded;
    ++shown_ab_bounded;
    khdays_shown2d_from_rects(rects, n, &prev_tiles); /* what the rects cover (a bbox covers more than `tiles`) */
    shown_tiles += (uint32_t)khdays_shown2d_count(&prev_tiles);
    shown_ab_tiles += (uint32_t)khdays_shown2d_count(&prev_tiles);
}

static uint32_t gpu_dirty_on_n, gpu_dirty_off_n; /* this lever's partial composes, by the state it read */
static uint32_t gpu_dirty_area;
static uint32_t gpu_dirty3d_n, gpu_dirty3d_whole, gpu_dirty3d_area; /* gpu2d_dirty3d's 3D rectangles */

/* The rectangle of engine e's dots this compose can change from its last one (made[e], before it is
 * overwritten), then the memories' copies brought up to this package. `bytes` is built's length. */
static int follow_on(void)
{
    return khdays_switch_settings()->gpu2d_follow != 0 && khdays_switch_settings()->hd_2d_precise != 0;
}
/* a compose's signatures, each picture's asked of the (uncached) table once */
static uint32_t sig_memo[PIC_SIGS], sig_memo_at[PIC_SIGS], sig_turn;
static uint32_t sig_of(uint32_t id)
{
    if (id >= PIC_SIGS) {
        return khdays_hd_nx_sig(id);
    }
    if (sig_memo_at[id] != sig_turn) {
        sig_memo_at[id] = sig_turn;
        sig_memo[id] = khdays_hd_nx_sig(id);
    }
    return sig_memo[id];
}

static void dirty_prepare(const KhdaysFramePackage *p, int e, uint32_t bytes)
{
    const int follow = follow_on();
    static uint32_t el_now[KHDAYS_PIC_ELEMENTS];
    const uint32_t els = ((const uint32_t *)built)[KD_ELEMENTS];
    int before_whole = 0; /* what asked for a whole compose without gpu2d_follow */
    const int bg_a = e ? BBG : ABG, obj_a = e ? BOBJ : AOBJ;
    const uint32_t hd_words = KHDAYS_FRAME_HD2D_PAGE_WORDS;
    const uint32_t entries = khdays_hd_nx_entries();
    uint32_t bg_pages = 0, obj_pages = 0;
    int other = !made[e].valid || !snap[e].mem_ok;
    if (made[e].bytes != bytes || snap[e].entries != entries) {
        before_whole = 1;
        other |= !follow;
    }
    for (int n = 0; n < area[bg_a].pages; ++n) {
        const int pg = area[bg_a].first + n;
        if (made[e].pages[pg] != p->mem2d_version[pg] || made[e].hd_pages[pg] != p->hd2d_version[pg]) {
            bg_pages |= 1u << n;
        }
    }
    for (int n = 0; n < area[obj_a].pages; ++n) {
        const int pg = area[obj_a].first + n;
        if (made[e].pages[pg] != p->mem2d_version[pg] || made[e].hd_pages[pg] != p->hd2d_version[pg]) {
            obj_pages |= 1u << n;
        }
    }
    /* the extended palettes are not followed (the VRAM display is: dirty2d asks for a whole compose then) */
    for (int k = 2; k < 4 && !other; ++k) {
        const int a = engine_areas[e][k];
        for (int n = 0; n < area[a].pages; ++n) {
            other |= made[e].pages[area[a].first + n] != p->mem2d_version[area[a].first + n];
        }
    }
    const int ext_changed = other;
    /* the pictures moved, as engine_same tests it: an element's image or an HD tile's may read others */
    if (khdays_switch_settings()->hd_2d_precise
            ? made[e].hd_layout != khdays_hd_nx_layout() || made[e].hd_fills != elements_fills(p, e)
            : made[e].hd_changes != khdays_hd_nx_changes()) {
        before_whole = 1;
        other |= !follow;
    }
    const int quads_moved = made[e].quads != quads_made[e] || made[e].bands != bands_made[e] ||
                            memcmp(made[e].band_head, built + BAND_AT * 4u, BAND_HEAD * 4u) != 0;
    other |= quads_moved;
    if (follow) {
        /* each picture by its own signature: the elements' beside their records, the tiles' in the maps' copies */
        KhdaysPicMarks *const m = &pic_marks[e];
        ++sig_turn;
        for (uint32_t k = 0; k < els && k < KHDAYS_PIC_ELEMENTS; ++k) {
            el_now[k] = sig_of(((const uint32_t *)(built + DESC_BYTES))[k * KE_WORDS + KE_IMAGE]);
        }
        other |= els > KHDAYS_PIC_ELEMENTS || m->el_n > KHDAYS_PIC_ELEMENTS || !snap[e].sigs_ok ||
                 m->el_n != ((const uint32_t *)made[e].desc)[KD_ELEMENTS];
        for (int k = 0; k < 2 && !other; ++k) {
            const int a = k ? obj_a : bg_a;
            *(k ? &obj_pages : &bg_pages) |=
                khdays_pic_marks_tiles(m, k ? snap[e].obj_hd : snap[e].bg_hd, p->hd2d + (size_t)area[a].first * hd_words,
                                       (uint32_t)area[a].pages, hd_words, sig_of);
        }
    }
    dirty_rect[e].x0 = dirty_rect[e].y0 = dirty_rect[e].x1 = dirty_rect[e].y1 = 0;
    if (other) {
        dirty_why[e] = DIRTY2D_OTHER;
        ++follow_other[ext_changed ? 0 : quads_moved ? 1 : 2];
    } else {
        KhdaysDirty2dInput in;
        memset(&in, 0, sizeof(in));
        in.was = (const uint32_t *)made[e].desc;
        in.now = (const uint32_t *)built;
        in.words = bytes / 4u;
        in.bg_was = snap[e].bg;
        in.bg_now = p->mem2d + (size_t)area[bg_a].first * PAGE;
        in.bg_hd_was = snap[e].bg_hd;
        in.bg_hd_now = p->hd2d + (size_t)area[bg_a].first * hd_words;
        in.bg_pages_changed = bg_pages;
        in.obj_was = snap[e].obj;
        in.obj_now = p->mem2d + (size_t)area[obj_a].first * PAGE;
        in.obj_hd_was = snap[e].obj_hd;
        in.obj_hd_now = p->hd2d + (size_t)area[obj_a].first * hd_words;
        in.obj_pages_changed = obj_pages;
        if (follow) {
            in.follow = 1;
            in.was_words = made[e].bytes / 4u;
            in.was_fills = pic_marks[e].el;
            in.now_fills = el_now;
        }
        dirty_why[e] = khdays_dirty2d_rect(&in, &dirty_rect[e]);
        if (dirty_why[e] == DIRTY2D_PART) {
            ++follow_n;
            follow_saved += (uint32_t)(before_whole || memcmp(in.was, in.now, KD_SPRITES * 4u) != 0);
        } else if (dirty_why[e] == DIRTY2D_HEAD) {
            uint32_t w = 0;
            while (w < KD_SPRITES && in.was[w] == in.now[w]) {
                ++w;
            }
            ++head_regs[w < KD_LAYERS ? w : w < KD_WINY ? KD_LAYERS : KD_LAYERS + 1];
        }
    }
    if (follow) {
        KhdaysPicMarks *const m = &pic_marks[e];
        m->el_n = els;
        memcpy(m->el, el_now, (els < KHDAYS_PIC_ELEMENTS ? els : KHDAYS_PIC_ELEMENTS) * 4u);
        for (int k = 0; k < 2; ++k) {
            const int a = k ? obj_a : bg_a;
            khdays_pic_marks_keep(m, p->hd2d + (size_t)area[a].first * hd_words, (uint32_t)area[a].pages * hd_words, sig_of);
        }
    }
    snap[e].sigs_ok = follow;
    /* the copies: every page the first time, else the moved ones */
    for (int k = 0; k < 2; ++k) {
        const int a = k ? obj_a : bg_a;
        const uint32_t moved = snap[e].mem_ok ? (k ? obj_pages : bg_pages) : ~0u;
        uint8_t *bytes_to = k ? snap[e].obj : snap[e].bg;
        uint32_t *hd_to = k ? snap[e].obj_hd : snap[e].bg_hd;
        for (int n = 0; n < area[a].pages; ++n) {
            const int pg = area[a].first + n;
            if ((moved >> n) & 1u) {
                memcpy(bytes_to + (size_t)n * PAGE, p->mem2d + (size_t)pg * PAGE, PAGE);
                memcpy(hd_to + (size_t)n * hd_words, p->hd2d + (size_t)pg * hd_words, hd_words * 4u);
            }
        }
    }
    snap[e].mem_ok = 1;
    snap[e].entries = entries;
}

/* gpu2d_dirty: the rectangle of engine e's dots this compose must write again (gpu2d_dirty.h), or 0:
 * the whole screen. The elements as its last compose drew them (made[e].desc and the fills its pictures
 * had then) and as this one will (built and their fills now), the changed ones' two places. Runs before
 * made[e] becomes this compose's (as dirty_prepare); the pictures' fills are hd_2d_precise's to trust. */
/* PARTIALFIX: the fills of every picture the HD tile maps name, summed over every map word's picture
 * (a word names a picture: its bits 20+ are the entry +1, as the upload's own word test reads it).
 * The tiles can show a picture NO element record names -- a DS text canvas (the mission panel's
 * content: `ui text: ... canvas ... hd` in the logs): its refill moves dots no element's rectangle
 * covers, so the bounded form cannot keep them. The sum is the exact test: with the maps' pages
 * unchanged (the guard in gpu_dirty_prepare) the named set is fixed and the fills only count up, so
 * the sum moving since this engine's compose before means a tile-named picture refilled and only a
 * whole compose is safe. Words the upload skips (the hd_2d_probe's no-HD-tiles, or an entry past
 * khdays_hd_nx_entries) are skipped here too: the GPU shows no tile from them. The areas are exactly
 * the engine's own (engine_areas, the ones engine_same's page tests walk): the other engine's map
 * churn must not decline this one's compose. */
static uint64_t named_fills_sum(const KhdaysFramePackage *p, int e)
{
    const uint32_t entries = khdays_hd_nx_entries();
    const int off = probe_kind() == PROBE_NO_HD_TILES;
    uint64_t sum = 0;
    for (int k = 0; k < 5; ++k) {
        const int a = engine_areas[e][k];
        if (a > BOBJ) {
            continue;
        }
        for (int n = 0; n < area[a].pages; ++n) {
            const uint32_t *const words =
                p->hd2d + (size_t)(area[a].first + n) * KHDAYS_FRAME_HD2D_PAGE_WORDS;
            for (uint32_t w = 0; w < KHDAYS_FRAME_HD2D_PAGE_WORDS; ++w) {
                const uint32_t word = words[w];
                if (off || word == 0u || (word >> 20) - 1u >= entries) {
                    continue;
                }
                sum += khdays_hd_nx_fills((word >> 20) - 1u);
            }
        }
    }
    return sum;
}

/* SPIKE2D (13 Dec, the architect's): what the slow 2D composes have that the others do not. Each submit's
 * inputs are noted as it is built (sk_now), and when its fence is waited (khdays_compose2d_nx_wait) its own GPU
 * time sorts it: slow (over 25 ms) or normal. One `2d spikes` line each 300 composes compares the two groups'
 * means: engines composed, elements, quads, bands, bounded composes, the HD pictures' bytes uploaded since the
 * submit before. Counted only. */
static struct {
    uint32_t el[2], q[2], b[2];
    uint64_t filled;
} sk_now;
static uint64_t sk_filled_prev;
static double sk_sum[2][8]; /* group (0 normal, 1 slow): ms, engines, A el, B el, quads, bands, rect composes, MB */
static uint32_t sk_n[2];
static double sk_worst;

/* LAYERCACHE census (13 Dec, the architect's: does caching whole layers pay?): per engine compose, against the
 * image last composed (made[e]), which parts' inputs are EXACTLY unchanged -- the same version counters
 * engine_same reads, per part instead of per screen. A layer is "still" when its own description words, the
 * mosaic word, the engine's layer memory pages (plain and HD map), its extended palettes, the palettes and the
 * HD tiles' pictures' fills are all unchanged (conservative: any page of the engine's layer memory moving
 * counts against every layer); "words" counts the layers whose own words held whatever the memory did (the
 * upper bound finer page tracking could reach). Sprites and elements are a group each. Counted only, never
 * acted on: the line `layer census` each 300 composes. */
static uint32_t lc_composes, lc_layers, lc_still, lc_words, lc_sprites_still, lc_elements_still, lc_elements_on;
static void layer_census(const KhdaysFramePackage *p, int e, uint32_t bytes, int scale)
{
    const uint32_t *was = (const uint32_t *)made[e].desc, *now = (const uint32_t *)built;
    const int shape_ok = made[e].valid && made[e].scale == scale && made[e].bytes == bytes;
    int bg_mem = shape_ok, obj_mem = shape_ok;
    ++lc_composes;
    for (int k = 0; k < 5 && shape_ok; ++k) {
        const int a = engine_areas[e][k];
        if (a == VRAM) {
            continue; /* the 3D's and the bitmaps' banks: not the text layers' */
        }
        for (int n = 0; n < area[a].pages; ++n) {
            const int pg = area[a].first + n;
            const int moved = made[e].pages[pg] != p->mem2d_version[pg] ||
                              (a <= BOBJ && made[e].hd_pages[pg] != p->hd2d_version[pg]);
            if (moved && (k == 0 || k == 2)) {
                bg_mem = 0; /* the layers' memory or their extended palettes */
            } else if (moved) {
                obj_mem = 0; /* the sprites' memory or theirs */
            }
        }
    }
    const int palettes = shape_ok && memcmp(made[e].desc + KHDAYS_DESC_WORDS * 4u, built + KHDAYS_DESC_WORDS * 4u,
                                            0x400u) == 0;
    const int hd_ok = shape_ok && made[e].hd_layout == khdays_hd_nx_layout() &&
                      made[e].named_fills_sum == named_fills_sum(p, e);
    const int mosaic = shape_ok && was[KD_MOSAIC] == now[KD_MOSAIC];
    for (int b = 0; b < 4; ++b) {
        if (((now[KD_FLAGS] >> (KDF_BG_ON_SHIFT + b)) & 1u) == 0u) {
            continue; /* not shown */
        }
        ++lc_layers;
        const int words = shape_ok && memcmp(was + KD_LAYERS + b * KD_LAYER_WORDS, now + KD_LAYERS + b * KD_LAYER_WORDS,
                                             KD_LAYER_WORDS * 4u) == 0;
        lc_words += (uint32_t)words;
        lc_still += (uint32_t)(words && bg_mem && palettes && hd_ok && mosaic);
    }
    lc_sprites_still += (uint32_t)(shape_ok && obj_mem && palettes &&
                                   memcmp(was + KD_SPRITES, now + KD_SPRITES, 128u * KD_SPRITE_WORDS * 4u) == 0);
    if (now[KD_ELEMENTS] != 0u) {
        ++lc_elements_on;
        lc_elements_still += (uint32_t)(shape_ok && bytes > DESC_BYTES && made[e].hd_fills == elements_fills(p, e) &&
                                        made[e].hd_layout == khdays_hd_nx_layout() &&
                                        memcmp(made[e].desc + DESC_BYTES, built + DESC_BYTES, bytes - DESC_BYTES) == 0);
    }
}

/* PARTIALMISS (13 Dec, the architect's diagnostic): gpu2d_partial still lost the mission gauge after
 * PARTIALFIX's guard. On every bounded compose, every HD picture whose fills moved since this engine's
 * compose before is accounted for: named by an element record (its rectangle is in the union: covered),
 * by a quad's words (covered: every quad's rectangle is), by the engine's tile maps (should be
 * impossible: named_fills_sum refuses first) -- or by nothing this code can see ("unseen": a picture
 * shown some other way, whose dots the bounded compose keeps stale). Counted per 300 composes and the
 * first few culprits named (id, size) on the `partial check` line. Only with gpu2d_partial set.
 * Any uncovered picture now refuses the bounded form (gpu_dirty_prepare): the whole compose. */
#define PM_TABLE 32768u
static uint32_t pm_fills[2][PM_TABLE];
static uint32_t pm_bounded, pm_missed, pm_unseen, pm_tile, pm_quad;
static uint32_t pm_ids[4], pm_w[4], pm_h[4], pm_ids_n;
static void partial_snapshot(int e)
{
    const uint32_t entries = khdays_hd_nx_entries() < PM_TABLE ? khdays_hd_nx_entries() : PM_TABLE;
    for (uint32_t id = 0; id < entries; ++id) {
        pm_fills[e][id] = khdays_hd_nx_fills(id);
    }
}
static int partial_check(const KhdaysFramePackage *p, int e, const KhdaysGpu2dDirtyEl *was,
                          const KhdaysGpu2dDirtyEl *now, uint32_t count, uint32_t quads_n)
{
    const uint32_t entries = khdays_hd_nx_entries() < PM_TABLE ? khdays_hd_nx_entries() : PM_TABLE;
    const uint32_t *const d = (const uint32_t *)built;
    int missed = 0;
    ++pm_bounded;
    for (uint32_t id = 0; id < entries; ++id) {
        if (khdays_hd_nx_fills(id) == pm_fills[e][id]) {
            continue;
        }
        int seen = 0;
        for (uint32_t k = 0; k < count && !seen; ++k) {
            seen = was[k].image == id || now[k].image == id;
        }
        if (seen) {
            continue;
        }
        for (uint32_t q = 0; q < quads_n && !seen; ++q) {
            for (uint32_t w = 4; w < QUAD_WORDS && !seen; ++w) {
                seen = d[QUAD_AT + QUAD_HEAD + q * QUAD_WORDS + w] == id;
            }
        }
        if (seen) {
            ++pm_quad; /* covered (a quad's rectangle is always in the union); counted to tell it apart */
            continue;
        }
        int tile = 0;
        for (int k = 0; k < 5 && !tile; ++k) {
            const int a = engine_areas[e][k];
            for (int n = 0; a <= BOBJ && n < area[a].pages && !tile; ++n) {
                const uint32_t *const words = p->hd2d + (size_t)(area[a].first + n) * KHDAYS_FRAME_HD2D_PAGE_WORDS;
                for (uint32_t w = 0; w < KHDAYS_FRAME_HD2D_PAGE_WORDS; ++w) {
                    if (words[w] != 0u && (words[w] >> 20) - 1u == id) {
                        tile = 1;
                        break;
                    }
                }
            }
        }
        if (tile) {
            ++pm_tile;
        } else {
            ++pm_unseen;
        }
        missed = 1;
        int known = 0;
        for (uint32_t i = 0; i < pm_ids_n; ++i) {
            known |= (pm_ids[i] & 0x3fffffffu) == id;
        }
        if (!known && pm_ids_n < 4u) {
            uint32_t bytes = 0, w = 0, h = 0;
            khdays_hd_nx_footprint(id, &bytes, &w, &h);
            pm_ids[pm_ids_n] = id | (tile ? 0x80000000u : 0u) | ((uint32_t)e << 30);
            pm_w[pm_ids_n] = w;
            pm_h[pm_ids_n] = h;
            ++pm_ids_n;
        }
    }
    pm_missed += (uint32_t)missed;
    return missed;
}

static int gpu_dirty_prepare(const KhdaysFramePackage *p, int e)
{
    static KhdaysGpu2dDirtyEl was[GPU2D_DIRTY_ELS], now[GPU2D_DIRTY_ELS];
    const uint32_t *const d = (const uint32_t *)built;
    const uint32_t count = d[KD_ELEMENTS];
    gpu_rect_ok[e] = 0;
    gpu_rect_why[e] = 0;
    use_rects[e] = 0;
    rect_n[e] = 0;
    if (!khdays_switch_settings()->hd_2d_precise || /* not trusting the fills' attribution */
        made[e].fills_n != count || count > GPU2D_DIRTY_ELS || /* the snapshot covers every element */
        made[e].hd_layout != khdays_hd_nx_layout() || /* pictures moved: an image or a tile may read others */
        made[e].hd_entries != khdays_hd_nx_entries()) { /* PARTIALFIX: an entry appeared (BGPART's guard
                                                         * already had this: a tile naming it shows the
                                                         * table's empty entry before any fill) */
        gpu_rect_why[e] = 3;
        return 0;
    }
    /* PARTIALFIX: a picture the HD tile maps name refilled since the compose before (named_fills_sum),
     * or the maps' pages moved under the sum's own words (the per-page test above the areas' own cannot
     * see: engine_same walks the same areas, this is the belt's braces): its dots are in no element's
     * rectangle -- the bounded form would keep them stale (the mission panel's content disappearing,
     * its background band drawn). The whole compose then: never wrong, only slower */
    for (int k = 0; k < 5; ++k) {
        const int a = engine_areas[e][k];
        for (int n = 0; a <= BOBJ && n < area[a].pages; ++n) {
            const int page = area[a].first + n;
            if (made[e].hd_pages[page] != p->hd2d_version[page]) {
                gpu_rect_why[e] = 4;
                return 0;
            }
        }
    }
    if (named_fills_sum(p, e) != made[e].named_fills_sum) {
        gpu_rect_why[e] = 4;
        return 0;
    }
    const uint32_t *const wr = (const uint32_t *)(made[e].desc + DESC_BYTES);
    const uint32_t *const nr = (const uint32_t *)(built + DESC_BYTES);
    for (uint32_t k = 0; k < count; ++k) {
        was[k].image = wr[k * KE_WORDS + KE_IMAGE];
        was[k].fills = made[e].fills[k];
        memcpy(&was[k].x, &wr[k * KE_WORDS + KE_X], 4 * sizeof(float));
        now[k].image = nr[k * KE_WORDS + KE_IMAGE];
        now[k].fills = khdays_hd_nx_fills(nr[k * KE_WORDS + KE_IMAGE]);
        memcpy(&now[k].x, &nr[k * KE_WORDS + KE_X], 4 * sizeof(float));
    }
    /* the layers' mosaic reads the dot at its block's corner: a change reaches the block's other dots */
    int mosaic = 0;
    if ((d[KD_MOSAIC] & 0x1f1fu) != 0u) {
        for (int l = 0; l < 4; ++l) {
            mosaic |= (d[KD_LAYERS + l * KD_LAYER_WORDS + KDL_KIND] & KDL_MOSAIC) != 0u;
        }
    }
    if (gpu2d_partial_on()) {
        /* PARTIALFIX's bisect: _hud holds the pictures' rectangle-only part back -- no bounded
         * partial at a pictures' change (the whole compose: the pre-lever behaviour here) */
        if (partial_hud_hold()) {
            gpu_rect_why[e] = 5;
            return 0;
        }
        /* PARTIAL2D: the union's rect list (gpu2d_dirty.h's khdays_gpu2d_dirty_rects): the changed
         * elements' runs of 8-dot groups AND every quad's screen rectangle -- this frame's and the
         * compose before's (quads_prev). The quads blend over the pixels under them every compose
         * (the fix pass then the two draws), so a kept pixel under a new quad would keep a blend the
         * compose before baked in (double-blended) and one under a vanished quad its ghost: both
         * places recomposed, no shader or draw change needed */
        static KhdaysGpu2dDirtyRect quads[2 * PARTIAL2D_QRECTS];
        const uint32_t now_quads = quads_made[e] + bands_made[e];
        uint32_t quads_n = 0;
        /* PARTIALFIX's bisect: _quads holds the quads' rects part back -- any bounded compose with
         * quads or bands (this frame's or the compose before's) refuses to the whole compose */
        if (partial_quads_hold() && (now_quads > 0u || quads_prev_n[e] > 0u)) {
            gpu_rect_why[e] = 5;
            return 0;
        }
        if (now_quads > PARTIAL2D_QRECTS || quads_prev_n[e] > PARTIAL2D_QRECTS) {
            gpu_rect_why[e] = 1;
            return 0;
        }
        quads_rects_read((const uint32_t *)built, now_quads, quads);
        quads_n = now_quads + quads_prev_n[e];
        memcpy(quads + now_quads, quads_prev[e], quads_prev_n[e] * sizeof(quads[0]));
        if (khdays_gpu2d_dirty_rects(was, count, now, count, quads, quads_n, mosaic, rect_list[e],
                                    PARTIAL2D_RECTS, &rect_n[e]) != 0) {
            gpu_rect_why[e] = 1; /* over 60%, a place not a number or too many runs: the whole screen */
            return 0;
        }
        /* PARTIALMISS's fix: a picture refilled that no element record or quad of this compose names is
         * shown some way the union cannot bound (the 13 Dec run: about half the bounded composes had one,
         * the gauge's loss) -- the whole compose then: never wrong, only slower */
        if (partial_check(p, e, was, now, count, now_quads)) {
            gpu_rect_why[e] = 4;
            return 0;
        }
        use_rects[e] = 1;
        if (rect_n[e] == 0u) {
            gpu_rect_why[e] = 2; /* no visible dot in the change: counted as a refusal (nothing to bound) */
            gpu_rect_ok[e] = 1;
            return 1;
        }
        gpu_rect[e] = rect_list[e][0]; /* the list's bounding box: the step's bookkeeping and the census' */
        for (uint32_t k = 1; k < rect_n[e]; ++k) {
            const KhdaysGpu2dDirtyRect *const rq = &rect_list[e][k];
            if (rq->x0 < gpu_rect[e].x0) gpu_rect[e].x0 = rq->x0;
            if (rq->y0 < gpu_rect[e].y0) gpu_rect[e].y0 = rq->y0;
            if (rq->x1 > gpu_rect[e].x1) gpu_rect[e].x1 = rq->x1;
            if (rq->y1 > gpu_rect[e].y1) gpu_rect[e].y1 = rq->y1;
        }
        gpu_rect_ok[e] = 1;
        return 1;
    }
    if (khdays_gpu2d_dirty_rect(was, count, now, count, mosaic, &gpu_rect[e]) != 0) {
        gpu_rect_why[e] = 1;
        return 0;
    }
    if (gpu_rect[e].x1 <= gpu_rect[e].x0 || gpu_rect[e].y1 <= gpu_rect[e].y0) {
        gpu_rect_why[e] = 2; /* no visible dot in the change: counted as a refusal (nothing to bound) */
    }
    gpu_rect_ok[e] = 1;
    return 1;
}

/* BGPART (gpu2d_bgpart) steps 0-1: a compose whose only change is the BG pages (khdays_bgpart_verdict)
 * in a turn that takes the bounded form: the changed BG dots' runs (dirty2d.h's khdays_dirty2d_bg_runs
 * over the compose before's snapshot and this package's) join the union's rect list beside the quads'
 * rectangles (this frame's and the compose before's -- the quads blend over the pixels under them every
 * compose, PARTIAL2D's rule). Declines keep the whole compose: engine B's window mode, the pictures'
 * count moved since the compose before (made[e].hd_entries), the runs' finder refusing, no visible dot
 * changed, too many runs or the union's area over 60% of the screen. Step 0's census (per 300 composes)
 * measures every candidate whatever the turn: how much of the BG memory and how many 8-dot groups
 * change when its pages do. The snapshot (snap[e].bg) is kept here only when hd_2d_dirty is off --
 * dirty_prepare keeps it when on, and copying before it ran would empty its own diff. */
static int bgpart_prepare(const KhdaysFramePackage *p, int e, uint32_t bytes)
{
    const int bg_a = e ? BBG : ABG;
    const uint32_t hd_words = KHDAYS_FRAME_HD2D_PAGE_WORDS;
    static uint32_t tick;
    static char refused[96];
    uint32_t bg_pages = 0;
    int base = (snap[e].mem_ok || bg_snap_ok[e]) && made[e].valid;
    KhdaysDirty2dInput in;
    KhdaysDirty2dRect box;
    uint32_t n = 0, groups = 0;
    for (int n2 = 0; n2 < area[bg_a].pages; ++n2) { /* kept needs it too: the pages moved since `made` */
        const int pg = area[bg_a].first + n2;
        if (made[e].pages[pg] != p->mem2d_version[pg] || made[e].hd_pages[pg] != p->hd2d_version[pg]) {
            bg_pages |= 1u << n2;
        }
    }
    bg_rect_ok[e] = 0;
    use_rects[e] = 0;
    rect_n[e] = 0;
    if (!bg_candidate[e]) {
        goto keep;
    }
    ++bg_m_frames[e];
    if (!base) {
        ++bg_m_whys[e][DIRTY2D_OTHER]; /* no compose before's BG to compare against: this one whole */
        goto keep;
    }
    memset(&in, 0, sizeof(in));
    in.was = (const uint32_t *)made[e].desc;
    in.now = (const uint32_t *)built;
    in.words = bytes / 4u;
    in.bg_was = snap[e].bg;
    in.bg_now = p->mem2d + (size_t)area[bg_a].first * PAGE;
    in.bg_hd_was = snap[e].bg_hd;
    in.bg_hd_now = p->hd2d + (size_t)area[bg_a].first * hd_words;
    in.bg_pages_changed = bg_pages;
    /* the census runs whatever the turn (step 0), into the list only in the turn's on (step 1) */
    {
        const uint32_t budget = gpu2d_bgpart_on() && !(e == 1 && b_win_ok) &&
                                        made[e].hd_entries == khdays_hd_nx_entries()
                                    ? (uint32_t)(PARTIAL2D_RECTS - rect_n[e])
                                    : 0u;
        static KhdaysDirty2dRect runs[PARTIAL2D_RECTS];
        const int why = khdays_dirty2d_bg_runs(&in, runs, budget > 0u ? budget : PARTIAL2D_RECTS, &n, &groups,
                                               &box);
        if (why != DIRTY2D_PART) {
            ++bg_m_whys[e][why];
            goto keep;
        }
        bg_m_units[e] += bg_changed_units(p, e);
        bg_m_groups[e] += groups;
        bg_m_empty[e] += n == 0u;
        if (budget == 0u) {
            goto keep; /* measured, not this turn's (or declined): the compose as before */
        }
        if (n == 0u) {
            ++bg_m_whys[e][DIRTY2D_SHAPE]; /* pages differ but no dot does: nothing to bound (a refusal) */
            goto keep;
        }
    }
    /* the quads' rectangles first (this frame's and the compose before's), the BG runs behind them */
    {
        static KhdaysGpu2dDirtyEl was[GPU2D_DIRTY_ELS], now[GPU2D_DIRTY_ELS];
        static KhdaysGpu2dDirtyRect quads[2 * PARTIAL2D_QRECTS];
        const uint32_t *const d = (const uint32_t *)built;
        const uint32_t count = d[KD_ELEMENTS];
        const uint32_t *const nr = (const uint32_t *)(built + DESC_BYTES);
        const uint32_t now_quads = quads_made[e] + bands_made[e];
        uint32_t quads_n;
        if (count > GPU2D_DIRTY_ELS || now_quads > PARTIAL2D_QRECTS || quads_prev_n[e] > PARTIAL2D_QRECTS) {
            ++bg_m_whys[e][DIRTY2D_SHAPE];
            goto keep;
        }
        for (uint32_t k = 0; k < count; ++k) { /* the elements do not change (the verdict's rule) */
            now[k].image = nr[k * KE_WORDS + KE_IMAGE];
            now[k].fills = khdays_hd_nx_fills(nr[k * KE_WORDS + KE_IMAGE]);
            memcpy(&now[k].x, &nr[k * KE_WORDS + KE_X], 4 * sizeof(float));
            was[k] = now[k];
        }
        quads_rects_read((const uint32_t *)built, now_quads, quads);
        quads_n = now_quads + quads_prev_n[e];
        memcpy(quads + now_quads, quads_prev[e], quads_prev_n[e] * sizeof(quads[0]));
        if (khdays_gpu2d_dirty_rects(was, count, now, count, quads, quads_n, 0, rect_list[e],
                                    PARTIAL2D_RECTS, &rect_n[e]) != 0) {
            ++bg_m_whys[e][DIRTY2D_SHAPE];
            rect_n[e] = 0;
            goto keep;
        }
    }
    /* the BG runs behind the quads' (the list's budget was left open for them above) */
    {
        static KhdaysDirty2dRect runs[PARTIAL2D_RECTS];
        uint32_t budget = (uint32_t)(PARTIAL2D_RECTS - rect_n[e]);
        uint32_t dummy = 0;
        if (khdays_dirty2d_bg_runs(&in, runs, budget, &n, &dummy, &box) != DIRTY2D_PART) {
            ++bg_m_whys[e][DIRTY2D_SHAPE];
            rect_n[e] = 0;
            goto keep;
        }
        for (uint32_t k = 0; k < n; ++k) {
            KhdaysGpu2dDirtyRect *const rq = &rect_list[e][rect_n[e] + k]; /* the rect types are their own:
                                                                           * fields, not a struct copy */
            rq->x0 = runs[k].x0;
            rq->y0 = runs[k].y0;
            rq->x1 = runs[k].x1;
            rq->y1 = runs[k].y1;
        }
        rect_n[e] += n;
    }
    /* the union's own bound: its total area under 60% of the screen (as khdays_gpu2d_dirty_rects') */
    {
        uint64_t area_sum = 0;
        for (uint32_t k = 0; k < rect_n[e]; ++k) {
            area_sum += (uint64_t)(rect_list[e][k].x1 - rect_list[e][k].x0) *
                        (uint64_t)(rect_list[e][k].y1 - rect_list[e][k].y0);
        }
        if (area_sum * 10u >= 6u * 256u * 192u) {
            ++bg_m_whys[e][DIRTY2D_SHAPE]; /* over 60%: the whole screen */
            rect_n[e] = 0;
            goto keep;
        }
        bg_rect[e] = rect_list[e][0]; /* the list's bounding box: the step's bookkeeping */
        for (uint32_t k = 1; k < rect_n[e]; ++k) {
            const KhdaysGpu2dDirtyRect *const rq = &rect_list[e][k];
            if (rq->x0 < bg_rect[e].x0) bg_rect[e].x0 = rq->x0;
            if (rq->y0 < bg_rect[e].y0) bg_rect[e].y0 = rq->y0;
            if (rq->x1 > bg_rect[e].x1) bg_rect[e].x1 = rq->x1;
            if (rq->y1 > bg_rect[e].y1) bg_rect[e].y1 = rq->y1;
        }
    }
    bg_m_bounded[e] += 1;
    bg_m_area[e] += (uint64_t)(box.x1 - box.x0) * (uint64_t)(box.y1 - box.y0);
    use_rects[e] = 1;
    bg_rect_ok[e] = 1;

keep:
    if (!dirty_on()) {
        /* the snapshot kept here when hd_2d_dirty is off (dirty_prepare keeps it when on): the pages
         * whose versions moved, every page the first time */
        const uint32_t moved = bg_snap_ok[e] ? bg_pages : ~0u;
        for (int n2 = 0; n2 < area[bg_a].pages; ++n2) {
            if ((moved >> n2) & 1u) {
                const int pg = area[bg_a].first + n2;
                memcpy(snap[e].bg + (size_t)n2 * PAGE, p->mem2d + (size_t)pg * PAGE, PAGE);
                memcpy(snap[e].bg_hd + (size_t)n2 * hd_words, p->hd2d + (size_t)pg * hd_words, hd_words * 4u);
            }
        }
        bg_snap_ok[e] = 1;
    }
    /* step 0's census line per 300 composes (only a window with candidates says anything) */
    if ((++tick % 300u) == 0u) {
        uint32_t frames = bg_m_frames[0] + bg_m_frames[1], bounded = bg_m_bounded[0] + bg_m_bounded[1];
        if (frames != 0u) {
            snprintf(refused, sizeof(refused),
                     "shape %u kind %u other %u",
                     bg_m_whys[0][DIRTY2D_SHAPE] + bg_m_whys[1][DIRTY2D_SHAPE],
                     bg_m_whys[0][DIRTY2D_BG_KIND] + bg_m_whys[1][DIRTY2D_BG_KIND],
                     bg_m_whys[0][DIRTY2D_OTHER] + bg_m_whys[1][DIRTY2D_OTHER]);
            log_present("gpu2d bgpart: %u composes changed the BG pages alone of 300, %u bounded (this turn), "
                        "%u with no dot changed; %llu 32-byte units and %llu 8-dot groups, the rect a mean "
                        "%.1f%% of the screen; refused: %s",
                        frames, bounded,
                        bg_m_empty[0] + bg_m_empty[1],
                        (unsigned long long)(bg_m_units[0] + bg_m_units[1]),
                        (unsigned long long)(bg_m_groups[0] + bg_m_groups[1]),
                        bounded != 0u
                            ? (double)(bg_m_area[0] + bg_m_area[1]) * 100.0 / (double)bounded /
                                  (256.0 * 192.0)
                            : 0.0,
                        refused);
        }
        memset(bg_m_frames, 0, sizeof(bg_m_frames));
        memset(bg_m_bounded, 0, sizeof(bg_m_bounded));
        memset(bg_m_empty, 0, sizeof(bg_m_empty));
        memset(bg_m_units, 0, sizeof(bg_m_units));
        memset(bg_m_groups, 0, sizeof(bg_m_groups));
        memset(bg_m_area, 0, sizeof(bg_m_area));
        memset(bg_m_whys, 0, sizeof(bg_m_whys));
    }
    return bg_rect_ok[e];
}

/* SPRITES2D: the sprites-only compose's rect list -- the quads' rectangles (this frame's and the compose
 * before's, as bgpart_prepare) and the changed sprites' old and new boxes (sprite_rects.h). Declines keep
 * the whole compose: engine B's window mode, the pictures' count moved, a mosaic, no shown sprite changed,
 * too many quads or the union's area over 60% of the screen. Returns spr_rect_ok[e]. */
static int sprite_prepare(int e, uint32_t bytes)
{
    static KhdaysGpu2dDirtyEl was[GPU2D_DIRTY_ELS], now[GPU2D_DIRTY_ELS];
    static KhdaysGpu2dDirtyRect quads[2 * PARTIAL2D_QRECTS];
    static KhdaysSpriteRect sr[PARTIAL2D_RECTS];
    const uint32_t *const d = (const uint32_t *)built;
    const uint32_t *const nr = (const uint32_t *)(built + DESC_BYTES);
    const uint32_t count = d[KD_ELEMENTS];
    const uint32_t now_quads = quads_made[e] + bands_made[e];
    uint32_t quads_n, sn = 0, budget;
    uint64_t area_sum = 0;
    spr_rect_ok[e] = 0;
    use_rects[e] = 0;
    rect_n[e] = 0;
    if (!spr_candidate[e] || !gpu2d_sprites_on() || !made[e].valid || (e == 1 && b_win_ok) ||
        made[e].hd_entries != khdays_hd_nx_entries()) {
        return 0;
    }
    if (count > GPU2D_DIRTY_ELS || now_quads > PARTIAL2D_QRECTS || quads_prev_n[e] > PARTIAL2D_QRECTS) {
        return 0;
    }
    for (uint32_t k = 0; k < count; ++k) { /* the elements do not change (the tail compared equal) */
        now[k].image = nr[k * KE_WORDS + KE_IMAGE];
        now[k].fills = khdays_hd_nx_fills(nr[k * KE_WORDS + KE_IMAGE]);
        memcpy(&now[k].x, &nr[k * KE_WORDS + KE_X], 4 * sizeof(float));
        was[k] = now[k];
    }
    quads_rects_read((const uint32_t *)built, now_quads, quads);
    quads_n = now_quads + quads_prev_n[e];
    memcpy(quads + now_quads, quads_prev[e], quads_prev_n[e] * sizeof(quads[0]));
    if (khdays_gpu2d_dirty_rects(was, count, now, count, quads, quads_n, 0, rect_list[e], PARTIAL2D_RECTS,
                                 &rect_n[e]) != 0) {
        rect_n[e] = 0;
        return 0;
    }
    budget = PARTIAL2D_RECTS - rect_n[e];
    if (budget == 0u ||
        khdays_sprite_rects((const uint32_t *)made[e].desc, (const uint32_t *)built, bytes / 4u, sr, budget,
                            &sn) != SPRITE_RECTS_OK) {
        rect_n[e] = 0;
        return 0;
    }
    for (uint32_t k = 0; k < sn; ++k) {
        KhdaysGpu2dDirtyRect *const rq = &rect_list[e][rect_n[e] + k];
        rq->x0 = sr[k].x0;
        rq->y0 = sr[k].y0;
        rq->x1 = sr[k].x1;
        rq->y1 = sr[k].y1;
    }
    rect_n[e] += sn;
    for (uint32_t k = 0; k < rect_n[e]; ++k) {
        area_sum += (uint64_t)(rect_list[e][k].x1 - rect_list[e][k].x0) *
                    (uint64_t)(rect_list[e][k].y1 - rect_list[e][k].y0);
    }
    if (area_sum * 10u >= 6u * 256u * 192u) {
        rect_n[e] = 0; /* over 60%: the whole screen */
        return 0;
    }
    spr_rect[e] = rect_list[e][0];
    for (uint32_t k = 1; k < rect_n[e]; ++k) {
        const KhdaysGpu2dDirtyRect *const rq = &rect_list[e][k];
        if (rq->x0 < spr_rect[e].x0) spr_rect[e].x0 = rq->x0;
        if (rq->y0 < spr_rect[e].y0) spr_rect[e].y0 = rq->y0;
        if (rq->x1 > spr_rect[e].x1) spr_rect[e].x1 = rq->x1;
        if (rq->y1 > spr_rect[e].y1) spr_rect[e].y1 = rq->y1;
    }
    use_rects[e] = 1;
    spr_rect_ok[e] = 1;
    return 1;
}

/* --- gpu2d_scroll: a scroll-only change shifted into place, its strips composed ------------------------------- *
 * Kept apart from hd_2d_dirty's own functions so the two levers merge cleanly: the finer census (what a
 * compose's change is, scroll-only vs the map/char pages), the plan's state, and its dispatch's pieces
 * (khdays_gpu2d_scroll_shift and khdays_gpu2d_scroll_rects in gpu2d_scroll.h, checked on the host). */
static int use_scroll[2];                                   /* this compose: only the strips, the rest shifted */
static KhdaysGpu2dScrollRect scroll_rect[2][2];
static int scroll_rects_n[2], scroll_dx[2], scroll_dy[2];
static int pre_stale[2]; /* out moved under it: pre's verdicts describe another image's dots */
static uint32_t scroll_composes[2], scroll_parts[2], scroll_class[2][GPU2D_SCROLL_CLASSES];

static int gpu2d_scroll_on(void)
{
    return khdays_gpu2d_scroll_wants(khdays_switch_settings()->gpu2d_scroll, lever_turn);
}

/* The finer census of this compose (made[e], before it is overwritten, against `built`), and where only
 * the scroll registers moved under the shift's rule, the plan: the image moved by (dx, dy), the exposed
 * strips' dispatch shapes written to the fixed pool. */
static void gpu2d_scroll_prepare(const KhdaysFramePackage *p, int e, uint32_t desc_bytes, int layer3d_same,
                                 int scale, int text)
{
    const uint32_t words = desc_bytes / 4u;
    const uint32_t *was = (const uint32_t *)made[e].desc, *now = (const uint32_t *)built;
    KhdaysGpu2dScrollShift shift;
    int pages_changed, cls;
    use_scroll[e] = 0;
    ++scroll_composes[e];
    if (!made[e].valid) {
        ++scroll_class[e][GPU2D_SCROLL_OTHER];
        return;
    }
    pages_changed = memcmp(made[e].pages, p->mem2d_version, sizeof(made[e].pages)) != 0 ||
                    memcmp(made[e].hd_pages, p->hd2d_version, sizeof(made[e].hd_pages)) != 0;
    cls = made[e].bytes != desc_bytes ? GPU2D_SCROLL_OTHER /* a different description's shape: not scroll */
                                      : khdays_gpu2d_scroll_classify(was, now, words, pages_changed);
    ++scroll_class[e][cls];
    if (cls != GPU2D_SCROLL_ONLY || !gpu2d_scroll_on()) {
        return;
    }
    if (whole_a || text || nx.dump != NULL || probe_kind() != 0u || made[e].scale != scale ||
        quads_made[e] != 0u || bands_made[e] != 0u || made[e].quads != 0u || made[e].bands != 0u || band_used[e]) {
        return; /* not this compose's own image alone: the whole compose as before */
    }
    if (!khdays_gpu2d_scroll_shift(was, now, words, layer3d_same, &shift)) {
        return;
    }
    scroll_rects_n[e] = khdays_gpu2d_scroll_rects(&shift, W, H, scroll_rect[e]);
    if (scroll_rects_n[e] < 0) {
        scroll_rects_n[e] = 0;
        return; /* the shift past the screen: every dot exposed, the whole compose */
    }
    scroll_dx[e] = shift.dx;
    scroll_dy[e] = shift.dy;
    if (shift.dx != 0 || shift.dy != 0) {
        pre_stale[e] = 1;
    }
    use_scroll[e] = 1;
    ++scroll_parts[e];
    /* the strips' dispatch shapes are written in the step block below, where this compose's params
     * templates are current (this runs before they are written) */
}

/* RASTER2D step 1's gate census (PLAN2's line): khdays_raster2d_layers is asked of every engine's
 * frame description -- evaluated whatever gpu2d_raster is set to (the gate is evaluated, the draws
 * are not) -- and the verdicts counted per 300-compose window, printed as the gpu2d_raster gate
 * line: how much of real play the step-1 slice would cover and what refuses the rest. The counts
 * are layers kept in the walk under their first failing test (raster2d.h's KhdaysRaster2dRef);
 * layers taken + the refusals = the layers the engines showed. */
static uint32_t r2d_frames, r2d_taken, r2d_refused[KHR2D_REF_KINDS];
/* RASTER2D (settings.ini raster2d): this window's picture of the lever -- whether it was on (the submit's own answer, taken
 * before the ab turn flips), the engine frames that fell back for the compose's own state (the raster's gate counts its
 * own reasons), and the compose submits' GPU ms apart: those that drew an engine and those that did not */
static int r2d_label;
static unsigned r2d_mask_last; /* the engines the raster drew in the last submit (bit e) -- queue_died says it */
static uint32_t r2d_state_fell, r2d_drawn_submit; /* the last submit's drawn engines (read at its wait) */
static double r2d_ms[2];
static uint32_t r2d_n[2];

/* RASTER2D step 0's census (raster2d.h): the hard features' use per engine, counted every frame
 * whatever gpu2d_raster is set to, printed as the `raster2d census:` line every 300 composes;
 * r2c_ticks its own CPU cost (19.2 MHz system ticks, armGetSystemTick) so the log can show it */
static KhdaysRaster2dCensus r2c[2];
static uint64_t r2c_ticks;

int khdays_compose2d_nx_submit(const KhdaysFramePackage *p, unsigned want, unsigned *current, int scale)
{
    uint8_t *fixed;
    DkGpuAddr fixed_gpu;
    uint32_t desc_bytes[2];
    unsigned dispatch = 0;
    int layer3d_same;
    int two_d_same = 0; /* engine A's: its 2D alone still as its image was composed from */
    int idle[2] = {0, 0}; /* composed only because a true whole compose is owed (khdays_dirty2d_owed) */
    int frame_reused = 0; /* reuse2d: a wanted engine's compose skipped this frame (its image reused) */
    const DkBufExtents hd = khdays_hd_nx_buffer();
    *current = 0;
    if (nx.state < 0 || hd.size == 0 || scale < 1) {
        slice_give_up(0); /* gpu2d_slice: no dispatch this submit: the half image never reused */
        slice_give_up(1);
        return 0;
    }
    {
        static uint32_t made_kind; /* hd_2d_probe: the kind the kept images were composed with */
        if (probe_kind() != made_kind) {
            made[0].valid = made[1].valid = 0;
            made_kind = probe_kind();
        }
    }
    if (nx.state == 0) {
        if (!open_nx()) {
            give_up("the GPU's 2D would not set up");
            slice_give_up(0);
            slice_give_up(1);
            return 0;
        }
        nx.state = 1;
        log_present("gpu2d: the GPU composes the 2D (compose2d.comp, %u bytes of code), up to %dx",
                    compose2d_comp_dksh_size, nx.largest);
    }
    if (dkQueueIsInErrorState(nx.queue)) {
        queue_died(); /* a fault's queue: the submit at the end of this function is what aborts the game */
        slice_give_up(0);
        slice_give_up(1);
        return 0;
    }
    if (scale > nx.largest) {
        slice_give_up(0);
        slice_give_up(1);
        return 0;
    }
    if (nx.pending && !khdays_compose2d_nx_wait(NULL, NULL)) {
        slice_give_up(0);
        slice_give_up(1);
        return 0;
    }
    khdays_ww_step("2D last one waited");
    whole_a = whole_wanted && p->upper != 0; /* as gfx_render.c's whole_a: engine A is the lower screen */
    /* PARTIAL2D step 3: this submit's window (the setter's is one submit's alone) and whether it
     * differs from the one the image was last composed for */
    b_win_ok = b_win_next_ok;
    b_win_n = b_win_next_n;
    memcpy(b_win, b_win_next, b_win_next_n * sizeof(b_win[0]));
    b_win_next_ok = 0;
    b_win_next_n = 0;
    b_win_change = b_win_ok != b_win_prev_ok || b_win_n != b_win_prev_n ||
                   memcmp(b_win, b_win_prev, b_win_n * sizeof(b_win[0])) != 0;
    const int quads_ok = quads_on() && probe_kind() != PROBE_NO_ELEMENTS && !whole_a;
    const int text_n = nx.text_next;
    /* hd_2d_text: the quads into their own images at text_n, finer than the 2D, not into the 2D's. Only
     * the HD picture asks for it, so at 1x too: the DS-sized copy for the CPU is never this frame's */
    const int text = quads_ok && text_n > scale && text_n <= nx.largest && text_images();
    const int quads_any = quads_ok && (scale > 1 || text);
    nx.text_next = 0;
    fixed = (uint8_t *)dkMemBlockGetCpuAddr(nx.fixed);
    fixed_gpu = dkMemBlockGetGpuAddr(nx.fixed);

    layer3d_same = layer3d_valid && memcmp(layer3d_made, p->layer3d, SCREEN_BYTES) == 0;
    /* gpu2d_dirty3d: where the 3D layer changed (layer3d_made is still the compose before's here, it
     * becomes this frame's below): the 3D-only composes cover this rectangle alone when it is small
     * enough, the rest of the screen keeping the compose before's dots and pixels. Its census counts
     * where the bounded form is actually taken (the dispatch plan below), not here: the log must say
     * bounded vs whole truthfully */
    int dirty3d_whole = 1;
    KhdaysGpu2dDirtyRect dirty3d = {0, 0, 0, 0};
    if (layer3d_valid && !layer3d_same && gpu2d_dirty3d_on()) {
        dirty3d_whole = khdays_gpu2d_dirty_rect3d(layer3d_made, p->layer3d, &dirty3d);
    }
    /* TAIL2D's gpu2d_slice: an in-flight half image must complete THIS frame -- wanted whatever the
     * frame planned (its skip below defeated too): a half image is never shown, never reused */
    for (int e = 0; e < 2; ++e) {
        if (slice_flight[e] != 0) {
            want |= 1u << e;
        }
    }
    for (int e = 0; e < 2; ++e) {
        desc_bytes[e] = write_desc(p, e, scale, quads_any);
        if (desc_bytes[e] == 0) {
            made[0].valid = made[1].valid = 0; /* what an engine's image is made of no longer known */
            slice_give_up(0); /* gpu2d_slice: and no band's half image left in flight */
            slice_give_up(1);
            return 0; /* more elements than the room: the CPU composes this frame */
        }
        layer_census(p, e, desc_bytes[e], scale); /* LAYERCACHE: counted only */
        sk_now.el[e] = ((const uint32_t *)built)[KD_ELEMENTS]; /* SPIKE2D: this submit's inputs */
        sk_now.q[e] = quads_made[e];
        sk_now.b[e] = bands_made[e];
        if (e == 0) {
            const uint64_t filled = khdays_hd_nx_filled_bytes();
            sk_now.filled = filled - sk_filled_prev;
            sk_filled_prev = filled;
        }
        /* RASTER2D: the step-1 gate's census asked of every engine's frame (PLAN2: evaluated even
         * with gpu2d_raster = off -- the gate is evaluated, the draws are not) */
        {
            int r2_layers[4], r2_why[KHR2D_REF_KINDS];
            r2d_taken += (uint32_t)khdays_raster2d_layers((const uint32_t *)built, r2_layers, r2_why);
            ++r2d_frames;
            for (int i = 0; i < KHR2D_REF_KINDS; ++i) {
                r2d_refused[i] += (uint32_t)r2_why[i];
            }
        }
        /* RASTER2D step 0's census (STUDY-2D-RASTER): the features' real use per engine, counted
         * whatever gpu2d_raster is set to -- cheap CPU counting of the words already built (its
         * cost measured here on every frame, shown in the census line) */
        {
            const uint64_t r2c_was = armGetSystemTick();
            khdays_raster2d_census((const uint32_t *)built, (const uint32_t *)(built + DESC_BYTES), &r2c[e]);
            r2c_ticks += armGetSystemTick() - r2c_was;
        }
        /* reuse2d off is the "if in doubt, compose" mode: even a matching image is composed again (a stale
         * HUD is worse than a slow frame). On (the default) a matching image is reused and its compose skipped. */
        const int same = engine_same(p, e, desc_bytes[e], layer3d_same, scale);
        slice_same[e] = same; /* gpu2d_slice: the machine's own "the inputs held" (band or abandon) */
        const uint32_t fail_mask = same_fail_all; /* step 0: every failed test (two_d_same's call below overwrites) */
        /* hd_2d_reuse/hd_2d_dirty kept pixels the picture going still must not keep: composed once more,
         * whole (khdays_dirty2d_owed) */
        idle[e] = khdays_dirty2d_idle(&runs[e], same); /* gpu2d_settle: once it has stayed still */
        /* PARTIAL2D step 3: a window change is composed even when the image is "the same": the dots
         * the new window brought in have no compose before (they would show whatever they held) */
        const int skip = same && khdays_switch_settings()->reuse2d && !idle[e] &&
                         !(e == 1 && b_win_change) && slice_flight[e] == 0; /* PHOLE: any window change, a window's END too */ /* gpu2d_slice:
                          * a half image is never the reused one: the slice completes this frame */
        if (skip) {
            *current |= 1u << e; /* its image is this package's already */
            ++why_sum[e][WHY_SAME];
            ++why_all[e][fail_mask];
            if ((want & (1u << e)) != 0) {
                frame_reused = 1; /* its compose skipped, its image reused */
            }
        } else if (want & (1u << e)) {
            int why = same_why;
            const int hd_only = same_hd_only; /* gpu2d_dirty: the pictures the only reason (engine_same) */
            /* composed now: what it is made from kept, its description handed to the GPU */
            if (e == 0) {
                /* the 3D apart: its image would be reused whole but for layer3d (engine_same's
                 * test), and of that only each dot's alpha and moved bits can change what the
                 * split form composes -- the dots' pass then skips the rest (part bit 27); asked at
                 * whole_a too now (the card's engine A whole): gpu2d_dirty3d's bounded form keys
                 * on it there */
                two_d_same = engine_same(p, e, desc_bytes[e], 1, scale);
            }
            /* the census's truth: a compose at a still picture (idle) is the true whole owed, not a
             * change of the 3D (combo3: every "only its 3D" count was exactly that window's idle
             * count -- 99 = 99, 61 = 61, 81 = 81, 79 = 79, 71 = 71, 85 = 85 -- so genuine 3D-only
             * changes were 0; WHY_STILL names it, WHY_3D means the 3D again) */
            why = same ? (idle[e] ? WHY_STILL : WHY_SAME) : (e == 0 && two_d_same ? WHY_3D : same_why);
            ++why_sum[e][why];
            ++why_all[e][fail_mask];
            hd_candidate[e] = why == WHY_HD && hd_only; /* gpu2d_dirty's partial candidate (step 0's refusals) */
            /* BGPART's trigger (reuse_verdict.h's khdays_bgpart_verdict): only the BG pages changed,
             * not the tutorial or a movie scene (their panels and frames are no HUD pieces) */
            {
                const KhdaysBgpartVerdict bv =
                    khdays_bgpart_verdict(fail_mask, p->situation.tutorial, p->situation.movie);
                bg_why_not[e] = bv.why_not;
                bg_candidate[e] = bv.candidate && !(e == 1 && b_win_ok);
            }
            spr_candidate[e] = khdays_sprites_candidate(fail_mask, 1u << WHY_DESC_SPRITES, p->situation.tutorial,
                                                        p->situation.movie) && !(e == 1 && b_win_ok);
            dispatch |= 1u << e;
            khdays_ov_ring_push_whole(&ring2d[e]); /* PICOVERLAY: the image is written (whole until refined) */
            *current |= 1u << e;
            gpu_rect_ok[e] = 0; /* gpu2d_dirty: the rectangle is THIS compose's alone -- a stale one left
                                 * from a compose before would compose a picture that no longer follows
                                 * (the 18:07 run's leak: "off" windows composing in part) */
            use_rects[e] = 0;   /* PARTIAL2D: the rect list alike (the ab-leak lesson, every compose) */
            rect_n[e] = 0;
            if (khdays_switch_settings()->gpu2d_bgpart != 0) {
                bgpart_prepare(p, e, desc_bytes[e]); /* before dirty_prepare: the same snapshot's `was` */
            }
            spr_rect_ok[e] = 0;
            if (khdays_switch_settings()->gpu2d_sprites != 0) {
                sprite_prepare(e, desc_bytes[e]); /* made[e] is still the compose before's here */
            }
            if (dirty_on()) {
                dirty_prepare(p, e, desc_bytes[e]); /* before made[e] becomes this compose's */
            }
            if (gpu2d_dirty_on() && why == WHY_HD && hd_only) {
                gpu_dirty_prepare(p, e); /* the pictures' rectangle, before made[e] becomes this compose's */
            }
            gpu2d_scroll_prepare(p, e, desc_bytes[e], layer3d_same, scale, text);
            made[e].valid = 1;
            made[e].scale = scale;
            made[e].bytes = desc_bytes[e];
            made[e].hd_changes = khdays_hd_nx_changes();
            made[e].hd_layout = khdays_hd_nx_layout();
            made[e].hd_entries = khdays_hd_nx_entries();
            made[e].hd_fills = elements_fills(p, e);
            /* gpu2d_dirty: the fills its elements' pictures have now -- the next compose's `was` */
            made[e].fills_n = ((const uint32_t *)built)[KD_ELEMENTS];
            for (uint32_t fk = 0; fk < made[e].fills_n && fk < GPU2D_DIRTY_ELS; ++fk) {
                made[e].fills[fk] =
                    khdays_hd_nx_fills(((const uint32_t *)(built + DESC_BYTES))[fk * KE_WORDS + KE_IMAGE]);
            }
            memcpy(made[e].desc, built, desc_bytes[e]);
            memcpy(made[e].pages, p->mem2d_version, sizeof(made[e].pages));
            memcpy(made[e].hd_pages, p->hd2d_version, sizeof(made[e].hd_pages));
            if (khdays_switch_settings()->gpu2d_partial != 0) {
                partial_snapshot(e); /* PARTIALMISS: every picture's fills as this compose drew them */
            }
            made[e].named_fills_sum = named_fills_sum(p, e); /* PARTIALFIX: the tiles' pictures as this
                                                              * compose drew them -- the next bounded
                                                              * compose's `was` */
            made[e].quads = quads_made[e]; /* B2: the band state kept for engine_same's test */
            made[e].bands = bands_made[e];
            /* PARTIAL2D: the quads' (and bands') screen rects as this compose drew them -- the next
             * partial compose's `was` (kept on every compose, lever on or not: a turn's first needs it) */
            quads_prev_n[e] = quads_made[e] + bands_made[e];
            quads_rects_read((const uint32_t *)built, quads_prev_n[e], quads_prev[e]);
            if (e == 1) {
                /* PARTIAL2D step 3: the window this image was made for -- its next change forces the
                 * whole window's compose */
                b_win_prev_ok = b_win_ok;
                b_win_prev_n = b_win_n;
                memcpy(b_win_prev, b_win, b_win_n * sizeof(b_win[0]));
            }
            quad_copy_n[e] = quads_made[e];
            memcpy(quad_copy[e], (const uint32_t *)built + QUAD_AT + QUAD_HEAD, (size_t)quads_made[e] * QUAD_WORDS * 4u);
            memcpy(made[e].band_head, built + BAND_AT * 4u, BAND_HEAD * 4u);
            memcpy(fixed + AT_DESC + (size_t)e * DESC_ROOM, built, desc_bytes[e]);
            if (quads_any) {
                memcpy(fixed + AT_DESC + (size_t)e * DESC_ROOM + QUAD_AT * 4u, built + QUAD_AT * 4u,
                       (QUAD_HEAD + (quads_made[e] + bands_made[e]) * QUAD_WORDS) * 4u);
                memcpy(fixed + AT_DESC + (size_t)e * DESC_ROOM + BAND_AT * 4u, built + BAND_AT * 4u,
                       BAND_HEAD * 4u);
            }
            if (band_used[e]) {
                for (int s = 0; s < 4; ++s) {
                    if (band_count[e][s] != 0u) {
                        band_rect_last[e][s] = band_rect_now[e][s]; /* what the atlas now holds */
                    }
                }
            }
        }
    }
    ++reuse2d_frames;
    reuse2d_last = frame_reused;
    if (frame_reused) {
        ++reuse2d_reused;
    }
    if (reuse2d_frames == 300u) {
        log_present("reuse2d: %u of %u frames reused (%s)", reuse2d_reused, reuse2d_frames,
                    khdays_switch_settings()->reuse2d ? "on" : "off, forced compose");
        reuse2d_frames = reuse2d_reused = 0;
    }
    nx.dispatched = dispatch;
    nx.kind_bits = 0; /* gpu2d_dirty: this submit's kind timings, set as its dispatches are recorded */
    if (quads_any) {
        quads_drawn_sum += (double)(quads_made[0] + quads_made[1]);
        quads_kept_sum += (double)(quads_kept[0] + quads_kept[1]);
        band_sum += (uint64_t)bands_made[0] + bands_made[1];
        ++quads_frames;
    }
    nx.scale = scale;
    nx.pending = 1;
    if (dispatch == 0) {
        return 1; /* nothing to compose: the images (and their copies) are this package's */
    }

    /* the 2D memory's pages that changed, each into its area's buffer */
    for (int a = 0; a < AREAS; ++a) {
        for (int n = 0; n < area[a].pages; ++n) {
            const int page = area[a].first + n;
            if (!nx.version_valid || nx.version[page] != p->mem2d_version[page]) {
                memcpy(fixed + nx.area_at[a] + (size_t)n * PAGE, p->mem2d + (size_t)page * PAGE, PAGE);
                nx.version[page] = p->mem2d_version[page];
            }
        }
    }
    /* the HD tiles' maps that changed, after their areas' pages (gfx_render.c's); a picture past the
     * GPU's table read as none (its tile the DS's own) */
    {
        static int maps_off; /* hd_2d_probe: the maps uploaded as none */
        const uint32_t entries = khdays_hd_nx_entries();
        const int off = probe_kind() == PROBE_NO_HD_TILES;
        const int all = !nx.version_valid || entries != nx.hd_entries || off != maps_off;
        nx.hd_entries = entries;
        maps_off = off;
        for (int a = 0; a <= BOBJ; ++a) {
            for (int n = 0; n < area[a].pages; ++n) {
                const int page = area[a].first + n;
                if (all || nx.hd_version[page] != p->hd2d_version[page]) {
                    const uint32_t *from = p->hd2d + (size_t)page * KHDAYS_FRAME_HD2D_PAGE_WORDS;
                    uint32_t *to = (uint32_t *)(fixed + nx.area_at[a] + (size_t)area[a].pages * PAGE) +
                                   (size_t)n * KHDAYS_FRAME_HD2D_PAGE_WORDS;
                    uint32_t used = 0;
                    for (uint32_t k = 0; k < KHDAYS_FRAME_HD2D_PAGE_WORDS; ++k) {
                        const uint32_t word = from[k];
                        to[k] = off || (word != 0u && (word >> 20) - 1u >= entries) ? 0u : word;
                        used |= to[k];
                    }
                    nx.hd_version[page] = p->hd2d_version[page];
                    nx.hd_used[page] = used != 0u;
                }
            }
        }
    }
    nx.version_valid = 1;
    if ((dispatch & 1u) && !layer3d_same) {
        memcpy(fixed + AT_LAYER3D, p->layer3d, SCREEN_BYTES);
        memcpy(layer3d_made, p->layer3d, SCREEN_BYTES);
        layer3d_valid = 1;
    }
    {
        static int said_whole;
        if (whole_a && (dispatch & 1u) && !said_whole) {
            said_whole = 1;
            log_present("gpu2d: engine A composed whole with its 3D from layer3d, the story's Panels page's card "
                        "(said once)");
        }
    }

    /* with the quads the elements leave the compose, so its once-a-DS-dot pass pays at 2x as well: the
     * hd_2d_ab measurement that kept it off at 2x was every element's dot composed at each of its places.
     * Not with engine A whole: its dots are not the split form's (gfx_render.c's `split`: once only split) */
    const int once = !whole_a && (once_on() || quads_any) && scale >= (quads_any ? 2 : ONCE_SCALE_LEAST);
    {
        static int said;
        if (once && !said) {
            said = 1;
            log_present("gpu2d: each DS dot composed once, then at %dx only where its place can matter (hd_2d_once)",
                        scale);
        }
    }
    for (int e = 0; e < 2; ++e) {
        Compose2dParams cp;
        memset(&cp, 0, sizeof(cp));
        cp.scale = (uint32_t)scale;
        cp.width = W * (uint32_t)scale;
        cp.height = H * (uint32_t)scale;
        cp.source3d = e == 0 ? 1u : 0u; /* the CPU's: engine A's layer3d, B none */
        cp.fine = 1;
        cp.scale3d = 1;
        cp.width3d = W;
        cp.height3d = H;
        cp.hud_width = quads_made[e]; /* the Switch's quads' count (hud3d never set on it): the skip
                                         * pass's test for a quad over a dot (compose2d.hlsl) */
        const uint32_t bits = (rows_on() ? 1u << 26 : 0u) | /* compose2d.hlsl's KD_SPRITE_ROW */
                              (khdays_switch_settings()->hd_2d_bilinear ? 1u << 30 : 0u) | /* its KD_HD_BILINEAR */
                              (fast_on() ? 1u << 31 : 0u); /* its KD_HD_FAST */
        element_sum[e] += p->desc2d[e][KD_ELEMENTS];
        khdays_bench_scene(BENCH_ELEMS, (double)p->desc2d[e][KD_ELEMENTS]);
        if (khdays_bench_step() != NULL) { /* the bench's other scene marker: the sprites the engine shows */
            uint32_t shown = 0;
            for (uint32_t i = 0; i < 128u; ++i) {
                shown += (p->desc2d[e][KD_SPRITES + i * KD_SPRITE_WORDS + KDS_SIZE] & KDS_SHOWN) != 0u;
            }
            khdays_bench_scene(BENCH_SPRITES, (double)shown);
        }
        cp.part = (once ? PASS_READ : PASS_EACH) << 24 | bits |
                  (band_used[e] ? 1u << 28 : 0u) | /* B2: the compose reads the bands (compose2d.hlsl) */
                  (nx.dump != NULL ? 1u << 29 : 0u); /* B2's echo: the atlas read out at the corner (band_echo) */
        memcpy(fixed + AT_PARAMS + (size_t)e * 0x100u, &cp, sizeof(cp));
        /* engine A, the 2D alone unchanged (two_d_same): each dot composed again only where its
         * 3D alpha and moved bits changed, the rest left as it was (compose2d.hlsl, part bit 27) */
        cp.part = PASS_DOTS << 24 | bits | (once && e == 0 && two_d_same ? 1u << 27 : 0u) |
                  (band_used[e] ? 1u << 28 : 0u);
        memcpy(fixed + AT_PARAMS + (size_t)(2 + e) * 0x100u, &cp, sizeof(cp));
    }
    /* B2: the bands' uniforms -- each slot's drawn rectangle for its own clear dispatch, the draws'
     * record bases, and the zero the over-picture quads read as theirs */
    for (int e = 0; e < 2; ++e) {
        for (int s = 0; s < 4; ++s) {
            memcpy(fixed + AT_BAND_RECT(e, s), band_rect_word[e][s], 0x10);
            *(uint32_t *)(fixed + AT_BAND_BASE(e * 4 + s)) = band_start[e][s];
        }
    }
    *(uint32_t *)(fixed + AT_BAND_BASE(8)) = 0u;

    khdays_ww_step("2D described");
    dkCmdBufClear(nx.cmdbuf);
    dkCmdBufAddMemory(nx.cmdbuf, nx.fixed, AT_CMD, CMD_BYTES);
    {
        const int texels = hd_texels_ready() && texcache_on(); /* hd_2d_texcache */
        /* gpu2d_split: the one big compose as compose2d_split (its pixels pass one DS dot a thread,
         * today's per-pixel compose where the specialised ones take the frame instead) */
        const int dot = nx.psplit && gpu2d_split_on() && nx.dump == NULL && probe_kind() == 0u;
        /* gpu2d_screen_rows: the split compose's screen-rows variant (its masks written whenever the
         * lever is on -- write_desc -- so the variant never reads stale words) */
        const int hoist = dot && nx.psplit_hoists && gpu2d_hoists_on();
        const int scr = dot && (hoist ? nx.psplit_hoists_rows : nx.psplit_rows) && screen_rows_on();
        /* gpu2d_empty: the plain split compose only (its summaries are in the HD buffer it reads) */
        const int empty = dot && !hoist && !scr && !texels && nx.psplit_empty && gpu2d_empty_on();
        const DkShader *compose[] = {
            empty ? &nx.compose_split_empty
            : hoist ? (scr ? (texels ? &nx.compose_split_hoists_rows_tex : &nx.compose_split_hoists_rows)
                         : (texels ? &nx.compose_split_hoists_tex : &nx.compose_split_hoists))
                  : scr ? (texels ? &nx.compose_split_rows_tex : &nx.compose_split_rows)
                        : dot ? (texels ? &nx.compose_split_tex : &nx.compose_split)
                              : texels ? &nx.compose_tex
                                       : &nx.compose};
        /* hd_2d_split: an engine whose frame has no element records -- so no bands and no quads either --
         * composed by the smaller specialised shader, the same picture (compose2d_noel.hlsl). The plain one
         * (no HD tiles either) needs element-free too, for an element's image is a replacement read from
         * the HD block -- the reason element-free alone is not enough the other way. The probe and the dump
         * keep the one big compose: their timings and captures are of it. */
        const int split = nx.split && split_on() && nx.dump == NULL && probe_kind() == 0u;
        int hd_any[2] = {0, 0};
        if (split) {
            for (int e = 0; e < 2; ++e) {
                for (int k = 0; k < 2; ++k) {
                    const int a = engine_areas[e][k];
                    for (int n = 0; n < area[a].pages; ++n) {
                        hd_any[e] |= nx.hd_used[area[a].first + n] != 0;
                    }
                }
            }
        }
        const uint32_t bank = p->desc2d[0][KD_VRAM] & 3u; /* compose_cpu.c's kd_vram16: 32 KB a bank */
        dkCmdBufBarrier(nx.cmdbuf, DkBarrier_None,
                        DkInvalidateFlags_Shader | DkInvalidateFlags_Descriptors | DkInvalidateFlags_Image |
                            DkInvalidateFlags_L2Cache);
        dkCmdBufBindImageDescriptorSet(nx.cmdbuf, fixed_gpu + AT_DESCRIPTORS, IMAGES + 1u);
        if (texels) {
            dkCmdBufBindSamplerDescriptorSet(nx.cmdbuf, fixed_gpu + AT_SAMPLERS, 1);
        }
        /* B2: the bands first, so the compose reads what this frame's elements draw into them. The
         * clear pass takes each slot's drawn rectangle with what the last composed frame left in its
         * block (write_desc's head), then the band draws are the quads' own -- the same shaders, the
         * same list, each slot's range drawn into its own viewport of the atlas, so the band's N is
         * the atlas', whatever the composed screen's. */
        for (int e = 0; e < 2; ++e) {
            if (!band_used[e] || !(dispatch & (1u << e))) {
                continue;
            }
            {
                const DkShader *clear_sh[1] = {&nx.band_clear};
                const DkResHandle clear_images[1] = {dkMakeImageHandle(5u)};
                dkCmdBufBindShaders(nx.cmdbuf, DkStageFlag_Compute, clear_sh, 1);
                dkCmdBufBindImages(nx.cmdbuf, DkStage_Compute, 0, clear_images, 1);
                /* only each slot's rectangle, the uniform's own extent: the first build walked the
                 * whole atlas (98,304 groups a frame, an engine's each) and jammed the GPU behind
                 * the compose's own timing, the frames ten times over budget wherever bands came */
                for (int s = 0; s < 4; ++s) {
                    const uint32_t *const r = band_rect_word[e][s];
                    uint32_t w, h;
                    const DkBufExtents clear_in[1] = {{fixed_gpu + AT_BAND_RECT(e, s), 0x10}};
                    if (band_count[e][s] == 0u) {
                        continue;
                    }
                    w = r[2] > r[0] ? r[2] - r[0] : 1u;
                    h = r[3] > r[1] ? r[3] - r[1] : 1u;
                    dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Compute, 0, clear_in, 1);
                    dkCmdBufDispatchCompute(nx.cmdbuf, (w + 7u) / 8u, (h + 7u) / 8u, 1);
                }
            }
        }
        {
            int any_bands = 0;
            for (int e = 0; e < 2; ++e) {
                any_bands |= band_used[e] && (dispatch & (1u << e)) != 0;
            }
            if (any_bands) {
                dkCmdBufBarrier(nx.cmdbuf, DkBarrier_Full, DkInvalidateFlags_Image);
            }
        }
        /* the band draws, one a slot. Src-over whole RGBA: the band's alpha is the cover the compose
         * reads; the colour's destination factor is what the alpha's wants too, the deko3d 0.5.0 bug
         * that writes it there harmless here */
        for (int e = 0; e < 2; ++e) {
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
            const DkBufExtents quad_in[3] = {
                {fixed_gpu + AT_DESC + (DkGpuAddr)e * DESC_ROOM,
                 (QUAD_AT + QUAD_HEAD + (quads_made[e] + bands_made[e]) * QUAD_WORDS) * 4u},
                hd,
                {fixed_gpu + nx.area_at[e != 0 ? BBGEXT : ABGEXT], area_bytes(e != 0 ? BBGEXT : ABGEXT)},
            };
            const DkVtxAttribState attrib = {0, 0, 0, DkVtxAttribSize_4x32, DkVtxAttribType_Float, 0};
            const DkVtxBufferState vbuf = {16, 0};
            const DkBufExtents cover = {fixed_gpu + AT_COVER, 0x100};
            int drew = 0;
            if (!band_used[e] || !(dispatch & (1u << e))) {
                continue;
            }
            for (int s = 0; s < 4; ++s) {
                if (band_count[e][s] == 0u) {
                    continue;
                }
                if (!drew) {
                    drew = 1;
                    dkImageViewDefaults(&view, &nx.bands);
                    targets[0] = &view;
                    dkCmdBufBindRenderTargets(nx.cmdbuf, targets, 1, NULL);
                    dkRasterizerStateDefaults(&raster);
                    raster.cullMode = DkFace_None; /* the quads wound either way: cull nothing */
                    dkCmdBufBindRasterizerState(nx.cmdbuf, &raster);
                    memset(&depth, 0, sizeof(depth)); /* no depth target: every test off */
                    dkCmdBufBindDepthStencilState(nx.cmdbuf, &depth);
                    dkColorStateDefaults(&color);
                    dkColorStateSetBlendEnable(&color, 0, true);
                    dkCmdBufBindColorState(nx.cmdbuf, &color);
                    dkCmdBufBindShaders(nx.cmdbuf, DkStageFlag_GraphicsMask, quad_sh, 2);
                    /* the vertex stage finds the quads itself (gl_VertexID); the attrib and its
                     * buffer are a dummy: a state fully bound, fetching nothing the shader looks at */
                    dkCmdBufBindVtxBuffers(nx.cmdbuf, 0, quad_in, 1);
                    dkCmdBufBindVtxAttribState(nx.cmdbuf, &attrib, 1);
                    dkCmdBufBindVtxBufferState(nx.cmdbuf, &vbuf, 1);
                    dkCmdBufBindStorageBuffers(nx.cmdbuf, DkStage_Vertex, 0, quad_in, 1);
                    dkCmdBufBindStorageBuffers(nx.cmdbuf, DkStage_Fragment, 0, quad_in, 3);
                    dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Fragment, 0, &cover, 1);
                    dkBlendStateDefaults(&blend);
                    dkBlendStateSetFactors(&blend, DkBlendFactor_SrcAlpha, DkBlendFactor_InvSrcAlpha,
                                           DkBlendFactor_One, DkBlendFactor_InvSrcAlpha);
                    dkCmdBufBindBlendStates(nx.cmdbuf, 0, &blend, 1);
                    dkColorWriteStateDefaults(&write);
                    dkColorWriteStateSetMask(&write, 0, DkColorMask_RGBA);
                    dkCmdBufBindColorWriteState(nx.cmdbuf, &write);
                }
                viewport.x = 0.0f;
                viewport.y = (float)((e * 4 + s) * H * (uint32_t)nx.largest);
                viewport.width = (float)(W * (uint32_t)nx.largest);
                viewport.height = (float)(H * (uint32_t)nx.largest);
                viewport.near = 0.0f;
                viewport.far = 1.0f;
                dkCmdBufSetViewports(nx.cmdbuf, 0, &viewport, 1);
                scissor.x = 0;
                scissor.y = (e * 4 + s) * H * (uint32_t)nx.largest;
                scissor.width = W * (uint32_t)nx.largest;
                scissor.height = H * (uint32_t)nx.largest;
                dkCmdBufSetScissors(nx.cmdbuf, 0, &scissor, 1);
                /* the Base uniform says the draw's records, firstVertex kept at zero: the range is the
                 * shader's own read, not a draw-command offset the hardware's ID semantics would own */
                {
                    const DkBufExtents band_base[1] = {{fixed_gpu + AT_BAND_BASE(e * 4 + s), 4u}};
                    dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Vertex, 0, band_base, 1);
                }
                dkCmdBufDraw(nx.cmdbuf, DkPrimitive_Triangles, 6u * band_count[e][s], 1u,
                             0u, 0u);
            }
        }
        {
            int any_bands = 0;
            for (int e = 0; e < 2; ++e) {
                any_bands |= band_used[e] && (dispatch & (1u << e)) != 0;
            }
            if (any_bands) {
                /* the draws' texels out of the render target's tile buffers and into the atlas' memory,
                 * its caches invalid, before the compose reads them. The TILED barrier is the one that
                 * hands a raster pass's target to what comes after it (Example08's g-buffer:
                 * DkBarrier_Tiles + Invalidate Image, "so that the next rendering step can access the
                 * output from this step") -- but the 29 Nov canary run read the cleared emptiness
                 * still (the head valid, the atlas' own dumps full of canary, every day-10 checkpoint
                 * blank), so the render target comes off the 3D engine as well before the compute:
                 * bands is the port's only raster-write the compute reads, and it stayed the bound
                 * target while the compose's imageLoad ran beside it. Bound to none (the documented
                 * disable, gpu_3d_base.cpp writes every target's format 0), with the barrier after it;
                 * the quads' own pass rebinds its targets later in the list, so nothing else sees
                 * this state. */
                dkCmdBufBindRenderTargets(nx.cmdbuf, NULL, 0, NULL);
                dkCmdBufBarrier(nx.cmdbuf, DkBarrier_Tiles, DkInvalidateFlags_Image);
            }
        }
        dkCmdBufReportCounter(nx.cmdbuf, DkCounter_Timestamp, dkMemBlockGetGpuAddr(nx.screens) + 2 * SCREEN_BYTES);
        dkCmdBufReportCounter(nx.cmdbuf, DkCounter_Timestamp, step_gpu(STEP_BEGAN));
        /* hd_2d_gl: an engine whose frame the raster path can take is composed by it instead -- the
         * per-pixel emulation's frame becomes quads and one lean stack pass. Its inputs are the
         * compose's OWN uploads (the CPU mirrors in `fixed' and the same GPU addresses), so nothing
         * is copied for it; the coverage rule keeps the rest on the compute path */
        int gl_done[2] = {0, 0};
        int r2_done[2] = {0, 0}; /* RASTER2D: drawn by the single-target raster (also marked in gl_done) */
        if (gl_on() && probe_kind() == 0u && !band_used[0] && !band_used[1]) {
            static int said;
            for (int e = 0; e < 2; ++e) {
                const int b = e != 0;
                gl2d_render2d_inputs in;
                KhdaysGl2dGpu gpu;
                if (!(dispatch & (1u << e)) || (e == 0 && whole_a) || /* whole: the compose's form, not the raster path's */
                    !khdays_gl2d_can(p->desc2d[e],
                                     ((const uint32_t *)(fixed + AT_DESC + (size_t)e * DESC_ROOM))[KD_ELEMENTS],
                                     (uint32_t)scale)) {
                    continue;
                }
                memset(&in, 0, sizeof(in));
                in.desc = (const uint32_t *)(fixed + AT_DESC + (size_t)e * DESC_ROOM);
                in.bg = fixed + nx.area_at[b ? BBG : ABG];
                in.bgext = fixed + nx.area_at[b ? BBGEXT : ABGEXT];
                in.obj = fixed + nx.area_at[b ? BOBJ : AOBJ];
                in.objext = fixed + nx.area_at[b ? BOBJEXT : AOBJEXT];
                /* no CPU copy of the HD buffer: the replay reads gpu.hd, and render2d would
                   memcpy all of it (~15 MB) into the shadow on every draw */
                in.hd = NULL;
                in.hd_bytes = 0;
                in.layer3d = e == 0 ? (const uint32_t *)(fixed + AT_LAYER3D) : NULL;
                in.vram = fixed + nx.area_at[VRAM] + bank * 0x8000u;
                in.scale = (uint32_t)scale;
                in.engine_b = b;
                memset(&gpu, 0, sizeof(gpu));
                gpu.desc = fixed_gpu + AT_DESC + (DkGpuAddr)e * DESC_ROOM;
                gpu.desc_bytes = desc_bytes[e];
                gpu.layer3d = fixed_gpu + AT_LAYER3D;
                gpu.layer3d_bytes = SCREEN_BYTES;
                gpu.vram = fixed_gpu + nx.area_at[VRAM] + bank * 0x8000u;
                gpu.vram_bytes = area_bytes(VRAM) - bank * 0x8000u;
                gpu.bg = fixed_gpu + nx.area_at[b ? BBG : ABG];
                gpu.bg_bytes = area_bytes(b ? BBG : ABG);
                gpu.bgext = fixed_gpu + nx.area_at[b ? BBGEXT : ABGEXT];
                gpu.bgext_bytes = area_bytes(b ? BBGEXT : ABGEXT);
                gpu.obj = fixed_gpu + nx.area_at[b ? BOBJ : AOBJ];
                gpu.obj_bytes = area_bytes(b ? BOBJ : AOBJ);
                gpu.objext = fixed_gpu + nx.area_at[b ? BOBJEXT : AOBJEXT];
                gpu.objext_bytes = area_bytes(b ? BOBJEXT : AOBJEXT);
                gpu.hd = hd.addr;
                gpu.hd_bytes = hd.size;
                gpu.palette = fixed_gpu + AT_DESC + (DkGpuAddr)e * DESC_ROOM + KHDAYS_DESC_WORDS * 4u;
                gl_done[e] =
                    khdays_gl2d_compose(nx.cmdbuf, nx.device, &in, e == 0 ? 1u : 0u, &gpu, &nx.out[e],
                                        (uint32_t)scale) != 0;
            }
            if ((gl_done[0] || gl_done[1]) && !said) {
                said = 1;
                log_present("gpu2d: hd_2d_gl: an engine composed by the raster path (said once)");
            }
            /* what this submit handed the raster path: a fault's summary reads it (queue_died) */
            last_gl = (unsigned)((gl_done[0] ? 1u : 0u) | (gl_done[1] ? 2u : 0u));
            for (int e = 0; e < 2; ++e) {
                last_elements[e] =
                    ((const uint32_t *)(fixed + AT_DESC + (size_t)e * DESC_ROOM))[KD_ELEMENTS];
            }
            if (gl_done[0] || gl_done[1]) {
                gl2d_dump_due = 1; /* hd_2d_dump: the raster's own targets go to the card at the wait */
            }
            if (gl_done[0] || gl_done[1]) {
                /* the raster path bound its own 8-image set: the compose's handles below index ours */
                dkCmdBufBindImageDescriptorSet(nx.cmdbuf, fixed_gpu + AT_DESCRIPTORS, IMAGES + 1u);
                if (texels) {
                    dkCmdBufBindSamplerDescriptorSet(nx.cmdbuf, fixed_gpu + AT_SAMPLERS, 1);
                }
            }
        }
        /* RASTER2D (settings.ini raster2d): an engine this compose was going to run -- reuse2d's skip keeps its image, the
         * dispatch bit is the proof -- whose frame the raster's gate (khdays_r2d_build) takes is DRAWN into its picture's
         * image as tile quads instead of composed; any other frame falls back to the compose, counted under its reason.
         * The engine is then marked as another path's (gl_done: no compose, no dirty-rectangle or slice bookkeeping for
         * it) and its pre image stale (a later whole compose's verdicts must not keep dots of an image that moved). An
         * engine with bands, the probe and the dump keep the compose; the quads, hd_2d_text and the slices coexist. */
        int told_cells[2] = {0, 0}, kept_now[2] = {0, 0};
        r2d_drawn_submit = 0u;
        r2d_label = raster2d_on();
        if (r2d_label && probe_kind() == 0u && nx.dump == NULL) {
            for (int e = 0; e < 2; ++e) {
                const int b = e != 0;
                if (!(dispatch & (1u << e)) || gl_done[e] || (e == 0 && whole_a)) {
                    continue;
                }
                /* The one compose-state refusal left: THIS engine's bands. Its slots' elements are drawn into the band
                 * atlas and the compose reads that atlas in slot order (compose2d.hlsl bit 28): the raster would leave
                 * them out. Everything else coexists, each for its own reason (STUDY step 1):
                 *  - the over-picture quads (pic_quads) and hd_2d_text's: write_desc took their elements out of the
                 *    description the raster reads, and they are drawn AFTER this point in the command buffer (the
                 *    fix pass and the two draws below read and blend over nx.out[e], or draw into nx.text[e]) --
                 *    the raster writes the same image, byte for byte, as the compose would have (the quads' only
                 *    effect on the compose, hud_width, merely un-keeps dots: compose2d.hlsl's `quad_here`);
                 *  - gpu2d_slice: a whole image replaces a half one; gl_done makes whole_now 0 below, which the
                 *    slice machine answers with ABANDON (flight 0) -- the same road a gl2d engine takes;
                 *  - the other engine's bands: they are drawn before this point and this draw touches neither the
                 *    atlas nor the image descriptor set. */
                if (band_used[e]) {
                    ++r2d_state_fell;
                    continue;
                }
                {
                    /* ONE binding of the whole block, the areas as word offsets (raster2d_draw.h's KhR2dAreas) */
                    const DkBufExtents r2_block = {fixed_gpu, nx.fixed_bytes};
                    const KhR2dAreas r2_areas = {
                        {AT_DESC + e * DESC_ROOM, nx.area_at[b ? BBG : ABG], nx.area_at[b ? BOBJ : AOBJ],
                         nx.area_at[b ? BBGEXT : ABGEXT], nx.area_at[b ? BOBJEXT : AOBJEXT], AT_LAYER3D},
                        {desc_bytes[e], area_bytes(b ? BBG : ABG), area_bytes(b ? BOBJ : AOBJ), area_bytes(b ? BBGEXT : ABGEXT),
                         area_bytes(b ? BOBJEXT : AOBJEXT), e == 0 ? SCREEN_BYTES : 0u}, /* engine A's layer3d (source3d 1), B has none */
                    };
                    const int tell = khdays_switch_raster2d_cells_on() && !(e == 1 && b_win_ok);
                    const int keep = khdays_switch_raster2d_keep_on();
                    if (tell || keep) {
                        cells_inputs(p, e, &r2_cells.in);
                        r2_cells.keep = keep;
                        r2_cells.was = kept_was[e].ok ? kept_was[e].sig : NULL;
                        r2_cells.refresh = kept_was[e].refresh;
                        kept_was[e].refresh = kept_was[e].refresh + 1u < KHR2D_CELLS_Y ? kept_was[e].refresh + 1u : 0u;
                    }
                    if (khdays_raster2d_draw_engine(nx.device, nx.cmdbuf, e,
                                                    (const uint32_t *)(fixed + AT_DESC + (size_t)e * DESC_ROOM), r2_block,
                                                    &r2_areas, hd,
                                                    fixed + nx.area_at[b ? BBG : ABG], area_bytes(b ? BBG : ABG),
                                                    fixed + nx.area_at[b ? BOBJ : AOBJ], area_bytes(b ? BOBJ : AOBJ),
                                                    khdays_hd_nx_block() != NULL
                                                        ? (const uint32_t *)dkMemBlockGetCpuAddr(khdays_hd_nx_block())
                                                        : NULL,
                                                    &nx.out[e], (uint32_t)scale, tell || keep ? &r2_cells : NULL,
                                                    step_gpu(e == 0 ? STEP_RASTER_A : STEP_RASTER_B))) {
                        r2_done[e] = 1;
                        gl_done[e] = 1;
                        pre_stale[e] = 1;
                        ++r2d_drawn_submit;
                        /* without the text's own image the quads are blended into this one after it: its cells are not the raster's */
                        if ((tell || keep) && (text || quads_made[e] == 0u)) {
                            memcpy(kept_was[e].sig, r2_cells.sig, sizeof(kept_was[e].sig));
                            kept_now[e] = 1;
                        }
                        if (tell) {
                            cells_tell(p, e, text ? text_n : 0, r2_cells.sig);
                            told_cells[e] = 1;
                        }
                    }
                }
            }
        }
        {
            for (int e = 0; e < 2; ++e) { /* PICDIRTY: drawn another way: what its cells were made from is not kept */
                if ((dispatch & (1u << e)) != 0u && !told_cells[e]) {
                    cells_was[e].ok = 0;
                }
                if ((dispatch & (1u << e)) != 0u) { /* the image is another now: the one just signed, or not known */
                    kept_was[e].ok = kept_now[e];
                }
            }
            if (cells_frames + cells_whole >= 300u) {
                log_present("raster2d_cells: %u engine frames, %.0f of 768 cells changed each, %u more whole; %.2f ms of CPU each", cells_frames,
                            cells_frames != 0u ? (double)cells_told / cells_frames : 0.0, cells_whole, cells_ms / (cells_frames + cells_whole));
                cells_told = cells_frames = cells_whole = 0u;
                cells_ms = 0.0;
            }
            /* the fault map's other half (17 Dec, the shop's page fault): when the raster's engines change */
            static unsigned last_mask, lines, composes;
            const unsigned mask = (unsigned)r2_done[0] | (unsigned)r2_done[1] << 1;
            ++composes;
            if (mask != last_mask && lines < 200u) {
                ++lines;
                log_present("raster2d: drawn engines %u -> %u at compose %u", last_mask, mask, composes);
            }
            last_mask = mask;
            r2d_mask_last = mask;
        }
        /* hd_2d_reuse: a PRE_EACH dot whose verdict, 3D bits and first colour match the compose before keeps
         * that compose's pixels (compose2d*.comp.glsl's dots pass sets bit 2, the pixels pass skips it) */
        int use_dirty[2] = {0, 0}, whole3d[2] = {0, 0};
        /* gpu2d_dirty3d's, per engine: gpu3d_r the 3D-only pass's rectangle, gpu3d_u the pixels pass's
         * (the two rects' bounding box), gpu3d_on the bounded form took (else the passes run whole) */
        KhdaysGpu2dDirtyRect gpu3d_r[2] = {{0, 0, 0, 0}, {0, 0, 0, 0}};
        KhdaysGpu2dDirtyRect gpu3d_u[2] = {{0, 0, 0, 0}, {0, 0, 0, 0}};
        int gpu3d_on[2] = {0, 0};
        for (int e = 0; e < 2; ++e) {
            if (!(dispatch & (1u << e))) {
                continue; /* not composed: its pre and out stay as they were */
            }
            /* clean's tests without `once`: gpu2d_dirty3d's bounded 3D-only form composes at whole_a
             * too (once off there by design) and keeps the compose before's pixels outside the 3D's
             * rectangle just as safely -- `once` only earns the dots pass's per-dot keeps */
            /* PARTIAL2D: with the lever on and the union's rect list built, the quads' presence no
             * longer forces the whole screen -- the list covers their rects (this frame's and the
             * compose before's), so a kept pixel outside it is never under a quad (the same text
             * clause as before: the text draws are the quads' path too when text is on) */
            const int clean_soft =
                !gl_done[e] && nx.dump == NULL &&
                (text || quads_made[e] == 0u ||
                 ((gpu2d_partial_on() || gpu2d_bgpart_on() || gpu2d_sprites_on()) && use_rects[e]));
            const int clean = once && clean_soft;
            /* hd_2d_dirty: only dirty2d's rectangle composed (and, engine A's 3D changed, the dots pass's
             * 3D-only form over the rest, as two_d_same has it); its out pixels elsewhere are the compose
             * before's, of the same 2D. A whole compose each REUSE_FULL_EVERY'th, and hd_2d_reuse's own
             * whole compose never done in part (khdays_dirty2d_step). */
            {
                const int noel = split && p->desc2d[e][KD_ELEMENTS] == 0u && !band_used[e] && quads_made[e] == 0u;
                const Compose2dParams *pix = (const Compose2dParams *)(fixed + AT_PARAMS + (size_t)e * 0x100u);
                const uint32_t sig = (pix->part & 0xfc000000u) | (texels ? 1u : 0u) | (dot ? 2u : 0u) |
                                     (hoist ? 4u : 0u) | (scr ? 8u : 0u) | (noel ? 16u : 0u) |
                                     (hd_any[e] ? 32u : 0u) | (text ? 64u : 0u) | (quads_any ? 128u : 0u);
                Compose2dParams *dp = (Compose2dParams *)(fixed + AT_PARAMS + (size_t)(2 + e) * 0x100u);
                /* gpu2d_dirty: the pictures' rectangle composes in part as hd_2d_dirty's own does (the
                 * same step's plan: a true whole compose every KHDAYS_DIRTY2D_FULL_EVERY'th, never in
                 * hd_2d_reuse's whole compose, never with the bands' atlas or the quads in the image).
                 * The lever is re-read here, per compose: gating the trigger alone left the rectangle
                 * live through the ab's "off" windows (18:07 run: 161-227 partial composes there) */
                /* combo3's one path per engine: the owed true whole compose (the wrongly-kept-pixel
                 * bound) wins over both levers' parts; then the scroll shift (its trigger is the
                 * strictest and a shifted image must move), then the dirty rect, then whole */
                const int refresh_due = khdays_dirty2d_refresh_due(&runs[e], idle[e]);
                /* PARTIAL2D step 3: engine B's window change composes the whole window (the dots it
                 * brought in have no compose before to keep), and a scroll shift sits the window out
                 * (it would move never-composed dots from outside it into view) */
                /* PHOLE (13 Dec, the architect's): the window's END forces too. An image composed for a window
                 * holds only the window's dots; the next submit without one (b_win_ok 0: the setter's window is
                 * one submit's alone -- a room change, a whole lower screen) was reused (skip) or composed in
                 * part (the dirty rects, the scroll shift) over it, keeping the never-composed dots outside the
                 * old window: the INFORMATION panel stuck, then the panel and the mission gauge gone after a
                 * room change (the 13 Dec run, gpu2d_partial on). With no window, win_force is a whole compose. */
                const int win_force = e == 1 && b_win_change;
                if (use_scroll[e] && (refresh_due || (e == 1 && (b_win_ok || b_win_change)))) {
                    use_scroll[e] = 0;
                    --scroll_parts[e]; /* log truth: counted when it runs (gpu2d_scroll_prepare's census) */
                }
                if (win_force) {
                    dirty_why[e] = DIRTY2D_OTHER; /* the caller's own: the window's whole compose */
                }
                const int gpu_ok =
                    gpu2d_dirty_on() && !refresh_due && !use_scroll[e] && gpu_rect_ok[e] && clean &&
                    !band_used[e] && !idle[e] && !win_force;
                if (gpu_ok) {
                    dirty_why[e] = DIRTY2D_PART;
                    dirty_rect[e].x0 = gpu_rect[e].x0;
                    dirty_rect[e].y0 = gpu_rect[e].y0;
                    dirty_rect[e].x1 = gpu_rect[e].x1;
                    dirty_rect[e].y1 = gpu_rect[e].y1;
                }
                /* BGPART: a BG-pages-only change composes only its rect list (bgpart_prepare's: the
                 * quads' rectangles and the changed BG dots' runs) as gpu2d_dirty's rectangle does --
                 * the same step's plan (a true whole every KHDAYS_DIRTY2D_FULL_EVERY'th repays a wrong
                 * keep). The lever is re-read here as gpu2d_dirty's is: gating the trigger alone left
                 * rectangles live through the ab's "off" windows (the 18:07 run's leak) */
                const int bg_ok =
                    bg_candidate[e] && gpu2d_bgpart_on() && bg_rect_ok[e] && !refresh_due && !use_scroll[e] &&
                    clean && !band_used[e] && !idle[e] && !win_force;
                if (bg_ok) {
                    dirty_why[e] = DIRTY2D_PART;
                    dirty_rect[e].x0 = bg_rect[e].x0;
                    dirty_rect[e].y0 = bg_rect[e].y0;
                    dirty_rect[e].x1 = bg_rect[e].x1;
                    dirty_rect[e].y1 = bg_rect[e].y1;
                }
                /* SPRITES2D: a sprites-only change composes only its rect list (sprite_prepare's), under
                 * the same step plan (a true whole every KHDAYS_DIRTY2D_FULL_EVERY'th). The lever is
                 * re-read here as the others' are (the 18:07 leak lesson) */
                const int spr_ok =
                    spr_candidate[e] && gpu2d_sprites_on() && spr_rect_ok[e] && !refresh_due && !use_scroll[e] &&
                    clean && !band_used[e] && !idle[e] && !win_force;
                if (spr_ok) {
                    dirty_why[e] = DIRTY2D_PART;
                    dirty_rect[e].x0 = spr_rect[e].x0;
                    dirty_rect[e].y0 = spr_rect[e].y0;
                    dirty_rect[e].x1 = spr_rect[e].x1;
                    dirty_rect[e].y1 = spr_rect[e].y1;
                }
                /* PARTIAL2D step 0's census: a pictures-only compose (hd_candidate) that no bounded
                 * partial served, each standing reason counted (a compose may stand refused for
                 * several; an empty rectangle counts even when its 0-area partial ran -- there was
                 * nothing to bound) */
                if (hd_candidate[e] && (!gpu_ok || gpu_rect_why[e] == 2)) {
                    int stood = 0;
                    if (!gpu2d_dirty_on()) {
                        ++gpu_refused[REF_LEVER];
                        stood = 1;
                    } else {
                        if (quads_made[e] != 0u && !text) {
                            ++gpu_refused[REF_QUADS];
                            stood = 1;
                        }
                        if (band_used[e]) {
                            ++gpu_refused[REF_BANDS];
                            stood = 1;
                        }
                        if (gpu_rect_why[e] == 1) {
                            ++gpu_refused[REF_OVER60];
                            stood = 1;
                        }
                        if (gpu_rect_why[e] == 2) {
                            ++gpu_refused[REF_EMPTY];
                            stood = 1;
                        }
                        if (gpu_rect_why[e] == 4) {
                            ++gpu_refused[REF_TILES]; /* PARTIALFIX: a tiles' picture refilled */
                            stood = 1;
                        }
                        if (gpu_rect_why[e] == 5) {
                            ++gpu_refused[REF_HELD]; /* PARTIALFIX: a bisect setting holds the part back */
                            stood = 1;
                        }
                    }
                    if (!stood) {
                        ++gpu_refused[REF_OTHER]; /* not followed, a true whole owed, the scroll's, a probe */
                    }
                }
                /* gpu2d_dirty3d: engine A's 3D layer the only change left (two_d_same: every 2D input
                 * byte-identical, the census's genuine WHY_3D) takes the bounded whole3d form: the
                 * 3D's changed rectangle composes alone (khdays_gpu2d_dirty_rect3d's, its plan below
                 * the whole3d passes), not the whole screen. Outside the rectangle every input is
                 * byte-identical too (the 2D by two_d_same, the 3D by the rectangle's own diff), so
                 * the kept pixels are exactly what the whole compose would write -- the "2D reused,
                 * 3D re-blended" shortcut, provable at the rectangle's edge. This reaches the story
                 * card's whole_a compose (engine A whole, its 3D in it, `once` off): it composed the
                 * whole screen every frame its camera moved. The true whole composes owed (every 8th,
                 * at a still picture) repay a wrong keep as for the other parts (khdays_dirty2d_step's
                 * contract); over 60% of the screen or any test failing: the whole compose as before */
                const int gpu3d_ok =
                    gpu2d_dirty3d_on() && e == 0 && two_d_same && !layer3d_same && layer3d_valid &&
                    !dirty3d_whole && dirty3d.x1 > dirty3d.x0 && dirty3d.y1 > dirty3d.y0 &&
                    !use_scroll[e] && !idle[e] && !refresh_due && !band_used[e] && clean_soft;
                if (gpu3d_ok) {
                    dirty_why[e] = DIRTY2D_PART;
                    dirty_rect[e].x0 = dirty3d.x0; /* the two rect types are their own (dirty2d.h's and
                                                    * gpu2d_dirty.h's): fields, not a struct copy */
                    dirty_rect[e].y0 = dirty3d.y0;
                    dirty_rect[e].x1 = dirty3d.x1;
                    dirty_rect[e].y1 = dirty3d.y1;
                }
                const KhdaysDirty2dStep step = {clean || gpu3d_ok, khdays_switch_settings()->hd_2d_reuse,
                                                (dirty_on() || gpu_ok || bg_ok || spr_ok || gpu3d_ok) && !use_scroll[e] && !win_force,
                                                band_used[e],
                                                scale,        sig,
                                                dirty_why[e], (dp->part & 1u << 27) != 0u || use_scroll[e],
                                                idle[e]};
                int keep3d;
                const uint32_t flags = khdays_dirty2d_step(&runs[e], &step, &use_dirty[e], &keep3d);
                dp->nx_flags = flags;
                if (!keep3d) {
                    dp->part &= ~(1u << 27); /* the true whole compose owed: every dot composed */
                }
                if (pre_stale[e]) {
                    /* gpu2d_scroll: out was shifted under pre: a kept dot would take another dot's pixels
                     * (the verdicts before it describe the image that moved). Nothing keeps until a whole
                     * dots pass writes every verdict again */
                    dp->nx_flags = 0u;
                    dp->part &= ~(1u << 27);
                }
                /* TAIL2D's gpu2d_slice (gpu2d_slice.h): this whole compose's rows spread over 2 horizontal
                 * bands on consecutive frames (the spike's two half dispatches), the picture held to the
                 * last band. A slice starts only here at a whole compose whose gates pass; an in-flight
                 * image completes THIS frame -- the next band while its inputs held (slice_same: reuse2d's
                 * own verdict), else today's whole compose -- so the bands never mix two frames' inputs
                 * (the ghost lesson's seam), and a half image is never shown (the hold) or reused */
                {
                    const int flight_before = slice_flight[e];
                    if (flight_before != 0) {
                        /* the half image completes now: never under a bounded form (its rectangle would
                         * leave the rest of the screen half), the window's pieces rects alike -- the
                         * whole compose, or the next band, remakes it */
                        use_scroll[e] = 0;
                        use_dirty[e] = 0;
                        use_rects[e] = 0;
                        rect_n[e] = 0;
                    }
                    slice_win_out[e] = flight_before != 0;
                    const int whole_now = !use_scroll[e] && !use_dirty[e] &&
                                          !((e == 1 && b_win_ok) && !flight_before) && !gl_done[e];
                    const int eligible =
                        gpu2d_slice_on() && !whole_a && !text && quads_made[e] == 0u && !band_used[e] &&
                        nx.dump == NULL && probe_kind() == 0 && !idle[e] && !refresh_due &&
                        !p->situation.tutorial && !p->situation.movie;
                    const int action = khdays_gpu2d_slice_step(&slice_flight[e], SLICE_BANDS, &slice_band[e],
                                                               (dispatch & (1u << e)) != 0, whole_now,
                                                               slice_same[e], eligible);
                    slice_gw[e] = slice_gh[e] = 0u;
                    if (action == KHDAYS_GPU2D_SLICE_BAND0 || action == KHDAYS_GPU2D_SLICE_BAND) {
                        int y0, y1;
                        uint32_t origin;
                        Compose2dParams cp;
                        khdays_gpu2d_slice_band(slice_band[e], SLICE_BANDS, W, H, &y0, &y1);
                        khdays_gpu2d_slice_groups(0, y0, W, y1, &slice_gw[e], &slice_gh[e]);
                        origin = khdays_gpu2d_slice_origin(0, y0);
                        /* the bounded forms' own pages pattern (the dirty rectangle's): the dots' and the
                         * pixels' copy of the templates, the band's rows' origin in `part` -- every dot of
                         * them composed again (bit 27 and the reuse's flags out): a band is bit for bit
                         * the whole compose's rows, whatever the keeps' verdicts */
                        cp = *dp;
                        cp.part = (cp.part & ~(0xffffffu | 1u << 27)) | origin;
                        cp.nx_flags = 0u;
                        memcpy(fixed + AT_DIRTY(e, 1), &cp, sizeof(cp));
                        cp = *pix;
                        cp.part = (cp.part & ~0xffffffu) | origin;
                        memcpy(fixed + AT_DIRTY(e, 2), &cp, sizeof(cp));
                        ++slice_banded;
                    }
                    if (action == KHDAYS_GPU2D_SLICE_BAND0) {
                        ++slice_started;
                    } else if (action == KHDAYS_GPU2D_SLICE_ABANDON) {
                        ++slice_abandoned;
                    }
                }
                if (e == 1 && b_win_ok) {
                    /* PARTIAL2D step 3: one uniform page per window rect (the whole-window composes'
                     * own origins in `part`, as the scroll strips' and the union's). The dots' copies
                     * keep the step's flags -- a keep is sound inside the window, its verdicts and
                     * pixels every window compose's -- except a window change's forced whole: every
                     * dot composed, its verdicts and pixels made fresh */
                    for (uint32_t k = 0; k < b_win_n; ++k) {
                        const KhdaysGpu2dDirtyRect *const rq = &b_win[k];
                        const uint32_t ro = (uint32_t)(rq->x0 / 8) | (uint32_t)(rq->y0 / 8) << 12;
                        Compose2dParams rp = *dp;
                        rp.part = (rp.part & ~(0xffffffu | 1u << 27)) | ro;
                        if (b_win_change) {
                            rp.nx_flags = 0u;
                        }
                        memcpy(fixed + AT_RECT(e, 1, k), &rp, sizeof(rp));
                        rp = *pix;
                        rp.part = (rp.part & ~(0xffffffu | 1u << 27)) | ro;
                        memcpy(fixed + AT_RECT(e, 0, k), &rp, sizeof(rp));
                    }
                    ++b_win_composes;
                    b_win_whole += use_dirty[e] == 0;
                    b_win_forced += b_win_change != 0;
                    shown_composed += gpu2d_shown_on() != 0; /* ONESCREEN's census: composes that ran bounded */
                    shown_forced += gpu2d_shown_on() != 0 && b_win_change != 0;
                    b_win_rects += b_win_n;
                    for (uint32_t k = 0; k < b_win_n; ++k) {
                        b_win_dots += (uint32_t)(b_win[k].x1 - b_win[k].x0) * (uint32_t)(b_win[k].y1 - b_win[k].y0);
                    }
                }
                /* PARTIAL2D step 5: the ab line's counts -- the dispatch below's own decision, its
                 * bounded routes (the union's list, the window's rects) counted as partial with the
                 * dots they cover; a scroll's strips and every full-grid compose are not this lever's */
                ++ab2_of;
                {
                    uint32_t cov = (uint32_t)W * (uint32_t)H;
                    if (use_dirty[e] && use_rects[e] && !use_scroll[e]) {
                        cov = 0;
                        for (uint32_t k = 0; k < rect_n[e]; ++k) {
                            cov += (uint32_t)(rect_list[e][k].x1 - rect_list[e][k].x0) *
                                   (uint32_t)(rect_list[e][k].y1 - rect_list[e][k].y0);
                        }
                    } else if (e == 1 && b_win_ok && !use_dirty[e] && !use_scroll[e]) {
                        cov = 0;
                        for (uint32_t k = 0; k < b_win_n; ++k) {
                            cov += (uint32_t)(b_win[k].x1 - b_win[k].x0) *
                                   (uint32_t)(b_win[k].y1 - b_win[k].y0);
                        }
                    }
                    if (cov < (uint32_t)W * (uint32_t)H) {
                        ++ab2_partial;
                        ab2_dots += cov;
                    }
                }
                /* BGPART step 3's ab line's counts: the candidates (only the BG pages changed) and the
                 * bounded ones (the union's rects dispatched) with the dots they covered; one in an
                 * "off" window is the leak detector (the 18:07 lesson) -- it must stay 0 */
                if (bg_candidate[e]) {
                    ++bg_of;
                    if (use_dirty[e] && use_rects[e] && !use_scroll[e]) {
                        uint32_t cov = 0;
                        for (uint32_t k = 0; k < rect_n[e]; ++k) {
                            cov += (uint32_t)(rect_list[e][k].x1 - rect_list[e][k].x0) *
                                   (uint32_t)(rect_list[e][k].y1 - rect_list[e][k].y0);
                        }
                        if (gpu2d_bgpart_on()) {
                            ++bg_partial;
                            bg_dots += cov;
                        } else {
                            ++bg_leak;
                        }
                    }
                }
                if (spr_candidate[e]) {
                    ++spr_of;
                    if (use_dirty[e] && use_rects[e] && !use_scroll[e] && spr_rect_ok[e]) {
                        uint32_t cov = 0;
                        for (uint32_t k = 0; k < rect_n[e]; ++k) {
                            cov += (uint32_t)(rect_list[e][k].x1 - rect_list[e][k].x0) *
                                   (uint32_t)(rect_list[e][k].y1 - rect_list[e][k].y0);
                        }
                        if (gpu2d_sprites_on()) {
                            ++spr_partial;
                            spr_dots += cov;
                        } else {
                            ++spr_leak;
                        }
                    }
                }
                refreshes[e] += step.keep3d && !keep3d;
                idles[e] += idle[e];
                reuse_sum[e] += flags;
                ++reuse_frames[e];
                /* hd_2d_dirty's census counts its own composes; gpu2d_dirty's are the other lever's,
                 * and a scroll-shifted one is neither's (its rect sat this compose out) */
                if (dirty_on() && !gpu_ok && !use_scroll[e]) {
                    ++dirty_frames[e];
                    ++dirty_whys[e][dirty_why[e]];
                }
                if ((dispatch & (1u << e)) != 0 && use_dirty[e] && !use_scroll[e] && !gl_done[e] &&
                    !(e == 1 && b_win_ok) && slice_gw[e] == 0u && !band_used[e] && !text &&
                    (quads_made[e] == 0u || use_rects[e])) {
                    /* PICOVERLAY: the plan is final: this compose wrote the rectangles below, not the whole screen
                     * (a scroll, the window, a slice's band, bands, text, the raster path: the whole, which the
                     * ring entry already says; the 3D layer's change outside the 3D-only form: whole) */
                    const int whole3d_now = e == 0 && !layer3d_same;
                    KhdaysOvRect w[KHDAYS_OV_RING_RECTS];
                    int wn = -1;
                    if (use_rects[e]) {
                        if (!whole3d_now && rect_n[e] <= KHDAYS_OV_RING_RECTS) {
                            wn = (int)rect_n[e];
                            for (int k = 0; k < wn; ++k) {
                                w[k].x0 = rect_list[e][k].x0;
                                w[k].y0 = rect_list[e][k].y0;
                                w[k].x1 = rect_list[e][k].x1;
                                w[k].y1 = rect_list[e][k].y1;
                            }
                        }
                    } else if (!whole3d_now) {
                        w[0].x0 = dirty_rect[e].x0;
                        w[0].y0 = dirty_rect[e].y0;
                        w[0].x1 = dirty_rect[e].x1;
                        w[0].y1 = dirty_rect[e].y1;
                        wn = w[0].x1 > w[0].x0 && w[0].y1 > w[0].y0 ? 1 : 0;
                    } else if (gpu2d_dirty3d_on() && layer3d_valid && !dirty3d_whole) {
                        /* gpu2d_dirty3d's bounded form: the dirty rectangle and the 3D's, their bounding box */
                        int x0 = dirty_rect[e].x0, y0 = dirty_rect[e].y0, x1 = dirty_rect[e].x1, y1 = dirty_rect[e].y1;
                        x0 = dirty3d.x0 < x0 ? dirty3d.x0 : x0;
                        y0 = dirty3d.y0 < y0 ? dirty3d.y0 : y0;
                        x1 = dirty3d.x1 > x1 ? dirty3d.x1 : x1;
                        y1 = dirty3d.y1 > y1 ? dirty3d.y1 : y1;
                        w[0].x0 = x0;
                        w[0].y0 = y0;
                        w[0].x1 = x1;
                        w[0].y1 = y1;
                        wn = 1;
                    }
                    khdays_ov_ring_refine(&ring2d[e], w, wn);
                }
                if (use_dirty[e]) {
                    const KhdaysDirty2dRect r = dirty_rect[e];
                    const int empty = r.x1 <= r.x0 || r.y1 <= r.y0;
                    if (gpu_ok) { /* gpu2d_dirty's own partial compose: counted in the window's lever state,
                                   * so the log tells which state actually composed (the off count is the
                                   * leak detector -- it must stay 0) */
                        if (gpu2d_dirty_on()) {
                            ++gpu_dirty_on_n;
                        } else {
                            ++gpu_dirty_off_n;
                        }
                        gpu_dirty_area += empty ? 0u : (uint32_t)(r.x1 - r.x0) * (uint32_t)(r.y1 - r.y0);
                    } else if (dirty_on()) {
                        ++dirty_parts[e]; /* hd_2d_dirty's own, its line's */
                        dirty_dots[e] += empty ? 0u : (uint64_t)(r.x1 - r.x0) * (uint64_t)(r.y1 - r.y0);
                    }
                    const uint32_t origin = empty ? 0u : (uint32_t)(r.x0 / 8) | (uint32_t)(r.y0 / 8) << 12;
                    Compose2dParams cp = *(const Compose2dParams *)(fixed + AT_PARAMS + (size_t)(2 + e) * 0x100u);
                    whole3d[e] = e == 0 && !layer3d_same;
                    /* gpu2d_dirty3d: the 3D-only pass covers the 3D's changed rectangle alone (its own
                     * origin in `part`) and the pixels pass the two rectangles' bounding box, not the
                     * full screen (the camera's move makes the 3D rect near full: whole then) */
                    gpu3d_on[e] = whole3d[e] && !dirty3d_whole;
                    gpu3d_r[e] = dirty3d;
                    gpu3d_u[e].x0 = r.x0; /* the two rect types are their own (dirty2d.h's and gpu2d_dirty.h's) */
                    gpu3d_u[e].y0 = r.y0;
                    gpu3d_u[e].x1 = r.x1;
                    gpu3d_u[e].y1 = r.y1;
                    if (gpu3d_on[e]) {
                        if (dirty3d.x0 < gpu3d_u[e].x0) gpu3d_u[e].x0 = dirty3d.x0;
                        if (dirty3d.y0 < gpu3d_u[e].y0) gpu3d_u[e].y0 = dirty3d.y0;
                        if (dirty3d.x1 > gpu3d_u[e].x1) gpu3d_u[e].x1 = dirty3d.x1;
                        if (dirty3d.y1 > gpu3d_u[e].y1) gpu3d_u[e].y1 = dirty3d.y1;
                    }
                    const uint32_t origin3 =
                        gpu3d_on[e] ? (uint32_t)(gpu3d_r[e].x0 / 8) | (uint32_t)(gpu3d_r[e].y0 / 8) << 12 : 0u;
                    cp.part = (cp.part & ~0xffffffu) | (1u << 27) | origin3;
                    /* the 3D-only form: the 2D is the compose before's outside r */
                    memcpy(fixed + AT_DIRTY(e, 0), &cp, sizeof(cp));
                    cp.part = (cp.part & ~(0xffffffu | 1u << 27)) | origin;
                    cp.nx_flags = 0u; /* every dot in r composed again */
                    memcpy(fixed + AT_DIRTY(e, 1), &cp, sizeof(cp));
                    cp = *pix;
                    cp.part = (cp.part & ~0xffffffu) |
                              (gpu3d_on[e] ? (uint32_t)(gpu3d_u[e].x0 / 8) | (uint32_t)(gpu3d_u[e].y0 / 8) << 12
                                           : origin);
                    memcpy(fixed + AT_DIRTY(e, 2), &cp, sizeof(cp));
                    if (use_rects[e]) {
                        /* PARTIAL2D: one uniform page per rect of the union's list (AT_RECT), each
                         * its own origin in `part`, dots and pixels apart -- the dispatch below binds
                         * them one by one (the scroll strips' pattern). nx_flags 0 on both: every dot
                         * in a rect composes again (a per-dot keep could keep a quad's old blend) */
                        for (uint32_t k = 0; k < rect_n[e]; ++k) {
                            const KhdaysGpu2dDirtyRect *const rq = &rect_list[e][k];
                            const uint32_t rorig = (uint32_t)(rq->x0 / 8) | (uint32_t)(rq->y0 / 8) << 12;
                            Compose2dParams rp = *(const Compose2dParams *)(fixed + AT_PARAMS +
                                                                           (size_t)(2 + e) * 0x100u);
                            rp.part = (rp.part & ~(0xffffffu | 1u << 27)) | rorig;
                            rp.nx_flags = 0u;
                            memcpy(fixed + AT_RECT(e, 1, k), &rp, sizeof(rp));
                            rp = *pix;
                            rp.part = (rp.part & ~(0xffffffu | 1u << 27)) | rorig;
                            memcpy(fixed + AT_RECT(e, 0, k), &rp, sizeof(rp));
                        }
                    }
                }
                /* gpu2d_dirty3d's own census, counted where the bounded form is actually taken (the
                 * log must say bounded vs whole truthfully): "bounded" the composes whose passes the
                 * 3D's rectangle bounds (use_dirty's whole3d plan with gpu3d_on), "whole" every other
                 * compose of an engine whose 3D changed (the >60% fallback and any gate unmet) */
                if (gpu2d_dirty3d_on() && e == 0 && layer3d_valid && !layer3d_same) {
                    if (use_dirty[e] && gpu3d_on[e]) {
                        ++gpu_dirty3d_n;
                        gpu_dirty3d_area +=
                            (uint32_t)(dirty3d.x1 - dirty3d.x0) * (uint32_t)(dirty3d.y1 - dirty3d.y0);
                    } else {
                        ++gpu_dirty3d_whole;
                    }
                }
                if (use_scroll[e]) {
                    /* gpu2d_scroll: the strips' dispatch shapes in AT_DIRTY's pages (hd_2d_dirty's
                     * rectangle sits this compose out): the first strip's dots and pixels in (e,1)/(e,2)
                     * as the dirty rectangle's, the second's in (e,0) and AT_SCROLL_PIX(e). Every dot in
                     * a strip composes (nx_flags 0), its origin in `part`. */
                    for (int rr = 0; rr < scroll_rects_n[e]; ++rr) {
                        const KhdaysGpu2dScrollRect *const r = &scroll_rect[e][rr];
                        const uint32_t origin = (uint32_t)(r->x0 / 8) | (uint32_t)(r->y0 / 8) << 12;
                        Compose2dParams cp = *dp;
                        cp.part = (cp.part & ~(0xffffffu | 1u << 27)) | origin;
                        cp.nx_flags = 0u;
                        memcpy(fixed + (rr == 0 ? AT_DIRTY(e, 1) : AT_DIRTY(e, 0)), &cp, sizeof(cp));
                        cp = *pix;
                        cp.part = (cp.part & ~0xffffffu) | origin;
                        cp.nx_flags = 0u;
                        memcpy(fixed + (rr == 0 ? AT_DIRTY(e, 2) : AT_SCROLL_PIX(e)), &cp, sizeof(cp));
                    }
                }
            }
        }
        /* gpu2d_scroll: the shifted image's copies first -- out whole to the scratch image and back at
         * (dx, dy) (a copy's overlap is not ordered; the copy engine's two rects are), the exposed strips
         * then composed over their own places by the dispatch below */
        for (int e = 0; e < 2; ++e) {
            if (!use_scroll[e] || !(dispatch & (1u << e))) {
                continue;
            }
            if (gl_done[e]) {
                use_scroll[e] = 0; /* the raster path composed this engine whole */
                --scroll_parts[e]; /* log truth: the shift did not run (its census counted at prepare) */
                continue;
            }
            if (scroll_dx[e] != 0 || scroll_dy[e] != 0) {
                const uint32_t n = (uint32_t)scale;
                const int ax = scroll_dx[e] < 0 ? -scroll_dx[e] : scroll_dx[e];
                const int ay = scroll_dy[e] < 0 ? -scroll_dy[e] : scroll_dy[e];
                const int x0c = scroll_dx[e] < 0 ? -scroll_dx[e] : 0, y0c = scroll_dy[e] < 0 ? -scroll_dy[e] : 0;
                DkImageView src, dst;
                const DkImageRect whole = {0, 0, 0, W * n, H * n, 1};
                DkImageRect from, to;
                from.x = (uint32_t)(x0c + scroll_dx[e]) * n;
                from.y = (uint32_t)(y0c + scroll_dy[e]) * n;
                from.z = 0;
                from.width = (uint32_t)(W - ax) * n;
                from.height = (uint32_t)(H - ay) * n;
                from.depth = 1;
                to = from;
                to.x = (uint32_t)x0c * n;
                to.y = (uint32_t)y0c * n;
                dkImageViewDefaults(&src, &nx.out[e]);
                dkImageViewDefaults(&dst, &nx.scroll);
                dkCmdBufCopyImage(nx.cmdbuf, &src, &whole, &dst, &whole, 0u);
                dkImageViewDefaults(&src, &nx.scroll);
                dkImageViewDefaults(&dst, &nx.out[e]);
                dkCmdBufCopyImage(nx.cmdbuf, &src, &from, &dst, &to, 0u);
                dkCmdBufBarrier(nx.cmdbuf, DkBarrier_Full, DkInvalidateFlags_Image); /* the strips after it */
            }
        }
        /* once: both engines' DS dots first, then (after their verdicts are written) their output pixels */
        for (int step = once ? 0 : 1; step < 2; ++step)
        for (int e = 0; e < 2; ++e) {
            const int b = e != 0, dots = step == 0;
            if (!(dispatch & (1u << e))) {
                continue;
            }
            if (gl_done[e]) {
                continue; /* the raster path composed this engine whole */
            }
            const int noel_pick =
                split && p->desc2d[e][KD_ELEMENTS] == 0u && !band_used[e] && quads_made[e] == 0u &&
                !(e == 1 && b_win_ok); /* PARTIAL2D: the window's rects dispatch over origins (part):
                                        * the big compose reads it, the specialised ones are full-grid */
            const DkShader *pick[1] = {compose[0]};
            if (noel_pick) {
                pick[0] = hd_any[e] ? (texels ? &nx.compose_noel_tex : &nx.compose_noel) : &nx.compose_plain;
                {
                    static int said_noel, said_plain;
                    if (pick[0] == &nx.compose_plain) {
                        if (!said_plain) {
                            said_plain = 1;
                            log_present("gpu2d: hd_2d_split: an engine with no elements and no HD tiles by "
                                        "compose2d_plain (said once)");
                        }
                    } else if (!said_noel) {
                        said_noel = 1;
                        log_present("gpu2d: hd_2d_split: an element-free engine by compose2d_noel (said once)");
                    }
                }
            }
            dkCmdBufBindShaders(nx.cmdbuf, DkStageFlag_Compute, pick, 1);
            if (once && !dots && e == (dispatch & 1u ? 0 : 1)) {
                dkCmdBufBarrier(nx.cmdbuf, DkBarrier_Full, DkInvalidateFlags_Image); /* the verdicts written */
                dkCmdBufReportCounter(nx.cmdbuf, DkCounter_Timestamp,
                                      dkMemBlockGetGpuAddr(nx.screens) + 2 * SCREEN_BYTES + 32u); /* the dots' end */
            }
            const DkResHandle dummy = dkMakeImageHandle(0);
            const DkResHandle images[7] = {dummy, dummy, dkMakeImageHandle(1 + (uint32_t)e), dummy, dummy,
                                           once ? dkMakeImageHandle(3 + (uint32_t)e) : dummy,
                                           band_used[e] ? dkMakeImageHandle(5u) : dummy};
            const DkBufExtents params = {fixed_gpu + AT_PARAMS + (DkGpuAddr)(dots ? 2 + e : e) * 0x100u, 0x100};
            const DkBufExtents inputs[8] = {
                {fixed_gpu + AT_DESC + (DkGpuAddr)e * DESC_ROOM,
                 quads_any ? (QUAD_AT + QUAD_HEAD + quads_made[e] * QUAD_WORDS) * 4u : desc_bytes[e]},
                {fixed_gpu + nx.area_at[b ? BBG : ABG], area_bytes(b ? BBG : ABG)},
                {fixed_gpu + nx.area_at[b ? BOBJ : AOBJ], area_bytes(b ? BOBJ : AOBJ)},
                {fixed_gpu + nx.area_at[b ? BBGEXT : ABGEXT], area_bytes(b ? BBGEXT : ABGEXT)},
                {fixed_gpu + nx.area_at[b ? BOBJEXT : AOBJEXT], area_bytes(b ? BOBJEXT : AOBJEXT)},
                {fixed_gpu + nx.area_at[VRAM] + bank * 0x8000u, area_bytes(VRAM) - bank * 0x8000u},
                {fixed_gpu + AT_LAYER3D, SCREEN_BYTES},
                hd,
            };
            dkCmdBufBindStorageBuffers(nx.cmdbuf, DkStage_Compute, 0, inputs, 8);
            dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Compute, 0, &params, 1);
            dkCmdBufBindImages(nx.cmdbuf, DkStage_Compute, 0, images, 7);
            if (texels) { /* compose2d_tex.comp.glsl's hd_texels, binding 7 */
                dkCmdBufBindTexture(nx.cmdbuf, DkStage_Compute, 7, dkMakeTextureHandle(HD_TEXELS, 0));
            }
            /* gpu2d_dirty's kind timings: a timestamp report around this engine's own dispatch (the frame's
             * three at reports 0-2, these at 3 + step * 4 + e * 2 and + 1), only when the lever is set --
             * flag off, nothing of this is added to the frame. kind bits 4 + 2e: 0 a whole compose, 1 a
             * rect one, 2 a rect one over a changed 3D layer (whole3d's extra passes), 3 a gpu2d_scroll
             * shift's strips (kind < 3u's gate keeps them out of this lever's kind timings: their time is
             * the gpu2d line's) */
            const uint32_t kind_r = 3u + (uint32_t)step * 4u + (uint32_t)e * 2u;
            if (khdays_switch_settings()->gpu2d_dirty != 0) {
                nx.kind_bits |= (dots ? 1u : 2u) << (2 * e) |
                                (use_scroll[e] ? 3u : use_dirty[e] ? (whole3d[e] ? 2u : 1u) : 0u) << (4 + 2 * e);
                dkCmdBufReportCounter(nx.cmdbuf, DkCounter_Timestamp,
                                      dkMemBlockGetGpuAddr(nx.screens) + 2 * SCREEN_BYTES +
                                          (DkGpuAddr)kind_r * 16u);
            }
            if (use_scroll[e]) {
                /* gpu2d_scroll: only the strips the shifted image left exposed (their shapes written in
                 * gpu2d_scroll_prepare), each over its own origin in `part` */
                for (int rr = 0; rr < scroll_rects_n[e]; ++rr) {
                    const KhdaysGpu2dScrollRect *const r = &scroll_rect[e][rr];
                    const uint32_t gw = r->x1 > r->x0 ? (uint32_t)(r->x1 - r->x0) / 8u : 0u;
                    const uint32_t gh = r->y1 > r->y0 ? (uint32_t)(r->y1 - r->y0) / 8u : 0u;
                    const uint32_t n = dots || (dot && !noel_pick) ? 1u : (uint32_t)scale;
                    const uint32_t at = rr == 0 ? (dots ? AT_DIRTY(e, 1) : AT_DIRTY(e, 2))
                                                : (dots ? AT_DIRTY(e, 0) : AT_SCROLL_PIX(e));
                    const DkBufExtents part_params = {fixed_gpu + at, 0x100};
                    if (gw == 0u || gh == 0u) {
                        continue;
                    }
                    dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Compute, 0, &part_params, 1);
                    dkCmdBufDispatchCompute(nx.cmdbuf, gw * n, gh * n, 1);
                }
            } else if (use_dirty[e] && use_rects[e]) {
                /* PARTIAL2D: the union's rect list, one dispatch a rect (each its own origin in the
                 * AT_RECT page the plan wrote), no barrier between them: a rect's compose writes only
                 * its own dots and is idempotent, so any overlap is safe */
                const uint32_t n = dots || (dot && !noel_pick) ? 1u : (uint32_t)scale;
                for (uint32_t k = 0; k < rect_n[e]; ++k) {
                    const KhdaysGpu2dDirtyRect *const rq = &rect_list[e][k];
                    const uint32_t gw = rq->x1 > rq->x0 ? (uint32_t)(rq->x1 - rq->x0) / 8u : 0u;
                    const uint32_t gh = rq->y1 > rq->y0 ? (uint32_t)(rq->y1 - rq->y0) / 8u : 0u;
                    const DkBufExtents part_params = {fixed_gpu + AT_RECT(e, dots, k), 0x100};
                    if (gw == 0u || gh == 0u) {
                        continue;
                    }
                    dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Compute, 0, &part_params, 1);
                    dkCmdBufDispatchCompute(nx.cmdbuf, gw * n, gh * n, 1);
                }
            } else if (use_dirty[e]) {
                /* hd_2d_dirty: the rectangle alone (its origin in `part`), after the 3D-only dots pass */
                const KhdaysDirty2dRect r = dirty_rect[e];
                const uint32_t gw = r.x1 > r.x0 ? (uint32_t)(r.x1 - r.x0) / 8u : 0u;
                const uint32_t gh = r.y1 > r.y0 ? (uint32_t)(r.y1 - r.y0) / 8u : 0u;
                const uint32_t n = dots || (dot && !noel_pick) ? 1u : (uint32_t)scale;
                if (dots && whole3d[e]) {
                    const DkBufExtents whole = {fixed_gpu + AT_DIRTY(e, 0), 0x100};
                    dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Compute, 0, &whole, 1);
                    /* gpu2d_dirty3d: over the 3D's changed rectangle alone (its origin in `part`) */
                    dkCmdBufDispatchCompute(
                        nx.cmdbuf,
                        gpu3d_on[e] ? (uint32_t)(gpu3d_r[e].x1 - gpu3d_r[e].x0) / 8u : W / 8,
                        gpu3d_on[e] ? (uint32_t)(gpu3d_r[e].y1 - gpu3d_r[e].y0) / 8u : H / 8, 1);
                    dkCmdBufBarrier(nx.cmdbuf, DkBarrier_Full, DkInvalidateFlags_Image); /* r's dots after it */
                }
                if (!dots && whole3d[e]) {
                    if (gpu3d_on[e]) {
                        /* gpu2d_dirty3d: the two rectangles' bounding box (kept dots skip as below) */
                        const DkBufExtents part_params = {fixed_gpu + AT_DIRTY(e, 2), 0x100};
                        dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Compute, 0, &part_params, 1);
                        dkCmdBufDispatchCompute(
                            nx.cmdbuf, (uint32_t)(gpu3d_u[e].x1 - gpu3d_u[e].x0) / 8u * n,
                            (uint32_t)(gpu3d_u[e].y1 - gpu3d_u[e].y0) / 8u * n, 1);
                    } else {
                        /* the 3D-only pass touched dots outside r: every dot's pixels read again (kept ones skip) */
                        dkCmdBufDispatchCompute(nx.cmdbuf, n == 1u ? W / 8 : W * n / 8, n == 1u ? H / 8 : H * n / 8, 1);
                    }
                } else if (gw != 0u && gh != 0u) {
                    const DkBufExtents part_params = {fixed_gpu + AT_DIRTY(e, dots ? 1 : 2), 0x100};
                    dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Compute, 0, &part_params, 1);
                    dkCmdBufDispatchCompute(nx.cmdbuf, gw * n, gh * n, 1);
                }
            } else if (e == 1 && b_win_ok && !slice_win_out[e]) { /* gpu2d_slice: a completing slice sits
                 * the window's rects out (its half image needs the whole, or the next band) */
                /* PARTIAL2D step 3: engine B's one-screen window: only the pieces' rects compose (each
                 * its own origin in its AT_RECT page), the dots outside keeping theirs -- the
                 * composition never shows them */
                const uint32_t n = dots || (dot && !noel_pick) ? 1u : (uint32_t)scale;
                for (uint32_t k = 0; k < b_win_n; ++k) {
                    const KhdaysGpu2dDirtyRect *const rq = &b_win[k];
                    const uint32_t gw = rq->x1 > rq->x0 ? (uint32_t)(rq->x1 - rq->x0) / 8u : 0u;
                    const uint32_t gh = rq->y1 > rq->y0 ? (uint32_t)(rq->y1 - rq->y0) / 8u : 0u;
                    const DkBufExtents part_params = {fixed_gpu + AT_RECT(e, dots, k), 0x100};
                    if (gw == 0u || gh == 0u) {
                        continue;
                    }
                    dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Compute, 0, &part_params, 1);
                    dkCmdBufDispatchCompute(nx.cmdbuf, gw * n, gh * n, 1);
                }
            } else if (slice_gw[e] != 0u) {
                /* TAIL2D's gpu2d_slice: this frame's band alone (its rows' origin in the AT_DIRTY(e, 1)/
                 * (e, 2) pages the step block wrote) -- the whole compose's own passes over an origin,
                 * the bounded forms' pattern */
                const uint32_t n = dots || (dot && !noel_pick) ? 1u : (uint32_t)scale;
                const DkBufExtents part_params = {fixed_gpu + AT_DIRTY(e, dots ? 1 : 2), 0x100};
                dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Compute, 0, &part_params, 1);
                dkCmdBufDispatchCompute(nx.cmdbuf, slice_gw[e] * n, slice_gh[e] * n, 1);
            } else if (dots || (dot && !noel_pick)) { /* gpu2d_split: its thread is a DS dot (its places in the shader) */
                dkCmdBufDispatchCompute(nx.cmdbuf, W / 8, H / 8, 1);
            } else {
                dkCmdBufDispatchCompute(nx.cmdbuf, W * (uint32_t)scale / 8, H * (uint32_t)scale / 8, 1);
            }
            if (khdays_switch_settings()->gpu2d_dirty != 0) {
                dkCmdBufReportCounter(nx.cmdbuf, DkCounter_Timestamp,
                                      dkMemBlockGetGpuAddr(nx.screens) + 2 * SCREEN_BYTES +
                                          (DkGpuAddr)(kind_r + 1u) * 16u);
            }
        }
        /* gpu2d_dirty: this barrier only where the submits' own later steps read the passes' images --
         * the quads' fix and draws (quads_any), the 1x copy (scale == 1) or the census's copy of pre
         * (its two in every 300 composes). With none of them the trailing barrier's flush for the fence
         * is the only reader, in another queue or the CPU, and this Full barrier only costs its flush */
        {
            const int census_now = census != NULL && once && census_tick % CENSUS_EVERY < 2u;
            if (khdays_switch_settings()->gpu2d_dirty == 0 || quads_any || scale == 1 || census_now) {
                dkCmdBufBarrier(nx.cmdbuf, DkBarrier_Full, DkInvalidateFlags_Image);
            }
        }
        /* gpu2d_scroll: a whole dots pass wrote every dot's verdict again: pre is no longer stale
         * from a shift (a whole compose after one is what rewrites the verdicts it moved under).
         * gpu2d_slice: never by a band's pass -- it wrote its rows' verdicts alone (the next band's
         * completion, or the abandon's whole compose, clears it) */
        for (int e = 0; e < 2; ++e) {
            if ((dispatch & (1u << e)) != 0 && !use_dirty[e] && !use_scroll[e] && once && !gl_done[e] &&
                slice_gw[e] == 0u) {
                pre_stale[e] = 0;
            }
        }
        if (quads_any) {
            /* the quads' fix first: where one shows over a pixel the 2D composed nothing over (the split
             * form's whole word zero, only the 3D there), the pixel becomes "the 3D whole" -- a mark the
             * quads' own blending cannot make of zero (quads2d_fix.comp.glsl). hd_2d_text: onescreen.comp's */
            const DkResHandle dummy = dkMakeImageHandle(0);
            const DkShader *fix_sh[1] = {&nx.fix};
            for (int e = 0; e < 2 && !text; ++e) {
                const DkBufExtents fix_in[2] = {
                    {fixed_gpu + AT_DESC + (DkGpuAddr)e * DESC_ROOM,
                     (QUAD_AT + QUAD_HEAD + quads_made[e] * QUAD_WORDS) * 4u},
                    hd,
                };
                const DkResHandle images[6] = {dummy, dummy, dkMakeImageHandle(1 + (uint32_t)e), dummy, dummy,
                                               dummy};
                if (!(dispatch & (1u << e)) || quads_made[e] == 0u) { /* gl2d too: write_desc took these out of its desc */
                    continue;
                }
                dkCmdBufBindShaders(nx.cmdbuf, DkStageFlag_Compute, fix_sh, 1);
                dkCmdBufBindStorageBuffers(nx.cmdbuf, DkStage_Compute, 0, fix_in, 2);
                dkCmdBufBindImages(nx.cmdbuf, DkStage_Compute, 0, images, 6);
                dkCmdBufDispatchCompute(nx.cmdbuf, W * (uint32_t)scale / 8, H * (uint32_t)scale / 8, 1);
            }
            dkCmdBufBarrier(nx.cmdbuf, DkBarrier_Full, DkInvalidateFlags_Image);
            /* the quads themselves. The colour's draw makes the split form's K; the cover's makes its alpha
             * byte, 1 + F x 254 with the element covering s of the dot: the source's constant 1/255 and the
             * destination's 1 - s. The deko3d 0.5.0 bug that writes the colour's destination factor into
             * the alpha's is dodged by each draw writing only its own channels -- and the alpha's
             * destination wants that same factor anyway. Both draws pass over the whole list: the alpha's
             * product does not care about the order, and the list is the lowest first for the colour's.
             * hd_2d_text: the same two draws into a cleared image at text_n -- its colour P and cover A,
             * which onescreen.comp puts over the 2D as these draws would have: P + (1 - A) K, and the alpha
             * byte A / 255 + (1 - A) byte; so the cover's draw keeps A itself there (One, not 1/255: 8 bits would
             * round A / 255 away) */
            dkCmdBufSetBlendConst(nx.cmdbuf, 0.0f, 0.0f, 0.0f, 1.0f / 255.0f);
            for (int e = 0; e < 2; ++e) {
                DkImageView view;
                DkRasterizerState raster;
                DkDepthStencilState depth;
                DkColorState color;
                DkBlendState blend;
                DkColorWriteState write;
                DkViewport viewport;
                DkScissor scissor;
                const DkShader *quad_sh[2] = {&nx.quad_vert, &nx.quad_frag};
                const DkBufExtents quad_in[3] = {
                    {fixed_gpu + AT_DESC + (DkGpuAddr)e * DESC_ROOM,
                     (QUAD_AT + QUAD_HEAD + quads_made[e] * QUAD_WORDS) * 4u},
                    hd,
                    {fixed_gpu + nx.area_at[e != 0 ? BBGEXT : ABGEXT], area_bytes(e != 0 ? BBGEXT : ABGEXT)},
                };
                const DkVtxAttribState attrib = {0, 0, 0, DkVtxAttribSize_4x32, DkVtxAttribType_Float, 0};
                const DkVtxBufferState vbuf = {16, 0};
                const DkBufExtents cover = {fixed_gpu + AT_COVER, 0x100};
                DkImageView const *targets[1];
                const uint32_t n = (uint32_t)(text ? text_n : scale);
                if (!(dispatch & (1u << e)) || (quads_made[e] == 0u && !text)) { /* gl2d too: write_desc took these out of its desc */
                    continue;
                }
                dkImageViewDefaults(&view, text ? &nx.text[e] : &nx.out[e]);
                targets[0] = &view;
                dkCmdBufBindRenderTargets(nx.cmdbuf, targets, 1, NULL);
                viewport.x = 0.0f;
                viewport.y = 0.0f;
                viewport.width = (float)(W * n);
                viewport.height = (float)(H * n);
                viewport.near = 0.0f;
                viewport.far = 1.0f;
                dkCmdBufSetViewports(nx.cmdbuf, 0, &viewport, 1);
                scissor.x = 0;
                scissor.y = 0;
                scissor.width = W * n;
                scissor.height = H * n;
                dkCmdBufSetScissors(nx.cmdbuf, 0, &scissor, 1);
                if (text) {
                    dkColorWriteStateDefaults(&write);
                    dkCmdBufBindColorWriteState(nx.cmdbuf, &write);
                    dkCmdBufClearColorFloat(nx.cmdbuf, 0, DkColorMask_RGBA, 0.0f, 0.0f, 0.0f, 0.0f);
                    if (quads_made[e] == 0u) {
                        continue;
                    }
                }
                dkRasterizerStateDefaults(&raster);
                raster.cullMode = DkFace_None; /* the quads wound either way: cull nothing */
                dkCmdBufBindRasterizerState(nx.cmdbuf, &raster);
                memset(&depth, 0, sizeof(depth)); /* no depth target: every test off, not the defaults' on */
                dkCmdBufBindDepthStencilState(nx.cmdbuf, &depth);
                dkColorStateDefaults(&color);
                dkColorStateSetBlendEnable(&color, 0, true);
                dkCmdBufBindColorState(nx.cmdbuf, &color);
                dkCmdBufBindShaders(nx.cmdbuf, DkStageFlag_GraphicsMask, quad_sh, 2);
                /* the vertex stage finds the quads itself (gl_VertexID); the attrib and its buffer are a
                 * dummy: a state fully bound, fetching nothing the shader looks at */
                dkCmdBufBindVtxBuffers(nx.cmdbuf, 0, quad_in, 1);
                dkCmdBufBindVtxAttribState(nx.cmdbuf, &attrib, 1);
                dkCmdBufBindVtxBufferState(nx.cmdbuf, &vbuf, 1);
                dkCmdBufBindStorageBuffers(nx.cmdbuf, DkStage_Vertex, 0, quad_in, 1);
                dkCmdBufBindStorageBuffers(nx.cmdbuf, DkStage_Fragment, 0, quad_in, 3);
                dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Fragment, 0, &cover, 1);
                /* the vertex stage's own base: the list's front, zero (the band draws read their range) */
                {
                    const DkBufExtents over_base[1] = {{fixed_gpu + AT_BAND_BASE(8), 4u}};
                    dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Vertex, 0, over_base, 1);
                }
                /* the colour's draw: K := s x colour + (1 - s) x K, the alpha byte left as it is */
                dkBlendStateDefaults(&blend);
                dkCmdBufBindBlendStates(nx.cmdbuf, 0, &blend, 1);
                dkColorWriteStateDefaults(&write);
                dkColorWriteStateSetMask(&write, 0, DkColorMask_RGB);
                dkCmdBufBindColorWriteState(nx.cmdbuf, &write);
                dkCmdBufDraw(nx.cmdbuf, DkPrimitive_Triangles, 6u * quads_made[e], 1u, 0u, 0u);
                /* the cover's draw: alpha byte := s + (1 - s) x byte, the colour channels left as they are */
                dkBlendStateSetFactors(&blend, DkBlendFactor_One, DkBlendFactor_InvSrcAlpha,
                                       text ? DkBlendFactor_One : DkBlendFactor_ConstAlpha,
                                       DkBlendFactor_InvSrcAlpha);
                dkCmdBufBindBlendStates(nx.cmdbuf, 0, &blend, 1);
                dkColorWriteStateSetMask(&write, 0, DkColorMask_A);
                dkCmdBufBindColorWriteState(nx.cmdbuf, &write);
                dkCmdBufDraw(nx.cmdbuf, DkPrimitive_Triangles, 6u * quads_made[e], 1u, 0u, 0u);
            }
            dkCmdBufBarrier(nx.cmdbuf, DkBarrier_Full, DkInvalidateFlags_Image);
        }
        for (int e = 0; e < 2; ++e) {
            if (dispatch & (1u << e)) {
                nx.text_n[e] = text ? text_n : 0; /* a reused engine keeps its text as its 2D */
            }
        }
        for (int e = 0; e < 2; ++e) {
            DkImageView view;
            if (!(dispatch & (1u << e)) || scale != 1) {
                continue; /* its copy is the reused image's already; at N only the pass reads it */
            }
            const DkImageRect rect = {0, 0, 0, W, H, 1};
            const DkCopyBuf dst = {dkMemBlockGetGpuAddr(nx.screens) + (DkGpuAddr)e * SCREEN_BYTES, 0, 0};
            dkImageViewDefaults(&view, &nx.out[e]);
            dkCmdBufCopyImageToBuffer(nx.cmdbuf, &view, &rect, &dst, 0);
        }
        if (census != NULL && once) {
            const uint32_t at = census_tick++ % CENSUS_EVERY;
            if (at < 2u) {
                census_slot = (int)at;
                census_mask[at] = 0;
                for (int e = 0; e < 2; ++e) {
                    DkImageView view;
                    if (!(dispatch & (1u << e)) || gl_done[e]) {
                        continue;
                    }
                    const DkImageRect rect = {0, 0, 0, 2 * W, H, 1};
                    const DkCopyBuf dst = {dkMemBlockGetGpuAddr(census) + (DkGpuAddr)(at * 2u + (uint32_t)e) * CENSUS_BYTES,
                                           0, 0};
                    dkImageViewDefaults(&view, &nx.pre[e]);
                    dkCmdBufCopyImageToBuffer(nx.cmdbuf, &view, &rect, &dst, 0);
                    census_mask[at] |= 1u << e;
                }
            }
        }
        dkCmdBufBarrier(nx.cmdbuf, DkBarrier_Full, DkInvalidateFlags_L2Cache);
        dkCmdBufReportCounter(nx.cmdbuf, DkCounter_Timestamp,
                              dkMemBlockGetGpuAddr(nx.screens) + 2 * SCREEN_BYTES + 16u);
        dkCmdBufReportCounter(nx.cmdbuf, DkCounter_Timestamp, step_gpu(STEP_ENDED));
    }
    {
        /* gpu_overlap: the last picture, still drawing, reads the images this writes -- the GPU waits it */
        DkFence *const picture = (DkFence *)khdays_overlap_fence();
        if (picture != NULL) {
            dkQueueWaitFence(nx.queue, picture);
        }
    }
    steps_clear();
    khdays_ww_step("2D recorded"); /* what follows is the hand-over alone (24 Dec: 299 ms in the two together) */
    dkQueueSubmitCommands(nx.queue, dkCmdBufFinishList(nx.cmdbuf));
    dkQueueSignalFence(nx.queue, &nx.fence, true);
    dkQueueFlush(nx.queue);
    /* RASTER2DPROBE (settings.ini raster2d_probe): the slim tile shader's micro-benchmark, its
     * OWN list on this queue, submitted after the fence signal -- the frame's wait never covers
     * it (STUDY-2D-RASTER's step 1: never hold the frame). Its tail resumes this compose's own
     * descriptor sets and viewport (persistent state), so the next list starts as before. */
    if (khdays_switch_settings()->raster2d_probe) {
        khdays_raster2d_probe_record(nx.device, nx.queue, fixed_gpu + AT_DESCRIPTORS, IMAGES + 1u,
                                     fixed_gpu + AT_SAMPLERS, 1u, (uint32_t)(W * scale),
                                     (uint32_t)(H * scale));
    }
    return 1;
}

const DkImage *khdays_compose2d_nx_image(int e)
{
    return nx.state > 0 && (e == 0 || e == 1) ? &nx.out[e] : NULL;
}

DkFence *khdays_compose2d_nx_fence(void)
{
    return nx.state > 0 && nx.pending && nx.dispatched != 0 ? &nx.fence : NULL;
}

/* hd_2d_dump: one image out of the GPU into the staging (the copy engine de-swizzles the block layout),
 * then onto the card as a 24-bit BMP. The copy is its own small list, in a slice of its own (AT_DUMPCMD):
 * the compose's list at AT_CMD is left as the GPU read it, so the frame a fault killed goes to the card
 * whole (queue_died). It goes through the dump's own queue, for
 * the compose's channel can already have died at this frame (a fault mid-compose; submitting to the dead
 * queue is what aborts the game), and a live channel still reads the images. The card's write is the
 * writer thread's (dump_write below), never this one's. */
static int dump_copy(const DkImage *image, const DkImageRect *rect)
{
    DkImageView view;
    DkCopyBuf dst = {dkMemBlockGetGpuAddr(nx.dump), 0, 0};
    DkFence fence;

    if (dkQueueIsInErrorState(nx.dump_queue)) {
        log_present("gpu2d dump: its own queue is in deko3d's error state; no more");
        dump_done = 1;
        return 0;
    }
    dkImageViewDefaults(&view, image);
    dkCmdBufClear(nx.dump_cmdbuf);
    dkCmdBufAddMemory(nx.dump_cmdbuf, nx.fixed, AT_DUMPCMD, DUMP_CMD_BYTES);
    dkCmdBufCopyImageToBuffer(nx.dump_cmdbuf, &view, rect, &dst, 0);
    dkCmdBufBarrier(nx.dump_cmdbuf, DkBarrier_Full, DkInvalidateFlags_L2Cache);
    dkQueueSubmitCommands(nx.dump_queue, dkCmdBufFinishList(nx.dump_cmdbuf));
    dkQueueSignalFence(nx.dump_queue, &fence, true);
    dkQueueFlush(nx.dump_queue);
    if (dkFenceWait(&fence, 2000000000ll) != DkResult_Success) {
        log_present("gpu2d dump: the copy would not finish; no more");
        dump_done = 1;
        return 0;
    }
    return 1;
}

/* An RGBA8 image (the rows top-down) as a BMP into logs/: 24-bit, the rows bottom-up, padded. The whole
 * file in ONE write: a row at a time (385 calls for a 512 x 384 picture) the card took seconds per file
 * and twice stopped for good in the middle of one, the same second every log of the game stopped (29 Nov,
 * 19:10 and 19:36) -- on the present thread the first time, on the writer thread the second, so it is the
 * card's write that stalls, and takes the game's own card traffic with it. */
static void dump_bmp(const char *name, uint32_t w, uint32_t h, const uint8_t *from)
{
    char path[96];
    FILE *f;

    snprintf(path, sizeof(path), "sdmc:/switch/khdays/logs/%s", name);
    f = fopen(path, "wb");
    if (f == NULL) {
        log_present("gpu2d dump: %s would not open", name);
        return;
    }
    {
        const uint32_t row = (w * 3u + 3u) & ~3u;
        const size_t size = 54u + (size_t)row * h;
        uint8_t *const file = (uint8_t *)malloc(size);
        uint32_t word, y;

        if (file == NULL) {
            fclose(f);
            return;
        }
        memset(file, 0, 54);
        file[0] = 'B';
        file[1] = 'M';
        file[10] = 54; /* the pixel array's offset */
        file[14] = 40; /* the info header's size */
        file[26] = 1;  /* the planes */
        file[28] = 24; /* the bits a pixel */
        word = 54u + row * h;
        memcpy(file + 2, &word, 4);  /* the file's size */
        word = w;
        memcpy(file + 18, &word, 4); /* the width */
        word = h;
        memcpy(file + 22, &word, 4); /* the height, positive: the rows bottom-up */
        word = row * h;
        memcpy(file + 34, &word, 4); /* the pixel array's size */
        for (y = h; y-- > 0;) {
            const uint8_t *src = from + (size_t)y * w * 4u;
            uint8_t *dst = file + 54u + (size_t)(h - 1u - y) * row; /* the picture's row y, bottom-up */
            uint32_t x;

            for (x = 0; x < w; ++x, src += 4) {
                *dst++ = src[2]; /* B */
                *dst++ = src[1]; /* G */
                *dst++ = src[0]; /* R */
            }
            memset(dst, 0, row - w * 3u); /* the row's padding */
        }
        if (fwrite(file, 1, size, f) != size) {
            log_present("gpu2d dump: %s written short", name);
        }
        free(file);
    }
    fclose(f);
}

/* A file's own bytes, in one write (as dump_bmp's): the command list the compose's channel was reading
 * when a fault killed it. It goes to the card before the frame's pictures, so it is there whatever the
 * card does with those. */
static void dump_raw(const char *name, size_t bytes, const uint8_t *from)
{
    char path[96];
    FILE *f;

    snprintf(path, sizeof(path), "sdmc:/switch/khdays/logs/%s", name);
    f = fopen(path, "wb");
    if (f == NULL) {
        log_present("gpu2d dump: %s would not open", name);
        return;
    }
    if (fwrite(from, 1, bytes, f) != bytes) {
        log_present("gpu2d dump: %s written short", name);
    }
    fclose(f);
}

static void *dump_writer_main(void *unused)
{
    (void)unused;
    for (;;) {
        DumpJob *job;

        pthread_mutex_lock(&dump_lock);
        while (dump_head == NULL) {
            pthread_cond_wait(&dump_wake, &dump_lock);
        }
        job = dump_head;
        dump_head = job->next;
        if (dump_head == NULL) {
            dump_tail = NULL;
        }
        --dump_kept;
        dump_busy = 1u;
        pthread_mutex_unlock(&dump_lock);
        if (job->bytes != 0u) {
            dump_raw(job->name, job->bytes, job->pixels);
        } else {
            dump_bmp(job->name, job->w, job->h, job->pixels);
        }
        free(job);
        dump_busy = 0u;
    }
    return NULL;
}

/* Bytes handed to the writer as a copy of their own, made here: the staging's image (w x h, RGBA8), or a
 * file's own bytes (w 0). The next dump_copy rewrites the staging. */
static void dump_write_bytes(const char *name, uint32_t w, uint32_t h, size_t bytes, const uint8_t *from)
{
    DumpJob *job;
    pthread_t thread;

    if (dump_writer < 0) {
        if (w == 0u) {
            dump_raw(name, bytes, from);
        } else {
            dump_bmp(name, w, h, from);
        }
        return;
    }
    job = (DumpJob *)malloc(sizeof(DumpJob) + bytes);
    if (job == NULL) {
        log_present("gpu2d dump: %s not kept: no memory for its copy", name);
        return;
    }
    memcpy(job->pixels, from, bytes);
    job->w = w;
    job->h = h;
    job->bytes = w == 0u ? (uint32_t)bytes : 0u;
    snprintf(job->name, sizeof(job->name), "%s", name);
    job->next = NULL;
    pthread_mutex_lock(&dump_lock);
    if (dump_writer == 0) {
        dump_writer = pthread_create(&thread, NULL, dump_writer_main, NULL) == 0 ? 1 : -1;
        if (dump_writer > 0) {
            pthread_detach(thread);
        }
    }
    if (dump_writer < 0 || dump_kept >= DUMP_KEPT) {
        pthread_mutex_unlock(&dump_lock);
        log_present("gpu2d dump: %s not kept: %s", name,
                    dump_writer < 0 ? "no thread would start for the files" : "the writer has twelve images yet");
        free(job);
        return;
    }
    if (dump_tail != NULL) {
        dump_tail->next = job;
    } else {
        dump_head = job;
    }
    dump_tail = job;
    ++dump_kept;
    pthread_cond_signal(&dump_wake);
    pthread_mutex_unlock(&dump_lock);
}

/* The staging's image handed to the writer as a copy of its own. */
static void dump_write(const char *name, uint32_t w, uint32_t h)
{
    dump_write_bytes(name, w, h, (size_t)w * h * 4u, (const uint8_t *)dkMemBlockGetCpuAddr(nx.dump));
}

/* hd_2d_dump: the two composed screens, then the engines' used band blocks (their n-sized region), each
 * its own copy and file; present.log's line says the frame the files are of. */
static void dump_frame(const char *why, uint32_t n)
{
    char name[40];
    DkImageRect rect;
    int e, s;

    /* the raster path's own layer targets FIRST (the SwitchGL fault's decisive evidence, and the
     * writer's cap drops what is queued LAST): all-zero targets say not even the clear quad
     * landed; the box in one of them says the draws are right and the stack's read is the fault.
     * The sprites' and the fold's blocks can follow once the layers' verdict is in. */
    if (gl2d_dump_due) {
        for (e = 0; e < 4; ++e) {
            const DkImage *img = khdays_gl2d_target((uint32_t)e);

            rect.x = rect.y = rect.z = 0;
            rect.width = W * n;
            rect.height = H * n;
            rect.depth = 1;
            snprintf(name, sizeof(name), "dump%03u-gl2d-t%d.bmp", dump_seq, e);
            if (img != NULL && dump_copy(img, &rect) != 0) {
                dump_write(name, W * n, H * n);
            }
        }
        gl2d_dump_due = 0;
    }

    /* B2: the words the band draws and the compose read, for the offline unit-check -- and the small
     * files FIRST: the writer keeps at most DUMP_KEPT jobs, a frame makes seven of them, and what is
     * queued behind a big one is what a full queue drops (29 Nov: every pages.bin lost behind the
     * 80-112 MB hd copies). The hd itself only once until the writer has emptied everything before
     * this frame: one a scene is all the replay pairs with the descriptions. */
    {
        const uint8_t *const cpu = (const uint8_t *)dkMemBlockGetCpuAddr(nx.fixed);
        const DkMemBlock hd_block = khdays_hd_nx_block();
        const DkBufExtents hd = khdays_hd_nx_buffer();

        snprintf(name, sizeof(name), "dump%03u-params.bin", dump_seq);
        dump_write_bytes(name, 0u, 0u, (size_t)AT_DESCRIPTORS, cpu); /* the words the compose's
                                                                          * passes read, both engines'
                                                                          * pixels' then dots': the
                                                                          * `part` word's band and echo
                                                                          * bits among them (the head
                                                                          * itself is in the desc bins) */
        snprintf(name, sizeof(name), "dump%03u-pages.bin", dump_seq);
        dump_write_bytes(name, 0u, 0u, (size_t)(AT_CMD - AT_COVER), cpu + AT_COVER);
        for (e = 0; e < 2; ++e) {
            snprintf(name, sizeof(name), "dump%03u-e%d-desc.bin", dump_seq, e);
            dump_write_bytes(name, 0u, 0u,
                             (size_t)(QUAD_AT + QUAD_HEAD + (quads_made[e] + bands_made[e]) * QUAD_WORDS) * 4u,
                             cpu + AT_DESC + (size_t)e * DESC_ROOM);
        }
        /* the SwitchGL migration's Step 0 (docs/SWITCHGL_MIGRATION.md): the memories the compose
         * read this frame, byte-exact as the GPU had them -- the nine areas (the DS's tile maps,
         * tilesets, sprite graphics, palettes-banks and the VRAM display's bank) and engine A's
         * layer3d. Without them no offline renderer can reproduce out.bmp, so the offline gates
         * (tools/tests/frame_diff.c) were impossible on the old dump format. Plain CPU reads of
         * the same fixed block the desc bins come from: still this frame's, the next prepare has
         * not run. mem.bin ~1.4 MB, 3d.bin 192 KB -- both ahead of hd.bin in the writer's queue. */
        snprintf(name, sizeof(name), "dump%03u-mem.bin", dump_seq);
        dump_write_bytes(name, 0u, 0u, (size_t)(nx.fixed_bytes - (uint32_t)AT_AREAS),
                         cpu + AT_AREAS);
        snprintf(name, sizeof(name), "dump%03u-3d.bin", dump_seq);
        dump_write_bytes(name, 0u, 0u, (size_t)SCREEN_BYTES, cpu + AT_LAYER3D);
        if (dump_kept == 0u && dump_busy == 0u) { /* plain reads of the writer's own words: close
                                                   * enough for when to allow one big copy again */
            dump_hd_due = 1;
        }
        if (dump_hd_due && hd_block != NULL && hd.size != 0u) {
            snprintf(name, sizeof(name), "dump%03u-hd.bin", dump_seq);
            dump_write_bytes(name, 0u, 0u, (size_t)hd.size, (const uint8_t *)dkMemBlockGetCpuAddr(hd_block));
            dump_hd_due = 0;
        }
    }
    for (e = 0; e < 2; ++e) {
        rect.x = rect.y = rect.z = 0;
        rect.width = W * n;
        rect.height = H * n;
        rect.depth = 1;
        if ((nx.dispatched & (1u << e)) == 0u) {
            /* this engine's image was not composed this frame (the picture's shapes read only
             * the other one, compose2d's `need`): its out image holds an EARLIER frame's
             * picture, not a reference this frame's desc and memory can reproduce -- the
             * 12:05 capture's e1 "white dialog" was exactly that, judged a 99 % mismatch
             * against a desc whose memory was empty. The desc and the memories still dump
             * (the layer gates need no out.bmp); the harness says "not composed, skipped"
             * when an engine's out.bmp is missing. */
            continue;
        }
        snprintf(name, sizeof(name), "dump%03u-e%d-out.bmp", dump_seq, e);
        if (dump_copy(&nx.out[e], &rect) != 0) {
            dump_write(name, W * n, H * n);
        }
    }
    for (e = 0; e < 2; ++e) {
        if (!band_used[e]) {
            continue;
        }
        for (s = 0; s < 4; ++s) {
            if (band_count[e][s] == 0u) {
                continue;
            }
            /* B2: the block's content is only its head's rectangle -- band_rect_word[e][s] are
             * exactly those words (the clear's uniform, the compose's guard, the block's y0
             * already folded in), and the bands draw low in the block: the copy must be of that
             * rectangle and not of the block's top-left n-sized region, which every past dump
             * took -- rows the content never touched, so the whole "banded content invisible"
             * chase went on over dumps that showed an empty region by construction */
            rect.x = band_rect_word[e][s][0];
            rect.y = band_rect_word[e][s][1];
            rect.z = 0;
            rect.width = band_rect_word[e][s][2] - band_rect_word[e][s][0];
            rect.height = band_rect_word[e][s][3] - band_rect_word[e][s][1];
            rect.depth = 1;
            snprintf(name, sizeof(name), "dump%03u-e%d-s%d-band.bmp", dump_seq, e, s);
            if (dump_copy(&nx.bands, &rect) != 0) {
                dump_write(name, rect.width, rect.height);
            }
        }
    }
    for (e = 0; e < 2; ++e) {
        if (band_used[e]) {
            log_present("gpu2d dump %u: e%d band starts %u %u %u %u, counts %u %u %u %u", dump_seq, e,
                        band_start[e][0], band_start[e][1], band_start[e][2], band_start[e][3],
                        band_count[e][0], band_count[e][1], band_count[e][2], band_count[e][3]);
        }
    }
    log_present("gpu2d dump %u (%s): the composed screens and the used band blocks at %ux, the "
                "descriptions with the records (e0 %u+%u, e1 %u+%u), the memory areas and the "
                "layer3d and the texels into logs/, the "
                "files dump%03u-*", dump_seq, why, n, quads_made[0], bands_made[0], quads_made[1],
                bands_made[1], dump_seq);
    ++dump_seq;
}

/* deko3d's queue in its error state: a fault (or a submit that failed for good) killed the compose's
 * channel. The fault frame's own fence gave no sign -- Queue::checkError releases the waiters itself --
 * and the next submit or flush on the queue is what aborts the game (0x367: the 18:41 and 18:49 deaths).
 * From here nothing is handed to it: the frame's images go to the card first when hd_2d_dump is on (the
 * dump's own channel still reads them), then the CPU composes. */
static void queue_died(void)
{
    {
        /* the shape of the compose the channel died on, said whatever hd_2d_dump says (the card's
           three field deaths of 3 Dec left no dump to read): which engines the raster path took,
           the frame's element counts, the raster's own draws */
        char what[128];
        khdays_gl2d_describe(what, sizeof(what));
        /* last_gl is gl2d's alone: raster2d's own engines are r2d_mask_last (the 21 Dec shop fault read "no engine" here
         * while the raster had drawn engine 1 in every compose since the last mask line) */
        log_present("gpu2d: the faulted compose: the gl2d path took %s; raster2d drew engines mask %u (%u quads-draws this submit); elements e0 %u, e1 %u; %s",
                    last_gl == 3u ? "e0 and e1" : last_gl == 1u ? "e0" : last_gl == 2u ? "e1" : "no engine",
                    r2d_mask_last, (unsigned)r2d_drawn_submit,
                    (unsigned)last_elements[0], (unsigned)last_elements[1], what);
    }
    {
        /* where the list stopped: the steps the GPU got past (the raster's only when it drew that engine) */
        const uint64_t *const at = steps_cpu();
        armDCacheFlush((void *)at, STEPS * 16u);
        log_present("gpu2d: the faulted compose got past: its start %d, the raster's engine A %d, engine B %d, its end %d (the raster drew mask %u)",
                    at[2 * STEP_BEGAN + 1] != 0u, at[2 * STEP_RASTER_A + 1] != 0u, at[2 * STEP_RASTER_B + 1] != 0u,
                    at[2 * STEP_ENDED + 1] != 0u, r2d_mask_last);
    }
    {
        /* the fault map's image half: a texture read faults at its descriptor's address (Maxwell's TIC: word 1 the
         * low 32 bits, word 2's low 16 the high ones), so each of the compose's descriptors and images is said */
        const uint32_t *tic = (const uint32_t *)((const uint8_t *)dkMemBlockGetCpuAddr(nx.fixed) + AT_DESCRIPTORS);
        const DkImage *image[IMAGES + 3] = {&nx.dummy, &nx.out[0], &nx.out[1], &nx.pre[0], &nx.pre[1],
                                            &nx.bands, &nx.scroll, &nx.text[0], &nx.text[1]};
        for (int i = 0; i <= IMAGES; ++i, tic += 8) {
            log_present("gpu2d: fault map: descriptor %d at 0x%02x%08x (words %08x %08x %08x %08x)", i,
                        (unsigned)(tic[2] & 0xffffu), (unsigned)tic[1], (unsigned)tic[0], (unsigned)tic[1],
                        (unsigned)tic[2], (unsigned)tic[3]);
        }
        for (int i = 0; i < IMAGES + 3; ++i) {
            log_present("gpu2d: fault map: image %d at 0x%010llx", i,
                        (unsigned long long)dkImageGetGpuAddr(image[i]));
        }
    }
    if (nx.dump != NULL && dump_done == 0u) {
        /* the list the channel was reading when it faulted, the first file of all (64 KB, one write): its
         * words say which command carried the fault -- 29 Nov's was a method error in a constant buffer's
         * address (stderr: [b197:8e2] = 0x07ab098c), and no bind in this file builds such an address */
        char name[40];

        snprintf(name, sizeof(name), "dump%03u-cmd.bin", dump_seq);
        dump_write_bytes(name, 0u, 0u, CMD_BYTES, (const uint8_t *)dkMemBlockGetCpuAddr(nx.fixed) + AT_CMD);
        dump_frame("the compose's queue failed", (uint32_t)(nx.scale > 0 ? nx.scale : 1));
    }
    give_up("the GPU's queue is in deko3d's error state (a fault; nothing more is handed to it)");
}

/* hd_2d_drop: a 2D at N over DROP_MS three frames running (or DROP_ONCE_MS once) is composed at 1x until the
 * scene is light again: its 1x time times what N cost it then (the first 1x frame's ratio, at most N squared:
 * the dots pass does not grow with N) stays under RECOVER_MS for quiet_needed frames running; each drop doubles
 * quiet_needed (up to 16x), so a scene on the edge cannot flap. */
#define DROP_MS 20.0
#define DROP_ONCE_MS 50.0
#define DROP_RECOVER_MS 16.0
#define DROP_QUIET 60
static struct {
    int slow, slow_frames, quiet, trips, scale, need_ratio;
    double at_n, ratio;
} drop;

static void drop_watch(double ms, int scale)
{
    if (!khdays_switch_settings()->hd_2d_drop) {
        drop.slow = 0;
        return;
    }
    if (!drop.slow && scale > 1) {
        drop.slow_frames = ms > DROP_MS ? drop.slow_frames + 1 : 0;
        if (ms > DROP_ONCE_MS || drop.slow_frames >= 3) {
            drop.slow = 1;
            drop.slow_frames = 0;
            drop.quiet = 0;
            drop.scale = scale;
            drop.at_n = ms;
            drop.need_ratio = 1;
            drop.trips += drop.trips < 4;
            log_present("gpu2d: the 2D at %dx took %.1f ms on the GPU: the 2D at 1x until %d quiet frames", scale, ms,
                        DROP_QUIET << (drop.trips - 1));
        }
    } else if (drop.slow && scale == 1) {
        const double most = (double)(drop.scale * drop.scale);
        if (drop.need_ratio) {
            drop.need_ratio = 0;
            drop.ratio = ms > 0.01 ? drop.at_n / ms : most;
            drop.ratio = drop.ratio < 1.0 ? 1.0 : drop.ratio > most ? most : drop.ratio;
        }
        const double predicted = ms * drop.ratio;
        drop.quiet = predicted < DROP_RECOVER_MS ? drop.quiet + 1 : 0;
        if (drop.quiet >= (DROP_QUIET << (drop.trips - 1))) {
            drop.slow = 0;
            log_present("gpu2d: the 2D back at %dx (1x took %.2f ms, x%.1f: %.1f predicted, %d quiet frames)",
                        drop.scale, ms, drop.ratio, predicted, drop.quiet);
        }
    }
}

/* gpu2d_slice (TAIL2D): a half-composed 2D is in flight -- this frame's picture is held (the last
 * complete one stays shown) until the slice completes it. Read after khdays_compose2d_nx_submit: 1
 * hold the picture (skip its pass and the present), 0 today's frame. */
int khdays_compose2d_nx_slice_hold(void)
{
    return slice_flight[0] != 0 || slice_flight[1] != 0;
}

int khdays_compose2d_nx_wait(uint32_t *out_a, uint32_t *out_b)
{
    const uint8_t *screens;
    if (nx.state < 0 || !nx.pending) {
        return 0;
    }
    nx.pending = 0;
    if (nx.dispatched != 0 && dkFenceWait(&nx.fence, WAIT_NS) != DkResult_Success &&
        dkFenceWait(&nx.fence, 2000000000ll) != DkResult_Success) {
        /* the GPU busy (a slow 3D before it) ends in the grace; one that hung does not */
        give_up("the GPU did not finish the 2D in 2 seconds (hung)");
        return 0;
    }
    if (nx.dispatched != 0 && dkQueueIsInErrorState(nx.queue)) {
        queue_died(); /* a fault's queue: the fence deko3d released is not the GPU's work finished */
        return 0;
    }
    /* RASTER2DPROBE: the probe's stamps, read here a frame or more after its list ran -- no CPU
     * wait for them ever (a not-yet-written pair is simply read again at the next wait) */
    if (khdays_switch_settings()->raster2d_probe) {
        khdays_raster2d_probe_collect();
    }
    if (census_slot >= 0) {
        const int at = census_slot;
        uint8_t *const base = (uint8_t *)dkMemBlockGetCpuAddr(census);
        census_slot = -1;
        armDCacheFlush(base, 4u * CENSUS_BYTES);
        for (int e = 0; e < 2; ++e) {
            if (!(census_mask[at] & (1u << e))) {
                continue;
            }
            const uint32_t *now = (const uint32_t *)(base + (size_t)(at * 2 + e) * CENSUS_BYTES);
            const uint32_t *was =
                at == 1 && (census_mask[0] & (1u << e)) ? (const uint32_t *)(base + (size_t)e * CENSUS_BYTES) : NULL;
            for (uint32_t i = 0; i < W * H; ++i) {
                const uint32_t v = now[2u * i];
                if (v & 4u) {
                    ++census_sum[e][CEN_KEPT];
                } else if ((v & 3u) == 1u) {
                    ++census_sum[e][CEN_SAME];
                } else if ((v & 3u) == 2u) {
                    ++census_sum[e][CEN_NOTHING];
                } else {
                    ++census_sum[e][CEN_EACH];
                    census_sum[e][CEN_EACH_UNCHANGED] +=
                        was != NULL && (was[2u * i] & ~4u) == v && was[2u * i + 1u] == now[2u * i + 1u];
                }
            }
            ++census_frames[e];
            census_pairs[e] += was != NULL;
        }
    }
    if (nx.dump != NULL && nx.dispatched != 0 && dump_done == 0u) {
        /* hd_2d_dump: a scene's first banded frame and a compose far over budget leave their images on
         * the card, the bands' misbehaviour looked at instead of guessed at */
        const uint8_t *const scr = (const uint8_t *)dkMemBlockGetCpuAddr(nx.screens);
        const uint64_t *const stamp = (const uint64_t *)(scr + 2 * SCREEN_BYTES);
        double ms;
        int first_band = 0, e;

        armDCacheFlush((void *)stamp, 48u);
        ms = stamp[3] > stamp[1] ? (double)(stamp[3] - stamp[1]) / 614400.0 : 0.0;
        for (e = 0; e < 2; ++e) {
            if (band_used[e] > band_was[e]) {
                first_band = 1;
            }
            band_was[e] = band_used[e];
        }
        if (dump_seq >= 64u) {
            dump_done = 1;
            log_present("gpu2d dump: the cap of 64 dumps reached; no more files");
        } else if (first_band) {
            dump_gap = 0;
            dump_frame("a scene's first banded frame", (uint32_t)(nx.scale > 0 ? nx.scale : 1));
        } else if (khdays_switch_settings()->hd_2d_dump == 2) {
            /* the capture mode (the SwitchGL migration's Step 0): one frame every 150 composes
             * whatever the game is showing, its inputs and its reference for the offline
             * frame-diff harness (tools/tests/frame_diff.c). ONLY when the writer is idle, so the
             * whole frame's ~9 jobs (params, pages, descs, mem, 3d, hd, the two out BMPs) queue
             * ahead of nothing and none is dropped -- the 04:07 capture lost every 3d.bin to the
             * writer's cap, with the >50 ms trigger raining a dump every few composes (quads and
             * once off make the composes heavy) and the queue never draining. That trigger stays
             * for the play modes only; here it is off. 150, not 900: with the capture levers on,
             * the composes run ~50-80 ms and the field presents at only a few a second, so 900
             * was 3-4 MINUTES a dump -- the 11:57 session reached it exactly as it ended, and
             * not one dump fired. 150 is 10-35 s at that rate, ~5 s in a menu. */
            if (dump_gap >= 150u && dump_kept == 0u && dump_busy == 0u) {
                dump_gap = 0;
                dump_frame("the capture mode's sample", (uint32_t)(nx.scale > 0 ? nx.scale : 1));
            } else {
                ++dump_gap;
            }
        } else if (ms > 50.0 && (dump_gap >= 8u || ms > 200.0)) {
            char why[40];

            dump_gap = 0;
            snprintf(why, sizeof(why), "a %.1f ms compose", ms);
            dump_frame(why, (uint32_t)(nx.scale > 0 ? nx.scale : 1));
        } else {
            ++dump_gap;
        }
    }
    if (out_a != NULL && out_b != NULL && nx.scale != 1) {
        return 0; /* composed at N for the HD picture: no DS-sized copy */
    }
    screens = (const uint8_t *)dkMemBlockGetCpuAddr(nx.screens);
    armDCacheFlush((void *)screens, 2 * SCREEN_BYTES + 176u); /* the frame's three reports, gpu2d_dirty's eight */
    if (out_a != NULL && out_b != NULL) {
        memcpy(out_a, screens, SCREEN_BYTES);
        memcpy(out_b, screens + SCREEN_BYTES, SCREEN_BYTES);
    }
    if (nx.dispatched != 0) {
        const uint64_t *own = (const uint64_t *)(screens + 2 * SCREEN_BYTES);
        drop_watch((double)(own[3] - own[1]) / 614400.0, nx.scale);
    }
    if (nx.dispatched != 0) {
        /* the GPU's own time for both engines (reports are {value, timestamp}, 614.4 MHz ticks) */
        /* apart at 1x and at N: the HD 2D's own cost (hd_2d) not hidden in the in-game 1x frames' */
        static uint64_t ticks[2], dots;
        static uint32_t composed, at_n, dotted;
        const uint64_t *stamp = (const uint64_t *)(screens + 2 * SCREEN_BYTES);
        ticks[nx.scale > 1] += stamp[3] - stamp[1];
        {
            /* RASTER2D: this compose submit's GPU ms, apart by whether the raster drew an engine of it */
            const int drew = r2d_drawn_submit != 0u;
            r2d_ms[drew] += stamp[3] > stamp[1] ? (double)(stamp[3] - stamp[1]) / 614400.0 : 0.0;
            ++r2d_n[drew];
        }
        {
            /* SPIKE2D: this submit's own time sorts its inputs (slow over 25 ms) */
            const double ms = (double)(stamp[3] - stamp[1]) / 614400.0;
            const int g = ms > 25.0;
            double *const v = sk_sum[g];
            v[0] += ms;
            for (int e = 0; e < 2; ++e) {
                if ((nx.dispatched >> e) & 1u) {
                    v[1] += 1.0;
                    v[2 + e] += sk_now.el[e];
                    v[4] += sk_now.q[e];
                    v[5] += sk_now.b[e];
                    v[6] += ((nx.kind_bits >> (4 + 2 * e)) & 3u) != 0u;
                }
            }
            v[7] += (double)sk_now.filled / 1048576.0;
            ++sk_n[g];
            if (ms > sk_worst) {
                sk_worst = ms;
            }
            if (sk_n[0] + sk_n[1] >= 300u) {
                const double n0 = sk_n[0] ? sk_n[0] : 1, n1 = sk_n[1] ? sk_n[1] : 1;
                log_present("2d spikes: %u slow composes (over 25 ms) of %u, worst %.1f ms; means slow vs normal: ms "
                            "%.1f/%.1f, engines %.2f/%.2f, A elements %.1f/%.1f, B elements %.1f/%.1f, quads %.1f/%.1f, "
                            "bands %.1f/%.1f, bounded %.2f/%.2f, HD MB uploaded %.2f/%.2f",
                            sk_n[1], sk_n[0] + sk_n[1], sk_worst, sk_sum[1][0] / n1, sk_sum[0][0] / n0,
                            sk_sum[1][1] / n1, sk_sum[0][1] / n0, sk_sum[1][2] / n1, sk_sum[0][2] / n0,
                            sk_sum[1][3] / n1, sk_sum[0][3] / n0, sk_sum[1][4] / n1, sk_sum[0][4] / n0,
                            sk_sum[1][5] / n1, sk_sum[0][5] / n0, sk_sum[1][6] / n1, sk_sum[0][6] / n0,
                            sk_sum[1][7] / n1, sk_sum[0][7] / n0);
                memset(sk_sum, 0, sizeof(sk_sum));
                sk_n[0] = sk_n[1] = 0u;
                sk_worst = 0.0;
            }
        }
        at_n += nx.scale > 1;
        if (nx.scale > 1 && stamp[5] > stamp[1] && stamp[5] < stamp[3]) {
            dots += stamp[5] - stamp[1]; /* hd_2d_once's first pass, its DS dots */
            ++dotted;
        }
        /* gpu2d_dirty: the kinds' own times (its eight reports past the frame's three): each engine's dots
         * and pixels pass apart, a rect compose (report 3 + step * 4 + e * 2) from a whole one and from
         * whole3d's (kind bits 4 + 2e: 0 whole, 1 rect, 2 rect over a changed 3D) */
        static uint64_t kt[2][2][3];
        static uint32_t kn[2][2][3];
        for (int e = 0; e < 2; ++e) {
            for (int step = 0; step < 2; ++step) {
                const uint32_t ran = (nx.kind_bits >> (2 * e + step)) & 1u;
                const uint32_t kind = (nx.kind_bits >> (4 + 2 * e)) & 3u;
                const uint64_t *const rs = &stamp[6 + step * 8 + e * 4]; /* its start's {value, timestamp} */
                if (ran != 0u && kind < 3u && rs[3] > rs[1]) {
                    kt[e][step][kind] += rs[3] - rs[1];
                    ++kn[e][step][kind];
                }
            }
        }
        if (++composed == 300) {
            khdays_switch_sys_log_clocks();
            /* which gpu2d_split mode this 300-compose window ran: the ab levers turn only at this
             * same boundary (lever_turn below, after this log), so every number above came from one
             * mode -- ab windows read "on" or "off" and can be compared pair by pair */
            log_present("gpu2d: the GPU's own time %.2f ms each at 1x (%u), %.2f at Nx (%u, the last at %dx): its dots "
                        "pass %.2f, its pixels pass the rest (%u timed), gpu2d_split %s, gpu2d_screen_rows %s, "
                        "gpu2d_hoists %s, gpu2d_empty %s",
                        composed > at_n ? (double)ticks[0] / 614400.0 / (double)(composed - at_n) : 0.0,
                        composed - at_n, at_n != 0 ? (double)ticks[1] / 614400.0 / (double)at_n : 0.0, at_n,
                        nx.scale, dotted != 0 ? (double)dots / 614400.0 / (double)dotted : 0.0, dotted,
                        gpu2d_split_on() ? "on" : "off", screen_rows_on() ? "on" : "off",
                        gpu2d_hoists_on() ? "on" : "off", nx.psplit_empty && gpu2d_empty_on() ? "on" : "off");
            /* PARTIAL2D step 3: engine B's one-screen window (the log's one pieces line) */
            if (b_win_composes != 0u) {
                log_present("gpu2d_partial pieces: engine B window %u composes (%u whole window, %u "
                            "forced by a window change), mean %.1f rects, mean %.0f%% of screen",
                            b_win_composes, b_win_whole, b_win_forced,
                            (double)b_win_rects / (double)b_win_composes,
                            100.0 * (double)b_win_dots / (double)b_win_composes / (double)(W * H));
                b_win_composes = b_win_whole = b_win_forced = 0;
                b_win_rects = b_win_dots = 0;
            }
            if (khdays_switch_settings()->gpu2d_shown != 0 && shown_bounded + shown_whole[0] + shown_whole[1] +
                    shown_whole[2] + shown_whole[3] + shown_whole[4] != 0u) {
                log_present("gpu2d_shown: engine B bounded %u (%u kept the last window, %u as a bounding box), "
                            "mean %.0f%% of screen; whole: %u by the guess/non-frame call, %u scene, %u unusable "
                            "shape, %u no shape reads B, %u most of the screen; %u engine B composes ran in a window, %u of them "
                            "forced whole-window by a change",
                            shown_bounded, shown_kept, shown_bbox,
                            shown_bounded != 0u ? 100.0 * (double)shown_tiles * 64.0 / (double)shown_bounded /
                                                      (double)(W * H)
                                                : 0.0,
                            shown_whole[SHOWN_WHY_ARG], shown_whole[SHOWN_WHY_SCENE], shown_whole[SHOWN_WHY_UNSURE],
                            shown_whole[SHOWN_WHY_NONE], shown_whole[SHOWN_WHY_MOST], shown_composed, shown_forced);
                shown_bounded = shown_kept = shown_tiles = shown_bbox = shown_composed = shown_forced = 0;
                memset(shown_whole, 0, sizeof(shown_whole));
            }
            if (khdays_switch_settings()->gpu2d_dirty) {
                /* gpu2d_dirty's own: this window's mode (the ab turns at the boundary below, so every
                 * partial compose above ran in one mode) and what its rectangles covered. The counts by
                 * the state the compose read: the "with it off" one is the leak detector, it must be 0 */
                const uint32_t parts = gpu_dirty_on_n + gpu_dirty_off_n;
                log_present("gpu2d_dirty ab: %s, %u partial composes (%u with the lever on, %u with it off), "
                            "mean rect %.0f%% of screen",
                            gpu2d_dirty_on() ? "on" : "off", parts, gpu_dirty_on_n, gpu_dirty_off_n,
                            parts != 0u ? 100.0 * (double)gpu_dirty_area / (double)parts / (double)(W * H)
                                        : 0.0);
                /* PARTIAL2D step 0: why a pictures-only compose took no bounded partial (each refused
                 * compose per standing reason) */
                log_present("gpu2d_dirty refused: quads present %u, bands %u, rect over 60%% %u, empty rect %u, "
                            "tiles' picture %u, held %u, lever off %u, other %u",
                            gpu_refused[REF_QUADS], gpu_refused[REF_BANDS], gpu_refused[REF_OVER60],
                            gpu_refused[REF_EMPTY], gpu_refused[REF_TILES], gpu_refused[REF_HELD],
                            gpu_refused[REF_LEVER], gpu_refused[REF_OTHER]);
                for (int e = 0; e < 2; ++e) {
                    /* where the window's GPU time went: the engine's own dots and pixels pass, a rect
                     * compose (its dispatch over the rectangle alone) from a whole one and from
                     * whole3d's (the rect over a changed 3D layer) */
                    log_present("gpu2d_dirty times, engine %c: dots full %.2f ms x%u, dots part %.2f ms x%u, "
                                "dots 3d %.2f ms x%u; pixels full %.2f ms x%u, pixels part %.2f ms x%u, "
                                "pixels 3d %.2f ms x%u",
                                'A' + e,
                                kn[e][0][0] != 0u ? (double)kt[e][0][0] / 614400.0 / (double)kn[e][0][0] : 0.0,
                                kn[e][0][0],
                                kn[e][0][1] != 0u ? (double)kt[e][0][1] / 614400.0 / (double)kn[e][0][1] : 0.0,
                                kn[e][0][1],
                                kn[e][0][2] != 0u ? (double)kt[e][0][2] / 614400.0 / (double)kn[e][0][2] : 0.0,
                                kn[e][0][2],
                                kn[e][1][0] != 0u ? (double)kt[e][1][0] / 614400.0 / (double)kn[e][1][0] : 0.0,
                                kn[e][1][0],
                                kn[e][1][1] != 0u ? (double)kt[e][1][1] / 614400.0 / (double)kn[e][1][1] : 0.0,
                                kn[e][1][1],
                                kn[e][1][2] != 0u ? (double)kt[e][1][2] / 614400.0 / (double)kn[e][1][2] : 0.0,
                                kn[e][1][2]);
                }
                gpu_dirty_on_n = gpu_dirty_off_n = gpu_dirty_area = 0u;
                memset(kt, 0, sizeof(kt));
                memset(kn, 0, sizeof(kn));
            }
            if (khdays_switch_settings()->gpu2d_dirty3d) {
                /* gpu2d_dirty3d's own: how big the 3D layer's changed rectangle ran in practice (the
                 * camera's move makes it near full: the passes run whole there, counted as such) */
                log_present("gpu2d_dirty3d: %u composes bounded by their 3D rect (%u whole), mean 3D rect "
                            "%.0f%% of screen",
                            gpu_dirty3d_n, gpu_dirty3d_whole,
                            gpu_dirty3d_n != 0u ? 100.0 * (double)gpu_dirty3d_area / (double)gpu_dirty3d_n /
                                                      (double)(W * H)
                                                : 0.0);
                gpu_dirty3d_n = gpu_dirty3d_whole = gpu_dirty3d_area = 0u;
            }
            {
                /* HITCHVRAM's census, always counted: the VRAM remaps of the last 300 frames */
                unsigned long long vs[13];
                khdays_vram_remap_stats(vs, 1);
                log_present("vram remaps: %llu (%llu banks moved), saved %llu KB, cleared %llu KB, loaded %llu KB, "
                            "left out %llu KB, %.2f ms; lazy: %llu parked round trips, materialised %llu (overlap) + "
                            "%llu (moved) + %llu (off), %llu KB actually copied, %llu KB of parked-window writes "
                            "dropped",
                            vs[0], vs[1], vs[2] / 1024, vs[3] / 1024, vs[4] / 1024, vs[5] / 1024,
                            (double)vs[6] / 1e6, vs[7], vs[8], vs[9], vs[10], vs[11] / 1024, vs[12] / 1024);
                unsigned long long us[2];
                khdays_vram_upload_stats(us, 1);
                if (us[0] != 0) {
                    log_present("vram direct: %llu texture uploads, %llu KB, no bank moved", us[0], us[1] / 1024);
                }
            }
            for (int e = 0; e < 2; ++e) {
                /* gpu2d_scroll: what this window's composes changed (the finer census, always counted),
                 * and how many the shift-and-strips took in place of the whole compose */
                log_present("gpu2d_scroll ab: %s, %u partial of %u composes (engine %c; scroll-only %u, "
                            "map/char %u, both %u, other %u)",
                            gpu2d_scroll_on() ? "on" : "off", scroll_parts[e], scroll_composes[e], 'A' + e,
                            scroll_class[e][GPU2D_SCROLL_ONLY], scroll_class[e][GPU2D_SCROLL_MAPCHAR],
                            scroll_class[e][GPU2D_SCROLL_BOTH],
                            scroll_class[e][GPU2D_SCROLL_NONE] + scroll_class[e][GPU2D_SCROLL_OTHER]);
                scroll_parts[e] = scroll_composes[e] = 0;
                for (int k = 0; k < GPU2D_SCROLL_CLASSES; ++k) {
                    scroll_class[e][k] = 0;
                }
            }
            if (khdays_switch_settings()->hd_2d_probe == 2) {
                static const char *const kinds[4] = {"real", "no elements", "no HD tiles", "no sprites"};
                log_present("gpu2d: hd_2d_probe: those %s; elements per frame: engine A %.1f, B %.1f", kinds[probe_kind()],
                            (double)element_sum[0] / 300.0, (double)element_sum[1] / 300.0);
                ++probe_turn;
            }
            if (khdays_switch_settings()->hd_2d_fast == 2 || khdays_switch_settings()->hd_2d_texcache == 2 ||
                khdays_switch_settings()->hd_2d_split == 2 || khdays_switch_settings()->hd_2d_gl == 2 ||
                khdays_switch_settings()->gpu2d_split == 2 || khdays_switch_settings()->gpu2d_screen_rows == 2 ||
                khdays_switch_settings()->gpu2d_hoists == 2 || khdays_switch_settings()->gpu2d_empty == 2 ||
                khdays_switch_settings()->gpu2d_dirty == 2 ||
                khdays_switch_settings()->gpu2d_partial == 2 || /* the ab turn must advance for this lever too */
                khdays_switch_settings()->gpu2d_partial_quads == 2 || /* PARTIALFIX's bisect three (the
                 * ab-lever lesson: without this gate the turn never advances and the windows never flip) */
                khdays_switch_settings()->gpu2d_partial_hud == 2 ||
                khdays_switch_settings()->gpu2d_partial_b == 2 ||
                khdays_switch_settings()->gpu2d_slice == 2 || /* TAIL2D's (the ab-lever lesson: without
                 * this gate the turn never advances and the windows never flip) */
                khdays_switch_settings()->file_cache == 2 || /* FILECACHE: and for this one */
                khdays_switch_settings()->decode_ahead == 2 || /* DECODE_AHEAD: and for this one */
                khdays_switch_settings()->ram_preload == 2 || /* RAM_PRELOAD: and for this one */
                khdays_switch_settings()->load_freeze == 2 || /* LOAD_FREEZE: and for this one (the ab-lever lesson) */
                khdays_switch_settings()->cpu_trim == 2 ||   /* CPU_TRIM: and for this one */
                khdays_switch_settings()->cpu2 == 2 ||       /* CPU2 part 2: and for this one */
                khdays_switch_settings()->gpu2d_sprites == 2 || /* and for SPRITES2D's (the ab-lever lesson) */
                khdays_switch_settings()->gpu2d_bgpart == 2 ||  /* and for BGPART's (the ab-lever lesson) */
                khdays_switch_settings()->gpu2d_blocky == 2 ||  /* and for BLOCKY's (the ab-lever lesson) */
                khdays_switch_settings()->hitch_io == 2 ||      /* and for HITCH_IO's (the ab-lever lesson) */
                khdays_switch_settings()->unpack_cache == 2 ||  /* and for UNPACK_CACHE's (the ab-lever lesson) */
                khdays_switch_settings()->gpu2d_shown == 2 ||   /* and for ONESCREEN's (the ab-lever lesson) */
                khdays_switch_settings()->hitch_text == 2 ||    /* and for hitch_text's (the ab-lever lesson) */
                khdays_switch_settings()->gpu3d_trim == 2 ||  /* and for CUT3D's (the ab-lever lesson) */
                khdays_switch_settings()->hd_save_list == 2 || /* and for the save list's (the ab-lever lesson) */
                khdays_switch_settings()->pic_fast == 2 ||    /* and for PIC2's (the ab-lever lesson) */
                khdays_switch_settings()->pic_slim_anim == 2 || /* and for PICSLIM's (the ab-lever lesson) */
                khdays_switch_settings()->pic_raster == 2 || /* and for PICRASTER's (the ab-lever lesson) */
                khdays_switch_settings()->picture_fast == 2 || /* and for PICFAST's (the ab-lever lesson) */
                khdays_switch_settings()->pic_full_fast == 2 || /* and for PICFULL's (the ab-lever lesson) */
                khdays_switch_settings()->pic_full_fast == 3 || /* and for its probe's (PICPROBE) */
                khdays_switch_settings()->pic_overlay == 2 || /* and for PICOVERLAY's (the ab-lever lesson) */
                khdays_switch_settings()->native3d_lean == 2 || /* and for native3d_lean's (the ab-lever lesson) */
                khdays_switch_settings()->raster2d_cells == 2 || /* and for PICDIRTY's (the ab-lever lesson) */
                khdays_switch_settings()->raster2d_keep == 2 || /* and for its keep's */
                khdays_switch_settings()->fsr3d == 2 ||       /* and for FSR3D's (the ab-lever lesson) */
                khdays_switch_settings()->fsr_mask == 2 ||    /* and for FSRMASK's (the ab-lever lesson) */
                khdays_switch_settings()->pic_piece_lean == 2 || /* and for PICPIECE's (the ab-lever lesson) */
                khdays_switch_settings()->pic_quads != 0 || /* PICQUADS: its line every 300 frames in every
                 * mode -- ab turns with the levers (the ab-lever lesson), on just logs */
                khdays_switch_settings()->ui_fixes == 2 || /* UIFIXES: the ab turn must advance for this lever too */
                khdays_switch_settings()->hitch_vram == 2 || /* HITCHVRAM: and for this one (the ab-lever lesson) */
                khdays_switch_settings()->gpu2d_raster == 2 || /* RASTER2D: and for this one (the ab lesson) */
                khdays_switch_settings()->raster2d == 2 ||     /* RASTER2D's single-target raster: and for this one */
                khdays_switch_settings()->gpu2d_scroll == 2) {
                if (khdays_switch_settings()->hd_2d_fast == 2 || khdays_switch_settings()->hd_2d_texcache == 2) {
                    log_present("gpu2d: hd_2d ab: those with hd_2d_fast %s, hd_2d_texcache %s; elements per "
                                "frame: engine A %.1f, B %.1f",
                                fast_on() ? "on" : "off", texcache_on() ? "on" : "off",
                                (double)element_sum[0] / 300.0, (double)element_sum[1] / 300.0);
                }
                if (khdays_switch_settings()->fsr3d == 2) {
                    khdays_fsr3d_window_say(); /* FSR3D: the window that just ran, before the flip */
                }
                if (khdays_switch_settings()->fsr_mask == 2) {
                    khdays_fsr_mask_window_say(); /* FSRMASK: the window that just ran, before the flip */
                }
                ++lever_turn; /* the ab levers' own turn (fast, texcache, split, gl, gpu2d_split): every 300
                                 composes */
                if (khdays_switch_settings()->ui_fixes == 2) {
                    /* UIFIXES: logged after the flip, so this labels the window that JUST RAN -- the
                     * reading is inverted (the new window's lever is the old window's answer) */
                    log_present("ui_fixes: the last 300 frames ran with ui_fixes %s",
                                khdays_switch_ui_fixes_on() ? "off" : "on");
                }
                if (khdays_switch_settings()->gpu2d_slice == 2) {
                    /* TAIL2D: after the flip as UIFIXES': this labels the window that JUST RAN */
                    log_present("gpu2d_slice ab: the last 300 frames ran with gpu2d_slice %s",
                                gpu2d_slice_on() ? "off" : "on");
                }
            }
            if (khdays_switch_settings()->gpu2d_slice != 0) {
                log_present("gpu2d_slice: %u slices over %u bands, %u abandoned (the picture held each "
                            "slice's first band)",
                            slice_started, slice_banded, slice_abandoned);
                slice_started = slice_banded = slice_abandoned = 0u;
            }
            if (quad_sum[QUAD_SAFE] + quad_sum[QUAD_INDEXED] + quad_sum[QUAD_SPRITE_SLOT] != 0u) {
                uint64_t all = 0;
                for (int k = 0; k < QUAD_KINDS; ++k) {
                    all += quad_sum[k];
                }
                log_present("gpu2d: quads: elements per frame %.1f: quad-safe %.1f (direct %.1f, indexed %.1f, the "
                            "fragment reads the palette); not: sprite slot %.1f, layer above %.1f, sprite above "
                            "%.1f, blend %.1f, window %.1f, brightness %.1f",
                            (double)all / 300.0, (double)(quad_sum[QUAD_SAFE] + quad_sum[QUAD_INDEXED]) / 300.0,
                            (double)quad_sum[QUAD_SAFE] / 300.0, (double)quad_sum[QUAD_INDEXED] / 300.0,
                            (double)quad_sum[QUAD_SPRITE_SLOT] / 300.0, (double)quad_sum[QUAD_LAYER_ABOVE] / 300.0,
                            (double)quad_sum[QUAD_SPRITE_ABOVE] / 300.0, (double)quad_sum[QUAD_BLEND] / 300.0,
                            (double)quad_sum[QUAD_WINDOW] / 300.0, (double)quad_sum[QUAD_BRIGHTNESS] / 300.0);
            }
            if (quads_frames != 0u) {
                log_present("gpu2d: hd_2d_quads: %.1f quads and %.1f elements kept in the compose a frame "
                            "(%u frames)",
                            quads_drawn_sum / (double)quads_frames, quads_kept_sum / (double)quads_frames, quads_frames);
                quads_drawn_sum = quads_kept_sum = 0.0;
                quads_frames = 0u;
            }
            if (band_sum != 0u) {
                log_present("gpu2d: bands: %.1f elements a frame drawn into their slots' band images, the "
                            "compose's per-dot walk of them gone (the quads' own shaders draw them, the "
                            "compose reads the bands as the layers' colours)",
                            (double)band_sum / 300.0);
                band_sum = 0;
            }
            /* RASTER2D step 1's gate census (PLAN2's line): the frames the slice would take and why
             * the rest keeps the walk -- printed whatever gpu2d_raster is set to (the gate is
             * evaluated even with the lever off). The counts are layers kept in the walk under their
             * first failing test; layers taken + the refusals = the layers the engines showed. */
            log_present("gpu2d_raster gate: frames %u, layers taken %u, refused by: elements %u, window %u, "
                        "brightness %u, blend %u, mosaic %u, sprite-priority %u, hd %u (should be 0 now), other %u",
                        r2d_frames, r2d_taken, r2d_refused[KHR2D_REF_ELEMENTS], r2d_refused[KHR2D_REF_WINDOW],
                        r2d_refused[KHR2D_REF_BRIGHTNESS], r2d_refused[KHR2D_REF_BLEND], r2d_refused[KHR2D_REF_MOSAIC],
                        r2d_refused[KHR2D_REF_SPRITE], r2d_refused[KHR2D_REF_HD], r2d_refused[KHR2D_REF_OTHER]);
            r2d_frames = r2d_taken = 0u;
            memset(r2d_refused, 0, sizeof(r2d_refused));
            /* RASTER2D (settings.ini raster2d): the window's one line -- the lever's state while it ran (before the ab flip),
             * the engine frames the raster drew and those that fell back to the compose by reason, and the compose
             * submit's GPU ms (the 2D, both engines) of the submits that drew against those that did not, so ab is
             * measurable pair by pair */
            if (khdays_switch_settings()->raster2d != 0) {
                uint32_t drawn, fell[KHR2D_FB_KINDS], fell_all = 0u;
                khdays_raster2d_counts(&drawn, fell);
                for (int k = 0; k < KHR2D_FB_KINDS; ++k) {
                    fell_all += fell[k];
                }
                log_present("raster2d: %s, %u engine frames drawn, %u fell back (%s %u, %s %u, %s %u, %s %u, %s %u, %s %u, "
                            "%s %u, %s %u, compose state %u), 2D GPU ms each: drawn %.2f (%u submits), composed %.2f (%u submits)",
                            r2d_label ? "on" : "off", drawn, fell_all + r2d_state_fell, khdays_r2d_reason_name[0], fell[0],
                            khdays_r2d_reason_name[1], fell[1], khdays_r2d_reason_name[2], fell[2],
                            khdays_r2d_reason_name[3], fell[3], khdays_r2d_reason_name[4], fell[4],
                            khdays_r2d_reason_name[5], fell[5], khdays_r2d_reason_name[6], fell[6], khdays_r2d_reason_name[7], fell[7], r2d_state_fell,
                            r2d_n[1] != 0u ? r2d_ms[1] / (double)r2d_n[1] : 0.0, r2d_n[1],
                            r2d_n[0] != 0u ? r2d_ms[0] / (double)r2d_n[0] : 0.0, r2d_n[0]);
                r2d_state_fell = 0u;
                {
                    uint32_t ec[KHR2D_EC_KINDS];
                    khdays_raster2d_engine_causes(ec);
                    log_present("raster2d: engine causes: %s %u, %s %u, %s %u, %s %u, %s %u",
                                khdays_r2d_engine_cause_name[0], ec[0], khdays_r2d_engine_cause_name[1], ec[1],
                                khdays_r2d_engine_cause_name[2], ec[2], khdays_r2d_engine_cause_name[3], ec[3],
                                khdays_r2d_engine_cause_name[4], ec[4]);
                }
                {
                    uint32_t xc[KHR2D_XC_KINDS];
                    khdays_raster2d_element_causes(xc);
                    log_present("raster2d: element causes (frames refused for elements / effect / hd, once under each): %s %u, %s %u, "
                                "%s %u, %s %u, %s %u, %s %u, %s %u, %s %u",
                                khdays_r2d_element_cause_name[0], xc[0], khdays_r2d_element_cause_name[1], xc[1],
                                khdays_r2d_element_cause_name[2], xc[2], khdays_r2d_element_cause_name[3], xc[3],
                                khdays_r2d_element_cause_name[4], xc[4], khdays_r2d_element_cause_name[5], xc[5],
                                khdays_r2d_element_cause_name[6], xc[6], khdays_r2d_element_cause_name[7], xc[7]);
                }
                {
                    uint32_t gathered, bl[KHR2D_FB_KINDS];
                    khdays_raster2d_gather_counts(&gathered, bl);
                    log_present("raster2d: the gather drew %u of them; fell back under EVERY reason: %s %u, %s %u, %s %u, %s %u, %s %u, "
                                "%s %u, %s %u, %s %u",
                                gathered, khdays_r2d_reason_name[0], bl[0], khdays_r2d_reason_name[1], bl[1], khdays_r2d_reason_name[2],
                                bl[2], khdays_r2d_reason_name[3], bl[3], khdays_r2d_reason_name[4], bl[4], khdays_r2d_reason_name[5], bl[5],
                                khdays_r2d_reason_name[6], bl[6], khdays_r2d_reason_name[7], bl[7]);
                }
                r2d_ms[0] = r2d_ms[1] = 0.0;
                r2d_n[0] = r2d_n[1] = 0u;
            }
            /* RASTER2D step 0's census (STUDY-2D-RASTER's own line): what the real frames use of the
             * design's hard features, per engine, whatever gpu2d_raster is set to -- and its own CPU
             * cost (19.2 MHz system ticks, both engines' counts summed, one window's mean a frame) */
            log_present("raster2d census: engine A: affine layers %u, bitmap layers %u, mode-1 sprites %u, "
                        "mode-2 sprites %u, blend-chain frames %u, 3d-blend frames %u, WIN0 frames %u, WIN1 frames %u, "
                        "OBJWIN frames %u, mosaic frames %u, elements by slot (bg0 %u bg1 %u bg2 %u bg3 %u "
                        "spr0 %u spr1 %u spr2 %u spr3 %u); engine B: affine layers %u, bitmap layers %u, "
                        "mode-1 sprites %u, mode-2 sprites %u, blend-chain frames %u, 3d-blend frames %u, WIN0 frames %u, "
                        "WIN1 frames %u, OBJWIN frames %u, mosaic frames %u, elements by slot (bg0 %u "
                        "bg1 %u bg2 %u bg3 %u spr0 %u spr1 %u spr2 %u spr3 %u); census cost %.1f us a frame",
                        r2c[0].affine, r2c[0].bitmap, r2c[0].spr_mode1, r2c[0].spr_mode2, r2c[0].chain,
                        r2c[0].blend3d,
                        r2c[0].windows[0], r2c[0].windows[1], r2c[0].windows[2], r2c[0].mosaic,
                        r2c[0].elements[0], r2c[0].elements[1], r2c[0].elements[2], r2c[0].elements[3],
                        r2c[0].elements[4], r2c[0].elements[5], r2c[0].elements[6], r2c[0].elements[7],
                        r2c[1].affine, r2c[1].bitmap, r2c[1].spr_mode1, r2c[1].spr_mode2, r2c[1].chain,
                        r2c[1].blend3d,
                        r2c[1].windows[0], r2c[1].windows[1], r2c[1].windows[2], r2c[1].mosaic,
                        r2c[1].elements[0], r2c[1].elements[1], r2c[1].elements[2], r2c[1].elements[3],
                        r2c[1].elements[4], r2c[1].elements[5], r2c[1].elements[6], r2c[1].elements[7],
                        r2c[0].frames != 0u ? (double)r2c_ticks / 19.2 / (double)r2c[0].frames : 0.0);
            memset(r2c, 0, sizeof(r2c));
            r2c_ticks = 0u;
            /* LAYERCACHE census (layer_census): how much of each compose a per-layer cache could reuse */
            log_present("layer census: %u composes, layers shown %u: still %u (%.0f%%), own words held %u (%.0f%%); "
                        "sprites still %u (%.0f%%); elements on %u, still %u (%.0f%%)",
                        lc_composes, lc_layers, lc_still, lc_layers ? 100.0 * lc_still / lc_layers : 0.0, lc_words,
                        lc_layers ? 100.0 * lc_words / lc_layers : 0.0, lc_sprites_still,
                        lc_composes ? 100.0 * lc_sprites_still / lc_composes : 0.0, lc_elements_on, lc_elements_still,
                        lc_elements_on ? 100.0 * lc_elements_still / lc_elements_on : 0.0);
            lc_composes = lc_layers = lc_still = lc_words = lc_sprites_still = lc_elements_still = lc_elements_on = 0u;
            if (khdays_switch_settings()->gpu2d_partial != 0) {
                /* PARTIALMISS: the bounded composes and the changed pictures nobody's rectangle covered */
                log_present("partial check: bounded composes %u, refused for an uncovered changed picture %u "
                            "(unseen %u, tile-named %u; quad-covered %u ok); culprits: "
                            "%s%u:%ux%u%s %s%u:%ux%u%s %s%u:%ux%u%s %s%u:%ux%u%s",
                            pm_bounded, pm_missed, pm_unseen, pm_tile, pm_quad,
                            pm_ids_n > 0 ? ((pm_ids[0] >> 30) & 1u ? "B" : "A") : "-", pm_ids[0] & 0x3fffffffu, pm_w[0], pm_h[0], pm_ids_n > 0 && (pm_ids[0] >> 31) ? "(tile)" : "",
                            pm_ids_n > 1 ? ((pm_ids[1] >> 30) & 1u ? "B" : "A") : "-", pm_ids[1] & 0x3fffffffu, pm_w[1], pm_h[1], pm_ids_n > 1 && (pm_ids[1] >> 31) ? "(tile)" : "",
                            pm_ids_n > 2 ? ((pm_ids[2] >> 30) & 1u ? "B" : "A") : "-", pm_ids[2] & 0x3fffffffu, pm_w[2], pm_h[2], pm_ids_n > 2 && (pm_ids[2] >> 31) ? "(tile)" : "",
                            pm_ids_n > 3 ? ((pm_ids[3] >> 30) & 1u ? "B" : "A") : "-", pm_ids[3] & 0x3fffffffu, pm_w[3], pm_h[3], pm_ids_n > 3 && (pm_ids[3] >> 31) ? "(tile)" : "");
                pm_bounded = pm_missed = pm_unseen = pm_tile = pm_quad = pm_ids_n = 0u;
                memset(pm_ids, 0, sizeof(pm_ids));
                memset(pm_w, 0, sizeof(pm_w));
                memset(pm_h, 0, sizeof(pm_h));
            }
            memset(quad_sum, 0, sizeof(quad_sum));
            element_sum[0] = element_sum[1] = 0;
            if (khdays_switch_settings()->hd_2d_ab) {
                log_present("gpu2d: hd_2d_ab: those with hd_2d_once %s, hd_2d_rows %s", once_on() ? "on" : "off",
                            rows_on() ? "on" : "off");
                ++ab_turn;
            }
            if (khdays_switch_settings()->file_cache != 0 || khdays_switch_settings()->ram_preload != 0) {
                /* FILECACHE: what the card's reads cost per file in the window that just ran
                 * (runtime/core/rom.cpp), once per 300 frames behind the setting -- and its ab
                 * label, the mode that window ran in (printed after the turn flipped: the window
                 * that just ran, gpu2d_partial's line below's rule). RAM_PRELOAD: the one call
                 * serves both levers (the sums are the window's, swapped out by the call), the
                 * label the lever that owns the kept bytes -- ram_preload when it is set */
                void khdays_rom_load_stats_log(const char *label); /* runtime/core/rom.h */
                const int ram = khdays_switch_settings()->ram_preload;
                khdays_rom_load_stats_log(ram != 0 ? (ram == 2 ? (khdays_switch_ram_preload_on() ? "off" : "on")
                                                               : "on")
                                                   : (khdays_switch_settings()->file_cache == 2
                                                          ? (khdays_switch_file_cache_on() ? "off" : "on")
                                                          : "on"));
            }
            if (khdays_switch_settings()->ram_preload == 2) {
                /* RAM_PRELOAD's ab line -- the mode the window that just ran ran in (printed after
                 * the turn flipped: the window that just ran, file_cache's idiom above) */
                log_present("ram_preload: the kept bytes %s in the window that just ran "
                            "(the primed loads answered from RAM, or read on demand)",
                            khdays_switch_ram_preload_on() ? "off" : "on");
            }
            if (khdays_switch_settings()->load_freeze != 0) {
                /* LOAD_FREEZE: what it read ahead whole, once per 300 frames behind the setting --
                 * and its ab label, the mode that window ran in (printed after the turn flipped:
                 * the window that just ran, file_cache's idiom above) */
                void khdays_load_freeze_stats_log(const char *label); /* runtime/core/rom.cpp */
                khdays_load_freeze_stats_log(khdays_switch_settings()->load_freeze == 2
                                                 ? (khdays_switch_load_freeze_on() ? "off" : "on")
                                                 : "on");
            }
            if (khdays_switch_settings()->decode_ahead != 0) {
                /* DECODE_AHEAD: what it decoded ahead in the window that just ran, once per 300
                 * frames behind the setting -- and its ab label, the mode that window ran in
                 * (printed after the turn flipped: the window that just ran, file_cache's idiom
                 * above) */
                void khdays_decode_ahead_stats_log(const char *label); /* mods/decode_ahead.h */
                khdays_decode_ahead_stats_log(khdays_switch_settings()->decode_ahead == 2
                                                  ? (khdays_switch_decode_ahead_on() ? "off" : "on")
                                                  : "on");
            }
            if (khdays_switch_settings()->hd_save_list == 2) {
                /* the save list's ab label: the window that JUST ran (this line prints after the flip
                 * above, so the helper's answer is the next window's -- the label inverts, as
                 * file_cache's line does) */
                log_present("save list: hd_save_list %s in the window that just ran (the port's list, "
                            "or the game's own lists in pages)",
                            khdays_switch_hd_save_list_on() ? "off" : "on");
            }
            if (khdays_switch_settings()->cpu_trim != 0) {
                /* CPU_TRIM: what each cut kept in the window that just ran, once per 300 frames behind
                 * the setting -- and its ab label, the mode that window ran in (printed after the turn
                 * flipped: the window that just ran, file_cache's idiom above) */
                void khdays_ui_replay_stats_log(const char *label); /* ui/elements.h */
                void khdays_split_stats_log(const char *label);     /* runtime/core/split.h */
                const char *label = khdays_switch_settings()->cpu_trim == 2
                                        ? (khdays_switch_cpu_trim_on() ? "off" : "on")
                                        : "on";
                khdays_ui_replay_stats_log(label);
                khdays_split_stats_log(label);
            }
            if (khdays_switch_settings()->cpu2 != 0) {
                /* CPU2 part 2: the mission panel mark gate's own line -- the mode the window that just
                 * ran ran in (printed after the turn flipped: the window that just ran, cpu_trim's
                 * rule above). With ab the label inverts (the helper answers for the window ahead). */
                log_present("cpu2: the mission panel's mark gate was %s in the window that just ran",
                            khdays_switch_settings()->cpu2 == 2 ? (khdays_switch_cpu2_on() ? "off" : "on") : "on");
            }
            if (khdays_switch_settings()->gpu3d_trim != 0) {
                /* CUT3D: the line (also when simply on: how many frames the skip kept) -- the mode the
                 * window that just ran ran in (printed after the turn flipped: the window that just
                 * ran, gpu2d_partial's rule above) */
                void khdays_gpu3d_trim_stats_log(const char *label); /* gpu3d_trim.h */
                khdays_gpu3d_trim_stats_log(khdays_switch_settings()->gpu3d_trim == 2
                                                ? (khdays_switch_gpu3d_trim_on() ? "off" : "on")
                                                : "on");
            }
            if (khdays_switch_settings()->pic_fast == 2) {
                /* PIC2: the ab line -- the mode the window that just ran ran in (printed after the
                 * turn flipped: the window that just ran, gpu3d_trim's rule above). The label's
                 * inversion is pic_fast.h's khdays_pic_fast_ab_says, so its truth is host-tested. */
                void khdays_onescreen_nx_fast_log(const char *label); /* onescreen_deko3d.c */
                khdays_onescreen_nx_fast_log(khdays_pic_fast_ab_says(khdays_switch_pic_fast_on()));
            }
            if (khdays_switch_settings()->pic_slim_anim == 2) {
                /* PICSLIM: the ab line -- the mode the window that just ran ran in (printed after the
                 * turn flipped: the window that just ran, pic_fast's rule above). The label's inversion
                 * is pic_fast.h's khdays_pic_fast_ab_says (the same tested truth), so the line names the
                 * window that JUST ran, never the one starting now. */
                void khdays_onescreen_nx_sanim_log(const char *label); /* onescreen_deko3d.c */
                khdays_onescreen_nx_sanim_log(khdays_pic_fast_ab_says(khdays_switch_pic_slim_anim_on()));
            }
            if (khdays_switch_settings()->pic_raster == 2) {
                /* PICRASTER: the ab line -- the mode the window that just ran ran in (printed after the
                 * turn flipped: the window that just ran, pic_fast's rule above). The label's inversion
                 * is pic_fast.h's khdays_pic_fast_ab_says (the same tested truth), so the line names the
                 * window that JUST ran, never the one starting now. */
                void khdays_onescreen_nx_raster_log(const char *label); /* onescreen_deko3d.c */
                khdays_onescreen_nx_raster_log(khdays_pic_fast_ab_says(khdays_switch_pic_raster_on()));
            }
            if (khdays_switch_settings()->pic_quads != 0) {
                /* PICQUADS: the line every 300 frames in every mode -- ab names the window that just ran
                 * (printed after the turn flipped; the label's inversion is pic_fast.h's
                 * khdays_pic_fast_ab_says, the same tested truth), on just says its own */
                void khdays_onescreen_nx_quads_log(const char *label); /* onescreen_deko3d.c */
                khdays_onescreen_nx_quads_log(khdays_switch_settings()->pic_quads == 2
                                                  ? khdays_pic_fast_ab_says(khdays_switch_pic_quads_on())
                                                  : "on");
            }
            if (khdays_switch_settings()->picture_fast == 2) {
                /* PICFAST: the ab line -- the mode the window that just ran ran in (printed after the
                 * turn flipped: the window that just ran, pic_fast's rule above; the label's inversion is
                 * pic_fast.h's khdays_pic_fast_ab_says, the same tested truth). */
                void khdays_onescreen_nx_pfast_log(const char *label); /* onescreen_deko3d.c */
                khdays_onescreen_nx_pfast_log(khdays_pic_fast_ab_says(khdays_switch_picture_fast_on()));
            }
            if (khdays_switch_settings()->pic_full_fast == 3) {
                /* PICPROBE: the window that just ran (the turn flipped already: the other binary's) */
                void khdays_onescreen_nx_pfull_log(const char *label); /* onescreen_deko3d.c */
                khdays_onescreen_nx_pfull_log(khdays_switch_pic_li_probe() == 1 ? "probe B: li by the generated binary"
                                                                                  : "probe A: li by the slim binary");
            }
            if (khdays_switch_settings()->pic_full_fast == 2) {
                /* PICFULL: the ab line -- the mode the window that just ran ran in (printed after the
                 * turn flipped: the window that just ran; the label's inversion is pic_fast.h's
                 * khdays_pic_fast_ab_says, the same tested truth). */
                void khdays_onescreen_nx_pfull_log(const char *label); /* onescreen_deko3d.c */
                khdays_onescreen_nx_pfull_log(khdays_pic_fast_ab_says(khdays_switch_pic_full_fast_on()));
            }
            if (khdays_switch_settings()->gpu2d_partial == 2) {
                /* PARTIAL2D step 5: the ab line -- the mode this window ran (the lever turns at the
                 * boundary below), the 2D's own GPU ms each (the "GPU's own time" above's measure) and
                 * how often the lever's bounded rects took the compose instead of the full grid */
                const double ms2 = at_n != 0u ? (double)ticks[1] / 614400.0 / (double)at_n
                                              : (double)ticks[0] / 614400.0 / (double)(composed - at_n);
                log_present("gpu2d_partial ab: %s, %.2f ms 2D each, partial %u of %u composes, "
                            "mean rect %.0f%% of screen",
                            gpu2d_partial_on() ? "off" : "on", /* printed after the turn flipped: the window that just ran */ ms2, ab2_partial, ab2_of,
                            ab2_partial != 0u ? 100.0 * (double)ab2_dots / (double)ab2_partial / (double)(W * H)
                                              : 0.0);
            }
            /* PARTIALFIX's bisect three: each ab line names the window that just ran (the label after
             * the turn flipped, gpu2d_partial's idiom above) and what its held-on window held back */
            if (khdays_switch_settings()->gpu2d_partial_quads == 2) {
                log_present("gpu2d_partial_quads ab: %s (the window that just ran; on = the quads' rects "
                            "held back to the whole compose)",
                            partial_quads_hold() ? "off" : "on");
            }
            if (khdays_switch_settings()->gpu2d_partial_hud == 2) {
                log_present("gpu2d_partial_hud ab: %s (the window that just ran; on = the HUD pictures' "
                            "rectangle-only part held back)",
                            partial_hud_hold() ? "off" : "on");
            }
            if (khdays_switch_settings()->gpu2d_partial_b == 2) {
                log_present("gpu2d_partial_b ab: %s (the window that just ran; on = engine B's pieces "
                            "window held back, the whole screen)",
                            partial_b_hold() ? "off" : "on");
            }
            if (khdays_switch_settings()->hitch_vram == 2) {
                khdays_hitch_vram_on = (int)(lever_turn & 1u); /* HITCHVRAM: the next window's mode */
                log_present("hitch_vram ab: %s (the window that just ran; on = lazy VRAM: banks that leave a "
                            "CPU window for a texture slot stay parked in it)",
                            khdays_hitch_vram_on ? "off" : "on");
            }
            if (khdays_switch_settings()->hitch_io != 0) {
                char line[512];
                if (khdays_save_stats_line(line, sizeof(line))) {
                    log_present("%s", line); /* the window that just ran: its mode is the line's start's below on ab */
                }
            }
            if (khdays_switch_settings()->hitch_io == 2) {
                /* ab: the queue is flushed by khdays_save_write's own sync before it goes direct, so a
                 * window turning off meets no older write still queued */
                khdays_hitch_io = (int)(lever_turn & 1u); /* the next window's: on in odd turns, as the others */
                log_present("hitch_io ab: %s (the window that just ran; on = the save's file written by the "
                            "writer thread, the scene's HD video opened behind the fade)",
                            khdays_hitch_io ? "off" : "on");
            }
            if (khdays_switch_settings()->unpack_cache != 0) {
                char line[512];
                if (khdays_unpack_stats_line(line, sizeof(line))) {
                    log_present("%s", line); /* the window that just ran (its mode is the line's own) */
                }
            }
            if (khdays_switch_settings()->unpack_cache == 2) {
                khdays_unpack_cache = (int)(lever_turn & 1u); /* the next window's: on in odd turns, as the others */
                log_present("unpack_cache ab: %s (the window that just ran; on = the unpacking of a sector seen "
                            "before answered by copying its bytes)",
                            khdays_unpack_cache ? "off" : "on");
            }
            if (khdays_switch_settings()->hitch_text == 2) {
                khdays_hitch_text = hitch_text_on(); /* the next turn's window */
                log_present("hitch_text ab: %s (the window that just ran; on = HD text tiles and font scopes "
                            "cached, the KH2 art decoded ahead)",
                            hitch_text_on() ? "off" : "on");
            }
            if (khdays_switch_settings()->gpu2d_blocky == 2) {
                khdays_ui_blocky = gpu2d_blocky_on(); /* BLOCKY: the next turn's records */
                log_present("gpu2d_blocky ab: %s (the window that just ran; on = the HUD's block pieces composed a "
                            "DS pixel once)",
                            gpu2d_blocky_on() ? "off" : "on");
            }
            if (khdays_switch_settings()->gpu2d_bgpart == 2) {
                /* BGPART step 3: the ab line -- the mode this window ran (the label after the turn
                 * flipped, gpu2d_partial's idiom: it names the window that just ran), the candidates
                 * and the bounded ones; `leaked` is the leak detector, it must stay 0 */
                log_present("gpu2d_bgpart ab: %s, bounded %u of %u composes changed the BG pages alone, "
                            "mean rect %.0f%% of screen, leaked %u",
                            gpu2d_bgpart_on() ? "off" : "on", bg_partial, bg_of,
                            bg_partial != 0u ? 100.0 * (double)bg_dots / (double)bg_partial / (double)(W * H)
                                             : 0.0,
                            bg_leak);
            }
            if (khdays_switch_settings()->gpu2d_sprites == 2) {
                /* SPRITES2D: after the flip, so it names the window that just ran; the 2D time of each
                 * window is the `gpu2d_sprites ab time` line beside the gpu frame line (onescreen_switch.c) */
                log_present("gpu2d_sprites ab: %s, bounded %u of %u composes changed the sprites alone, "
                            "mean rect %.0f%% of screen, leaked %u",
                            gpu2d_sprites_on() ? "off" : "on", spr_partial, spr_of,
                            spr_partial != 0u ? 100.0 * (double)spr_dots / (double)spr_partial / (double)(W * H)
                                              : 0.0,
                            spr_leak);
            }
            spr_of = spr_partial = spr_dots = spr_leak = 0;
            if (khdays_switch_settings()->gpu2d_shown == 2) {
                /* ONESCREEN: after the flip, so it names the window that just ran (gpu2d_bgpart's idiom) */
                log_present("gpu2d_shown ab: %s (the window that just ran), engine B bounded %u, whole %u, mean "
                            "%.0f%% of screen composed when bounded",
                            gpu2d_shown_on() ? "off" : "on", shown_ab_bounded, shown_ab_whole,
                            shown_ab_bounded != 0u ? 100.0 * (double)shown_ab_tiles * 64.0 /
                                                         (double)shown_ab_bounded / (double)(W * H)
                                                   : 0.0);
            }
            shown_ab_bounded = shown_ab_whole = shown_ab_tiles = 0;
            bg_of = bg_partial = bg_dots = bg_leak = 0; /* the next window's counts, printed or not */
            ab2_of = ab2_partial = ab2_dots = 0; /* the next window's counts, printed or not */
            for (int e = 0; e < 2; ++e) {
                static const char *const whys[WHYS] = {"reused whole",
                                                       "at a still picture",
                                                       "new shape", "only its 3D", "HD pictures",
                                                       "BG pages", "OBJ pages", "ext/VRAM pages", "HD pages",
                                                       "bands", "desc head", "desc layers", "desc windows",
                                                       "desc sprites", "desc rest"};
                char line[400];
                int at = 0;
                for (int k = 0; k < WHYS && at < (int)sizeof(line) - 40; ++k) {
                    if (why_sum[e][k] != 0u) {
                        at += snprintf(line + at, sizeof(line) - (size_t)at, "%s%s %u", at ? ", " : "", whys[k],
                                       why_sum[e][k]);
                    }
                }
                if (at != 0) {
                    log_present("gpu2d census: engine %c's composes, why not reused (first failed test): %s", 'A' + e,
                                line);
                }
                /* PARTIAL2D step 0: every failed test of each compose together -- the mask's classes
                 * (why_all), the window's top 8 combinations */
                {
                    static const char *const why_names[WHYS] = {
                        "reused whole", "still", "new shape", "3D", "HD", "BG pages", "OBJ pages", "ext/VRAM pages",
                        "HD pages", "bands", "desc head", "desc layers", "desc windows", "desc sprites",
                        "desc rest"};
                    int top_m[8];
                    uint32_t top_n[8] = {0, 0, 0, 0, 0, 0, 0, 0};
                    char line2[420];
                    int at2 = 0;
                    for (int k = 0; k < 8; ++k) {
                        top_m[k] = -1;
                    }
                    for (uint32_t m = 0; m < (1u << WHYS); ++m) {
                        const uint32_t n = why_all[e][m];
                        int k;
                        if (n == 0u) {
                            continue;
                        }
                        for (k = 0; k < 8 && n <= top_n[k]; ++k) {
                        }
                        if (k == 8) {
                            continue;
                        }
                        for (int j = 7; j > k; --j) {
                            top_n[j] = top_n[j - 1];
                            top_m[j] = top_m[j - 1];
                        }
                        top_n[k] = n;
                        top_m[k] = (int)m;
                    }
                    for (int k = 0; k < 8 && top_m[k] >= 0; ++k) {
                        char label[96];
                        int la = 0, named = 0;
                        if (top_m[k] == 0) {
                            la = snprintf(label, sizeof(label), "%s", why_names[WHY_SAME]);
                        } else {
                            label[0] = '\0';
                            for (int w = 0; w < WHYS && la < (int)sizeof(label) - 16; ++w) {
                                if ((top_m[k] >> w & 1) == 0) {
                                    continue;
                                }
                                la += snprintf(label + la, sizeof(label) - (size_t)la, "%s%s", named ? "+" : "",
                                               why_names[w]);
                                ++named;
                            }
                            if (named == 1) {
                                la += snprintf(label + la, sizeof(label) - (size_t)la, " only");
                            }
                        }
                        (void)la;
                        at2 += snprintf(line2 + at2, sizeof(line2) - (size_t)at2, "%s%s %u", at2 ? ", " : "", label,
                                        top_n[k]);
                        if (at2 >= (int)sizeof(line2) - 24) {
                            break;
                        }
                    }
                    if (at2 != 0) {
                        log_present("gpu2d census all: engine %c's every failed test counted (top combinations): %s",
                                    'A' + e, line2);
                    }
                }
                if (census_frames[e] != 0u) {
                    const double all = (double)census_frames[e] * W * H;
                    log_present("gpu2d census: engine %c's DS dots (%u frames): kept %.1f%%, once %.1f%%, nothing "
                                "%.1f%%, at each place %.1f%% (of those, the same as the compose before %.1f%%, "
                                "%u pairs)",
                                'A' + e, census_frames[e], 100.0 * (double)census_sum[e][CEN_KEPT] / all,
                                100.0 * (double)census_sum[e][CEN_SAME] / all,
                                100.0 * (double)census_sum[e][CEN_NOTHING] / all,
                                100.0 * (double)census_sum[e][CEN_EACH] / all,
                                census_sum[e][CEN_EACH] != 0u
                                    ? 100.0 * (double)census_sum[e][CEN_EACH_UNCHANGED] / (double)census_sum[e][CEN_EACH]
                                    : 0.0,
                                census_pairs[e]);
                }
                if (khdays_switch_settings()->hd_2d_reuse && reuse_frames[e] != 0u) {
                    log_present("gpu2d: hd_2d_reuse: engine %c's dots pass compared with the compose before in %u of "
                                "%u composes (each %uth composes every dot; census 'kept' = dots kept)",
                                'A' + e, reuse_sum[e], reuse_frames[e], khdays_dirty2d_full_every);
                }
                if ((khdays_switch_settings()->hd_2d_reuse || dirty_on()) && reuse_frames[e] != 0u) {
                    log_present("gpu2d: kept pixels' whole compose: engine %c %u in place of the 3D-only form, "
                                "%u at a still picture (of %u composes)",
                                'A' + e, refreshes[e], idles[e], reuse_frames[e]);
                }
                refreshes[e] = idles[e] = 0;
                reuse_sum[e] = reuse_frames[e] = 0;
                if (dirty_on() && dirty_frames[e] != 0u) {
                    const uint32_t *w = dirty_whys[e];
                    log_present("gpu2d: hd_2d_dirty: engine %c composed in part in %u of %u composes, %.0f%% of its "
                                "dots each (whole because: shape %u, head %u, tail %u, BG palette %u, other %u, "
                                "BG kind %u, place %u)",
                                'A' + e, dirty_parts[e], dirty_frames[e],
                                dirty_parts[e] != 0u ? 100.0 * (double)dirty_dots[e] / (double)dirty_parts[e] /
                                                           (double)(W * H)
                                                     : 0.0,
                                w[DIRTY2D_SHAPE], w[DIRTY2D_HEAD], w[DIRTY2D_TAIL], w[DIRTY2D_BG_PALETTE],
                                w[DIRTY2D_OTHER], w[DIRTY2D_BG_KIND], w[DIRTY2D_FLOAT]);
                }
                if (e == 1 && follow_n + follow_other[0] + follow_other[1] + follow_other[2] != 0u) {
                    char regs[160];
                    int at = 0;
                    regs[0] = 0;
                    for (uint32_t k = 0; k < KD_LAYERS + 2u && at < 130; ++k) {
                        if (head_regs[k] != 0u) {
                            at += snprintf(regs + at, sizeof(regs) - (size_t)at, " %u:%u", k, head_regs[k]);
                        }
                    }
                    log_present("gpu2d_follow %s: %u changes bounded, %u of them composed whole without it; still whole: "
                                "extended palettes or first %u, quads %u, pictures %u, a register%s", follow_on() ? "on" : "off",
                                follow_n, follow_saved, follow_other[0], follow_other[1], follow_other[2],
                                at != 0 ? regs : " 0");
                    follow_n = follow_saved = 0;
                    memset(follow_other, 0, sizeof(follow_other));
                    memset(head_regs, 0, sizeof(head_regs));
                }
                dirty_frames[e] = dirty_parts[e] = 0;
                dirty_dots[e] = 0;
                memset(dirty_whys[e], 0, sizeof(dirty_whys[e]));
            }
            memset(why_sum, 0, sizeof(why_sum));
            memset(why_all, 0, sizeof(why_all));
            memset(gpu_refused, 0, sizeof(gpu_refused));
            memset(census_sum, 0, sizeof(census_sum));
            census_frames[0] = census_frames[1] = census_pairs[0] = census_pairs[1] = 0;
            dots = 0;
            dotted = 0;
            ticks[0] = ticks[1] = 0;
            composed = 0;
            at_n = 0;
        }
    }
    return 1;
}

/* The composition waited last's own stamps: its GPU start and end (614.4 MHz ticks; 0: not composed), for
 * onescreen_switch.c's timeline of the frame's three passes. */
int khdays_compose2d_nx_slow(void)
{
    return drop.slow;
}

/* 1 when the last frame had a wanted engine's compose skipped (reuse2d reused its image). */
int khdays_compose2d_nx_reused(void)
{
    return reuse2d_last;
}

void khdays_compose2d_nx_stamp(uint64_t *start, uint64_t *end)
{
    const uint64_t *stamp =
        (const uint64_t *)((const uint8_t *)dkMemBlockGetCpuAddr(nx.screens) + 2 * SCREEN_BYTES);
    armDCacheFlush((void *)stamp, 48u);
    *start = stamp[1];
    *end = stamp[3];
}
