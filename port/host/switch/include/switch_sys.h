/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The console's own services, behind a plain C face: this is the ONLY file beside win32_shim.c
 * that includes <switch.h>, because libnx's types.h and the port's hal.h define the same names
 * with different underlying types (u64), and the two must never meet in one translation unit.
 * The host files that need the pad, the touch screen, or the audio output include this header
 * instead. */
#ifndef KHDAYS_SWITCH_SYS_H
#define KHDAYS_SWITCH_SYS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The pad: one standard set, updated by khdays_switch_sys_pad_update. The buttons are this
 * header's own bits (libnx's own names are only seen inside the bridge's translation unit). */
enum {
    KHDAYS_SWITCH_BTN_A = 1 << 0,
    KHDAYS_SWITCH_BTN_B = 1 << 1,
    KHDAYS_SWITCH_BTN_X = 1 << 2,
    KHDAYS_SWITCH_BTN_Y = 1 << 3,
    KHDAYS_SWITCH_BTN_PLUS = 1 << 4,
    KHDAYS_SWITCH_BTN_MINUS = 1 << 5,
    KHDAYS_SWITCH_BTN_L = 1 << 6,
    KHDAYS_SWITCH_BTN_R = 1 << 7,
    KHDAYS_SWITCH_BTN_UP = 1 << 8, /* the D-pad's */
    KHDAYS_SWITCH_BTN_DOWN = 1 << 9,
    KHDAYS_SWITCH_BTN_LEFT = 1 << 10,
    KHDAYS_SWITCH_BTN_RIGHT = 1 << 11,
    KHDAYS_SWITCH_BTN_ZL = 1 << 12,
    KHDAYS_SWITCH_BTN_ZR = 1 << 13,
    KHDAYS_SWITCH_BTN_STICK_R = 1 << 14, /* the right stick's click */
    KHDAYS_SWITCH_BTN_LSTICK_UP = 1 << 15, /* the left stick pushed that way */
    KHDAYS_SWITCH_BTN_LSTICK_DOWN = 1 << 16,
    KHDAYS_SWITCH_BTN_LSTICK_LEFT = 1 << 17,
    KHDAYS_SWITCH_BTN_LSTICK_RIGHT = 1 << 18,
};
int khdays_switch_sys_pad_init(void);
void khdays_switch_sys_pad_update(void);
uint64_t khdays_switch_sys_pad_buttons(void);
void khdays_switch_sys_pad_stick(int which, int32_t *x, int32_t *y);

/* The touch screen: where the finger is, in the display's pixels (count 0 when none). */
int khdays_switch_sys_touch(int32_t *x, int32_t *y);

/* The audio output (audout: PCM16 stereo at 48 kHz). The buffers are the caller's, appended
 * whole; khdays_switch_sys_audout_wait returns how many came back (0 when none did). The
 * service is started once the queue holds its lead, and its own view of playback -- played
 * samples, buffers held, refused appends -- is read for the health line. */
int khdays_switch_sys_audout_open(void);
int khdays_switch_sys_audout_start(void);
int khdays_switch_sys_audout_append(const void *samples, size_t bytes);
int khdays_switch_sys_audout_wait(int timeout_ms);
void khdays_switch_sys_audout_health(unsigned long long *played, unsigned *in_flight,
                                     unsigned *fails);

/* One MS-style auto-reset event (win32_shim.c's, for the window's own waits). */
/* Moves the calling thread to CPU core `core` (0-2 are the application's), says so in the log under
 * `who`; the core it then runs on, or -1. */
int khdays_switch_sys_pin(int core, const char *who);
int khdays_switch_sys_pin_spare(int fallback, const char *who); /* core 3 when granted (the 4-core NSP), else fallback */
int khdays_switch_sys_pin_shared(int fallback, const char *who); /* the same, and on core 2 too when that one is idle (core_share) */
/* every 5 s (the log's thread): each pinned thread's share of its core, and each core's sum (`cpu:` lines) */
void khdays_switch_sys_cores_report(void);
/* cpu_census (CPU2): per-thread CPU time for every thread we create or know (docs/ai-tasks/cpu-census.md).
 * thread_watch registers the calling thread (no pin; the core observed now) -- for threads no pin covers;
 * pinned threads register through khdays_switch_sys_pin. No-op when settings cpu_census is off. */
void khdays_switch_sys_thread_watch(const char *who);
/* prints the census every 300 game frames (the caller passes khdays_input_game_frames()), beside the
 * cpu: line: name, core, busy ms per frame, share of 33.3, then the critical path and the cores' busy */
void khdays_switch_sys_census(unsigned frames);
/* text NULL: the pinned threads' clocks noted; else those that ran 2 ms or more since, with their cores */
void khdays_switch_sys_threads_look(char *text, int size);
double khdays_switch_sys_thread_ms(void); /* the calling thread's own running time, ms; < 0 unknown */
/* Raises the calling thread's priority `steps` above the one it has (a lower number is higher on
 * Horizon), said in the log under `who`. */
void khdays_switch_sys_raise(int steps, const char *who);
/* Lists the folder `path` (as stdio names it) with the FS service's own calls, not newlib's readdir
 * (which faulted in a thread of ours): `each` gets every name and whether it is a folder. 0 when the
 * folder can't be opened. */
int khdays_switch_sys_list(const char *path, void (*each)(void *ctx, const char *name, int folder, long long size), void *ctx);
/* The port's own settings on the card (profile_switch.c): sdmc:/switch/khdays/settings.ini, the
 * Switch's stand-in for the PC's settings menu, which the Switch has none of -- the file is the
 * menu. Read once by khdays_switch_settings_load, before any thread asks; a card with none gets a
 * fresh file with the defaults. The old flag files (twoscreens, dslayout, diagnostics) still work,
 * one setting each, and win over the file. */
typedef struct {
    int two_screens;      /* 1: the reference's own two-screen present, not the one-screen compose */
    int ds_layout;        /* 1: the DS's own pad layout by position, not the PC's KH2 preset */
    int button_icons;     /* KhdaysButtonIcons (profile.h): 0 automatic, else the family the pad's buttons show */
    int diagnostics;      /* 1: the hang trap, the stall sampler and the script traces */
    int camera_speed;     /* the camera's rate, percent of the game's own, 25..200 */
    int camera_invert_x;  /* 1: the camera stick's x is negated (it looks the other way) */
    int camera_invert_y;  /* 1: the camera stick's y is negated (up looks down) */
    int camera_dead_zone; /* percent of the stick's range the camera ignores, 5..90 */
    int gpu3d;            /* 1: the GPU draws the one-screen 3D (raster3d_deko3d.c), not gpu3d.c on the CPU */
    int gpu2d;            /* 1: the GPU composes both engines' 2D (compose2d_deko3d.c), not compose_cpu.c */
    int session_log;      /* 1: the game's own log (khdays_log) to logs/session-*.log */
    int fast_clocks;      /* 1: khdays_switch_sys_fast_clocks at start */
    int hd_graphics;      /* 1: the mods' models and textures drawn (KHDAYS_HOST_HD_GRAPHICS); the GPU's 3D only */
    int native3d;         /* 1: the GPU's own triangles draw the 3D (native3d_deko3d.c), raster3d.comp the rest */
    int hd_picture;       /* 1: the GPU makes the one-screen picture at the display's size (onescreen_deko3d.c) */
    int hd_scale;         /* the HD picture's N (DS pixels to its texels): 0 the display's (4 handheld, 5 docked) */
    int hd_scale_docked;  /* docked's own hd_scale (0: hd_scale's) */
    int hd_3d;            /* the HD picture's 3D drawn at its N (0: at the DS's, grown) */
    int hd_cull;          /* the HD pass's tiles list the shapes and pieces reaching them first (1 the GPU, 2 the CPU) */
    int hd_2d;            /* the HD picture's 2D composed at its N (the mods' HD 2D sharp): 1 menus, 2 the field too */
    int hd_3d_keep;       /* the HD 3D kept at N when the GPU is slow (else it falls to the DS's) */
    int seq_late;         /* the native 3D draws past the sequences, the compute only those after it */
    int hd_texcache;      /* the native 3D reads the replacements' texels through the texture cache */
    int hd_2d_once;       /* hd_2d: each DS dot composed once, at N only the dots that can differ (HD tiles) */
    int upscale;          /* the GPU's picture grown to the display: 0 linear, 1 FSR 1's EASU (edge-aware) */
    int hd_2d_scale;      /* hd_2d's own N (the 2D and the game's text and HUD pictures): 0 hd_scale's, less is cheaper */
    int hd_depth24;       /* the native 3D's depth and stencil in 32 bits (Z24S8), not 64 (ZF32_X24S8) */
    int hd_serial;        /* the GPU's 3D after its 2D, not beside it; 2: the two ways in turn (the log says which) */
    int hd_2d_rows;       /* hd_2d: a pixel visits only the sprites reaching its row (else all 128) */
    int hd_2d_ab;         /* test: hd_2d_once and hd_2d_rows in turn, each way timed (the log's gpu2d lines) */
    int hd_3d_once;       /* native 3D: a polygon with a fully opaque HD texture drawn once, not twice (opaque, then translucent pixels) */
    int hd_zcull;         /* native 3D (with hd_depth24): the GPU's Z-cull and depth compression on, no shader-written depth */
    int hd_3d_cache;      /* native 3D: the DS's texture memory read through the GPU's texture cache, not plain buffer loads (2: on and off in turn, a test) */
    int hd_3d_slim;       /* native 3D: the commonest polygons (HD, modulated) by a small shader of their own (2: on and off in turn, a test) */
    int hd_3d_early;      /* native 3D: a two-pass polygon's translucent draw depth- and stencil-tested before its shading (2: on and off in turn, a test) */
    int hd_3d_probe;      /* test: the 3D's pixels only their vertex colour (1), or real, that, untextured and DS-textured in turn (2) */
    int hd_3d_cutout;     /* native 3D: an HD texture all clear or solid texels has its smaller copies' alpha rounded, drawn once (2: once and twice in turn, a test) */
    int hd_2d_probe;      /* test (2): the 2D real, without elements, without HD tiles and without sprites in turn, each timed */
    int hd_3d_split;      /* test (2): the 3D real, HD plain, DS slim plain, the rest plain, no second draws, all plain in turn */
    int hd_3d_slim_ds;    /* native 3D: hd_3d_slim's kind of polygon without a replacement by a slim shader too (2: on and off in turn, a test) */
    int hd_bench;         /* test: every test in one run, a step each in turn, a table in the log (bench_switch.c) */
    int hd_3d_ds_probe;   /* test: hd_3d_ds_decode's pixels in turn real, one texel, no texel read, opaque (a test) */
    int hd_3d_ds_decode;  /* native 3D: hd_3d_slim_ds's textures decoded once a picture, not by each pixel (2: on and off in turn, a test) */
    int hd_3d_ds_lean;    /* native 3D: those DS pixels by native3d_ds_lean.hlsl when all their textures are decoded */
    int hd_3d_ds_cache;   /* native 3D: decoded DS textures kept until their VRAM pages change */
    int hd_pipeline;      /* the CPU's composition of a frame while the GPU still draws the last (its wait deferred) */
    int hd_2d_quads;      /* hd_2d: the elements that nothing of the compose shows over drawn as the GPU's quads (fix 4) */
    int hd_2d_bilinear;   /* hd_2d: HD tiles sampled bilinear (4 taps) not Catmull-Rom (16): ~4x less sampling, a little softer */
    int hd_2d_fast;       /* hd_2d: the HD area average's taps unrolled (compose.h, the same bits) */
    int hd_2d_texcache;   /* hd_2d: the compose reads the HD texels through the texture cache (compose2d_tex), not plain loads */
    int hd_2d_bands;      /* hd_2d: the compose's under-text elements as per-slot band images (B2); off: the quads alone */
    int hd_2d_dump;       /* hd_2d: debug, the composed screens and the used band blocks to the card as BMP files;
                             2 (capture): the SwitchGL migration's frames, every ~900 composes, with the memory
                             areas and the layer3d for the offline frame-diff harness */
    int hd_2d_pre3d;      /* hd_2d: where the dots pass proves no 2D shows over the wide 3D, its pixels composed of the 3D alone */
    int hd_2d_split;     /* hd_2d: an engine's frame with no elements (and plain: no HD tiles either) composed by a
                             smaller specialised shader (compose2d_noel / compose2d_plain), off: the one big compose */
    int gpu2d_split;     /* gpu2d: the pixels pass composed one DS dot a thread (gpu2d_split's place loop) with the
                             elements' five walks merged into one (compose.h's kd_element_fold); the same picture;
                             ab: on and off in turn every 300 frames, each timed in the log */
    int hd_2d_gl;       /* hd_2d: the raster 2D backend (the SwitchGL migration's gl2d) takes the frames its
                             coverage rule allows -- quads and the elements' fold atlas, one lean stack pass;
                             ab: the two ways in turn, timed; off: the per-pixel compute emulation */
    int hd_3d_ds_wrap;  /* native 3D: hd_3d_ds_lean's polygons that repeat (or clamp) both ways drawn by a variant
                           without the per-pixel wrap choice; ab: on and off in turn, timed */
    int hd_2d_drop;       /* hd_2d: the 2D at N too slow for the GPU composed at 1x until the scene is light */
    int hd_3d_clip_tiles; /* native 3D: a list with a mod's clip volumes drawn natively, raster3d.comp redrawing only
                             the tiles the volumes touch (else it draws the whole list); ab: on and off in turn;
                             3 (skip): the volumes left out, no redraw */
    int hd_2d_text;       /* hd_2d_quads' over-picture quads (the text) drawn apart at hd_scale, over the 2D at
                             hd_2d_scale (compose2d_deko3d.c, onescreen.comp) */
    int kh2_pause; /* the Menu Overhaul's KH2-look pause (modern_pause.c); off: the game's own DS pause */
    int seq_split; /* the KH2 HUD's CPU drawing (sequence_switch.c) shared with a helper on core 2 */
    int seq_gpu;   /* the KH2 HUD's pictures drawn by kh2_sequence.comp on the GPU, in the HD buffer */
    int seq_async; /* the KH2 HUD's CPU drawing on a core 2 worker, shown when done (the frame never waits) */
    int seq_every; /* seq_async: a HUD picture shown again at most every this many frames (1: as drawn) */
    int hd_2d_precise; /* compose2d reuses an engine's 2D unless its own elements' pictures were refilled */
    int probe_log; /* session_log: also the text/HUD probes' lines (each one a stderr write on the game's thread) */
    int hd_2d_reuse; /* hd_2d_once: a dot composed at each place keeps last compose's pixels when its key matches */
    int seq_half; /* seq_async: the KH2 HUD's wide bars (INFORMATION, examine) drawn at half resolution */
    int seq_3d;   /* seq_async: the HUD's 3D sequence programs drawn on the CPU, raster3d reads one texel each */
    int seq_tiles; /* seq_3d: their polygons on raster3d's tiles only where the pictures' visible texels reach */
    int seq_marks; /* the 3D's HUD sequences by marks3d.comp, a small shader of their own (marks3d.h); 2: ab */
    int skip_logos; /* the three logos before the title: 0 they play, START passes them; 1 never lit (menus/logo_skip.c) */
    int hd_pic_split; /* the HD picture's plain tiles by onescreen_lean.comp, the rest by onescreen.comp; 2: ab */
    int movies;           /* 1: the HD videos play in the movies' places (KHDAYS_HOST_MOVIES_HD); 0: the DS's own */
    int hd_movie_hw;      /* 1: the HD video's picture decodes on NVDEC when the console has it (plan B; software only now) */
    int hd_movie_threads; /* the software decoder's frame threads, 1..4 */
    int hd_movie_sound;   /* 1: the videos' own sound is played; 0: the picture alone */
    int reuse2d;          /* 1: compose2d reuses an engine's 2D picture when its inputs are unchanged; 0: always compose */
    int frame_interp;     /* 1: the window thread keeps two list3d frames and reports interp: X% pairable (measure only) */
    int present60;        /* 1: re-present the last finished picture every VBlank (frame doubling to 60) */
    int gpu_skinning;     /* the mod models' vertices skinned by the GPU (skin.comp, skin_deko3d.c): 0 off (the CPU
                           * skins), 1 on, 2 validate (the CPU skins too and the kernel's output is compared with it) */
    int hd_rgb16;         /* hd_rgb16: an opaque replacement picture's texels packed two RGB565 halfwords per
                             word (hd_deko3d.c), any picture with transparency kept RGBA8 */
    int shape_cache;      /* 1: the HD picture's tile shape words read once into the tile's shared memory
                             (onescreen.comp's shape_words), not by every texel; the same picture */
    int piece_cache;      /* 1: the piece walk's index and rectangle words read once a tile (piece_walk/
                             piece_rect), not by every texel; the same picture */
    int key_cache;        /* 1: the tile's shapes' colour keys read once a tile (key_words), not by every
                             tap of every texel; the same picture */
    int frame_gen;        /* 1: one frame generated between two real ones (frame_gen_switch.h, the lsfg
                             flow; needs its shader cache on the SD): shown in the gap, the real one at
                             the next gap; 0: the gap re-shows the real one */
    int frame_gen_dump;   /* 1: frame_gen writes its two real frames and the generated one of its 120th
                             generation to sdmc:/switch/khdays/logs/fg-*.rgba (a debug look, once a run) */
    int frame_gen_lean;   /* 1: a real picture whose generated frame will not be shown runs only the flow's
                             prepass (its history), not the generation (tools/tests/fg_prepass_split.cpp) */
    int hd_pic_fast;      /* 1: the HD picture's walk reads its ground (the 3D's finished texel, the backdrop)
                             where it needs it (onescreen.hlsl's ko_pixel_fast), not before the walk; 2: ab;
                             0: ko_pixel, the ground read before the walk. The same picture either way */
    int pic_fold;         /* 1: an animated picture's tiles fold into hd_pic_split's buckets too (a tile any
                             piece can reach to the generated shader's per-tile lists, the rest by their class
                             with the flat ground -- pic_buckets.h); 2 (ab): on and off in turn every 300
                             pictures, each timed in the pic: line; 0: an animated picture unsplit, as before */
    int pic_buckets;      /* 1: the pic: line's per-bucket numbers: each dispatch's tiles and the pictures the
                             split left out with why (off / no lean / no lists / animated); 2 (ab): the numbers
                             in turn every 300 pictures; 0: as before */
    int pic_fast;         /* 1: the picture's piece-free "rest" tiles drawn by the slim onescreen_rest.comp
                             instead of the generated onescreen.comp (pic_fast.h; a tile any piece can reach
                             stays the generated shader's -- only it walks pieces); 2 (ab): on and off in turn
                             with the ab turn (lever_turn, every 300 frames), each window timed in the
                             pic_fast line (the window that just ran); 0: as before */
    int pic_slim_anim;    /* 1 (with pic_fast): the slim shader draws an animated picture's piece-free,
                             wholly-unflagged rest tiles too (rule (2) lifted: its dispatch binds the flat
                             ground copy, pic_fast.h's khdays_pic_rest_full_anim; docs/ai-tasks/pic-slim-anim.md);
                             2 (ab): on and off in turn with the ab turn, each window timed in the
                             pic_slim_anim line (the window that just ran); 0: as before */
    int pic_raster;       /* 1: the picture's lean tiles (ground + plain shapes) drawn as rasterised quads
                             (picquad.vert/frag) instead of the lean compute pass, the rest of the tiles as
                             before (docs/ai-tasks/pic-raster-design.md); 2 (ab): on and off in turn with the
                             ab turn, each window timed in the pic_raster line (the window that just ran);
                             0: as before */
    int gpu2d_screen_rows; /* gpu2d (with gpu2d_split): a place visits only the elements whose rows reach its
                              output row (compose2d_split_rows's KD_SCREEN_ROW masks, the row lists' screen
                              side); ab: on and off in turn every 300 frames, each timed (the gpu2d line says
                              which); off: every place walks every element */
    int hd_bc;            /* hd_bc: a mod's 3D textures kept as BC1 (opaque) / BC3 (alpha) blocks in the HD
                             buffer (.kbc beside their PNGs, stage-switch-mods.py), the shaders decoding them
                             (bc_decode.hlsli): a quarter of the RGBA8 texels' memory (an eighth when hd_rgb16
                             would have packed it); 0: the PNGs' RGBA8. Needs hd_graphics */
    int gpu2d_hoists;     /* gpu2d (with gpu2d_split): the layer walk, the OAM scan and the fold's plan capture
                             their per-dot work once per dot (compose2d_split_hoists's KD_HOIST_*), each place
                             paying only what moves with it; ab: four 300-frame turns on and four off, its own
                             turn bit so it never turns with gpu2d_screen_rows (the gpu2d line says which);
                             off: every place re-walks the dot */
    int lean_memory;      /* 1: the game's memory window maps only the regions the game uses, its heaps 64 + 128 MB
                             (memory_switch.c), about 800 MB more free; 0: one flat 1 GiB allocation */
    int room_wait;        /* 1: a room of a world a mod replaces (its archive and its rooms' models) is waited for,
                             the game's time held, before it is drawn (models.cpp): the archive's own rooms are
                             stand-ins (grey slabs); 0: built on a worker, the stand-in drawn meanwhile */
    int empty_fallback;   /* 1: a mod's model file with no meshes leaves the game's own model drawn (model_load.cpp);
                             0: it replaces the game's with nothing (a replaced world's own is a grey stand-in) */
    int gpu_skin_translucent; /* [graphics] gpu_skin_translucent: 1 (with gpu_skinning) a translucent mod mesh's
                             triangles are skinned by the GPU too, their Y sort keys computed by a slim CPU pass
                             (khdays_g3d_mod_skinned_keys) so the sort at SwapBuffers is exactly the CPU path's;
                             0: translucent meshes skin on the CPU as always. Never on while the character shadows
                             capture (character_shadow.c) -- those need the CPU polygons' positions */
    int mod_lod;          /* mod_lod: 0 off, else the percent of each skinned mod mesh's triangles kept when the
                             model is built (model_lod.cpp, meshoptimizer): the skin loop costs per vertex;
                             rooms' and static meshes are never simplified. settings.ini's 75 or 50 */
    int gpu_skin_partial;   /* [graphics] gpu_skin_partial: 1 (with gpu_skinning) a mesh whose box crosses the
                             safe box (gpu_safe_box) is skinned by the GPU in part
                             (khdays_g3d_mod_skinned_partial): a triangle wholly within the safe box takes the
                             kernel's rows, one crossing a side, the near plane or MOD_FAR takes the CPU's own
                             path alone (its vertices' full rows skinned lazily) and one wholly past a side of
                             the view is left out as before -- the same polygons, order, keys and ordinal places
                             as the CPU path; 0: such a mesh skins on the CPU whole, as always */
    int room_prefetch;    /* 1: a mod model's PNG with a .kbc beside it is not decoded at import (its size from its
                             header): model_load.cpp reads it only where the .kbc is not taken or a blend/unknown
                             material needs its alphas; 0: every PNG read and decoded at import */
    int gpu_skin_static;  /* [graphics] gpu_skin_static: 1 (with gpu_skinning) a mod mesh with no skeleton (a room's)
                             goes to the skin kernel with an empty palette: every vertex takes `unskinned`, as
                             skin_vertices does (skin.comp's mat_at falls back past joint_count); 0: such a mesh
                             is refused (args) and skins on the CPU */
    int gpu_skin_guard;   /* [graphics] gpu_skin_guard: 1 (with gpu_skinning) an opaque mod triangle crossing the
                             view's sides, in front of the camera, takes the kernel's rows (the hardware clips it)
                             instead of the CPU's clip; 0: the CPU clips it, as always */
    int gpu_skin_chunks;  /* [graphics] gpu_skin_chunks: 1 (with gpu_skin_partial) a one-joint mesh's runs of
                             triangles whose box lies past a view side are left out before their corners are
                             placed (model_parts.h Mesh::chunks); 0: every corner placed */
    int cull_frustum;     /* [graphics] cull_frustum: 1 a mod's meshes, their place-grouped cells and triangles left
                             out past the view's true sides plus kFrustumMargin and past its near plane
                             (model_parts.h CullFrustum); 0: past twice the view's sides only */
    int room_preload;     /* 1: a world a mod replaces entered, its other replaced rooms built on the worker one
                             * at a time before the game asks for them (room_preload.cpp), and their PNGs beside
                             * a .kbc not opened at import either (gltf.cpp: the .kbc's own size stands); 0: each
                             * room built when the game first draws it, every PNG opened as before */
    int hd_pic_walk;      /* [graphics] hd_pic_walk: 1 (with hd_pic_split) a picture tile whose every shape is of
                             gfx/onescreen.h's KO_WALK_FLAGS class (the field HUD's shrunk, keyed, faded ones) goes
                             to onescreen_walk.comp's ko_pixel_walk, not onescreen.comp (the same texels); 0: only
                             empty and one-plain-shape tiles are lean, as before */
    int gpu_skin_needed;  /* [graphics] gpu_skin_needed: 1 (with gpu_skinning) the skin kernel is skin_lean.comp:
                             positions first, normals/lights/colours only for triangles that can be drawn (not
                             backface-culled, not wholly past a view side; skin_needed.h), fewer registers;
                             0: skin.comp skins and lights every corner, as before */
    int hd_2d_dirty;      /* [graphics] hd_2d_dirty: 1 an engine's 2D compose (with hd_2d_once) runs only over the
                             DS dots its changed inputs can reach (dirty2d.c's rectangle; engine A's 3D-only dots
                             pass over the rest), the other pixels kept from the compose before; 0: every dot */
    int room_cache;       /* 1: a mod's glTF model's import kept beside it as <file>.kmc (with the .kbc blocks of its
                             * pictures, hd_bc) the first time it is read, and read back in one go after while the
                             * model file's size and time match (import_cache.h); a blend material's PNG not decoded
                             * just for its alphas; 0: every model file parsed, every picture opened, as before */
    int mod_weld;         /* 1: each mod mesh's byte-equal vertices merged into one and the unused dropped when the
                             * model is built (model_lod.cpp apply_mod_weld; lossless, the triangles' corners
                             * byte for byte as they were): ~3x fewer vertices to skin and hold; 0: as built */
    int room_preload_first; /* 1 (with room_preload): the entered room's siblings queued first, then the smallest
                             * read first, and none started until 1 s after the world's entry or the game's own
                             * build (room_preload.cpp); 0: the archive's order, started at once */
    int gpu_front_to_back; /* native3d: 1 the picture's opaque draws sorted nearest-first (the depth test
                            * settles those alone, so the picture cannot change -- native3d_sort.c) so the
                            * GPU's early depth test rejects what the nearer ones already cover instead of
                            * shading every overlapping room piece; 0: the list's order */
    int hd_layer_bias;    /* [graphics] hd_layer_bias: 1 a mod polygon with vertex alpha (a blend layer laid on a
                             floor, as KH2's maps fade grass into path) is drawn a hair nearer (a depth bias), so
                             it wins over the coplanar layer under it at every pixel instead of a noisy few that
                             change as the camera moves (z-fighting: a flickering floor); 0: no bias, as before */
    int room_early;       /* 1: the first room a scene's HD video or a world's read led to, learned once
                             * (sdmc:/switch/khdays/room_early.txt), built from that moment on (room_preload.cpp);
                             * 0: built when the game first draws it */
    int gpu_overlap;      /* 1 (with hd_pipeline): the next frame's 2D and 3D are queued while the last picture still
                             * draws (their queues wait its fence on the GPU; the HD sync waits it on the CPU only before
                             * a write the picture reads: overlap_switch.h); 0: the CPU waits the picture first */
    int dyn_res;          /* 1: the 3D's hardware draws at fewer pixels (2.75x, 2.5x, 2.25x, 2x at hd_scale 3, never
                             * under dyn_res_min) while the GPU's frame runs over dyn_res_target ms, back at hd_scale
                             * when calm (dynres.h); the 2D always at hd_scale; 0: always hd_scale */
    int dyn_res_target;   /* dyn_res's GPU frame span aimed under, ms */
    int dyn_res_min;      /* dyn_res's floor in quarter DS pixels (10: 2.5x as before, 9: 2.25x, 8: 2.0x): the 3D's
                           * scale never drops under it, one level a step while over dyn_res_target */
    int dyn_res_fsr;      /* the shrunk 3D grown back how (the 3D alone, never the 2D): 2: bilinear plus the cheap
                             * 5-tap sharpen (sharp), 1: FSR 1's EASU (on), 0: bilinear (off) */
    int gpu3d_probe;      /* 1 (diagnostic): the native 3D's GPU time by draw group (rooms, skinned, DS, translucent,
                             * shadows, effects; a timestamp after a fragment barrier at each change), with triangle,
                             * vertex and HD texture counts: the log's `gpu3d_probe:` lines every 5 s
                             * (gpu3d_probe.h); also makes the 3D wait the 2D (hd_serial's), so its time is its own.
                             * The probe_* toggles below act only with it; 0: nothing of it */
    int probe_tiny_viewport; /* 1 (with gpu3d_probe): the draws' scissor 1x1 (no pixels: what is left is the vertex,
                                * triangle and fixed cost); breaks the picture */
    int probe_flat_tex;   /* 1 (with gpu3d_probe): every HD replacement read by the native 3D as one white texel
                             * (no texture memory traffic, no BC decode); breaks the picture */
    int probe_skip_skinned; /* 1 (with gpu3d_probe): the skinned mod meshes' draws left out (the kernel still runs) */
    int probe_skip_rooms; /* 1 (with gpu3d_probe): the mods' static opaque meshes' draws left out */
    int probe_skip_ds;    /* 1 (with gpu3d_probe): the game's own (DS) opaque polygons' draws left out */
    int gpu2d_empty;      /* gpu2d (with gpu2d_split): a dot reading only clear texels (an HD tile clear at every
                             size read, an element image's clear 8x8 blocks under it, hd_empty.h's summaries built
                             at each picture's fill) is composed once, not at every place (compose2d_split_empty);
                             the same picture; ab: on in odd 300-frame turns; 0: off */
    int gpu2d_dirty;      /* gpu2d (with gpu2d_split): an engine's 2D compose that could be reused whole but for
                             its elements' HD pictures (their fills; the shape, pages and description the same)
                             recomposed only the changed elements' rectangle (their old and new places: a moved or
                             vanished one ghosts otherwise), the rest of the screen keeping the compose before's
                             pixels (gpu2d_dirty.h/.c, compose2d_deko3d.c); ab: on in odd 300-frame turns; 0: off */
    int gpu2d_dirty3d;    /* gpu2d (with gpu2d_split and gpu2d_dirty): a compose whose engine's 3D layer
                             also changed (whole3d's passes, and the whole_a compose whose 2D is all the
                             same) bounded by the 3D's changed rectangle (the differing pixels' bounding
                             box, a dot round it: gpu2d_dirty.h/.c's khdays_gpu2d_dirty_rect3d) instead of
                             the full screen; over 60% of the screen it composes whole as before;
                             ab: on in odd 300-frame turns; 1: on; 0: off */
    int gpu2d_scroll;     /* gpu2d: an engine whose only change is the BG scroll registers has its last composed
                             image moved by the delta (gpu2d_scroll.h's rule) and only the exposed edge strips
                             composed; ab: on and off in turn every 300 frames (lever_turn's bit 0); 0: as before */
    int gpu2d_partial;    /* gpu2d_partial (PARTIAL2D): the bounded partial composes correct with the over-picture
                             quads on (the quads' screen rectangles -- this frame's and the compose before's --
                             join the changed elements' in the dirty union: one rect per run of touched 8-dot
                             groups, gpu2d_dirty.h's khdays_gpu2d_dirty_rects) and engine B's one-screen mode
                             composing only the HUD pieces' source rects instead of the whole screen;
                             ab: on and off in turn every 300 frames (lever_turn's bit 0); 1: on; 0: as before */
    int gpu2d_partial_quads; /* PARTIALFIX's bisect: 1 holds the quads' rects part back (a bounded compose with
                             quads or bands refused to the whole one); ab: in turn (lever_turn's bit 0); 0: as
                             before (byte-for-byte today) */
    int gpu2d_partial_hud; /* PARTIALFIX's bisect: 1 holds the HUD pictures' rectangle-only part back (no
                             bounded partial at a pictures' change); ab: in turn; 0: as before */
    int gpu2d_partial_b;   /* PARTIALFIX's bisect: 1 holds engine B's one-screen pieces window back (the whole
                             screen composes as before the lever); ab: in turn; 0: as before */
    int gpu2d_raster;    /* RASTER2D (docs/ai-tasks/2d-raster-design.md): engine B's text BG layers drawn as
                             full-screen textured quads (the map/chars tile lookup in the fragment, the HD
                             replacements sampled as compose.h's kd_hd) instead of the compute compose's
                             per-dot walk of them -- a full 2D redraw every frame, no skip logic; only the
                             frames khdays_raster2d_layers takes (its gpu2d_raster gate line counts what it
                             takes and what refuses every 300 composes, evaluated even with this off);
                             ab: the quads on and off in turn (lever_turn's bit 0); 1: on; 0: as before */
    int gpu2d_full_every; /* FULL_EVERY: the kept pixels' owed true whole compose's interval (dirty2d.h's
                             khdays_dirty2d_full_every): one each N composes (8: as today); larger N spikes
                             less often but a wrongly kept pixel may stand that much longer (1..256) */
    int gpu2d_settle; /* the frames nothing changes in before the kept pixels' owed whole compose at a still picture
                       * (dirty2d.h khdays_dirty2d_idle); 1: at once, as it was */
    int hd_reload_ahead; /* the 3D pictures a frame lacks, read again by core 3 too while the render thread reads them */
    int hd_pool_ahead; /* hd_pool.h: the oldest 3D pictures leave the HD block, some at a time, before it is full */
    int gpu2d_slice;     /* gpu2d_slice (TAIL2D): a whole 2D compose spread over 2 horizontal bands on
                            consecutive frames (the display keeps the last complete picture until the
                            second band lands; inputs changing between them abandon the slice to today's
                            whole compose); ab: in turn every 300 frames (lever_turn's bit 0); 0: as
                            before (one whole compose a frame) */
    int file_cache;       /* file_cache (FILECACHE): the game's files' bytes read off the SD kept in an in-RAM
                             cache, a repeated load of the same bytes answered from memory instead of the card
                             (runtime/core/file_cache.h); ab: on and off in turn every 300 frames (lever_turn's
                             bit 0), each window's mode in the file_cache line; 1: on; 0: as before (every load
                             read off the SD, byte for byte today) */
    int file_cache_mb;    /* file_cache's byte budget (file_cache.h): how many MB of file bytes the cache may
                             keep, the least recently used gone first; a small budget falls back on the LRU,
                             never on more memory (default 64: a fraction of the free memory the boot's
                             "rom:" line prints, no texture or heap budget touched) */
    int decode_ahead;     /* DECODE_AHEAD: 1: the mod's HD replacement PNGs (a 3D texture drawn instead of
                             the game's, textures.c) decoded on a worker when their game file's textures
                             load (texture_banks.c), not at each texture's first draw where their 17-52 ms
                             decodes were the 30 fps tail's bursts; ab: on and off in turn every 300 frames
                             (lever_turn's bit 0), each window's mode in the decode_ahead line; 0: as before
                             (every picture decoded at its first draw, byte for byte today) */
    int decode_ahead_mb;  /* decode_ahead's byte budget (mods/decode_ahead.cpp): how many MB of pictures it
                             may decode ahead whole-run; a picture past the budget is left to its first draw
                             as before (default 16) */
    int ram_preload;      /* ram_preload (RAM_PRELOAD): the loads the evidence log shows costing the stalls
                             (snd/sound_data.sdat's bank index, the fonts, the small UI archives) primed into
                             the file cache's kept bytes before the game asks (runtime/core/ram_preload.h),
                             and the HD fonts' and camp pictures' preloads run even when the data set is over
                             the whole-file preload's 768 MB; ab: the kept bytes answered in one 300-frame
                             window and the loads read on demand in the next (lever_turn's bit 0), the
                             window's mode in the log's ram_preload line; 1: on; 0: as before (byte for byte
                             today) */
    int ram_preload_mb;   /* ram_preload's hard cap (ram_preload.h): how many MB the primer may prime; past
                             it, and for any file it does not reach, the loads read on demand as before.
                             Keep it at or under file_cache_mb (the kept bytes live in that budget) */
    int gpu2d_bgpart;     /* gpu2d_bgpart (BGPART): a compose whose only change is the BG pages (engine_same's
                             WHY_BG_PAGES the first and only failed test) takes the bounded partial compose --
                             the changed BG dots' rectangle (dirty2d.h's khdays_dirty2d_rect over the old and
                             new BG contents, the scroll registers' change keeping the whole compose) joins the
                             dirty union with the quads' rectangles; ab: on and off in turn every 300 frames
                             (lever_turn's bit 0); 1: on; 0: as before (byte-for-byte today) */
    int gpu3d_trim;       /* gpu3d_trim (CUT3D): the 3D and the picture pass reused while every input they read
                             is byte for byte the frame before's (gpu3d_trim.h's exact-equality guard: the list,
                             the 3D's registers, the texture pages' counts, the replacements' versions, the skin
                             batch, the picture's own state) -- the passes skipped, their last pixels kept;
                             ab: on and off in turn every 300 frames (lever_turn's bit 0), each window's mode in
                             the gpu3d_trim line; 1: on; 0: as before (every pass runs, byte-for-byte today) */
    int hd_bc_more;       /* 1 (with hd_bc): an opaque material's BC3 .kbc kept as BC1 and a cut-out's soft BC3 cut
                             at load (kbc_adapt.h) instead of the texture falling back to RGBA8, a KH2 model's HD
                             pictures' .kbc taken (stage-switch-mods.py writes them), and each texture still RGBA8
                             logged once with why (`textures: RGBA8`); 0: hd_bc's own rules */
    int load_boost;       /* 1: Nintendo's CPU boost (FastLoad: CPU 1785, GPU 76.8 MHz) only while the game's
                             thread is held up by a load (load_boost.h); never with fast_clocks; 0: off */
    int hd_hw_tex;        /* 1 (with hd_3d_slim): the native 3D's HD polygons read their texel by the texture unit
                             from each picture's own image (hd_deko3d.c's khdays_hd_nx_image, native3d_hd_hw.frag),
                             not by the software walk and BC decode; ab: on in odd 300-frame turns; 0: off */
    int frame_skip;       /* 1: a game step whose VBlank comes while the frame before is still being drawn or
                             presented steps anyway and its picture is dropped (merged into the next capture),
                             so the game's time follows the console's (frameskip.h); ab: on and off in turn every
                             300 frames; 0: every step's picture taken at its own VBlank, as before */
    int frame_skip_max;   /* frame_skip's cap: never more than this many pictures dropped in a row (the screen
                             always updates; the picture trails the game by at most this many steps) */
    int arm7_fast_reply;  /* 1: a sound command list the game sends runs in the driver at once (the wake
                             word 0's own message-2 run) instead of at the periodic tick up to 5.21 ms
                             later; the tick's sequencer/channel steps unchanged (arm7_fast.h);
                             ab: on and off in turn every 300 frames; 0: as before */
    int cpu_trim;         /* cpu_trim (CPU_TRIM): the per-frame CPU kept where it is provably the same
                             picture and the same results (ui/elements.c's replay, core/split.c's wait);
                             2 (ab): on and off in turn every 300 frames (lever_turn's bit 0), each
                             window's numbers in the log's cpu_trim lines; 1: on; 0: as before */
    int hd_save_list;     /* hd_save_list: 1: the port's HD save/load list takes the save screens
                             (runtime/menus/savelist.c, layouts/save's pieces) with the game's own list
                             hidden under it steered to the file; 2 (ab): the port's list and the game's
                             own lists in pages in turn every 300 frames (lever_turn's bit 0), each
                             window's mode in the log's save list line; 0: the game's own lists page
                             through the files, as before (byte-for-byte today) */
    int cpu_census;       /* cpu_census (CPU2): per-thread CPU time for every thread we create or know,
                              printed every 300 frames next to the cpu: line (switch_sys.c's census); the
                              OS thread CPU clock (svcGetInfo InfoType_ThreadTickCount) -- CLOCK_THREAD_CPUTIME_ID
                              does not exist on the Switch; 1: on; 0: as before (no census, no extra reads) */
    int ui_fixes;         /* UIFIXES: the text-hitch and heart-counter fixes (docs/ai-tasks/ui-bugs-diagnosis.md):
                             the identical font reload keeps its parsed state and canvases (text.c's font cache
                             keyed by the bytes' content, not the block's address) and a changed 3D sequence redraws
                             only the changed quads' rows (sequence_switch.c's draw_3d_job memo); the same picture,
                             only the repeats skipped; ab: on and off in turn every 300 frames (lever_turn's bit 0),
                             each window's mode in the log's ui_fixes line; 1: on; 0: as before (every reload
                             reparsed and every changed sequence drawn whole, byte for byte today) */
    int cpu2;             /* cpu2 (CPU2): the mission panel marks KHDAYS_UI_TEXT only when its picture can
                             still change (kh2_mission_panel.cpp's mark gate, ui_fixes 2B's shape), so the
                             text collect replays while the panel sits still; ab: on and off in turn every
                             300 frames (lever_turn's bit 0), each window's mode in the log's cpu2 line;
                             1: on; 0: as before (marked every frame, byte for byte today) */
    int hud_map_every;    /* hud_map_every (MAPEVERY): the minimap's icons and radar drawn again each Nth frame
                             (the last picture kept between); 1: every frame, as before */
    int hud_slow_every;   /* hud_slow_every (HUDSLOW): INFORMATION, the pop-ups, the mission panel, the allies'
                             gauges and the labels drawn each Nth frame; 1: every frame, as before */
    int gpu2d_blocky;     /* gpu2d_blocky (BLOCKY): the HUD's pieces and sprites, DS pixels as whole blocks, compose
                             a DS pixel once rather than at each of its places; ab: on and off in turn every 300
                             frames (lever_turn's bit 0); 0: as before (every element pixel composed place by place) */
    int gpu2d_shown;      /* gpu2d_shown (ONESCREEN, after khdays-358-android 07ffe1f5): on one screen, engine B's 2D
                             composed only in the 8 x 8 tiles the picture's shapes read (shown2d.h), not the whole
                             lower screen; ab: on and off in turn every 300 frames (lever_turn's bit 0); 0: as
                             before (the whole screen) */
    int hitch_vram;       /* hitch_vram (HITCHVRAM): a VRAMCNT remap (texture uploads' bank moves) leaves out the
                             clears and the copies whose result is byte for byte the same (runtime/core/vram.c);
                             ab: on and off in turn every 300 frames (lever_turn's bit 0); 0: as before */
    int hitch_io;         /* hitch_io (HITCH_IO): the save's file written by a writer thread (runtime/core/savequeue.c)
                             and a scene's first HD video opened while the game fades, not waited for; ab: on and
                             off in turn every 300 frames (lever_turn's bit 0); 0: as before (both on the game's thread) */
    int hitch_text;       /* hitch_text (ui/hitch_text.h): HD text off the game thread's hot path -- painted tiles
                             and font-scope strings cached, the KH2 HUD art decoded ahead on a thread; ab: on and off
                             in turn every 300 frames (lever_turn's bit 0); 0: as before */
    int unpack_cache;     /* unpack_cache (UNPACK_CACHE, runtime/core/unpack_cache.h): the game's LZ unpacking of a
                             file's sectors answered from RAM when that exact input was unpacked before (the same
                             bytes, state and result); ab: on and off in turn every 300 frames (lever_turn's bit 0);
                             0: as before (every sector decoded) */
    int unpack_cache_mb;  /* unpack_cache's byte budget in MB (inputs + outputs kept; LRU), 1..512 */
    int dump_graphics;    /* dump_graphics (TEXDUMP): every DS texture the 3D shows written once as a PNG under
                             saves/dump/graphics (textures.c's dump, the PC's "Dump graphics"); 0: off */
    int picture_fast;     /* picture_fast (PICFAST): 1: the picture's lean, walk and slim-rest tiles drawn by the
                             _na variants of their shaders (the 3D's attribute texel read only when edge marking
                             or fog is on: the same picture), and the picture's per-bucket GPU times logged;
                             2 (ab): on and off in turn with the ab turn, each window in the picture_fast line
                             (the window that just ran); 0: as before */
    int pic_full_fast;    /* pic_full_fast (PICFULL, with pic_fast): 1: the picture's piece-free rest tiles blocked
                             from the slim shader only by KOF_LOWER (the lower screen's source) or KOF_IMAGE (an HD
                             image) are drawn by the slim shader's walk in their own dispatch (it reproduces both:
                             the same picture) instead of the generated one's; 2 (ab): on and off in turn with the
                             ab turn, each window in the pic_full_fast line (the window that just ran); 0: as before */
    int load_freeze;      /* load_freeze (LOAD_FREEZE, runtime/core/load_freeze.h): a game file the loads keep
                             asking for read whole off the SD once and kept in the file cache's kept bytes, so its
                             later loads are RAM hits instead of more SD seeks (the evidence log's long tail: 116-134
                             small files loaded thousands of times a window that ram_preload's fixed list does not
                             name); ab: read ahead in one 300-frame window and read on demand in the next
                             (lever_turn's bit 0), the window's mode in the log's load_freeze line; 1: on; 0: as
                             before (every load reads the bytes it asks for) */
    int gpu2d_sprites;   /* gpu2d_sprites (SPRITES2D): a compose whose only change is the sprites' description
                             words (engine_same's fail mask exactly the sprite-words class: no page, picture, 3D,
                             layer, window or element moved) composes only the changed sprites' old and new boxes
                             (rounded out to 8-dot groups, with the quads' rectangles), not the whole screen; ab: on
                             and off in turn every 300 frames (lever_turn's bit 0), the log's gpu2d_sprites ab line
                             with each window's mean 2D time; 1: on; 0: as before (the whole compose) */
    int pic_overlay;     /* pic_overlay (PICOVERLAY, with pic_fast): the picture's rest tiles (shapes of the slim/li
                             class, no piece, no 3D over the 2D) are RECORDED as an overlay (premultiplied top and the
                             weights of the 3D and the ground under it) when any input but the 3D changed, and only
                             REPLAYED (ground + overlay, no shape walk) when none did; ab: on and off in turn every 300
                             frames (lever_turn's bit 0), the log's pic_overlay line with each window's picture ms;
                             1: on; 0: as before */
    int fsr3d;           /* fsr3d (FSR3D): 1: the 3D drawn at hd_scale (hd_scale_docked) and grown by FSR 1's EASU to the
                             game image's size (the picture composed at the display's N: 4 handheld, 6 docked), the 2D
                             not through EASU; off with dyn_res on (dyn_res's own grow); ab: on and off in turn every
                             300 frames (lever_turn's bit 0), the log's fsr3d line; 0: as before */
    int pic_piece_lean;  /* pic_piece_lean (PICPIECE, with hd_pic_split + pic_fold): an animated picture's tile that a
                             piece reaches and that holds no shape, or one plain shape, is drawn by onescreen_piece.comp
                             (the lean pass with the generated shader's own piece walk for the ground) instead of
                             the generated shader's whole shape machinery; ab: on and off in turn every 300 frames
                             (lever_turn's bit 0), the log's pic_piece_lean line with each window's animated picture
                             ms; 1: on; 0: as before */
    int pic_quads;       /* pic_quads (PICQUADS): the WHOLE picture pass (ground, every shape, the image
                             layer, the brightness rule) drawn as GPU-rasterised quads (picquads.vert/frag)
                             in the walk's priority order, one frame out of the compute walk entirely; a frame
                             with anything the quad path cannot express keeps today's whole compute pass (the
                             fallback's reason in the log's pic_quads line); ab: on and off in turn every 300
                             frames (lever_turn's bit 0), the log's pic_quads line names the window and its
                             picture ms on vs off; 1: on; 0: as before (the compute walk) */
    int hd_pool_mb;      /* HDPOOL: the most MB the GPU's replacement graphics block may grow to (hd_deko3d.c);
                             full at it: emptied and refilled with what is drawn (a hitch, not a close). 0: as
                             before (doubling up to 1 GB; 15 Dec run66: 256 -> 512 MB then out of memory, the
                             application closed after ~45 min with the HD packs) */
    int fsr_mask;        /* FSRMASK: the present's grow to the screen takes EASU (FSR 1) with a light RCAS on the
                             picture texels whose colour came from the 3D layer and the plain bilinear on the rest
                             (the picture pass marks the 3D's texels in its alpha byte) -- FSR-sharp 3D, no ringing
                             on the 2D, HUD or text; only where the picture is grown (hd_scale 3 or less, the same
                             gate as upscale = fsr); ab: on and off in turn every 300 frames (lever_turn's bit 0),
                             the log's fsr_mask line names the window, its upscale pass GPU ms on vs off and the
                             frame's total; 1: on; 0: as before (upscale's grow) */
    int mem_onescreen;   /* MEMONESC: the story's memories (the 3D on both screens, the DS's capture/swap) with the
                             secondary screen dropped -- only the upper screen (the main view) at the gameplay
                             layout, the lower screen's 2D compose and picture shapes skipped (ui/situation.c
                             khdays_situation_mem_onescreen, port_days.txt's mem-onescreen sections); the log's
                             mem_onescreen line says when it engages and why; 1: on; 0: as before (both screens) */
    int raster2d_probe;  /* RASTER2DPROBE (STUDY-2D-RASTER's step 1): once every 300 frames the slim tile
                             shader is micro-benchmarked on the real GPU -- ~2M fragments of instanced 8x8
                             tile quads (map decode in the vertex stage, an indexed-texel + palette lookup
                             in the fragment, synthetic DS-shaped data) into a THROWAWAY target nothing
                             reads, bracketed by GPU timestamps read a frame later; the log's raster2d probe
                             line: fragments, ms, ns per fragment (pass if <= 3 ns). It never touches the
                             displayed picture and never holds a frame; 1: on; 0: as before (no probe) */
    int hd_3d_once_skin;  /* native 3D: hd_3d_once for GPU-skinned polygons too (native3d_once.h's gate; 2 = ab: on and off in
                             turn every 300 frames, lever_turn's bit 0, each timed in the log's once_skin line) */
    int mem_roxas_only;  /* MEMROXAS: with mem_onescreen engaged in the story's memories, Sora's VBlanks (engine A
                             on the lower screen) are never captured and Roxas's are never dropped for load
                             (host/switch/roxas_only.h) -- the game itself is untouched (it still draws both
                             fights); only which finished pictures are taken changes; the log's mem_roxas_only
                             line says when it engages; 1: on; 0: as before */
    int raster2d;         /* RASTER2D (docs/STUDY-2D-RASTER.md, port/host/switch/raster2d_draw.h): a qualifying engine
                             frame drawn straight into the picture's image as rasterized tile quads instead of the
                             compute compose (non-HD text layers + normal sprites + WIN0/WIN1; everything else falls
                             back to the compose for that frame); 2 = ab: on and off in turn every 300 frames
                             (lever_turn's bit 0); 0 off (default), 1 on */
    int hd_pool_smart;    /* HDPOOLSMART (hd_deko3d.c, hd_pool.h): once the HD block is full, the pictures the frame
                             draws are placed FIRST and the block is emptied and refilled only when one of them has
                             no room (and not again for 30 syncs when that failed), not every sync for a picture
                             nothing draws (15 Dec: 200 ms of copying a frame, pictures with no room); the same
                             pictures, only the order and the number of refills change; 0 off (default), 1 on */
    int hd_pool_lru;      /* HDPOOLLRU (hd_deko3d.c, hd_pool.h): a full HD block evicts only the least recently drawn
                             pictures (never one drawn this or the last frame) until the drawn ones fit, instead of
                             emptying and refilling everything (700-780 ms frames); emptying stays the last resort;
                             0 off (default), 1 on */
    int models_evict;     /* models_evict (models.cpp, models_evict.h): an HD model not drawn for 30 s (a room: 2 min)
                             is freed (its meshes, vertex data, skin registrations), oldest first, only while more
                             than 32 are loaded; a model needed again reloads as on first use (20 Dec: 178 models,
                             2.4 GB after 22 minutes); 0 off, 1 on (default) */
    int hw_compress;      /* hw_compress (hw_compress.h): DkImageFlags_HwCompression on the depth target and on every
                             colour target only rendered and sampled (compose2d's hd_2d_text images); the targets
                             compute load/stores or the 2D engine copies stay plain. Same picture, less memory
                             traffic. Flags are fixed at creation, so ab (2) cannot flip: it means on.
                             0 off (default), 1 on, 2 ab (= on) */
    int hd_tex_ram_mb;    /* hd_tex_ram_mb (textures.c): the CPU bytes the HD replacement textures read from a file
                             (mod PNG / .kbc) may keep once the GPU has them; the least recently used are freed
                             and read again from their file when wanted. 96 (default); 0 = no cap */
    int shader_harden; /* [graphics] shader_harden: 1 every .dksh is checked (sizes inside the module, a valid shader of the stage), each shader of a code block made with room for it starts on DK_SHADER_CODE_ALIGNMENT with DK_SHADER_CODE_UNUSABLE_SIZE reserved after it, and the shader cache is invalidated once before a block's first use; 0: as before */
    int clear_skip; /* [graphics] clear_skip: 1 the native 3D's per-frame clears (colour targets and depth/stencil) are left out when the values, targets and drawn area equal the last clear's and nothing was drawn since (clear_skip.h); a skipped count is logged every 300 frames; 0: cleared every frame, as before */
    int render_prio; /* [graphics] render_prio: 1 the window thread (present and compose) runs at priority 0x2C and every other pinned helper thread (not the sound, music, video or log threads) at 0x3B or lower-priority, so the helpers on cores 1 and 2 cannot starve the present; 0: priorities as the threads were made (thread_prio.h) */
    int occl_probe;       /* occl_probe (occl_probe.h): 1 (diagnostic): once every 300 frames, for that one frame, each HD
                             model draw of the native 3D wrapped in a samples-passed query, and the log's `occl_probe:`
                             line says how many drew no sample at all (hidden) and their share of triangles and
                             corners; no other change. 0 (default): off */
    int screens_join;     /* screens_join (screens_deko3d.cpp release_place): 1: a freed HD-screen picture's room joins its
                             neighbours and the block's end is taken back (the 20 Dec memory fix); 0 (default, the old
                             way): freed places kept one by one -- 20 Dec hardware: black menu panels with the fix on */
    int raster2d_skip_screens; /* raster2d_skip_screens: 1 (default) the raster draws nothing while the Moogle shop (ov026) or a
                             mission list (ov025, ov008) is loaded: the compose draws them (raster2d_draw.h); 0 raster2d everywhere */
    int raster2d_blend3d; /* raster2d_blend3d (raster2d_draw.h STEP 8): 1 raster2d also draws a frame whose 2D blends on the engine
                             with the 3D (the field's HUD); 0 (default, until the hardware shows it right): the compose draws those */
    int raster2d_gather; /* raster2d_gather (raster2d_draw.h STEP 9): 1 raster2d also draws a frame with replaced (HD) tiles, or direct images
                          * over the 3D / in two layers' slots / under a blend, with its second shader; 0 the compose draws those */
    int raster2d_cells; /* raster2d_cells (raster2d_draw.h PICDIRTY): 1 (default) a frame raster2d drew tells the picture which 8x8 cells it
                         * changed, so pic_overlay replays the others; 0 the whole screen, as before; 2 ab */
    int native3d_lean; /* native3d_lean: 1 (default) the native 3D's solid draws do not blend, its stencil wipes are the GPU's clears, and
                        * a frame whose only 3D left to raster3d.comp is HUD marks writes no ID or depth target; 0 as before; 2 ab */
    int room_line; /* room_line: 1 (default) a room entered while a message is up opens at once, its own line posted after the
                    * message (runtime/rooms/room_line.h); 0 the game's own wait, black until the message ends */
    int raster2d_keep; /* raster2d_keep (raster2d_draw.h khdays_r2d_keep_cells): 1 (default) raster2d draws only the 8x8 cells that changed since
                        * the engine's image was last drawn, and a row in turn; 0 every cell; 2 (ab) in turn */
    int vram_direct; /* vram_direct (runtime/core/tex_upload.c): 1 (default) the game's texture uploads go straight to where the bank lives;
                      * 0 the bank mapped to the LCDC and back around each */
    int hd_3d_whole; /* hd_3d_whole: 1 (default) an HD polygon whose every pixel is solid is depth tested before it is shaded; 0 after */
    int kh2_camera; /* kh2_camera (runtime/camera/kh2_camera.c, docs/KH2_CAMERA.md): 1 the field camera moves as KH2's; 0 (default) Days' own */
    int auto_lock;  /* auto_lock (runtime/input/input.c): 1 a lock lost but by letting it go locks on again; 0 (default) as the game */
    int pic_overlay_images; /* pic_overlay_images: 1 (default) pic_overlay records the tiles with HD images too; 0 walks them */
    int hd_load_late; /* hd_load_late (runtime/mods/textures.c): 1 (default) a 3D HD texture first shown is read on core 3; 0 inside the frame */
    int hd_ahead; /* hd_ahead (runtime/mods/models.cpp): 1 (default) a loaded file's HD models and textures are begun at the load; 0 at their first draw */
    int capture_live; /* capture_live (runtime/display/capture_live.h): 1 (default) a scene showing its own capture is shown live; 0 its bank */
    int seq_worker_core; /* seq_worker_core (sequence_switch.c): 3 (default) the HUD's CPU drawing worker on core 3 (the 4th, idle but for loads); 2 on core 2 as before */
    int cloth_core; /* cloth_core (runtime/core/split.c): 3 (default) the game's tasks (Roxas's cloth and hair ticks) on core 3; 2 on core 2 as before */
    int dual_capture_every; /* dual_capture_every (runtime/display/display.c): while engine A swaps screens every VBlank (the memories' 3D on both screens), the capture for the other screen written at most once every N VBlanks (default 6: 10 per second), the main screen keeping the time; 0 every capture */
    int dual_ds_models; /* dual_ds_models (runtime/mods/models.cpp, display.c): 1 (default) in the memories the lower screen's capture shows the game's own models where a mod replaces them (the software 3D cannot draw the mods'); 0 left out */
    int skin_carry; /* [graphics] skin_carry (skin_deko3d.c): 1 (default) a picture's GPU skinning also runs the requests of an earlier picture the window skipped (the game draws the next picture's first models before the VBlank: the room drawn blank for a frame, the sky alone seen); 0 as before */
    int skin_noblank; /* [graphics] skin_noblank (skin_deko3d.c, with skin_carry): 1 (default) a request's rows not blanked by the CPU at request time (the kernel writes them; a never-dispatched one's are blanked when its batch is freed); 0 blanked as before */
    int near_clip; /* [graphics] near_clip (runtime/mods/models.cpp, native3d*.vert, skin*.comp): 1 (default) an opaque mod room piece skinned whole on the GPU wherever it lies, the hardware clipping it at the near plane (the floors under the camera off the CPU's per-triangle path); 0 as before */
    int probe_cycle; /* probe_cycle (native3d_deko3d.c): 1 once a run, from the first Twilight Town room: gpu3d_probe's timing by 300-frame turns -- normal, flat (no texture reads) -- three rounds, then off; 0 never */
    int tt_test; /* tt_test (tt_test.h): 1 (default) counts and times Twilight Town's pictures for the log */
    int depth_prepass; /* depth_prepass (native3d_deko3d.c): 1 the solid HD room polygons' depth drawn first, then each pixel shaded once (the same picture); 2 (ab, default for the test) on and off by the A/B lever's turns; 0 as before */
    int boot_first; /* boot_first (rom.cpp start_preload): 1 (default) the sound bank read whole before the game starts (the 17 s black before the title); 0 as before */
    int room_layers; /* room_layers (model_load.cpp's mark_layers, native3d_deko3d.c): 1 (default) a mod room's solid mesh lying on another's floor drawn as a layer (no flashing); 0 as before */
    int room_static; /* room_static (skin_deko3d.c, skin_lean.comp): 1 (default) a mod room piece's lit colours kept on the GPU and reused while its lights, material and texture stay (the camera may move); 0 computed every frame as before */
    int skin_flat; /* skin_flat (skin_deko3d.c, skin_lean.comp): 1 (default) the skinning kernel's grid one group per 64 triangles of each request (a map in the stage); 0 the largest request's groups times the requests, as before */
    int skin_fast; /* skin_fast (skin_deko3d.c, skin_fast.comp): 1 (default) a corner placed by one matrix made on the CPU (projection times joint), a mesh on one joint reads no weights; one picture in 64 by skin_lean, to time the two; 0 skin_lean, as before */
    int skin_list; /* skin_list (skin_deko3d.c, runtime/mods/models.cpp, skin_list.h): 1 (default) a room piece asks the GPU for its triangles in the view alone; 0 for all of them, as before */
    int rom_readers; /* rom_readers (runtime/core/rom.cpp): the game files' preload read by this many threads at once (1-4, default 3; 1 one at a time as before) */
    int player_ahead; /* player_ahead (runtime/mods/models.cpp): 1 (default) Roxas's HD model built on a worker once the mods' index is done (the title), kept till his first draw (10 min at most); 0 built at the world's first entry as before */
    int hud_first; /* hud_first (sequence_switch.c): 1 (default) the HUD's worker one priority step up, level with the game's tasks and above core 3's loads (the HUD's face drawn at once on the first world load); 0 at the lowest as before */
    int room_floor_decals; /* room_floor_decals (runtime/mods/models.cpp, model_load.cpp's flat_decal): 0 (default) a mod room's flat blended layers on its floors left out (they z-fought the floor: the Back Alley's flashing); 1 drawn */
    int gpu_skin_runs; /* [graphics] gpu_skin_runs (runtime/mods/models.cpp): 1 (default) a GPU-skinned opaque mesh's triangles sent as runs, one record a run of one attr (a KH2 room's pieces: thousands of records fewer each frame); 0 one record a triangle as before */
    int room_keep; /* room_keep (runtime/mods/models.cpp evict_unused): 1 (default) models_evict never frees a room (a world its mod replaces, or a room a mod adds) while the rooms' meshes stay under 256 MB (22 Dec: Twilight Town's preloaded rooms freed 2 min after the preload, every later door a 200-955 ms room_wait with the game's time and its music held); 0 rooms freed after 2 min undrawn as before */
    int dual_upper_skip; /* dual_upper_skip (runtime/display/dual_copy.h): 1 (default) in the memories the copy of the upper screen's picture, which one picture never shows, is not drawn (kept to be drawn if it is needed); 0 every one, as before */
    int dual_copy_thread; /* dual_copy_thread (runtime/display/capture_copy.c): 1 (default) in the memories the lower screen's copy is drawn on core 3 beside the game; 0 on the game's thread, as before */
    int steady_pace; /* steady_pace (runtime/input/input.c): 1 (default) each picture of play stands its two VBlanks; 0 the press pace: a press starts a picture a VBlank early, a later one stands 50 ms to give it back */
    int sheets_ahead; /* sheets_ahead (runtime/mods/sheets_ahead.c): 1 (default) the mods' HD 2D sheets read on core 2 when the game loads their file; 0 inside the frame that first shows them */
    int hd_model_wait; /* hd_model_wait (runtime/mods/models.cpp): 1 (default) a mod's model not built yet is waited for (4 s at most), never the DS's in its place, and Roxas's are built on the title and kept; 0 as before */
    int room_list_ahead; /* room_list_ahead (runtime/mods/room_preload.cpp): 1 (default) a replaced world's other rooms found on core 2; 0 inside the draw that enters the world */
    int core_share; /* core_share (switch_sys.c): 1 (default) the HUD's worker and the models' imports run on core 2 too when it is idle and core 3 is not; 0 on core 3 alone */
    int models_keep; /* models_keep (runtime/mods/models.cpp): 1 (default) the small HD models (all but rooms) stay once read, 64 MB of meshes at most, and the castle's and the Heartless' are read on the title; 0 freed 30 s after their last draw */
    int raster2d_lists; /* raster2d_lists (raster2d_draw.h khdays_r2d_lists): 1 a test: the new 2D draws the castle's scene too (the world and mission selection), never while the Moogle shop is loaded; 0 (default, not yet proven on the Switch) the compose draws them */
    int gpu2d_follow; /* gpu2d_follow (dirty2d.h, pic_marks.h): 1 (default) a 2D compose follows each HD picture by itself, a layer's scroll and another count of elements, and composes only the dots they reach; 0 the whole screen for those, as before */
    int raster2d_camp; /* raster2d_camp (raster2d_draw.h): 1 (default) the new 2D draws the story's camp menu (ov025) and its lists though raster2d_skip_screens is on, never while the Moogle shop is loaded; 0 the compose draws them */
} KhdaysSwitchSettings;
/* CPU 1785, GPU 384 (never raised past it; docked keeps its own 768), memory 1600 MHz while the game runs
 * (settings.ini fast_clocks), put back at exit */
int khdays_switch_sys_fast_clocks(void);
/* logs the clocks running now (read only: an overclock tool's per-game profile shows here) */
void khdays_switch_sys_log_clocks(void);
/* load_boost (load_boost.h): set up once at start when settings.ini asks (Normal put back at exit); the
 * window's thread polls it each loop, the game's thread opens a scope around a blocking load */
void khdays_switch_sys_load_boost_init(void);
void khdays_switch_sys_load_boost_poll(void);
/* 1 when a boost had the GPU's clock down at any moment since `since_ms` (the system tick in ms); any thread */
int khdays_switch_sys_load_boost_since(uint64_t since_ms);
/* HITCH_IO: the queued save's file flushed to the card when the console takes the focus (applet hook) */
void khdays_switch_sys_save_hooks(void);
void khdays_switch_settings_load(void); /* the one read, at khdays_host_start, before any thread */
const KhdaysSwitchSettings *khdays_switch_settings(void); /* what was read, or the defaults */
void khdays_switch_set_probe(int on, int tiny_viewport, int skip_skinned); /* probe_cycle's modes */
/* 1 when diagnostics are on: the hang trap, the stall sampler and the script traces run only
 * then. On when the old flag sdmc:/switch/khdays/diagnostics exists (it wins) or settings.ini
 * says so. Looked for once (the first call, from khdays_host_start, before any thread). */
int khdays_switch_sys_diagnostics(void);

void *khdays_switch_sys_event_create(void);
void khdays_switch_sys_event_set(void *event);
int khdays_switch_sys_event_wait(void *event, unsigned timeout_ms);

/* Whether the console lets the game go on: 0 once it asked the application to leave (the home
 * menu's close, the power menu's turn-off), from then on. */
int khdays_switch_sys_running(void);

/* The thread the game runs on (all its contexts switch on it): called on that thread. */
void khdays_switch_sys_mark_game_thread(void);

/* Pauses the game's thread, hands `look` its registers while it stands -- regs[0] the pc, [1] the
 * link register, [2] the frame pointer, [3] the stack pointer, [4..8] x19..x23 -- and lets it run
 * again. A thread that stalls anywhere (a lock, a loop that never touches the registers) is read
 * this way. 0 when the console would not pause or read it. */
int khdays_switch_sys_inspect_game(void (*look)(const unsigned long long *regs, void *user), void *user);

#ifdef __cplusplus
}
#endif

#endif
