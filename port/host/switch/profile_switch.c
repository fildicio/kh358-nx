/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The settings the game reads from the player's side (host.h): on the PC they are profile.c's
 * file, written by the settings menu. The Switch has no settings menu yet, so the language is
 * the one chosen on the title (runtime/menus/language_menu.c), KHDAYS_LANGUAGE winning over it.
 * The multiplayer's server and nickname are empty (its session is off, net_stub.c). The port's own settings are this file's other half: settings.ini on the card, the
 * PC's settings menu stood-in for by the file itself (see switch_sys.h). */
#include "../app/host.h"
#include "../app/profile.h"
#include "../app/files.h"
#include "../screens/ui_text.h"
#include "../../runtime/menus/language_menu.h"
#include "switch_sys.h"

#include "dirty2d.h" /* FULL_EVERY: khdays_dirty2d_set_full_every */
#include "../../ui/minimap.h" /* MAPEVERY: khdays_minimap_set_every */
void khdays_display_set_hud_slow_every(int every);
extern volatile int khdays_vram_direct_on; /* runtime/core/tex_upload.c's */
extern volatile int khdays_hitch_vram_on; /* HITCHVRAM: runtime/core/vram.c's (its header pulls hal.h); ab: compose2d's turn sets it */
extern volatile int khdays_unpack_cache;    /* UNPACK_CACHE: runtime/core/unpack_cache.c's (set here, and at each ab turn) */
extern volatile int khdays_unpack_cache_mb; /* its budget in MB */
extern volatile int khdays_hitch_io; /* HITCH_IO: runtime/core/savequeue.c's (its header pulls the runtime's types) */
extern volatile int khdays_hitch_text; /* hitch_text: ui/hitch_text.c's (its header is plain C; declared here as khdays_ui_blocky is) */
extern void khdays_tile_cache_clear(void);
extern volatile int khdays_ui_blocky; /* BLOCKY: ui/elements.c's (its header pulls the runtime's types) */ /* HUDSLOW: display.c (its header pulls hal.h's types) */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <switch.h>
#include <sys/stat.h>

void khdays_savelist_set_settings(int files, int autosave); /* runtime/menus/savelist.c */

/* The language chosen on the title (runtime/menus/language_menu.c): a file of its own, one word -- en, fr, de, it, es,
 * or console -- so that settings.ini, the player's own, is never written. None, or a word not understood: English, as the
 * game always started here (the console's language was asked for but never recognised). */
void log_present(const char *format, ...); /* present_deko3d.cpp's queue */
#define LANGUAGE_FILE "sdmc:/switch/khdays/language.txt"
static int language_kept = -1;

int khdays_settings_language_kept(void)
{
    if (language_kept < 0) {
        char word[17];
        const long n = khdays_host_read_file(LANGUAGE_FILE, word, sizeof(word) - 1);
        int length = 0;
        while (length < n && word[length] >= 'a' && word[length] <= 'z') {
            ++length;
        }
        word[length] = '\0';
        language_kept = KHDAYS_LANGUAGE_ENGLISH;
        if (strcmp(word, "console") == 0) {
            language_kept = KHDAYS_LANGUAGE_SYSTEM;
        } else if (length == 2 && khdays_language_from_code(word) != 0) {
            language_kept = khdays_language_from_code(word);
        }
        if (n > 0) {
            log_present("language: %s says \"%s\": %s", LANGUAGE_FILE, word,
                        language_kept != 0 ? khdays_language_code(language_kept) : "the console's");
        }
    }
    return language_kept;
}

int khdays_settings_language_keep(int language)
{
    char line[17];
    const int length = snprintf(line, sizeof(line), "%s\n", language != 0 ? khdays_language_code(language) : "console");
    if (!khdays_host_write_file_atomic(LANGUAGE_FILE, line, (size_t)length)) {
        log_present("language: %s could not be written", LANGUAGE_FILE);
        return 0;
    }
    language_kept = language;
    log_present("language: %s kept for the next start", language != 0 ? khdays_language_code(language) : "the console's");
    return 1;
}

int khdays_settings_language_console(void)
{
    static const struct {
        u64 code;
        int language;
    } codes[] = {
        {0x0000000000007266ull, 2}, /* "fr", fr-FR and fr-CA */
        {0x0000000000006564ull, 3}, /* "de" */
        {0x0000000000007469ull, 4}, /* "it" */
        {0x0000000000007365ull, 5}, /* "es", es-ES and es-419 */
    };
    static int console;
    if (console == 0) {
        u64 code = 0;
        console = 1; /* English */
        int got = 0;
        if (R_SUCCEEDED(setInitialize())) { /* the console's own; the applet's is cut to what the package lists */
            got = R_SUCCEEDED(setGetSystemLanguage(&code));
            setExit();
        }
        if (got || R_SUCCEEDED(appletGetDesiredLanguage(&code))) {
            for (size_t i = 0; i < sizeof(codes) / sizeof(codes[0]); ++i) {
                if ((code & 0xffff) == codes[i].code) {
                    console = codes[i].language;
                    break;
                }
            }
        }
        log_present("language: the console's is %.8s: %s", (const char *)&code, khdays_language_code(console));
    }
    return console;
}

/* The game's, for this whole run (khdays_devices_switch_init asks first, before there are threads): KHDAYS_LANGUAGE,
 * else the one chosen on the title, else the console's. */
int khdays_settings_game_language(void)
{
    static int cached;
    if (cached == 0) {
        const char *set = getenv("KHDAYS_LANGUAGE");
        const int forced = set != NULL ? atoi(set) : 0;
        const int kept = khdays_settings_language_kept();
        cached = forced >= 1 && forced <= 5 ? forced : kept != 0 ? kept : khdays_settings_language_console();
    }
    return cached;
}

void khdays_settings_nickname(char *nickname, int size)
{
    snprintf(nickname, (size_t)size, ""); /* an automatic one (instance.h) */
}

int khdays_settings_skip_logos(void)
{
    return khdays_switch_settings()->skip_logos;
}

int khdays_settings_server(char *server, int size)
{
    (void)server;
    (void)size;
    return 0; /* no multiplayer server */
}

/* The port's own settings, the Switch's stand-in for the PC's settings menu: there the menu
 * (profile.c's file) is written by the game's own screens; here the file itself is the menu,
 * sdmc:/switch/khdays/settings.ini, read once by khdays_switch_settings_load (window_switch.c
 * calls it at khdays_host_start, before any thread asks). A card with none gets a fresh file with
 * the defaults and the comments, so the player finds a file to edit instead of a manual; a line
 * the file does not have keeps its default, a value or key the port does not know is said in
 * present.log, and the old flag files (twoscreens, dslayout, diagnostics) still work, one setting
 * each, and win over the file. */
static const char settings_path[] = "sdmc:/switch/khdays/settings.ini";

static KhdaysSwitchSettings settings = {
    0,   /* two_screens: the one-screen compose */
    0,   /* ds_layout: the PC's KH2 preset by position */
    0,   /* button_icons: KHDAYS_ICONS_AUTO, the pad played's own family */
    0,   /* diagnostics */
    100, /* camera_speed: the game's own turn rate */
    0,   /* camera_invert_x */
    0,   /* camera_invert_y */
    30,  /* camera_dead_zone: the PC's default */
    1,   /* gpu3d: the GPU draws the 3D */
    1,   /* gpu2d: the GPU composes the 2D */
    0,   /* session_log */
    0,   /* fast_clocks: stock clocks; the user does not want overclocking (opt-in in settings.ini) */
    1,   /* hd_graphics: the mods' models and textures */
    1,   /* native3d: the GPU's own triangles */
    0,   /* hd_picture: the CPU's one-screen pass, at the DS's size */
    0,   /* hd_scale: the display's */
    0,   /* hd_scale_docked: hd_scale's */
    0,   /* hd_3d: off until the GPU hang at N is found (the field and the load menu hung) */
    2,   /* hd_cull: cpu, the CPU lists the tiles (the GPU's own lists' barriers hung it once a frame had shapes and 3D) */
    0,   /* hd_2d: off, at 5x the GPU took over 100 ms for the 2D and handed it to the CPU */
    0,   /* hd_3d_keep: the 3D falls to the DS's size when the GPU is too slow for it at N */
    1,   /* seq_late: the native 3D draws past the sequences */
    0,   /* hd_texcache: off until tried on the Switch */
    1,   /* hd_2d_once: the PC's two passes, the same pixels */
    0,   /* upscale: linear until FSR is seen on the Switch */
    0,   /* hd_2d_scale: hd_scale's */
    0,   /* hd_depth24: off until tried on the Switch */
    0,   /* hd_serial: off until tried on the Switch */
    0,   /* hd_2d_rows: off until tried on the Switch */
    0,   /* hd_2d_ab: a test */
    0,   /* hd_3d_once: off until tried on the Switch */
    0,   /* hd_zcull: off until tried on the Switch */
    0,   /* hd_3d_cache: off until tried on the Switch */
    0,   /* hd_3d_slim: off until tried on the Switch */
    0,   /* hd_3d_early: off until tried on the Switch */
    0,   /* hd_3d_probe: a test */
    0,   /* hd_3d_cutout: off until tried on the Switch */
    0,   /* hd_2d_probe: a test */
    0,   /* hd_3d_split: a test */
    0,   /* hd_3d_slim_ds: off until tried on the Switch */
    0,   /* hd_bench: a test */
    0,   /* hd_3d_ds_probe: a test */
    0,   /* hd_3d_ds_decode: off until tried on the Switch */
    0,   /* hd_3d_ds_lean: off until tried on the Switch */
    0,   /* hd_3d_ds_cache: off until tried on the Switch */
    0,   /* hd_pipeline: off until tried on the Switch */
    0,   /* hd_2d_quads: the elements as the GPU's quads, off until the Switch tries it */
    0,   /* hd_2d_bilinear: HD tiles bilinear (4 taps) not Catmull-Rom (16), off: sharpest */
    0,   /* hd_2d_fast: the HD area average unrolled, off until tried on the Switch */
    0,   /* hd_2d_texcache: the 2D's HD texels through the texture cache, off until tried on the Switch */
    1,   /* hd_2d_bands: the compose's under-text elements as band images (B2), on with hd_2d_quads; the ini lever turns it off */
    0,   /* hd_2d_dump: debug, the composed screens and the used band blocks to the card as BMPs; off */
    1,   /* hd_2d_pre3d: dots proven 3D-only composed of the 3D alone; on, the ini lever turns it off */
    0,   /* hd_2d_split: the smaller specialised composes, off until the Switch tries them */
    0,   /* gpu2d_split: the pixels pass one DS dot a thread, the elements' walks merged; off until the Switch tries it */
    0,   /* hd_2d_gl: the raster 2D backend, off until the first hardware gate passes */
    1,   /* hd_3d_ds_wrap: on, 4 Dec A/B: 3D draws 6.85 vs 8.0 ms in a field */
    0,   /* hd_2d_drop: off until tried on the Switch */
    0,   /* hd_3d_clip_tiles: off until tried on the Switch */
    0,   /* hd_2d_text: off until tried on the Switch */
    1,   /* kh2_pause: on, as the PC */
    1,   /* seq_split: the HUD's rows on two cores */
    0,   /* seq_gpu: 5 Dec, off: whole warps drew wrong texels (speckles) */
    1,   /* seq_async: the HUD's pictures drawn in the background */
    3,   /* seq_every: a HUD picture at most every 3rd frame (each one a 2D recompose) */
    1,   /* hd_2d_precise: a picture refill redraws only the engines that show it */
    0,   /* probe_log: 4 Dec, 1286 lines in one 2-minute boot, written by the game's thread */
    0,   /* hd_2d_reuse: 5 Dec, untested on the console */
    1,   /* seq_half: the HUD's wide bars at half resolution (a quarter of their CPU drawing) */
    1,   /* seq_3d: the HUD's 3D sequences (the examine mark) drawn on the CPU, one texel read on the GPU */
    1,   /* seq_tiles: seq_3d's polygons computed only on the tiles their visible texels reach */
    1,   /* seq_marks: the 3D's HUD sequences (the examine mark) by a small shader of their own */
    0,   /* skip_logos: the logos before the title play, START passes them */
    1,   /* hd_pic_split: the picture's plain tiles by a small shader of their own */
    1,   /* movies: the HD videos in the movies' places (hd_cutscenes' whole point); the ini turns it off */
    0,   /* hd_movie_hw: 0 software (tested); 1 NVDEC on the console's own block (untested on hardware) */
    2,   /* hd_movie_threads: the software decoder's frame threads */
    1,   /* hd_movie_sound: the videos' own sound is played */
    1,   /* reuse2d: compose2d reuses an unchanged 2D picture (off: always compose; a stale HUD is worse than a slow frame) */
    0,   /* frame_interp: the window thread keeps two list3d frames and reports interp: X% pairable (measure only, off until the spike) */
    0,   /* present60: re-present the last finished picture every VBlank (frame doubling to 60; off until the pacing is measured) */
    0,   /* gpu_skinning: off until the kernel is proven on hardware (on, then validate as a test) */
    0,   /* hd_rgb16: the opaque pictures' texels as RGB565, off until the bench measures it */
    0,   /* shape_cache: the picture's tile shape words read once into shared memory (off until measured) */
    0,   /* piece_cache: the piece walk's rectangles read once into shared memory (off until measured) */
    0,   /* key_cache: the tile's shapes' colour keys read once into shared memory (off until measured) */
    0,   /* frame_gen: one frame generated between two real ones (needs the lsfg cache on the SD; off until its hardware test) */
    0,   /* frame_gen_dump: no fg-*.rgba dump */
    0,   /* frame_gen_lean: the whole flow on every real picture (off until its hardware test) */
    0,   /* hd_pic_fast: off until its hardware test (on: the picture's walk reads its ground lazily; ab: timed) */
    0,   /* pic_fold: an animated picture's tiles unsplit until the Switch times the fold (ab: timed) */
    0,   /* pic_buckets: the pic: line's per-bucket numbers, off in play */
    0,   /* pic_fast: the generated onescreen.comp draws the rest tiles, until the Switch shows the slim one right */
    0,   /* pic_slim_anim: an animated picture's tiles stay the generated shader's (rule (2)), until the Switch shows the flat-ground slim right */
    0,   /* pic_raster: the lean tiles stay the compute pass's, until the Switch shows the quad path right (docs/ai-tasks/pic-raster-design.md) */
    0,   /* gpu2d_screen_rows: the elements by their screen rows (with gpu2d_split), off until the Switch tries it */
    0,   /* hd_bc: the mod textures' BC blocks off until the bench measures it (staged .kbc beside the PNGs) */
    0,   /* gpu2d_hoists: the walks' per-dot work once per dot (with gpu2d_split), off until the Switch times it */
    0,   /* lean_memory: the flat 1 GiB window until the lean one is tried on the Switch */
    0,   /* room_wait: a replaced world's rooms built on a worker until the wait is tried on the Switch */
    0,   /* empty_fallback: an empty mod model draws nothing, as before, until the Switch tries it */
    0,   /* gpu_skin_translucent: translucent meshes skin on the CPU until the flag is tried on the Switch */
    0,   /* mod_lod: a mod's meshes whole, as before, until the Switch measures the LOD */
    0,   /* gpu_skin_partial: meshes crossing the safe box skin on the CPU until the flag is tried on the Switch */
    0,   /* room_prefetch: every PNG decoded at import, as before, until the Switch tries the .kbc-first build */
    0,   /* gpu_skin_static: a room's meshes skin on the CPU until the Switch tries the kernel on them */
    0,   /* gpu_skin_guard: triangles crossing the view's sides clipped on the CPU until the Switch tries it */
    0,   /* gpu_skin_chunks: every corner of a split mesh placed until the Switch tries the chunk boxes */
    0,   /* cull_frustum: mod meshes left out past twice the view's sides until the Switch tries the true planes */
    0,   /* room_preload: each room built when the game first draws it, as before, until the Switch tries them ahead */
    0,   /* hd_pic_walk: the HUD's shrunk shapes take the full picture shader until the Switch times the lean walk */
    0,   /* gpu_skin_needed: skin.comp lights every corner, as before, until the Switch times skin_lean.comp */
    0,   /* hd_2d_dirty: every DS dot composed, as before, until the Switch shows the partial compose's picture */
    0,   /* room_cache: every model file parsed at each load, as before, until the Switch tries its .kmc */
    0,   /* mod_weld: a mod's meshes as the loader builds them (unwelded) until the Switch tries the weld */
    0,   /* room_preload_first: the archive's order, started at once, until the Switch tries the settled order */
    0,   /* gpu_front_to_back: the opaque draws in the list's order until the Switch tries them nearest-first */
    0,   /* hd_layer_bias: no depth bias, as before, until the Switch shows the floor steady with it */
    0,   /* room_early: each room built when the game first draws it until the Switch tries the learned early start */
    0,   /* gpu_overlap: the CPU waits the last picture before the next frame's passes until the Switch times it */
    0,   /* dyn_res: the 3D always at hd_scale until the Switch shows the shrunk 3D right */
    31,  /* dyn_res_target: ms, under the 33.3 of 30 fps with room for the GPU's jitter */
    10,  /* dyn_res_min: the 2.5x floor, as before, until the Switch shows 2.25x/2.0x right */
    0,   /* dyn_res_fsr: the shrunk 3D grown back bilinear */
    0,   /* gpu3d_probe: a diagnostic, off in play */
    0,   /* probe_tiny_viewport */
    0,   /* probe_flat_tex */
    0,   /* probe_skip_skinned */
    0,   /* probe_skip_rooms */
    0,   /* probe_skip_ds */
    0,   /* gpu2d_empty: every dot reading an HD tile or an element composed at each place, until the Switch times it */
    0,   /* gpu2d_dirty: the whole screen composed again when only the elements' HD pictures changed, until the Switch times the rectangle */
    0,   /* gpu2d_dirty3d: the whole3d passes' full screen, until the Switch times the 3D's rectangle */
    0,   /* gpu2d_scroll: the whole 2D composed at every change, until the Switch shows the shifted strips' picture */
    0,   /* gpu2d_partial: today's partial composes (the quads still whole-screen), until the Switch times the union's rects */
    0,   /* gpu2d_partial_quads: the quads' rects part runs (PARTIALFIX's bisect: 1 holds it back to whole) */
    0,   /* gpu2d_partial_hud: the HUD pictures' rectangle-only part runs (PARTIALFIX's bisect: 1 holds it back) */
    0,   /* gpu2d_partial_b: engine B's one-screen pieces window runs (PARTIALFIX's bisect: 1 holds it back) */
    0,   /* gpu2d_raster: today's compute compose, until the Switch times the text layers' quads (RASTER2D) */
    8,   /* gpu2d_full_every: a true whole compose each 8th (FULL_EVERY: as today; larger: less often) */
    12,  /* gpu2d_settle: the owed whole compose after 12 still frames, not between a cursor's blinks */
    1,   /* hd_reload_ahead: core 3 shares a frame's missing 3D pictures */
    1,   /* hd_pool_ahead: room made in the HD block before it is full */
    0,   /* gpu2d_slice: a whole compose in 2 bands over 2 frames (TAIL2D), until the Switch times it */
    0,   /* file_cache: every load read off the SD as before, until the Switch times the kept bytes (FILECACHE) */
    64,  /* file_cache_mb: 64 MB of kept file bytes (the least recently used gone first) */
    0,   /* decode_ahead: every HD replacement picture decoded at its first draw, as before (DECODE_AHEAD) */
    16,  /* decode_ahead_mb: 16 MB of pictures decoded ahead of their first draw at most */
    0,   /* ram_preload: nothing primed before the game asks, until the Switch times the primed bytes (RAM_PRELOAD) */
    32,  /* ram_preload_mb: 32 MB may be primed (sdat's 16 MB head, the fonts, the small archives) */
    0,   /* gpu2d_bgpart: today's whole compose at a BG-pages-only change, until the Switch times the BG rectangle */
    0,   /* gpu3d_trim: every 3D and picture pass runs as before, until the Switch times the reused frames (CUT3D) */
    0,   /* hd_bc_more: hd_bc's own rules (the refused .kbc's textures RGBA8) until the Switch shows the adapted ones right */
    0,   /* load_boost: the stock clocks during loads too, until the Switch times the boost */
    0,   /* hd_hw_tex: the software texel read until the Switch has run the texture unit's */
    0,   /* frame_skip: every step's picture at its own VBlank, until the Switch times the skip */
    2,   /* frame_skip_max: two pictures dropped in a row at most */
    1,   /* arm7_fast_reply: a sound command list runs as it is sent (23 Dec: late frames after a load ended on its reply) */
    0,   /* cpu_trim: the per-frame CPU kept as it is until the Switch times the kept pictures and waits (CPU_TRIM) */
    0,   /* hd_save_list: the game's own lists page through the files as before; the port's list behind the setting */
    0,   /* cpu_census: no per-thread CPU census until the user asks (CPU2's measure; default off) */
    0,   /* ui_fixes: today's font reparse and whole 3D sequence redraws, until the Switch times the cache (UIFIXES) */
    0,   /* cpu2: the mission panel marks as before until the Switch times the gate (CPU2's part 2) */
    1,   /* hud_map_every: the minimap drawn every frame, as before (MAPEVERY) */
    1,   /* hud_slow_every: the not-live HUD pictures drawn every frame, as before (HUDSLOW) */
    0,   /* gpu2d_blocky: every element pixel composed place by place, as before (BLOCKY) */
    0,   /* gpu2d_shown: engine B's whole screen composed, until the Switch times the shown tiles (ONESCREEN) */
    0,   /* hitch_vram: every VRAM remap saves, clears and loads in full, until the Switch times the saving (HITCHVRAM) */
    0,   /* hitch_io: the save written and the scene's HD video opened on the game's thread, as before (HITCH_IO) */
    0,   /* hitch_text: HD text painted and KH2 art read as before (ui/hitch_text.h) */
    0,   /* unpack_cache: every sector of a packed file decoded as before, until the Switch times the cache (UNPACK_CACHE) */
    32,  /* unpack_cache_mb: 32 MB of kept unpacked results (the least recently used gone first) */
    0,   /* dump_graphics: no texture dump */
    0,   /* picture_fast: the picture's tiles drawn by the shaders as before, until the Switch times the _na ones (PICFAST) */
    0,   /* pic_full_fast: lower-screen and image tiles stay the generated shader's, until the Switch times the slim's (PICFULL) */
    0,   /* load_freeze: every load reads the bytes it asks for, until the Switch times the read-ahead (LOAD_FREEZE) */
    0,   /* gpu2d_sprites: the whole compose at a sprites-only change, until the Switch times the sprites' rectangles (SPRITES2D) */
    0,   /* pic_overlay: every rest tile walked every picture as before, until the Switch times the overlay (PICOVERLAY) */
    0,   /* fsr3d: the 3D at the picture's N as before, until the Switch shows the EASU-grown 3D (FSR3D) */
    0,   /* pic_piece_lean: every tile a piece reaches by the generated shader, until the Switch times the piece pass (PICPIECE) */
    0,   /* pic_quads: the compute walk draws until the Switch times the whole-pictures quads (PICQUADS) */
    256, /* hd_pool_mb: the HD graphics block held at its first 256 MB (HDPOOL, run66's close) */
    0,   /* fsr_mask: the plain grow until the Switch times the masked one (FSRMASK) */
    0,   /* mem_onescreen: both screens as before, until the Switch drops the secondary (MEMONESC) */
    0,   /* raster2d_probe: no probe until asked; when on, the slim tile shader timed once every 300 frames (RASTER2DPROBE) */
    1,   /* hd_3d_once_skin: a solid skinned polygon drawn once */
    0,   /* mem_roxas_only: every VBlank's picture as frame_skip decides, until the Switch keeps only Roxas's in the memories (MEMROXAS) */
    0,   /* raster2d: the compute compose draws every 2D frame until the Switch times the single-target raster (RASTER2D) */
    0,   /* hd_pool_smart: a full HD block emptied and refilled by id order every sync, until the Switch tries the smart one */
    0,   /* hd_pool_lru: a full HD block emptied whole, until the Switch tries evicting the least recently drawn */
    1,   /* models_evict: HD models not drawn for 30 s freed (the map was never erased: 2.4 GB in 22 minutes) */
    0,   /* hw_compress: render targets plain until the Switch measures the compression */
    192, /* hd_tex_ram_mb: 192 MB of HD texture texels kept on the CPU once the GPU has them (the least recently used freed, read again on demand); 0 no cap */
    0,  /* shader_harden: [graphics] shader_harden: 1 every .dksh is checked (sizes inside the module, a valid shader of the stage), each shader of a code block made with room for it starts on DK_SHADER_CODE_ALIGNMENT with DK_SHADER_CODE_UNUSABLE_SIZE reserved after it, and the shader cache is invalidated once before a block's first use; 0: as before */
    0,  /* clear_skip: [graphics] clear_skip: 1 the native 3D's per-frame clears (colour targets and depth/stencil) are left out when the values, targets and drawn area equal the last clear's and nothing was drawn since (clear_skip.h); a skipped count is logged every 300 frames; 0: cleared every frame, as before */
    0,  /* render_prio: [graphics] render_prio: 1 the window thread (present and compose) runs at priority 0x2C and every other pinned helper thread (not the sound, music, video or log threads) at 0x3B or lower-priority, so the helpers on cores 1 and 2 cannot starve the present; 0: priorities as the threads were made (thread_prio.h) */
    0,   /* occl_probe: a diagnostic, off in play */
    0,   /* screens_join: off (the old way) until the black menu panels are explained */
    1,   /* raster2d_skip_screens: the compose draws the Moogle shop and the mission lists (the raster faults there) */
    0,   /* raster2d_blend3d: off until the hardware shows the blends over the 3D right */
    0,   /* raster2d_gather: off until the hardware shows the replaced tiles and the pictures over the 3D right */
    1,   /* raster2d_cells: a raster2d frame tells the picture which cells changed */
    1,   /* native3d_lean: the same picture with fewer target writes */
    1,   /* room_line: a room entered under a message opens at once */
    1,   /* raster2d_keep: raster2d draws only the cells that changed */
    1,   /* vram_direct: texture uploads without moving the bank */
    1,   /* hd_3d_whole: solid HD polygons depth tested before shading */
    0,   /* kh2_camera: Days' own field camera */
    0,   /* auto_lock: a lost lock stays lost, as the game */
    1,   /* pic_overlay_images: tiles with HD images recorded and replayed too */
    1,   /* hd_load_late: a 3D HD texture's first read on core 3 */
    1,   /* hd_ahead: a loaded file's HD models and textures begun at the load */
    1,   /* capture_live: a scene showing its own display capture shown live */
    3,   /* seq_worker_core: the HUD's drawing worker on core 3 */
    3,   /* cloth_core: the game's tasks (cloth ticks) on core 3 */
    6,   /* dual_capture_every: the memories' second screen at 10 pictures a second */
    1,   /* dual_ds_models: the memories' second screen with the game's own models */
    1,   /* skin_carry: a skipped picture's GPU skinning run with the next one's */
    1,   /* skin_noblank: no CPU blank of the rows at request time (with skin_carry) */
    1,   /* near_clip: opaque room pieces whole on the GPU, clipped by the hardware */
    0,   /* probe_cycle: the 2-minute GPU split test in the first Twilight Town room (once a run) */
    0,   /* tt_test: Twilight Town's own counts in the log (tt_test.h): read 22 Dec, off since */
    0,   /* depth_prepass: off -- 1222s's test: only 5-17 solid draws a frame qualified, nothing to gain */
    1,   /* boot_first: the sound bank read before the game starts */
    0,   /* room_layers: off -- 1222q's lift moved 1,000-3,400 triangles a room: floating floor stones */
    1,   /* room_static: the rooms' lighting kept on the GPU */
    1,   /* skin_flat: the skinning kernel's grid sized to the triangles */
    1,   /* skin_fast: a skinned corner placed by one matrix the CPU made */
    1,   /* skin_list: a room piece's triangles in the view alone skinned */
    3,   /* rom_readers: the game files' preload, 3 files at once */
    1,   /* player_ahead: Roxas's HD model built on the title */
    1,   /* hud_first: the HUD's worker above core 3's loads */
    0,   /* room_floor_decals: a mod room's flat blended floor layers left out (the flashing floor) */
    1,   /* gpu_skin_runs: a GPU-skinned opaque mesh's triangles one record a run */
    1,   /* room_keep: models_evict leaves the rooms (a few MB of meshes; rebuilt, each is a held room_wait) */
    1,   /* dual_upper_skip: the memories' upper screen's copy, never shown, not drawn */
    1,   /* dual_copy_thread: the memories' lower screen's copy drawn on core 3 */
    1,   /* steady_pace: a press never moves a frame a VBlank (no 50 ms frame after it) */
    1,   /* sheets_ahead: the mods' HD 2D sheets read when the game loads their file */
    1,   /* hd_model_wait: the HD model waited for, never the DS's in its place */
    1,   /* room_list_ahead: a replaced world's rooms found on core 2 */
    1,   /* core_share: the HUD's worker and the imports on core 2 too when it is idle */
    1,   /* models_keep: the small HD models stay once read */
    0,   /* raster2d_lists: off until a Switch shows the world and mission selection right with the new 2D */
    1,   /* gpu2d_follow: only the dots a change of the 2D reaches composed again */
    1,   /* raster2d_camp: the new 2D in the camp menu too (seen right on the Switch, 24 Dec) */
};

/* input.c's steady_pace (the runtime does not include switch_sys.h) */
int khdays_switch_steady_pace(void)
{
    return settings.steady_pace;
}

/* sheets_ahead.c's sheets_ahead */
int khdays_switch_sheets_ahead(void)
{
    return settings.sheets_ahead;
}

/* models.cpp's hd_model_wait */
int khdays_switch_hd_model_wait(void)
{
    return settings.hd_model_wait;
}

/* models.cpp's models_keep */
int khdays_switch_models_keep(void)
{
    return settings.models_keep;
}

/* room_preload.cpp's room_list_ahead */
int khdays_switch_room_list_ahead(void)
{
    return settings.room_list_ahead;
}

/* room_line.c's room_line (the runtime does not include switch_sys.h) */
int khdays_switch_room_line(void)
{
    return settings.room_line;
}

/* models.cpp's models_evict (the runtime does not include switch_sys.h) */
int khdays_switch_capture_live(void)
{
    return settings.capture_live;
}

int khdays_switch_dual_ds_models(void)
{
    return settings.dual_ds_models;
}

int khdays_switch_dual_upper_skip(void)
{
    return settings.dual_upper_skip;
}

int khdays_switch_dual_copy_thread(void)
{
    return settings.dual_copy_thread;
}

int khdays_switch_dual_capture_every(void)
{
    return settings.dual_capture_every;
}

int khdays_switch_cloth_core(void)
{
    return settings.cloth_core;
}

int khdays_switch_seq_worker_core(void)
{
    return settings.seq_worker_core;
}

int khdays_switch_hd_ahead(void)
{
    return settings.hd_ahead;
}

int khdays_switch_models_evict(void)
{
    return settings.models_evict;
}

/* models.cpp's player_ahead (the runtime does not include switch_sys.h) */
int khdays_switch_player_ahead(void)
{
    return settings.player_ahead;
}

/* models.cpp's room_floor_decals (the runtime does not include switch_sys.h) */
int khdays_switch_room_layers(void)
{
    return khdays_switch_settings()->room_layers;
}

int khdays_switch_room_floor_decals(void)
{
    return settings.room_floor_decals;
}

/* models.cpp's room_keep (the runtime does not include switch_sys.h) */
int khdays_switch_room_keep(void)
{
    return settings.room_keep;
}

/* models.cpp's room_wait (the runtime does not include switch_sys.h) */
int khdays_switch_room_wait(void)
{
    return settings.room_wait;
}

/* events.c's frame_skip lever (the runtime does not include switch_sys.h) */
int khdays_switch_frame_skip(void)
{
    return settings.frame_skip;
}

/* events.c's mem_roxas_only lever (MEMROXAS) */
int khdays_switch_mem_roxas_only(void)
{
    return settings.mem_roxas_only;
}

int khdays_switch_frame_skip_max(void)
{
    return settings.frame_skip_max;
}

/* events.c's arm7_fast_reply lever (the runtime does not include switch_sys.h) */
int khdays_switch_arm7_fast_reply(void)
{
    return settings.arm7_fast_reply;
}

/* model_load.cpp's empty_fallback */
int khdays_switch_empty_fallback(void)
{
    return settings.empty_fallback;
}

/* model_load.cpp's mod_lod (model_lod.cpp) */
int khdays_switch_mod_lod(void)
{
    return settings.mod_lod;
}

/* model_load.cpp's mod_weld (model_lod.cpp) */
int khdays_switch_mod_weld(void)
{
    return settings.mod_weld;
}

/* model_load.cpp's room_prefetch */
int khdays_switch_room_prefetch(void)
{
    return settings.room_prefetch;
}

/* room_preload.cpp's room_preload (the runtime does not include switch_sys.h) */
int khdays_switch_room_preload(void)
{
    return settings.room_preload;
}

/* room_preload.cpp's room_preload_first */
int khdays_switch_room_preload_first(void)
{
    return settings.room_preload_first;
}

/* decode_ahead.cpp's byte cap (the runtime does not include switch_sys.h) */
int khdays_switch_decode_ahead_mb(void)
{
    return settings.decode_ahead_mb;
}

/* decode_ahead.cpp's setting itself: 0 when the lever is off (byte for byte today then -- not even
 * its funnel counts run), 1 on, 2 ab (khdays_switch_decode_ahead_on is the window's way) */
int khdays_switch_decode_ahead_setting(void)
{
    return settings.decode_ahead;
}

/* room_preload.cpp's room_early */
int khdays_switch_room_early(void)
{
    return settings.room_early;
}

/* model_load.cpp's room_cache (import_cache.h) */
int khdays_switch_room_cache(void)
{
    return settings.room_cache;
}

/* probe_cycle (native3d_deko3d.c): the probe's modes set while the game runs -- the one writer after the read */
void khdays_switch_set_probe(int on, int tiny_viewport, int skip_skinned)
{
    settings.gpu3d_probe = on;
    settings.probe_tiny_viewport = tiny_viewport;
    settings.probe_skip_skinned = skip_skinned;
    settings.probe_flat_tex = 0;
}

const KhdaysSwitchSettings *khdays_switch_settings(void)
{
    return &settings;
}

/* present_deko3d.cpp's channel to the card (files_switch.c declares it the same way). */
void log_present(const char *format, ...);

/* button_icons's words in settings.ini and the boot line (KhdaysButtonIcons's order). */
static const char *const button_icon_words[KHDAYS_ICONS_COUNT] = {"auto", "generic", "xbox", "playstation", "switch"};

/* The file written when the card has none: the defaults, one line each with its comment (the
 * parser takes a '#' the PC's way, with a space on each side of it). */
static const char settings_default_file[] =
    "# Kingdom Hearts 358/2 Days: the port's own settings. The Switch has no settings\n"
    "# menu, so this file is the menu, read once at the game's start. A line missing\n"
    "# here keeps the value written beside it; a value the game does not know is said\n"
    "# in present.log and the default kept. The old flag files in this folder\n"
    "# (twoscreens, dslayout, diagnostics) still work, and win over this file.\n"
    "\n"
    "screens = one          # one: the one-screen present; two: the reference's own two\n"
    "pad_layout = kh2       # kh2: the PC's KH2 preset by position; ds: the DS's own\n"
    "button_icons = auto    # the buttons the prompts show: auto, generic, xbox, playstation or switch\n"
    "diagnostics = off      # on: the hang trap, the stall sampler, the script traces\n"
    "camera_speed = 100     # the camera's rate, percent of the game's own, 25..200\n"
    "camera_invert_x = off  # on: the camera stick's left looks right\n"
    "camera_invert_y = off  # on: the camera stick's up looks down\n"
    "camera_dead_zone = 30  # percent of the stick's range the camera ignores, 5..90\n"
    "gpu3d = on             # on: the GPU draws the 3D; off: the CPU does (slower)\n"
    "gpu2d = on             # on: the GPU composes the 2D screens; off: the CPU does (slower)\n"
    "session_log = off      # on: the game's own log (mods, models) to logs/session-*.log\n"
    "fast_clocks = off      # off: stock clocks (default). on: CPU 1785, GPU 384, memory 1600 MHz (overclock)\n"
    "hd_graphics = on       # on: the mods' models and textures (KH2 Roxas...); needs gpu3d\n"
    "hd_rgb16 = off         # on: an opaque replacement picture's texels packed two RGB565 per word (half the memory, half its reading); a picture with any transparency stays RGBA8; needs hd_graphics\n"
    "hd_bc = off            # on: a mod's 3D textures kept compressed as BC1/BC3 blocks (.kbc beside their PNGs) and decoded by the shaders (about a quarter of the memory and reading; needs hd_graphics; without a .kbc the PNG is drawn as before)\n"
    "native3d = on          # on: the GPU's own triangles draw the 3D (faster); off: its compute shader; needs gpu3d\n"
    "hd_picture = off       # on: the GPU draws the picture at 720p handheld, 1080p docked; needs gpu2d and gpu3d\n"
    "hd_scale = 0           # the HD picture's sharpness: 0 the display's (4 handheld, 5 docked), 1..6 your own\n"
    "hd_scale_docked = 0    # docked's own hd_scale (the GPU twice as fast there: e.g. 4 with hd_scale 3); 0: hd_scale's\n"
    "hd_3d = off            # on: the HD picture's 3D drawn sharp at its size (slower GPU); off: the DS's, grown\n"
    "hd_cull = cpu          # cpu: the CPU lists what reaches each tile, the HD pass skips the rest (faster); on: the GPU lists them (it hung); off: none\n"
    "hd_2d = off            # on: the menus' 2D (and HD text) drawn at the HD picture's size, sharp; all: the field's HUD and dialogue too (costs more); off: the DS's\n"
    "hd_3d_keep = off       # on: hd_3d stays sharp even when the GPU is too slow for it (lower frame rate); off: it falls to 1x and climbs back once the scene is light again\n"
    "seq_late = on          # on: the GPU's triangles draw all but the HUD's sequences, the slow compute only those (faster); off: the compute draws all from the first\n"
    "hd_texcache = off      # on: the 3D reads the HD textures through the GPU's texture cache (test: faster?); off: plain reads\n"
    "hd_2d_once = on        # with hd_2d: each DS dot composed once, at HD only where HD tiles are (fast); off: every pixel\n"
    "upscale = linear       # fsr: AMD FSR 1 (EASU) grows the HD picture to the screen, sharper edges (for hd_scale 3 or less); linear: plain\n"
    "hd_2d_scale = 0        # with hd_2d: the 2D's (and text's) own sharpness, 1..6 below hd_scale is faster (2 at hd_scale 3: under half the 2D's cost); 0: hd_scale's\n"
    "hd_depth24 = off       # on: the 3D's depth buffer in half the memory (24-bit, the DS's own), its depth tests faster (test: same picture?); off: 32-bit float\n"
    "hd_serial = off        # on: the GPU draws the 3D after the 2D, not both at once taking turns (test: faster? and true timings); ab: the two ways in turn every 300 frames, each timed in the log; off: both at once\n"
    "hd_2d_rows = off       # on: each 2D pixel looks only at the sprites on its row, not all 128 (test: faster 2D? same picture?); off: all\n"
    "hd_2d_ab = off         # test: hd_2d_once and hd_2d_rows taken in turn every 300 frames, each way timed in the log; off: as set\n"
    "hd_3d_once = off       # on: 3D polygons with a fully opaque HD texture drawn in one pass, not two (not the GPU-skinned models: they still draw twice) (test: faster 3D? same picture?); off: two\n"
    "hd_zcull = off         # on (needs hd_depth24): the GPU skips hidden 3D pixels early (Z-cull) and compresses the depth (test: faster 3D? same picture?); off: not\n"
    "hd_3d_cache = off      # on: the 3D reads the DS's textures through the GPU's texture cache (test: faster 3D? same picture?); ab: on and off in turn every 300 frames, each timed in the log; off: plain loads\n"
    "hd_3d_slim = off       # on (needs hd_texcache or hd_3d_cache = on): the commonest 3D polygons (HD texture, plain colour mode) drawn by a small shader of their own (faster 3D, the same picture); ab: on and off in turn every 300 frames, each timed in the log\n"
    "hd_3d_early = off      # on (needs hd_3d_cache = on): the second (translucent) draw of a polygon drawn twice skips the pixels the first drew before shading them (faster 3D; a rare soft edge may go missing where two polygons of one ID overlap); ab: on and off in turn every 300 frames, each timed in the log\n"
    "hd_3d_cutout = off     # on (with hd_3d_once): 3D polygons whose HD texture is cut out (each texel clear or solid, like leaves and fences) drawn in one pass, not two; its far, smaller copies keep hard edges (faster 3D); ab: one and two passes in turn every 300 frames, each timed in the log\n"
    "hd_2d_probe = off      # test: ab: the 2D real, without the port's elements, without HD tiles and without sprites in turn every 300 frames, each timed in the log; off: real\n"
    "hd_2d_quads = off       # on (with hd_2d): the elements drawn as the GPU's quads over the composed picture, the 2D composed once a DS dot (fix 4: faster 2D, the same picture; the once pass at 2x comes with it); off: every pixel composes them\n"
    "hd_2d_bilinear = off    # on (with hd_2d): HD tiles drawn larger than their texels (art smaller than hd_scale) sampled bilinear (4 taps) instead of Catmull-Rom (16): a little softer; off: sharpest\n"
    "hd_2d_fast = off        # on (with hd_2d): the HD tiles' area average done as an unrolled 2 x 2 (the same picture bit for bit; test: faster?); ab: on in odd 300-frame turns (gpu2d logs which); off: the general loop\n"
    "hd_2d_texcache = off    # on (with hd_2d): the 2D reads the HD tiles through the GPU's texture cache, as hd_texcache does for the 3D (the same picture; test: faster?); ab: on in turns 2-3 of every 4 (with hd_2d_fast = ab, all four pairs); off: plain reads\n"
    "hd_2d_bands = on        # on (with hd_2d_quads, B2): the compose's under-text elements drawn into per-slot band images first, their per-dot walk gone; off: only the quads' over-picture elements, as before B2\n"
    "hd_2d_split = off       # on: an engine's frame with no elements (plain: none and no HD tiles either) composed by a smaller specialised shader, the same picture; ab: on and off in turn every 300 frames, each timed in the log; off: the one big compose\n"
    "gpu2d_split = off       # on: the 2D's pixels pass composed one DS dot a thread and the elements' five walks merged into one (the same picture bit for bit; test: faster?); ab: on and off in turn every 300 frames, each timed in the log; off: today's per-pixel compose\n"
    "gpu2d_screen_rows = off # on (with gpu2d_split): a place visits only the elements whose rows reach its output row (the row lists' screen side); ab: on and off in turn every 300 frames, each timed in the log's gpu2d line (with gpu2d_split = ab the two turn together -- gpu2d_split = on and this ab measures the masks); off: every place walks every element\n"
    "gpu2d_hoists = off      # on (with gpu2d_split): the layer walk, the OAM scan and the fold's plan capture their per-dot work once per dot, each place paying only what moves with it (the same picture bit for bit; the walks' per-place samples and marks unchanged); ab: four 300-frame turns on and four off, its own turn bit so it never turns with gpu2d_screen_rows, each timed in the log's gpu2d line; off: every place re-walks the dot\n"
    "lean_memory = off      # on: the game's memory window holds only what the game uses (its heaps 64 + 128 MB): about 800 MB more free memory; off: one flat 1 GiB block\n"
    "room_wait = off        # on: a room of a world a mod replaces (Twilight Town) is waited for, the game's time held, before it is drawn (no grey stand-in slabs as a scene starts); off: built on a worker, the stand-in drawn meanwhile\n"
    "empty_fallback = off   # on: a mod's model file with no meshes in it leaves the game's own model drawn; off: it replaces the game's with nothing (a world the same mod replaces draws its grey stand-in otherwise)\n"
    "mod_lod = off          # off: a mod's models as they are built; 75 or 50: each skinned mesh simplified to that percent of its triangles at load (less CPU skinning in heavy scenes; borders, seams and cuffs hold). Rooms' and static meshes are never simplified\n"
    "mod_weld = off         # on: each mod mesh's identical vertices merged into one when the model loads (lossless: every triangle draws exactly as before; ~3x fewer vertices to skin and keep in GPU memory, Twilight Town's rooms included); off: the meshes as the loader builds them\n"
    "hd_layer_bias = off    # on: a mod's blend layers (vertex alpha, laid on a floor) drawn a hair nearer, so they stop z-fighting the floor under them (test: floor steady, no flicker?); off: as before\n"
    "room_prefetch = off    # on: a mod model's PNG with a .kbc beside it is not decoded when the model loads (only where the .kbc is not taken): rooms build faster; off: every PNG decoded\n"
    "gpu_skin_static = off  # on (with gpu_skinning): a mod mesh with no skeleton (Twilight Town's rooms) is skinned by the GPU too (the same rows); off: it skins on the CPU\n"
    "gpu_skin_guard = off   # on (with gpu_skinning): an opaque mod triangle crossing the screen's sides is drawn from the GPU's rows (the hardware clips it) instead of being clipped on the CPU; off: the CPU clips it\n"
    "skin_carry = on        # on: GPU work the window skipped with a frame is run with the next frame (the room no longer blank for a frame: the green flash before a cutscene); off: as before\n"
    "skin_noblank = on      # on (with skin_carry): the CPU no longer blanks every GPU room piece's output first (a big cost in KH2 rooms); off: blanked as before -- turn off if pieces show garbage for a frame\n"
    "near_clip = on         # on: KH2 room floors near the camera drawn wholly by the GPU, which clips them itself (much less CPU work in mod rooms); off: the CPU clips them triangle by triangle as before -- turn off if a floor near the camera tears or vanishes\n"
    "probe_cycle = off      # on: once a run, in the first Twilight Town room, ~1 minute of GPU timing (the 3D plain white every 10 s: the test), then normal; off: never\n"
    "tt_test = off          # on: in Twilight Town the log says each room's new pictures a second and what held each freeze, and for its first 90 s times the old pixel shaders against the new (the same picture); off: nothing\n"
    "depth_prepass = off    # on: the rooms' solid shapes' depth drawn first, each pixel then shaded once (same picture); ab: on and off by turns (to measure); off: as before\n"
    "boot_first = on        # on: the sound bank read in one go before the game starts (title in a few seconds, not ~18); off: as before\n"
    "room_layers = off      # on: a room's floor pieces lying on other floor pieces drawn on top every frame (no flashing floor); off: as before\n"
    "room_static = on       # on: the rooms' lighting worked out once and kept on the GPU (the GPU's room pass a few ms lighter); off: worked out every frame, as before\n"
    "skin_flat = on         # on: the GPU's skinning pass launched for the triangles it has (a room's small pieces no longer launch the biggest piece's work); off: as before\n"
    "skin_fast = on         # on: the GPU places each corner of a mod model or room with one matrix made ahead by the CPU (walls and floors do far less work, the same picture); off: as before\n"
    "skin_list = on         # on: a mod room's pieces send the GPU only the triangles in view (busy castle scenes no longer fall back to the CPU; the same picture); off: all of them, as before\n"
    "rom_readers = 3        # the game files read into memory at the start by this many threads at once (1-4; 1: one at a time as before)\n"
    "player_ahead = on      # on: Roxas's HD model built in the background on the title screen (the first world load as quick as the next); off: built at the world's entry\n"
    "hud_first = on         # on: the HUD's pictures drawn ahead of the loads (Roxas's face at once on the first world load); off: after them, as before\n"
    "room_floor_decals = off # off: a KH2 room's flat see-through layers painted on its floors are left out (they flashed: the Back Alley); on: drawn\n"
    "gpu_skin_runs = on     # on: a GPU-drawn room piece's triangles sent as a few runs instead of one by one (less CPU work a frame, the same picture); off: one by one as before\n"
    "gpu_skin_chunks = off  # on (with gpu_skin_partial): a big room piece's runs of triangles wholly off the screen are left out before the CPU places their corners; off: every corner placed\n"
    "cull_frustum = off     # on: a mod's room pieces, their parts grouped by place and their triangles are left out when wholly off the screen (its true sides plus 10%) or behind the camera, before the GPU skins or draws them (the same picture, fewer triangles); off: only what lies past twice the screen's width or height\n"
    "gpu_skin_needed = off  # on (with gpu_skinning): the GPU skin kernel lights only the triangles that can be drawn (not facing away, not wholly off the screen), a smaller kernel; the same picture; off: every corner skinned and lit\n"
    "room_preload = off    # on: a world a mod replaces entered (Twilight Town), its other replaced rooms built on the worker one at a time before the game asks for them -- and, with room_prefetch, their PNGs beside a .kbc not opened at import either (the .kbc's own size stands; a re-staged PNG is no longer caught by the size check); off: each room built when the game first draws it\n"
    "room_preload_first = off # on (with room_preload): the entered room's own siblings built ahead first (tt_06_1 -> tt_06_2), then the smallest file first (Twilight Town's 60 MB tt_02 last), and none started until 1 s after the scene began or the game's own room build ran -- the scene's first second (its rooms, its music, the clock tower intro) keeps the SD card to itself; off: the archive's order, the first started at once\n"
    "room_early = off      # on: the first replaced room a scene's HD video or a world's read led to is learned (switch/khdays/room_early.txt) and, the next time, built from that moment on -- Twilight Town's intro room (the clock tower) is ready when the video ends instead of waited for; also the world's other rooms queued after the game's own build starts, not before; off: each room built when the game first draws it\n"
    "room_cache = off      # on: a mod's glTF model (Twilight Town's rooms) kept beside it as <file>.kmc the first time it loads (its pictures' .kbc blocks and the texels of the few PNGs it decodes in it too; or made on the Mac: stage-switch-mods.py --room-cache) and read back in one read after, no picture opened -- the room built in a fraction of the time; a changed model file is noticed and read again (delete the .kmc files after re-staging only pictures); needs room_prefetch and hd_bc as the .kmc was made with; off: every model file parsed and every picture opened at each load\n"
    "hd_2d_gl = off          # on: the raster 2D backend takes the frames its coverage allows (quads, the elements' fold atlas, one stack pass -- the field's HUD included); ab: the raster and the compute in turn, each timed; off: the per-pixel compute emulation\n"
    "hd_2d_pre3d = on        # on (with hd_2d): where the dots pass proves no 2D shows over the wide 3D at a DS dot, its pixels composed of the 3D alone, the 2D never fetched (faster 2D, the same picture); off: every pixel walks the 2D\n"
    "hd_2d_dump = off       # debug: on (with gpu2d) writes the composed screens and the used band blocks as BMP files into logs/ -- every scene's first banded frame and every compose over 50 ms; capture (the SwitchGL migration): one frame every ~900 composes with ALL its inputs (the memory areas, the layer3d) for the offline frame-diff harness -- capture with hd_2d_once = off and hd_2d_quads = off, off again after; the game hitches a moment each\n"
    "hd_3d_slim_ds = off    # on (with hd_3d_slim): the 3D polygons without an HD texture by a slim shader too (the 3D's biggest cost); ab: on and off in turn every 300 frames, each timed in the log\n"
    "hd_bench = off         # test: on runs every test in turn, each beside slices of its base setting (~12 s each, ~2 min a cycle; stand still in a field 4+ min), pairs whose scene changed left out; a table of their times in present.log; the tests' own settings then ignored\n"
    "hd_3d_ds_probe = off   # test (with hd_3d_ds_decode on): ab, the slim DS pixels in turn real, one texel, no texel read, opaque, each timed in the log\n"
    "hd_3d_ds_decode = off  # on (with hd_3d_slim_ds): their DS textures decoded once a picture on the GPU, each pixel then reads one word; ab: on and off in turn every 300 frames, each timed in the log\n"
    "hd_3d_ds_lean = off    # on (with hd_3d_ds_decode): a lean shader for those DS pixels (no decode of its own, float maths) when all their textures are decoded\n"
    "hd_3d_ds_wrap = on     # on (with hd_3d_ds_lean): its polygons that repeat or clamp both ways drawn without the per-pixel wrap choice (faster 3D?); ab: on and off in turn every 300 frames, each timed in the log\n"
    "hd_2d_drop = off       # on: a 2D too slow for the GPU at N (a heavy cutscene) composed at the DS's size until the scene is light again\n"
"kh2_pause = on         # off: the game's own DS pause instead of the Menu Overhaul's KH2-look one\n"
    "seq_split = on         # on: the KH2 HUD's pictures drawn by two cores (half the rows each); off: the window thread alone\n"
    "seq_gpu = off          # on: the KH2 HUD's pictures drawn by the GPU (kh2_sequence.comp; speckles); off: by the CPU\n"
    "seq_async = on         # on: the CPU draws the KH2 HUD's pictures in the background, shown a frame or two later; off: the frame waits for them\n"
    "seq_every = 3          # with seq_async: a HUD picture (minimap, INFORMATION) shown again at most every N frames; each one redraws that screen's 2D on the GPU\n"
    "hd_2d_precise = on     # on: a refilled HUD/text picture redraws only the 2D that shows it; off: any refill redraws both screens' 2D\n"
    "probe_log = off        # on (with session_log): why the text/HUD replays were defeated, a line each time (slow)\n"
    "hd_2d_reuse = off      # test: on: a 2D dot whose verdict, 3D bits and first colour match the last compose keeps its pixels (faster 2D; may leave a sub-dot detail stale up to 8 frames)\n"
    "seq_half = on          # on: the KH2 HUD's wide bars (INFORMATION, the examine bar) drawn at half resolution, a quarter of the CPU work; off: full\n"
    "seq_3d = on            # on: the HUD's 3D sequences (the examine triangle/\"?\") drawn once on the CPU at half resolution, the GPU reads one texel; off: every quad on the GPU (slow)\n"
    "seq_tiles = on         # on: raster3d.comp works only where the examine mark's visible pixels are (its polygon covers nearly the screen); off: its whole polygon\n"
    "seq_marks = on         # on: the marks in the 3D (the Talk/Examine triangle, lock-on, hearts, prizes) drawn by a small fast shader of their own, the same picture; ab: on and off in turn every 300 pictures, timed; off: by the slow general one\n"
    "skip_logos = off       # off: the three logos before the title play, + or A skips them; on: straight to the title every time\n"
    "hd_pic_split = on      # on: the HD picture's plain tiles drawn by a small fast shader, the rest by the full one; ab: on and off in turn every 300 pictures, timed; off: all by the full one\n"
    "hd_pic_fast = off      # on: the HD picture's walk reads its ground (the 3D's finished texel, the backdrop) only where it needs it, not before the walk (the same picture); ab: on and off in turn every 300 pictures, timed; off: as before\n"
    "pic_fold = off         # on (with hd_pic_split): an animated picture's tiles fold into the split's buckets too -- a tile any piece can reach drawn by the generated shader's own per-tile lists (the same picture: the piece walk it draws unsplit), the piece-free tiles by their class with the flat ground; ab: on and off in turn every 300 pictures, each timed in the pic: line (keep hd_pic_split = on; never ab both); off: an animated picture unsplit, as before\n"
    "pic_buckets = off      # diagnostic: on: the log's pic line gains the tiles each picture's dispatches drew and the pictures hd_pic_split left out with why; ab: the numbers in turn every 300 pictures; off: as before\n"
    "pic_fast = off         # on (with hd_pic_split): the picture's piece-free rest tiles (see-through map and panels, KH2 HUD images, 3D, round and repeated shapes) drawn by a slim shader (no shared memory, no spills) instead of the generated one -- a tile any piece can reach stays the generated shader's, piece walk and all (pic_fast.h); the same picture; ab: on and off in turn every 300 frames (the ab turn), each window timed in the log's pic_fast line, labelled with the window that just ran; off: as before\n"
    "pic_slim_anim = off    # on (with pic_fast): the slim shader draws an animated picture's piece-free, wholly-unflagged rest tiles too -- its ground is the flat word the slim's backdrop_at returns with no backdrop to sample (the same flat copy pic_fold gives the lean/walk tiles); a tile any piece can reach, or any flagged one (KOF_LOWER/KOF_3D/KOF_IMAGE/unnamed), stays the generated shader's (pic_fast.h, docs/ai-tasks/pic-slim-anim.md); ab: on and off in turn every 300 frames (the ab turn), each window timed in the log's pic_slim_anim line, labelled with the window that just ran; off: as before\n"
    "pic_raster = off       # on (with hd_pic_split): the picture's lean tiles (the ground, and tiles one plain shape reaches) drawn as rasterised quads (picquad.vert/frag) instead of the lean compute pass -- the walk/rest tiles by today's shaders, drawn over the quads; tutorial and movie scenes unchanged (docs/ai-tasks/pic-raster-design.md); ab: on and off in turn every 300 frames (the ab turn), each window timed in the log's pic_raster line, labelled with the window that just ran; off: as before\n"
    "hd_pic_walk = off      # on (with hd_pic_split): picture tiles holding only the HUD's shrunk, keyed or faded shapes take their own small shader (onescreen_walk.comp) instead of the full one (the same picture); off: as before\n"    "hd_2d_dirty = off      # on: the 2D compose runs only over the part of the screen whose 2D changed since the last one (the rest kept, the same picture); off: the whole screen each time\n"


    "movies = hd            # hd: the HD videos (data/cutscenes/cinematics/hd<id>.mp4) play in the movies' places; ds: the game's own pictures\n"
    "hd_movie_hw = off      # on: the HD video decodes on the console's own NVDEC block (fast, untested); off: software\n"
    "hd_movie_threads = 2   # the HD video's software decoder threads, 1..4 (more: faster decode, more CPU)\n"
    "hd_movie_sound = on    # on: the videos' own sound is played; off: the picture alone\n"
    "reuse2d = on          # on: compose2d reuses an engine's unchanged 2D picture (skip the compose, faster); off: always compose (a stale HUD is worse than a slow frame)\n"
    "frame_interp = off    # on: the window thread keeps two 3D frames and logs 'interp: X% pairable' (measures whether 60 fps interpolation is possible; draws nothing new)\n"
    "present60 = off       # on: re-present the last finished picture every VBlank (frame doubling to 60; no visual change; watch the present: pacing)\n"
    "shape_cache = off     # on: the HD picture reads each tile's shape words once for its texels, not by each (same picture; test: faster?); off: as before\n"
    "piece_cache = off     # on: the piece walk reads each piece's rectangle once a tile, not by each texel (same picture; test: faster?); off: as before\n"
    "key_cache = off       # on: the colour keys read once a tile, not by each tap of each texel (same picture; test: faster?); off: as before\n"
    "frame_gen = off       # on (with present60): one frame generated between two real ones (lsfg; needs its shader cache in sdmc:/switch/khdays/lsfg/Cache/: manifest.bin + NN.dksh, the player's own like the ROM); off: the gap re-shows the real frame\n"
    "frame_gen_dump = off  # on: frame_gen writes its 120th generation's two real frames and the generated one to logs/fg-*.rgba (debug)\n"
    "frame_gen_lean = off  # on: frame_gen runs only its prepass (~1/3 of the work) on real frames whose generated frame will not be shown; off: the whole flow every time\n"
    "hd_2d_text = off       # on (with hd_2d_quads, hd_2d_scale below hd_scale): the text drawn apart at hd_scale over the 2D at hd_2d_scale -- sharp text, the 2D's cost\n"
    "hd_3d_clip_tiles = off # on: a scene with a KH2 model's clip volumes keeps the fast native 3D, the compute redrawing only the tiles the volumes touch; ab: on and off in turn, timed; skip: the volumes left out, no redraw (fastest; the world may show through the coat)\n"
    "hd_3d_ds_cache = off   # on (with hd_3d_ds_decode): decoded DS textures kept across pictures, decoded again only when their VRAM pages change\n"
    "hd_3d_split = off      # test: ab: the 3D real, HD plain, DS slim plain, the rest plain, no second draws, all plain in turn every 300 frames, each timed in the log; off: real\n"
    "hd_3d_probe = off      # test: ab: the 3D's pixels real, plain (vertex colour), without textures and with the DS's textures in turn every 300 frames, each timed in the log; off: real\n"
    "hd_pipeline = off      # on: the CPU prepares the next frame while the GPU still draws this one (test: faster?); off: one after the other\n"
    "gpu_overlap = off      # on (with hd_pipeline): the next frame's 2D and 3D are sent to the GPU while the last picture still draws (no GPU idle gap between frames; the same picture); off: the CPU waits the picture first\n"
    "dyn_res = off          # on (with hd_3d): dynamic resolution for the 3D only: while the GPU's frame runs over dyn_res_target ms the 3D draws at 2.75x then 2.5x and lower (never under dyn_res_min; hd_scale 3's 3x), back at hd_scale in calm places; the 2D (HUD, menus, text) always at hd_scale; off: the 3D always at hd_scale\n"
    "dyn_res_target = 31    # with dyn_res: the GPU's frame time aimed under, ms (33 is 30 fps)\n"
    "dyn_res_min = 2.5      # with dyn_res: the lowest the 3D's scale may drop to (2.5, 2.25 or 2.0x the DS's), one step at a time while over dyn_res_target\n"
    "dyn_res_fsr = off      # with dyn_res: sharp: the shrunk 3D grown back bilinear plus a cheap 5-tap sharpen fused in the same pack (the 3D only, never the 2D); on: FSR 1 (EASU, sharper still, costly); off: bilinear\n"
    "gpu3d_probe = off      # diagnostic: on: every 5 s the log's gpu3d_probe lines: the 3D's GPU ms by draw group (rooms, skinned, DS, translucent, shadows, effects, pack) with their triangles, vertices and HD textures read; the 3D then waits the 2D (true timings), a little slower\n"
    "probe_tiny_viewport = off # with gpu3d_probe, diagnostic: on: the 3D draws into a 1x1 scissor (no pixels: what is left is the vertex/triangle cost; the picture breaks)\n"
    "probe_flat_tex = off   # with gpu3d_probe, diagnostic: on: the 3D reads each HD texture as one white texel (no texture traffic; the picture breaks)\n"
    "probe_skip_skinned = off # with gpu3d_probe, diagnostic: on: the skinned mod characters not drawn\n"
    "probe_skip_rooms = off # with gpu3d_probe, diagnostic: on: the mods' static meshes (rooms, props) not drawn\n"
    "probe_skip_ds = off    # with gpu3d_probe, diagnostic: on: the game's own opaque DS polygons not drawn\n"
    "gpu2d_empty = off      # on (with gpu2d_split): a DS dot whose HD tiles and element images are clear under it is composed once, not at each of its places (the HUD's mostly clear full-screen frames made nearly every dot compose 4-9 times); the same picture; ab: on and off in turn every 300 frames (keep gpu2d_hoists and gpu2d_screen_rows off), each timed in the log's gpu2d line; off: as before\n"
    "gpu2d_dirty = off      # on (with gpu2d_split): a frame whose only change is its elements' HD pictures (the face's, the log's; the shape, pages and description the same) composes just the changed elements' rectangle at both their old and new places, the rest of the screen kept from the compose before (a moved or vanished element ghosts if its old place is left out; on a scene or text change the whole screen composes as before); ab: on in odd 300-frame turns (keep gpu2d_hoists and gpu2d_screen_rows off), each timed in the log's gpu2d line; off: as before\n"
    "gpu2d_dirty3d = off    # on (with gpu2d_dirty): a compose whose engine's 3D layer also changed composes only the 3D's changed rectangle (and the elements' rectangle where there is one), not the full screen -- the partial compose's 3D-only dots pass and full-grid pixels pass, and the whole_a compose whose 2D is all the same (the story card's engine A whole: every dot outside the rectangle reads byte-identical inputs and keeps the compose before's pixels, the 3D re-blended in them); a camera's move makes the 3D rect near full: it composes whole then (the log's gpu2d_dirty3d line says bounded vs whole and the rectangle's mean); ab: on in odd 300-frame turns; off: as before\n"
    "gpu2d_sprites = off    # on (SPRITES2D): a compose whose only change is the sprites' words (every page, picture, layer, window and element the same) composes only the changed sprites' old and new boxes (rounded out to 8-dot groups, with the quads' rectangles in the dirty union), not the whole screen; a mosaic or any other change keeps the whole compose; every 8th compose stays a true whole; ab: on and off in turn every 300 frames (lever_turn's bit 0), each counted in the log's gpu2d_sprites lines with the window's mean 2D time; off: as before\n"
    "fsr3d = off            # on (with hd_picture, hd_3d): the 3D drawn at hd_scale (hd_scale_docked) and grown by FSR 1 EASU to the game image (picture at 4 handheld, 6 docked), the 2D stays linear; use dyn_res = off; ab: on and off every 300 frames, the log's fsr3d line; off: as before\n"
    "pic_overlay = off      # on (with pic_fast): a picture's rest tiles whose 2D, shapes and pictures did not change since they were recorded are only replayed over the new 3D (a stored overlay, no shape walk); a tile whose input changed, or that a piece, a 3D over the 2D or an unnamed flag reaches, is walked and recorded as before; ab: on and off in turn every 300 frames (the ab turn), the log's pic_overlay line names the window and its picture ms; off: as before\n"
    "pic_piece_lean = off   # on (with hd_pic_split and pic_fold): an animated picture's tile that a piece reaches and that holds no shape, or one plain shape, is drawn by a small shader (the plain tiles' pass with the animated ground's piece walk) instead of the generated one; the same picture; a tile with any other shape stays the generated shader's; ab: on and off in turn every 300 frames (the ab turn), the log's pic_piece_lean line names the window and its animated pictures' ms; off: as before\n"
    "pic_quads = off        # on: the whole picture pass (the ground, every shape, the image layer, the brightness rule) drawn as GPU-rasterised quads (picquads.vert/frag) in the walk's priority order, the compute walk skipped; a frame with anything the quad path cannot express (a piece, a 3D over the 2D, an unnamed flag, a fade run of images, ...) keeps today's whole compute pass and its reason is counted in the log's pic_quads line; ab: on and off in turn every 300 frames (the ab turn), the log's pic_quads line names the window and its picture ms on vs off; off: as before\n"
    "hd_pool_mb = 256       # the most MB the HD replacement graphics may take on the GPU; when full they are emptied and refilled with what is on screen (a short hitch). 0: grow up to 1 GB (can run out of memory and close the game)\n"
    "fsr_mask = off         # on: the grow to the screen takes FSR 1's EASU with a light sharpening on the picture's 3D texels (the picture pass marks the 3D's own in the picture's alpha) and the plain bilinear on the 2D, HUD and text -- sharp 3D, no ringing on the 2D; only where the picture is grown (hd_scale 3 or less, as upscale = fsr); ab: on and off in turn every 300 frames (the ab turn), the log's fsr_mask line names the window, its upscale pass GPU ms on vs off and the frame's total; off: as before\n"
    "mem_onescreen = off    # on: the story's memories (the 3D on both screens, the DS's capture/swap of the two fights) show the upper screen alone at the gameplay layout -- Roxas's live view full size -- and the lower screen's picture, noise and 2D compose are skipped (its halves and INFORMATION banner gone); off: as before (the two screens as one, joined in the middle)\n"
    "raster2d_probe = off   # on (RASTER2DPROBE, STUDY-2D-RASTER's step 1): once every 300 frames the slim tile shader is micro-benchmarked on the real GPU -- about 2M fragments of instanced 8x8 tile quads (the map entry decoded in the vertex stage, an indexed-texel + palette lookup in the fragment, synthetic DS-shaped tile/palette data) drawn into a throwaway render target nothing reads, bracketed by GPU timestamps read a frame or more later; the log's raster2d probe line: fragments, ms, ns per fragment (pass if <= 3 ns). Never the displayed picture, never a held frame; off: as before (no probe)\n"
    "hd_3d_once_skin = on   # on (with gpu_skinning): the GPU-skinned mod polygons (characters, props) whose texture is fully opaque and whose mesh is not translucent drawn in one pass, not two, as hd_3d_once does the rest (faster 3D, the same picture); ab: on and off in turn every 300 frames (lever_turn's bit 0), each timed in the log's once_skin line; off: two passes\n"
    "mem_roxas_only = off   # on (needs mem_onescreen on): in the story's memories the VBlanks that show Sora's fight are never captured and Roxas's are never dropped for load -- Roxas's view then updates on every one of its VBlanks (up to ~30 a second) instead of ~13. The game still draws both fights (its state, timers and the event's end are untouched); only which finished pictures are taken changes. The log's mem_roxas_only line says when it engages; off: as before\n"
    "raster2d = off         # on (RASTER2D, docs/STUDY-2D-RASTER.md): an engine frame the gate qualifies (non-HD text BG layers, normal sprites, WIN0/WIN1; no elements, blend, mosaic, 3D, affine or bitmap) is DRAWN into the picture's image as rasterized 8x8 tile quads in priority order, bit-identical to the compose, instead of composed by the compute shader; every other frame falls back to the compose; ab: on and off in turn every 300 frames (lever_turn's bit 0), each timed in the log's raster2d line; off: the compute compose as before\n"
    "hd_pool_smart = off   # on (HDPOOLSMART): a full HD block places what the frame draws first and is emptied only when a drawn picture has no room, not every sync (15 Dec: 200 ms of copying a frame, the character and HUD text missing); off: as before\n"
    "hd_pool_lru = off     # on (HDPOOLLRU): a full HD block evicts only the least recently drawn pictures (never one drawn this or the last frame) until the drawn ones fit, not everything (a 700-780 ms frame, 8 times in 4 minutes); emptying all stays the last resort; off: as before\n"
    "models_evict = on      # off: HD models are kept for the whole session; on: one not drawn for 30 s (a room: 2 min) is freed, oldest first, while more than 32 are loaded (reloaded as on first use if needed again)\n"
    "room_keep = on         # on (with models_evict): a mod's rooms (Twilight Town's) are never freed while their meshes stay under 256 MB, so a door finds its room built (no wait, the music not cut); off: a room not drawn for 2 min is freed and built again, the game held, at its next door\n"
    "hw_compress = off      # on: the depth target and the colour targets only drawn and sampled (hd_2d_text's) use the GPU's memory compression (less memory traffic, the same picture); the load/store targets stay plain; ab: same as on (image flags are fixed when made)\n"
    "hd_tex_ram_mb = 192   # how many MB of HD texture texels read from a file (mod PNG/.kbc) the CPU may keep once the GPU holds them, the least recently used freed and read again from the file when drawn again (0-1024; 0: no cap, as before)\n"
    "occl_probe = off      # diagnostic: on: once every 300 frames the HD model draws are queried (samples passed) and the log's occl_probe line says how many were fully hidden; needs gpu3d, hd_graphics\n"
    "screens_join = off    # on: freed HD-screen picture room is joined and reused (memory fix); off: the old way\n"
    "raster2d_skip_screens = on  # on: raster2d draws nothing while the Moogle shop (ov026) or a mission list (ov025, ov008) is open, the compose draws them; off: raster2d everywhere\n"
    "raster2d_camp = on     # on: the new, faster 2D draws the camp menu and its lists too, never the Moogle shop; off: the old one there, if text is left behind\n"
    "raster2d_lists = off   # on (a test, not yet seen on a Switch): the new, faster 2D also draws the castle's screens (choosing a world and a mission); never the Moogle shop. Off again if text is left behind or the game stops there\n"
    "gpu2d_follow = on     # on: when a text, a picture or a list's scroll changes on the 2D screens, only the dots it reaches are drawn again (the same picture, faster page changes); off: the whole screen each time\n"
    "shop_text_keep = on   # on: the Moogle Shop writes its list and description again only when a word of them changed (the same picture; it was 20 fps); off: every frame, as the DS does\n"
    "raster2d_blend3d = off  # on: raster2d also draws the frames whose 2D blends on the engine with the 3D (the field's HUD); off: the compose draws those\n"
    "raster2d_gather = off   # on: raster2d also draws the frames with HD tiles or HD pictures over the 3D (needs hd_2d_bilinear off); off: the compose draws those\n"
    "raster2d_cells = on   # on: a frame raster2d drew tells pic_overlay which 8x8 cells changed; off: the whole screen; ab: turns\n"
    "native3d_lean = on    # on: the 3D writes fewer targets for the same picture (solid draws unblended, HUD marks read the depth buffer); off: as before; ab: turns\n"
    "room_line = on        # on: a room entered while a message is up opens at once, its own message follows, and one with other music opens while the last fades; off: black until both end\n"
    "raster2d_keep = on    # on: raster2d draws only the 8x8 cells that changed; off: the whole screen each time; ab: turns\n"
    "vram_direct = on      # on: the game's textures go straight into video memory; off: the whole block copied around each one\n"
    "hd_3d_whole = on      # on: what a nearer solid HD surface hides is not shaded (the same picture); off: as before\n"
    "kh2_camera = off      # on: the field camera moves as in Kingdom Hearts II (the game's Controls on Type A; the right stick's click centres it); off: the game's own\n"
    "auto_lock = off       # on: a target the game lets go of (too far, behind a wall) is locked on again when it can be; off: as the game\n"
    "pic_overlay_images = on   # on (with pic_overlay): the picture's tiles with an HD image (text, cards, menu art) are recorded and replayed too, until an image's pixels change; off: worked out every frame\n"
    "hd_load_late = on      # on: an HD texture of the 3D shown for the first time is read from the card in the background, the game's own drawn until then (a fade waits for it); off: the frame waits for the card (stutters)\n"
    "hd_ahead = on      # on: the HD models and textures of a file are made ready as soon as the game loads it, before they are drawn; off: when they are first drawn\n"
    "steady_pace = on  # on: every picture of play stands 2 screen refreshes, a button press read at the next one; off: a press starts a picture one refresh early and a later one stands 50 ms to give it back\n"
    "sheets_ahead = on  # on: the mods' HD menu and HUD pictures are read as soon as the game loads their file; off: inside the frame that first shows them (stutters)\n"
    "hd_model_wait = on  # on: an HD model not read yet is waited for (the game held a moment), so the DS one never shows, and Roxas's are kept ready; off: the DS model until then\n"
    "room_list_ahead = on  # on: a replaced world's other rooms are looked for on another core; off: inside the frame that enters the world (a 0.3-0.5 s stop)\n"
    "core_share = on       # on: the HUD's drawings and the models' reading also use core 2 when it is idle; off: core 3 alone\n"
    "models_keep = on      # on: characters' and Heartless' HD models stay in memory once read, and are read on the title; off: read again each time\n"
    "capture_live = on  # on: a cutscene that shows its own captured picture (the big boss scenes) is drawn live, with the HD models; off: as the DS\n"
    "seq_worker_core = 3  # 3: the HUD pictures the CPU draws are drawn on the 4th core (idle but for loads); 2: on core 2, with the sound and the 2D helper, as before\n"
    "cloth_core = 3  # 3: Roxas's cloth and hair (the game's tasks) on the 4th core, off the sound's core; 2: on core 2 as before\n"
    "dual_capture_every = 6  # the memories (3D on both screens): the second screen's picture made once every N VBlanks (6: 10 a second), the main screen keeps the time; 0: every one, as the DS\n"
    "dual_ds_models = on  # on: in the memories the second screen shows the game's own models (its picture cannot draw the HD ones); off: they are left out of it\n"
    "dual_upper_skip = on   # on: in the memories the copy of the main screen's picture, which is never shown on one screen, is not drawn; off: it is, about 50 ms each\n"
    "dual_copy_thread = on  # on: in the memories the second screen's picture is drawn on the 4th core, the game going on meanwhile; off: the game waits for it\n"
    "gpu2d_scroll = off     # on: an engine whose only change against its last compose is its BG scroll registers (KDL_HOFS/KDL_VOFS, the affine KDL_REFX/KDL_REFY, KD_HOFS3D) has that image moved by the delta and only the newly exposed edge strips composed, not the whole screen (the same picture where every visible layer moves with the shift; sprites, windows, mosaic, elements, a parallax or an affine/bitmap layer fall back to the whole compose); ab: on and off in turn every 300 frames (lever_turn's bit 0), each counted in the log's gpu2d_scroll line; off: as before\n"
    "gpu2d_partial = off    # on (PARTIAL2D, with gpu2d_dirty): the bounded partial compose works with the over-picture quads on -- the quads' screen rectangles (this frame's and the compose before's, a moved quad ghosts otherwise) join the changed elements' places in the dirty union, each 8-dot group run its own tight rect (the union's area under 60% of the screen) instead of the quads forcing the whole screen; and engine B's one-screen mode composes only the HUD pieces' source rects (one rect a piece, rounded out to 8-dot groups), not the whole screen (lower_whole keeps the whole-frame compose); ab: on and off in turn every 300 frames (lever_turn's bit 0), each timed in the log's gpu2d_partial line; off: as before\n"
    "gpu2d_partial_quads = off  # PARTIALFIX's bisect (gpu2d_partial the master): on holds the quads' rects part back -- any bounded compose with quads or bands refuses to the whole compose; gpu2d_partial_hud = off  # on holds the HUD pictures' rectangle-only part back (no bounded partial at a pictures' change); gpu2d_partial_b = off  # on holds engine B's one-screen pieces window back (the whole screen composes); each ab: in turn every 300 frames with the others' turn, its own log line naming the window that just ran; all three off: as before (byte-for-byte)\n"
    "gpu2d_raster = off     # RASTER2D: engine B's text BG layers drawn as full-screen textured quads (the map/chars tile lookup in the fragment, the HD replacements sampled as compose.h's kd_hd) instead of the compute compose's per-dot walk of them -- a full 2D redraw every frame with no skip logic; only the frames the gpu2d_raster gate takes (its line in the log every 300 composes: frames, layers taken and what refused the rest -- evaluated even with this off); ab: the quads on and off in turn every 300 frames (lever_turn's bit 0), each timed in the log; off: today's compose\n"
    "gpu2d_full_every = 8  # (FULL_EVERY) how far apart the kept pixels' owed true whole compose comes, in an engine's composes (8: as today); a bigger N makes that whole-compose spike rarer but a wrongly kept pixel may stand longer (1..256); no line: 8\n"
    "gpu2d_settle = 12     # how many frames the 2D stays unchanged before its owed whole compose (1..120); 1: at once, as before 1229a\n"
    "hd_pool_ahead = on    # on: the HD pictures not drawn for 20 s leave the graphics memory some at a time before it is full; off: it is emptied whole when full\n"
    "hd_reload_ahead = on  # on: the 3D pictures a frame lacks are read by the reader on core 2 too, the frame waiting for them as before; off: the window thread alone\n"
    "gpu2d_slice = off    # on (TAIL2D, with gpu2d): a whole 2D compose composes the screen in 2 horizontal bands on consecutive frames (each band's rows dispatched on their own frame), the display keeping the last complete picture until the second band lands -- one whole-compose spike becomes two half ones; if the frame's inputs change between the bands the slice is abandoned and today's whole compose remakes the picture (never a half-updated one); ab: on and off in turn every 300 frames (lever_turn's bit 0), each window in the gpu2d_slice line; off: as before\n"
    "file_cache = off      # on (FILECACHE): the bytes of the game's files kept in RAM after their first load -- a repeated load (the fonts, the UI's archives, the field's pieces) answered from memory instead of the SD, the load stalls gone (the same bytes; the game sees no change); ab: on and off in turn every 300 frames (lever_turn's bit 0), each window's mode in the log's file_cache line; off: as before, every load read off the SD\n"
    "file_cache_mb = 64    # with file_cache: how many MB of file bytes may be kept, the least recently used gone first; a big file is kept as the ranges its loads read (its header's reads), never whole\n"
    "decode_ahead = off    # on (DECODE_AHEAD): the mod's HD pictures drawn instead of the game's 3D textures decoded on a worker when their file's textures load (a character's or room's file arriving), not at each texture's first draw, where their 17-52 ms decodes were the 30 fps tail's bursts -- the draw gets the same bytes (png_io's kept picture), the game sees no change; ab: on and off in turn every 300 frames (lever_turn's bit 0), each window's mode in the log's decode_ahead line; off: as before, every picture decoded at its first draw\n"
    "decode_ahead_mb = 16  # with decode_ahead: how many MB of pictures it may decode ahead of their first draw whole-run; a picture past the budget is left to its first draw as before\n"
    "ram_preload = off     # on (RAM_PRELOAD): the loads the evidence log shows costing the stalls -- snd/sound_data.sdat's bank index (17.6 s of SD seeks in the boot/title window alone), the fonts and the small UI archives -- read into the kept file bytes before the game asks, and the HD fonts' and camp pictures' preloads run even when the data set is over the whole-file preload's 768 MB; ab: the kept bytes answered in one 300-frame window and the loads read on demand in the next (lever_turn's bit 0), each window's mode in the log's ram_preload line; off: as before (byte for byte)\n"
    "ram_preload_mb = 32   # with ram_preload: the primer's hard cap in MB -- sdat's first 16 MB and the small files fit under 32; past the cap the loads read on demand as before. Keep it at or under file_cache_mb\n"
    "cpu_trim = off        # on (CPU_TRIM): the per-frame CPU cut where it is provably the same picture and the same results -- the UI parts whose inputs have not moved replay their elements (ui/elements.c), the game's split helper is waited on instead of yield-spun (core/split.c); ab: on and off in turn every 300 frames (lever_turn's bit 0), each window's kept ms in the log's cpu_trim lines; off: as before\n"
    "cpu_census = off      # on (CPU2): per-thread CPU time for every thread (game, window, helpers, HUD, shop, sound, file, imports) every 300 frames next to the cpu: line -- name, core, busy ms per frame, share of 33.3, the critical path and the idle cores; off: as before\n"
    "cpu2 = off            # on (CPU2): the mission panel marks the text collect only when its picture can still change (its inputs moved, its clip plays, its outro closes), so unchanged frames replay the collect instead of redoing it; ab: on and off in turn every 300 frames (lever_turn's bit 0), each window's mode in the log's cpu2 line; off: as before (marked every frame)\n"
   "gpu2d_bgpart = off     # on (BGPART): a compose whose only change is the BG pages (the map or the tiles' bytes; the shape, the pictures and every other page the same) composes only the changed BG dots' rectangle (old against new BG contents, rounded out to 8-dot groups; a changed scroll register or a layer that is not a text one keeps the whole compose) with the quads' rectangles in the dirty union, not the whole screen; every 8th compose stays a true whole; ab: on and off in turn every 300 frames (lever_turn's bit 0), each counted in the log's gpu2d_bgpart lines; off: as before\n"
   "hitch_io = off         # on (HITCH_IO): the save file written to the card by a thread of its own (the game's save is in memory at once, the file follows whole, in order, the latest data winning; flushed at exit and when the console takes focus) and a scene's HD video opened while the game fades to black, not waited for by the game's thread; ab: on and off in turn every 300 frames (lever_turn's bit 0), the window's mode in the log's hitch_io lines; off: as before\n"
   "hitch_text = off      # on: HD text off the game thread's hot path -- painted text tiles and font-scope strings cached, the KH2 HUD art (portraits, reticles) decoded ahead on a thread instead of read from the SD at first use; ab: on and off in turn every 300 frames (lever_turn's bit 0), the window's mode in the log's hitch_text ab line, hitch_text: stats every 300 frames; off: as before\n"
   "gpu2d_shown = off      # on (ONESCREEN, after khdays-358-android 07ffe1f5): on one screen engine B's 2D is composed only in the 8 x 8 dot tiles the picture's shapes read (their source rectangles, a dot wider each side), not the whole lower screen; a change in that tile set composes it whole once; ab: on and off in turn every 300 frames (lever_turn's bit 0), the window's mode in the log's gpu2d_shown line; off: as before\n"
    "hitch_vram = off      # on (HITCHVRAM): lazy VRAM -- a bank that leaves an ARM9 window (LCDC...) for a texture/palette slot stays parked in that window and coming back copies nothing; its bytes are saved and the window cleared only when another bank maps over it or it moves to another window (assumes the game never reads/writes an unmapped VRAM window); ab: on and off in turn every 300 frames (lever_turn's bit 0), the window's mode in the log's hitch_vram line; off: as before. The log's vram remaps line counts the remaps either way\n"
   "gpu3d_trim = off       # on (CUT3D): a frame whose 3D inputs and picture inputs are byte for byte the frame before's (the list, the 3D's registers, the texture pages' counts, the replacements' versions, the skin batch, the picture's own state, all exact-equal) skips its 3D draw and its picture pass and keeps their last pixels; ab: on and off in turn every 300 frames (lever_turn's bit 0), each window's mode in the log's gpu3d_trim line; off: as before, every pass runs\n"
    "hd_bc_more = off       # on (with hd_bc): fewer uncompressed 3D textures: an opaque material's BC3 .kbc kept as BC1, a cut-out's soft-alpha BC3 cut at its cutoff at load, the KH2 models' HD pictures (Roxas) read from their .kbc (stage-switch-mods.py), and the log's `textures: RGBA8` lines name each texture still uncompressed and why; off: as before\n"
    "autosave = on          # on: after a cleared mission the camp writes file 99 (the autosave); off: only your own saves\n"
    "hd_save_list = off     # on: the port's HD save/load list takes the save screens (the layouts/save pieces the mods add; the camp's save page draws it in the camp's look), the game's own list hidden under it steered to the file the cursor is on; ab: the port's list and the game's own lists in pages in turn every 300 frames (lever_turn's bit 0), each window's mode in the log's save list line; off: the game's own lists page through the files (as today)\n"
    "load_boost = off       # on: Nintendo's own CPU boost (CPU 1785 MHz, the GPU down to 76.8) only while the game is held up by a load (a room waited for, the game's thread 200 ms without a frame), back to normal after it or after 5 s; never with fast_clocks; off: stock clocks\n"
    "hd_hw_tex = off        # on (with hd_3d_slim): the 3D's HD textures read by the GPU's texture unit from images of their own (hardware BC decode, tiled; faster 3D? BC1/BC3 colours may differ by a step); ab: on and off in turn every 300 frames, each timed in the log; off: the software read\n"
    "frame_skip = off       # on: a game step whose VBlank comes while the frame before is still being drawn or presented steps anyway and its picture is dropped (the next capture shows it instead), so in busy scenes the game's time follows the console's instead of slowing with the picture; ab: on and off in turn every 300 frames, each counted in the log's frameskip line; off: as before\n"
    "frame_skip_max = 2     # frame_skip's cap: never more than this many pictures dropped in a row, so the screen always updates and the picture trails the game by at most this many steps (1-8)\n"
    "arm7_fast_reply = on  # on: a sound command list the game sends runs in the sound driver at once (the wake word 0's own run) instead of waiting for the driver's periodic tick up to 5.21 ms later, so the command's result reaches the game when it is sent; the tick's sequencer and channel steps are unchanged (sound timing as before, commands landing sooner); ab: on and off in turn every 300 frames, each counted in the log's arm7 line; off: as before\n"
    "ui_fixes = off         # on (UIFIXES): the text hitch and the heart counter's lag fixed -- an identical font reload keeps its parsed glyphs and canvases instead of rebuilding them (same bytes, same picture), and a 3D sequence whose quads changed redraws just those quads' rows instead of the whole canvas; ab: on and off in turn every 300 frames (lever_turn's bit 0), each window's mode in the log's ui_fixes line; off: as before, every reload reparsed and every change drawn whole\n"
    "gpu_skinning = off     # on: the mod models' vertices skinned by the GPU (faster CPU); validate: that, checked against the CPU's own skinning (slow)\n"
    "gpu_skin_translucent = off # on (with gpu_skinning): translucent mod meshes are GPU-skinned too, their Y sort keys computed by a slim CPU pass (same draw, far less CPU); off: they skin on the CPU\n"
    "gpu_skin_partial = off # on (with gpu_skinning): a mesh crossing the safe box is GPU-skinned per triangle (inside: kernel rows, crossing a side: the CPU's own path, wholly past: left out; same draw, far less CPU); off: it skins on the CPU\n"
    "unpack_cache = off     # on (UNPACK_CACHE): the game's unpacking of its packed (.z) files kept -- a sector of input unpacked before, in the same stream position, is answered by copying the bytes it gave (the same bytes, state and result; the game sees no change), so a file loaded again costs the copy instead of the decoder; ab: on and off in turn every 300 frames (lever_turn's bit 0), each window's mode in the log's unpack_cache lines; off: as before, every sector decoded\n"
    "unpack_cache_mb = 32   # with unpack_cache: how many MB of unpacked results (and the inputs they are checked against) may be kept, the least recently used gone first (1-512), apart from file_cache_mb\n"
    "picture_fast = off     # on: the picture's lean, walk and slim-rest tiles drawn by shader variants that read the 3D's attribute texel only when edge marking or fog is on (the same picture), and the picture's GPU ms per pass logged every 300 pictures; ab: on and off in turn every 300 frames (the ab turn), each window in the log's picture_fast line, labelled with the window that just ran; off: as before\n"
    "pic_full_fast = off    # on (with pic_fast): the picture's piece-free tiles blocked from the slim shader only by a lower-screen source (KOF_LOWER) or an HD image (KOF_IMAGE) are drawn by the slim shader's walk in their own dispatch instead of the generated shader (the same picture: the slim reproduces both, host-proven in tools/tests/pic_full_fast_test.sh); a tile a piece can reach, a 3D or unnamed flag, or an animated one stays the generated shader's; ab: on and off in turn every 300 frames (the ab turn), each window in the log's pic_full_fast line, labelled with the window that just ran; off: as before\n"
    "load_freeze = off      # on (LOAD_FREEZE): a game file the loads keep asking for read whole off the SD once and kept in the file cache's kept bytes, so its later loads are RAM hits instead of more SD seeks (the long tail of small files the evidence log loads thousands of times a window); ab: read ahead in one 300-frame window and read on demand in the next (the ab turn), each window's mode in the log's load_freeze line; off: every load reads the bytes it asks for\n"
    "dump_graphics = off    # on: every DS texture the 3D shows written once as a PNG to saves/dump/graphics (for an HD pack; slow while on)\n"
    "gpu_front_to_back = off # on (with native3d): the opaque 3D draws sorted nearest-first, so the GPU's early depth test rejects the pixels the nearer ones already cover instead of shading every overlapping room piece (the same picture, the draws' order alone); off: the list's order\n"
    "shader_harden = off    # on: every shader module's sizes checked and the made shader checked valid (a bad one logged and refused, not run), each code block's shaders spaced with deko3d's unusable tail after them, the shader cache invalidated once before a block's first dispatch/draw (the raster2d first-dispatch fault); off: as before\n"
    "clear_skip = off       # on: the native 3D leaves out a frame's render-target clears when they repeat the last ones (same targets, values and area) with nothing drawn since (an empty 3D frame); the count is logged every 300 frames; off: cleared every frame\n"
    "render_prio = off      # on: the window thread (present + compose) raised to priority 0x2C, the pinned helper threads (the HUD's, the game's tasks, the compose helper, model imports, decode-ahead, SDL threads; not sound, music, video or the log) held at 0x3B, so helpers on cores 1 and 2 cannot starve the present; the priorities are logged; off: as made\n";

/* profile.c's trim: the spaces and tabs off both ends, the '\r' off the last. */
static char *trim(char *s)
{
    char *end;
    while (*s == ' ' || *s == '\t') {
        ++s;
    }
    end = s + strlen(s);
    while (end > s && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r')) {
        *--end = '\0';
    }
    return s;
}

/* profile.c's cut_comment: a '#' with a space on each side cuts the value there, so a '#'
 * without them survives (the value may hold one). */
static void cut_comment(char *value)
{
    for (char *c = value; *c != '\0'; ++c) {
        if (c > value && *c == '#' && (c[-1] == ' ' || c[-1] == '\t') && (c[1] == ' ' || c[1] == '\t')) {
            *c = '\0';
            return;
        }
    }
}

/* profile.c's read_number: a whole number kept inside low..high (clamped, and said when it was
 * not); anything else is said and the default kept. */
static int read_number(const char *key, char *value, int low, int high, int *out)
{
    char *end;
    const long n = strtol(value, &end, 10);
    if (end == value || *trim(end) != '\0') {
        log_present("settings: %s: \"%s\" is not a number; the default is kept", key, value);
        return 0;
    }
    *out = (int)(n < low ? low : n > high ? high : n);
    if (n < low || n > high) {
        log_present("settings: %s: %ld is outside %d..%d; %d is used", key, n, low, high, *out);
    }
    return 1;
}

/* profile.c's read_switch: on or off (yes/no, true/false, 1/0); anything else is said and the
 * default kept. */
static int read_switch(const char *key, const char *value, int *out)
{
    if (strcasecmp(value, "on") == 0 || strcasecmp(value, "yes") == 0 || strcasecmp(value, "true") == 0 ||
        strcmp(value, "1") == 0) {
        *out = 1;
        return 1;
    }
    if (strcasecmp(value, "off") == 0 || strcasecmp(value, "no") == 0 || strcasecmp(value, "false") == 0 ||
        strcmp(value, "0") == 0) {
        *out = 0;
        return 1;
    }
    log_present("settings: %s: \"%s\" should be on or off; the default is kept", key, value);
    return 0;
}

/* dyn_res_min: 2.5, 2.25 or 2.0 (a quarter DS pixel's step), kept in quarter DS pixels (10, 9, 8);
 * anything else is said and the default kept. */
static int read_quarters(const char *key, const char *value, int *out)
{
    char *end;
    const double x = strtod(value, &end);
    const long hundredths = (long)(x * 100.0 + 0.5);
    if (end == value || *trim(end) != '\0') {
        log_present("settings: %s: \"%s\" is not a number; the default is kept", key, value);
        return 0;
    }
    if (hundredths != 200 && hundredths != 225 && hundredths != 250) {
        log_present("settings: %s: \"%s\" is not 2.0, 2.25 or 2.5; the default is kept", key, value);
        return 0;
    }
    *out = (int)(hundredths / 25);
    return 1;
}

/* dyn_res_fsr: off, on (FSR 1's EASU) or sharp (bilinear plus the cheap unsharp), kept as 0, 1 or 2;
 * anything else is said and the default kept. */
static int read_fsr(const char *key, const char *value, int *out)
{
    if (strcasecmp(value, "sharp") == 0) {
        *out = 2;
        return 1;
    }
    if (strcasecmp(value, "on") == 0 || strcasecmp(value, "yes") == 0 || strcasecmp(value, "true") == 0 ||
        strcmp(value, "1") == 0) {
        *out = 1;
        return 1;
    }
    if (strcasecmp(value, "off") == 0 || strcasecmp(value, "no") == 0 || strcasecmp(value, "false") == 0 ||
        strcmp(value, "0") == 0) {
        *out = 0;
        return 1;
    }
    log_present("settings: %s: \"%s\" should be off, on or sharp; the default is kept", key, value);
    return 0;
}

/* One line's key and value, given to the setting it names, the words matched without case as the
 * PC's are. A key this version does not know is said and skipped (the PC keeps its unknown lines
 * to rewrite them into the file; this file is the player's own and is never rewritten). */
static void read_setting(const char *key, char *value)
{
    if (strcasecmp(key, "screens") == 0) {
        if (strcasecmp(value, "one") == 0) {
            settings.two_screens = 0;
        } else if (strcasecmp(value, "two") == 0) {
            settings.two_screens = 1;
        } else {
            log_present("settings: screens: \"%s\" should be one or two; the default is kept", value);
        }
    } else if (strcasecmp(key, "pad_layout") == 0) {
        if (strcasecmp(value, "kh2") == 0) {
            settings.ds_layout = 0;
        } else if (strcasecmp(value, "ds") == 0) {
            settings.ds_layout = 1;
        } else {
            log_present("settings: pad_layout: \"%s\" should be kh2 or ds; the default is kept", value);
        }
    } else if (strcasecmp(key, "button_icons") == 0) {
        int i;
        for (i = 0; i < KHDAYS_ICONS_COUNT && strcasecmp(value, button_icon_words[i]) != 0; ++i) {
        }
        if (i < KHDAYS_ICONS_COUNT) {
            settings.button_icons = i;
        } else {
            log_present("settings: button_icons: \"%s\" should be auto, generic, xbox, playstation or switch; "
                        "the default is kept",
                        value);
        }
    } else if (strcasecmp(key, "diagnostics") == 0) {
        read_switch(key, value, &settings.diagnostics);
    } else if (strcasecmp(key, "camera_speed") == 0) {
        read_number(key, value, 25, 200, &settings.camera_speed);
    } else if (strcasecmp(key, "camera_invert_x") == 0) {
        read_switch(key, value, &settings.camera_invert_x);
    } else if (strcasecmp(key, "camera_invert_y") == 0) {
        read_switch(key, value, &settings.camera_invert_y);
    } else if (strcasecmp(key, "camera_dead_zone") == 0) {
        read_number(key, value, 5, 90, &settings.camera_dead_zone);
    } else if (strcasecmp(key, "gpu3d") == 0) {
        read_switch(key, value, &settings.gpu3d);
    } else if (strcasecmp(key, "gpu2d") == 0) {
        read_switch(key, value, &settings.gpu2d);
    } else if (strcasecmp(key, "native3d") == 0) {
        read_switch(key, value, &settings.native3d);
    } else if (strcasecmp(key, "gpu_skinning") == 0) {
        if (strcasecmp(value, "off") == 0) {
            settings.gpu_skinning = 0;
        } else if (strcasecmp(value, "on") == 0) {
            settings.gpu_skinning = 1;
        } else if (strcasecmp(value, "validate") == 0) {
            settings.gpu_skinning = 2;
        } else {
            log_present("settings: gpu_skinning: \"%s\" should be off, on or validate; the default is kept", value);
        }
    } else if (strcasecmp(key, "gpu_skin_translucent") == 0) {
        read_switch(key, value, &settings.gpu_skin_translucent);
    } else if (strcasecmp(key, "gpu_skin_partial") == 0) {
        read_switch(key, value, &settings.gpu_skin_partial);
    } else if (strcasecmp(key, "session_log") == 0) {
        read_switch(key, value, &settings.session_log);
    } else if (strcasecmp(key, "fast_clocks") == 0) {
        read_switch(key, value, &settings.fast_clocks);
    } else if (strcasecmp(key, "hd_graphics") == 0) {
        read_switch(key, value, &settings.hd_graphics);
    } else if (strcasecmp(key, "hd_rgb16") == 0) {
        read_switch(key, value, &settings.hd_rgb16);
    } else if (strcasecmp(key, "hd_bc") == 0) {
        read_switch(key, value, &settings.hd_bc);
    } else if (strcasecmp(key, "hd_picture") == 0) {
        read_switch(key, value, &settings.hd_picture);
    } else if (strcasecmp(key, "hd_scale") == 0) {
        read_number(key, value, 0, 6, &settings.hd_scale);
    } else if (strcasecmp(key, "hd_scale_docked") == 0) {
        read_number(key, value, 0, 6, &settings.hd_scale_docked);
    } else if (strcasecmp(key, "hd_3d") == 0) {
        read_switch(key, value, &settings.hd_3d);
    } else if (strcasecmp(key, "hd_cull") == 0) {
        if (strcasecmp(value, "cpu") == 0) {
            settings.hd_cull = 2;
        } else {
            read_switch(key, value, &settings.hd_cull);
        }
    } else if (strcasecmp(key, "hd_2d") == 0) {
        if (strcasecmp(value, "all") == 0) {
            settings.hd_2d = 2;
        } else {
            read_switch(key, value, &settings.hd_2d);
        }
    } else if (strcasecmp(key, "hd_3d_keep") == 0) {
        read_switch(key, value, &settings.hd_3d_keep);
    } else if (strcasecmp(key, "seq_late") == 0) {
        read_switch(key, value, &settings.seq_late);
    } else if (strcasecmp(key, "hd_texcache") == 0) {
        read_switch(key, value, &settings.hd_texcache);
    } else if (strcasecmp(key, "hd_2d_scale") == 0) {
        read_number(key, value, 0, 6, &settings.hd_2d_scale);
    } else if (strcasecmp(key, "hd_depth24") == 0) {
        read_switch(key, value, &settings.hd_depth24);
    } else if (strcasecmp(key, "hd_2d_ab") == 0) {
        read_switch(key, value, &settings.hd_2d_ab);
    } else if (strcasecmp(key, "hd_zcull") == 0) {
        read_switch(key, value, &settings.hd_zcull);
    } else if (strcasecmp(key, "hd_2d_probe") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.hd_2d_probe = 2;
        } else {
            read_switch(key, value, &settings.hd_2d_probe);
        }
    } else if (strcasecmp(key, "hd_bench") == 0) {
        read_switch(key, value, &settings.hd_bench);
    } else if (strcasecmp(key, "hd_3d_ds_probe") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.hd_3d_ds_probe = 2;
        } else {
            read_switch(key, value, &settings.hd_3d_ds_probe);
        }
    } else if (strcasecmp(key, "hd_3d_ds_decode") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.hd_3d_ds_decode = 2;
        } else {
            read_switch(key, value, &settings.hd_3d_ds_decode);
        }
    } else if (strcasecmp(key, "hd_3d_ds_lean") == 0) {
        read_switch(key, value, &settings.hd_3d_ds_lean);
    } else if (strcasecmp(key, "hd_3d_ds_wrap") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.hd_3d_ds_wrap = 2;
        } else {
            read_switch(key, value, &settings.hd_3d_ds_wrap);
        }
    } else if (strcasecmp(key, "kh2_pause") == 0) {
        read_switch(key, value, &settings.kh2_pause);
    } else if (strcasecmp(key, "seq_split") == 0) {
        read_switch(key, value, &settings.seq_split);
    } else if (strcasecmp(key, "seq_gpu") == 0) {
        read_switch(key, value, &settings.seq_gpu);
    } else if (strcasecmp(key, "seq_async") == 0) {
        read_switch(key, value, &settings.seq_async);
    } else if (strcasecmp(key, "seq_every") == 0) {
        read_number(key, value, 1, 10, &settings.seq_every);
    } else if (strcasecmp(key, "hd_2d_precise") == 0) {
        read_switch(key, value, &settings.hd_2d_precise);
    } else if (strcasecmp(key, "probe_log") == 0) {
        read_switch(key, value, &settings.probe_log);
    } else if (strcasecmp(key, "hd_2d_reuse") == 0) {
        read_switch(key, value, &settings.hd_2d_reuse);
    } else if (strcasecmp(key, "reuse2d") == 0) {
        read_switch(key, value, &settings.reuse2d);
    } else if (strcasecmp(key, "frame_interp") == 0) {
        read_switch(key, value, &settings.frame_interp);
    } else if (strcasecmp(key, "present60") == 0) {
        read_switch(key, value, &settings.present60);
    } else if (strcasecmp(key, "shape_cache") == 0) {
        read_switch(key, value, &settings.shape_cache);
    } else if (strcasecmp(key, "piece_cache") == 0) {
        read_switch(key, value, &settings.piece_cache);
    } else if (strcasecmp(key, "key_cache") == 0) {
        read_switch(key, value, &settings.key_cache);
    } else if (strcasecmp(key, "frame_gen") == 0) {
        read_switch(key, value, &settings.frame_gen);
    } else if (strcasecmp(key, "frame_gen_dump") == 0) {
        read_switch(key, value, &settings.frame_gen_dump);
    } else if (strcasecmp(key, "frame_gen_lean") == 0) {
        read_switch(key, value, &settings.frame_gen_lean);
    } else if (strcasecmp(key, "seq_half") == 0) {
        read_switch(key, value, &settings.seq_half);
    } else if (strcasecmp(key, "seq_3d") == 0) {
        read_switch(key, value, &settings.seq_3d);
    } else if (strcasecmp(key, "seq_tiles") == 0) {
        read_switch(key, value, &settings.seq_tiles);
    } else if (strcasecmp(key, "seq_marks") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.seq_marks = 2;
        } else {
            read_switch(key, value, &settings.seq_marks);
        }
    } else if (strcasecmp(key, "skip_logos") == 0) {
        read_switch(key, value, &settings.skip_logos);
    } else if (strcasecmp(key, "hd_pic_split") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.hd_pic_split = 2;
        } else {
            read_switch(key, value, &settings.hd_pic_split);
        }
    } else if (strcasecmp(key, "hd_pic_fast") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.hd_pic_fast = 2;
        } else {
            read_switch(key, value, &settings.hd_pic_fast);
        }
    } else if (strcasecmp(key, "pic_fold") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.pic_fold = 2;
        } else {
            read_switch(key, value, &settings.pic_fold);
        }
    } else if (strcasecmp(key, "pic_buckets") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.pic_buckets = 2;
        } else {
            read_switch(key, value, &settings.pic_buckets);
        }
    } else if (strcasecmp(key, "pic_fast") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.pic_fast = 2;
        } else {
            read_switch(key, value, &settings.pic_fast);
        }
    } else if (strcasecmp(key, "pic_slim_anim") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.pic_slim_anim = 2;
        } else {
            read_switch(key, value, &settings.pic_slim_anim);
        }
    } else if (strcasecmp(key, "pic_raster") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.pic_raster = 2;
        } else {
            read_switch(key, value, &settings.pic_raster);
        }
    } else if (strcasecmp(key, "movies") == 0) {
        if (strcasecmp(value, "hd") == 0) {
            settings.movies = 1;
        } else if (strcasecmp(value, "ds") == 0) {
            settings.movies = 0;
        } else {
            log_present("settings: movies: \"%s\" should be hd or ds; the default is kept", value);
        }
    } else if (strcasecmp(key, "hd_movie_hw") == 0) {
        read_switch(key, value, &settings.hd_movie_hw);
    } else if (strcasecmp(key, "hd_movie_threads") == 0) {
        read_number(key, value, 1, 4, &settings.hd_movie_threads);
    } else if (strcasecmp(key, "hd_movie_sound") == 0) {
        read_switch(key, value, &settings.hd_movie_sound);
    } else if (strcasecmp(key, "hd_2d_text") == 0) {
        read_switch(key, value, &settings.hd_2d_text);
    } else if (strcasecmp(key, "hd_2d_drop") == 0) {
        read_switch(key, value, &settings.hd_2d_drop);
    } else if (strcasecmp(key, "hd_3d_clip_tiles") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.hd_3d_clip_tiles = 2;
        } else if (strcasecmp(value, "skip") == 0) {
            settings.hd_3d_clip_tiles = 3;
        } else {
            read_switch(key, value, &settings.hd_3d_clip_tiles);
        }
    } else if (strcasecmp(key, "hd_3d_ds_cache") == 0) {
        read_switch(key, value, &settings.hd_3d_ds_cache);
    } else if (strcasecmp(key, "hd_3d_slim_ds") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.hd_3d_slim_ds = 2;
        } else {
            read_switch(key, value, &settings.hd_3d_slim_ds);
        }
    } else if (strcasecmp(key, "hd_3d_split") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.hd_3d_split = 2;
        } else {
            read_switch(key, value, &settings.hd_3d_split);
        }
    } else if (strcasecmp(key, "hd_3d_cutout") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.hd_3d_cutout = 2;
        } else {
            read_switch(key, value, &settings.hd_3d_cutout);
        }
    } else if (strcasecmp(key, "hd_3d_slim") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.hd_3d_slim = 2;
        } else {
            read_switch(key, value, &settings.hd_3d_slim);
        }
    } else if (strcasecmp(key, "hd_3d_early") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.hd_3d_early = 2;
        } else {
            read_switch(key, value, &settings.hd_3d_early);
        }
    } else if (strcasecmp(key, "hd_3d_probe") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.hd_3d_probe = 2;
        } else {
            read_switch(key, value, &settings.hd_3d_probe);
        }
    } else if (strcasecmp(key, "hd_3d_cache") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.hd_3d_cache = 2;
        } else {
            read_switch(key, value, &settings.hd_3d_cache);
        }
    } else if (strcasecmp(key, "hd_3d_once") == 0) {
        read_switch(key, value, &settings.hd_3d_once);
    } else if (strcasecmp(key, "hd_2d_rows") == 0) {
        read_switch(key, value, &settings.hd_2d_rows);
    } else if (strcasecmp(key, "hd_2d_quads") == 0) {
        read_switch(key, value, &settings.hd_2d_quads);
    } else if (strcasecmp(key, "hd_2d_bilinear") == 0) {
        read_switch(key, value, &settings.hd_2d_bilinear);
    } else if (strcasecmp(key, "hd_2d_fast") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.hd_2d_fast = 2;
        } else {
            read_switch(key, value, &settings.hd_2d_fast);
        }
    } else if (strcasecmp(key, "hd_2d_texcache") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.hd_2d_texcache = 2;
        } else {
            read_switch(key, value, &settings.hd_2d_texcache);
        }
    } else if (strcasecmp(key, "hd_2d_bands") == 0) {
        read_switch(key, value, &settings.hd_2d_bands);
    } else if (strcasecmp(key, "hd_2d_split") == 0) {
        read_switch(key, value, &settings.hd_2d_split);
    } else if (strcasecmp(key, "gpu2d_split") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.gpu2d_split = 2;
        } else {
            read_switch(key, value, &settings.gpu2d_split);
        }
    } else if (strcasecmp(key, "gpu2d_screen_rows") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.gpu2d_screen_rows = 2;
        } else {
            read_switch(key, value, &settings.gpu2d_screen_rows);
        }
    } else if (strcasecmp(key, "lean_memory") == 0) {
        read_switch(key, value, &settings.lean_memory);
    } else if (strcasecmp(key, "room_wait") == 0) {
        read_switch(key, value, &settings.room_wait);
    } else if (strcasecmp(key, "empty_fallback") == 0) {
        read_switch(key, value, &settings.empty_fallback);
    } else if (strcasecmp(key, "mod_lod") == 0) {
        if (strcasecmp(value, "off") == 0) {
            settings.mod_lod = 0;
        } else {
            read_number(key, value, 1, 100, &settings.mod_lod); /* 75 or 50: the percent of triangles kept */
        }
    } else if (strcasecmp(key, "gpu_overlap") == 0) {
        read_switch(key, value, &settings.gpu_overlap);
    } else if (strcasecmp(key, "dyn_res") == 0) {
        read_switch(key, value, &settings.dyn_res);
    } else if (strcasecmp(key, "dyn_res_target") == 0) {
        read_number(key, value, 16, 60, &settings.dyn_res_target);
    } else if (strcasecmp(key, "dyn_res_min") == 0) {
        read_quarters(key, value, &settings.dyn_res_min);
    } else if (strcasecmp(key, "dyn_res_fsr") == 0) {
        read_fsr(key, value, &settings.dyn_res_fsr);
    } else if (strcasecmp(key, "gpu3d_probe") == 0) {
        read_switch(key, value, &settings.gpu3d_probe);
    } else if (strcasecmp(key, "probe_tiny_viewport") == 0) {
        read_switch(key, value, &settings.probe_tiny_viewport);
    } else if (strcasecmp(key, "probe_flat_tex") == 0) {
        read_switch(key, value, &settings.probe_flat_tex);
    } else if (strcasecmp(key, "probe_skip_skinned") == 0) {
        read_switch(key, value, &settings.probe_skip_skinned);
    } else if (strcasecmp(key, "probe_skip_rooms") == 0) {
        read_switch(key, value, &settings.probe_skip_rooms);
    } else if (strcasecmp(key, "probe_skip_ds") == 0) {
        read_switch(key, value, &settings.probe_skip_ds);
    } else if (strcasecmp(key, "hd_bc_more") == 0) {
        read_switch(key, value, &settings.hd_bc_more);
    } else if (strcasecmp(key, "hd_hw_tex") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.hd_hw_tex = 2;
        } else {
            read_switch(key, value, &settings.hd_hw_tex);
        }
    } else if (strcasecmp(key, "frame_skip") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.frame_skip = 2;
        } else {
            read_switch(key, value, &settings.frame_skip);
        }
    } else if (strcasecmp(key, "frame_skip_max") == 0) {
        read_number(key, value, 1, 8, &settings.frame_skip_max);
    } else if (strcasecmp(key, "arm7_fast_reply") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.arm7_fast_reply = 2;
        } else {
            read_switch(key, value, &settings.arm7_fast_reply);
        }
    } else if (strcasecmp(key, "ui_fixes") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.ui_fixes = 2;
        } else {
            read_switch(key, value, &settings.ui_fixes);
        }
    } else if (strcasecmp(key, "gpu2d_empty") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.gpu2d_empty = 2;
        } else {
            read_switch(key, value, &settings.gpu2d_empty);
        }
    } else if (strcasecmp(key, "gpu2d_dirty") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.gpu2d_dirty = 2;
        } else {
            read_switch(key, value, &settings.gpu2d_dirty);
        }
    } else if (strcasecmp(key, "gpu2d_dirty3d") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.gpu2d_dirty3d = 2;
        } else {
            read_switch(key, value, &settings.gpu2d_dirty3d);
        }
    } else if (strcasecmp(key, "gpu2d_scroll") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.gpu2d_scroll = 2;
        } else {
            read_switch(key, value, &settings.gpu2d_scroll);
        }
    } else if (strcasecmp(key, "gpu2d_partial") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.gpu2d_partial = 2;
        } else {
            read_switch(key, value, &settings.gpu2d_partial);
        }
    } else if (strcasecmp(key, "gpu2d_partial_quads") == 0) { /* PARTIALFIX's bisect settings */
        if (strcasecmp(value, "ab") == 0) {
            settings.gpu2d_partial_quads = 2;
        } else {
            read_switch(key, value, &settings.gpu2d_partial_quads);
        }
    } else if (strcasecmp(key, "gpu2d_partial_hud") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.gpu2d_partial_hud = 2;
        } else {
            read_switch(key, value, &settings.gpu2d_partial_hud);
        }
    } else if (strcasecmp(key, "gpu2d_partial_b") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.gpu2d_partial_b = 2;
        } else {
            read_switch(key, value, &settings.gpu2d_partial_b);
        }
    } else if (strcasecmp(key, "gpu2d_raster") == 0) { /* RASTER2D */
        if (strcasecmp(value, "ab") == 0) {
            settings.gpu2d_raster = 2;
        } else {
            read_switch(key, value, &settings.gpu2d_raster);
        }
    } else if (strcasecmp(key, "gpu2d_blocky") == 0) { /* BLOCKY */
        if (strcasecmp(value, "ab") == 0) {
            settings.gpu2d_blocky = 2;
        } else {
            read_switch(key, value, &settings.gpu2d_blocky);
        }
        khdays_ui_blocky = settings.gpu2d_blocky == 1; /* ab: compose2d's turn sets it */
    } else if (strcasecmp(key, "hitch_text") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.hitch_text = 2;
        } else {
            read_switch(key, value, &settings.hitch_text);
        }
        khdays_hitch_text = settings.hitch_text == 1; /* ab: compose2d's turn sets it */
        khdays_tile_cache_clear();
    } else if (strcasecmp(key, "shop_text_keep") == 0) {
        extern volatile int khdays_shop_text_keep; /* runtime/menus/shop.c */
        int keep = khdays_shop_text_keep;
        read_switch(key, value, &keep);
        khdays_shop_text_keep = keep;
        log_present("settings: shop_text_keep=%s", keep ? "on" : "off");
    } else if (strcasecmp(key, "hud_slow_every") == 0) { /* HUDSLOW */
        read_number(key, value, 1, 8, &settings.hud_slow_every);
        khdays_display_set_hud_slow_every(settings.hud_slow_every);
    } else if (strcasecmp(key, "hud_map_every") == 0) { /* MAPEVERY */
        read_number(key, value, 1, 8, &settings.hud_map_every);
        khdays_minimap_set_every(settings.hud_map_every);
    } else if (strcasecmp(key, "gpu2d_full_every") == 0) {
        read_number(key, value, 1, 256, &settings.gpu2d_full_every);
        khdays_dirty2d_set_full_every((uint32_t)settings.gpu2d_full_every);
    } else if (strcasecmp(key, "gpu2d_settle") == 0) {
        read_number(key, value, 1, 120, &settings.gpu2d_settle);
        khdays_dirty2d_set_settle((uint32_t)settings.gpu2d_settle);
    } else if (strcasecmp(key, "hd_reload_ahead") == 0) {
        read_switch(key, value, &settings.hd_reload_ahead);
    } else if (strcasecmp(key, "hd_pool_ahead") == 0) {
        read_switch(key, value, &settings.hd_pool_ahead);
    } else if (strcasecmp(key, "gpu2d_slice") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.gpu2d_slice = 2;
        } else {
            read_switch(key, value, &settings.gpu2d_slice);
        }
    } else if (strcasecmp(key, "file_cache") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.file_cache = 2;
        } else {
            read_switch(key, value, &settings.file_cache);
        }
    } else if (strcasecmp(key, "file_cache_mb") == 0) {
        read_number(key, value, 1, 512, &settings.file_cache_mb);
    } else if (strcasecmp(key, "decode_ahead") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.decode_ahead = 2;
        } else {
            read_switch(key, value, &settings.decode_ahead);
        }
    } else if (strcasecmp(key, "decode_ahead_mb") == 0) {
        read_number(key, value, 1, 512, &settings.decode_ahead_mb);
    } else if (strcasecmp(key, "ram_preload") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.ram_preload = 2;
        } else {
            read_switch(key, value, &settings.ram_preload);
        }
    } else if (strcasecmp(key, "ram_preload_mb") == 0) {
        read_number(key, value, 1, 512, &settings.ram_preload_mb);
    } else if (strcasecmp(key, "cpu_trim") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.cpu_trim = 2;
        } else {
            read_switch(key, value, &settings.cpu_trim);
        }
    } else if (strcasecmp(key, "cpu_census") == 0) {
        read_switch(key, value, &settings.cpu_census);
    } else if (strcasecmp(key, "cpu2") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.cpu2 = 2;
        } else {
            read_switch(key, value, &settings.cpu2);
        }
    } else if (strcasecmp(key, "pic_overlay") == 0) { /* PICOVERLAY */
        if (strcasecmp(value, "ab") == 0) {
            settings.pic_overlay = 2;
        } else {
            read_switch(key, value, &settings.pic_overlay);
        }
    } else if (strcasecmp(key, "fsr3d") == 0) { /* FSR3D */
        if (strcasecmp(value, "ab") == 0) {
            settings.fsr3d = 2;
        } else {
            read_switch(key, value, &settings.fsr3d);
        }
    } else if (strcasecmp(key, "pic_piece_lean") == 0) { /* PICPIECE */
        if (strcasecmp(value, "ab") == 0) {
            settings.pic_piece_lean = 2;
        } else {
            read_switch(key, value, &settings.pic_piece_lean);
        }
    } else if (strcasecmp(key, "hd_pool_mb") == 0) { /* HDPOOL */
        read_number(key, value, 0, 1024, &settings.hd_pool_mb);
    } else if (strcasecmp(key, "fsr_mask") == 0) { /* FSRMASK */
        if (strcasecmp(value, "ab") == 0) {
            settings.fsr_mask = 2;
        } else {
            read_switch(key, value, &settings.fsr_mask);
        }
    } else if (strcasecmp(key, "mem_onescreen") == 0) { /* MEMONESC */
        read_switch(key, value, &settings.mem_onescreen);
    } else if (strcasecmp(key, "raster2d_probe") == 0) { /* RASTER2DPROBE: off|on only (no ab: the probe
                                                          * is its own once-per-300 measurement) */
        read_switch(key, value, &settings.raster2d_probe);
    } else if (strcasecmp(key, "hd_3d_once_skin") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.hd_3d_once_skin = 2;
        } else {
            read_switch(key, value, &settings.hd_3d_once_skin);
        }
    } else if (strcasecmp(key, "mem_roxas_only") == 0) { /* MEMROXAS */
        read_switch(key, value, &settings.mem_roxas_only);
    } else if (strcasecmp(key, "raster2d") == 0) { /* RASTER2D */
        if (strcasecmp(value, "ab") == 0) {
            settings.raster2d = 2;
        } else {
            read_switch(key, value, &settings.raster2d);
        }
    } else if (strcasecmp(key, "hd_pool_smart") == 0) { /* HDPOOLSMART */
        read_switch(key, value, &settings.hd_pool_smart);
    } else if (strcasecmp(key, "hd_pool_lru") == 0) { /* HDPOOLLRU */
        read_switch(key, value, &settings.hd_pool_lru);
    } else if (strcasecmp(key, "models_evict") == 0) {
        read_switch(key, value, &settings.models_evict);
    } else if (strcasecmp(key, "hd_tex_ram_mb") == 0) {
        read_number(key, value, 0, 1024, &settings.hd_tex_ram_mb);
    } else if (strcasecmp(key, "render_prio") == 0) {
        read_switch(key, value, &settings.render_prio);
    } else if (strcasecmp(key, "clear_skip") == 0) {
        read_switch(key, value, &settings.clear_skip);
    } else if (strcasecmp(key, "shader_harden") == 0) {
        read_switch(key, value, &settings.shader_harden);
    } else if (strcasecmp(key, "occl_probe") == 0) {
        read_switch(key, value, &settings.occl_probe);
    } else if (strcasecmp(key, "screens_join") == 0) {
        read_switch(key, value, &settings.screens_join);
    } else if (strcasecmp(key, "raster2d_skip_screens") == 0) {
        read_switch(key, value, &settings.raster2d_skip_screens);
    } else if (strcasecmp(key, "raster2d_blend3d") == 0) {
        read_switch(key, value, &settings.raster2d_blend3d);
    } else if (strcasecmp(key, "raster2d_gather") == 0) {
        read_switch(key, value, &settings.raster2d_gather);
    } else if (strcasecmp(key, "raster2d_cells") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.raster2d_cells = 2;
        } else {
            read_switch(key, value, &settings.raster2d_cells);
        }
    } else if (strcasecmp(key, "room_line") == 0) {
        read_switch(key, value, &settings.room_line);
    } else if (strcasecmp(key, "raster2d_keep") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.raster2d_keep = 2;
        } else {
            read_switch(key, value, &settings.raster2d_keep);
        }
    } else if (strcasecmp(key, "steady_pace") == 0) {
        read_switch(key, value, &settings.steady_pace);
    } else if (strcasecmp(key, "sheets_ahead") == 0) {
        read_switch(key, value, &settings.sheets_ahead);
    } else if (strcasecmp(key, "hd_model_wait") == 0) {
        read_switch(key, value, &settings.hd_model_wait);
    } else if (strcasecmp(key, "room_list_ahead") == 0) {
        read_switch(key, value, &settings.room_list_ahead);
    } else if (strcasecmp(key, "raster2d_lists") == 0) {
        read_switch(key, value, &settings.raster2d_lists);
    } else if (strcasecmp(key, "raster2d_camp") == 0) {
        read_switch(key, value, &settings.raster2d_camp);
    } else if (strcasecmp(key, "gpu2d_follow") == 0) {
        read_switch(key, value, &settings.gpu2d_follow);
    } else if (strcasecmp(key, "core_share") == 0) {
        read_switch(key, value, &settings.core_share);
    } else if (strcasecmp(key, "models_keep") == 0) {
        read_switch(key, value, &settings.models_keep);
    } else if (strcasecmp(key, "hd_ahead") == 0) {
        read_switch(key, value, &settings.hd_ahead);
    } else if (strcasecmp(key, "capture_live") == 0) {
        read_switch(key, value, &settings.capture_live);
    } else if (strcasecmp(key, "seq_worker_core") == 0) {
        read_number(key, value, 2, 3, &settings.seq_worker_core);
    } else if (strcasecmp(key, "cloth_core") == 0) {
        read_number(key, value, 2, 3, &settings.cloth_core);
    } else if (strcasecmp(key, "dual_capture_every") == 0) {
        read_number(key, value, 0, 60, &settings.dual_capture_every);
    } else if (strcasecmp(key, "dual_ds_models") == 0) {
        read_switch(key, value, &settings.dual_ds_models);
    } else if (strcasecmp(key, "dual_upper_skip") == 0) {
        read_switch(key, value, &settings.dual_upper_skip);
    } else if (strcasecmp(key, "dual_copy_thread") == 0) {
        read_switch(key, value, &settings.dual_copy_thread);
    } else if (strcasecmp(key, "hd_load_late") == 0) {
        read_switch(key, value, &settings.hd_load_late);
    } else if (strcasecmp(key, "pic_overlay_images") == 0) {
        read_switch(key, value, &settings.pic_overlay_images);
    } else if (strcasecmp(key, "kh2_camera") == 0) {
        read_switch(key, value, &settings.kh2_camera);
    } else if (strcasecmp(key, "auto_lock") == 0) {
        read_switch(key, value, &settings.auto_lock);
    } else if (strcasecmp(key, "hd_3d_whole") == 0) {
        read_switch(key, value, &settings.hd_3d_whole);
    } else if (strcasecmp(key, "vram_direct") == 0) {
        read_switch(key, value, &settings.vram_direct);
        khdays_vram_direct_on = settings.vram_direct;
    } else if (strcasecmp(key, "native3d_lean") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.native3d_lean = 2;
        } else {
            read_switch(key, value, &settings.native3d_lean);
        }
    } else if (strcasecmp(key, "hw_compress") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.hw_compress = 2; /* image flags are fixed at creation: ab is on */
        } else {
            read_switch(key, value, &settings.hw_compress);
        }
    } else if (strcasecmp(key, "pic_quads") == 0) { /* PICQUADS */
        if (strcasecmp(value, "ab") == 0) {
            settings.pic_quads = 2;
        } else {
            read_switch(key, value, &settings.pic_quads);
        }
    } else if (strcasecmp(key, "gpu2d_sprites") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.gpu2d_sprites = 2;
        } else {
            read_switch(key, value, &settings.gpu2d_sprites);
        }
    } else if (strcasecmp(key, "gpu2d_bgpart") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.gpu2d_bgpart = 2;
        } else {
            read_switch(key, value, &settings.gpu2d_bgpart);
        }
    } else if (strcasecmp(key, "hitch_io") == 0) { /* HITCH_IO */
        if (strcasecmp(value, "ab") == 0) {
            settings.hitch_io = 2;
        } else {
            read_switch(key, value, &settings.hitch_io);
        }
        khdays_hitch_io = settings.hitch_io == 1; /* ab: compose2d's turn sets it */
    } else if (strcasecmp(key, "unpack_cache") == 0) { /* UNPACK_CACHE */
        if (strcasecmp(value, "ab") == 0) {
            settings.unpack_cache = 2;
        } else {
            read_switch(key, value, &settings.unpack_cache);
        }
        khdays_unpack_cache = settings.unpack_cache == 1; /* ab: compose2d's turn sets it */
    } else if (strcasecmp(key, "picture_fast") == 0) { /* PICFAST */
        if (strcasecmp(value, "ab") == 0) {
            settings.picture_fast = 2;
        } else {
            read_switch(key, value, &settings.picture_fast);
        }
    } else if (strcasecmp(key, "pic_full_fast") == 0) { /* PICFULL */
        if (strcasecmp(value, "probe") == 0) {
            settings.pic_full_fast = 3; /* PICPROBE */
        } else if (strcasecmp(value, "ab") == 0) {
            settings.pic_full_fast = 2;
        } else {
            read_switch(key, value, &settings.pic_full_fast);
        }
    } else if (strcasecmp(key, "load_freeze") == 0) { /* LOAD_FREEZE */
        if (strcasecmp(value, "ab") == 0) {
            settings.load_freeze = 2;
        } else {
            read_switch(key, value, &settings.load_freeze);
        }
    } else if (strcasecmp(key, "dump_graphics") == 0) { /* TEXDUMP */
        read_switch(key, value, &settings.dump_graphics);
    } else if (strcasecmp(key, "unpack_cache_mb") == 0) {
        read_number(key, value, 1, 512, &settings.unpack_cache_mb);
        khdays_unpack_cache_mb = settings.unpack_cache_mb;
    } else if (strcasecmp(key, "gpu2d_shown") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.gpu2d_shown = 2;
        } else {
            read_switch(key, value, &settings.gpu2d_shown);
        }
    } else if (strcasecmp(key, "hitch_vram") == 0) { /* HITCHVRAM */
        if (strcasecmp(value, "ab") == 0) {
            settings.hitch_vram = 2;
        } else {
            read_switch(key, value, &settings.hitch_vram);
        }
        khdays_hitch_vram_on = settings.hitch_vram == 1; /* ab: compose2d's turn sets it */
    } else if (strcasecmp(key, "gpu3d_trim") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.gpu3d_trim = 2;
        } else {
            read_switch(key, value, &settings.gpu3d_trim);
        }
    } else if (strcasecmp(key, "load_boost") == 0) {
        read_switch(key, value, &settings.load_boost);
    } else if (strcasecmp(key, "mod_weld") == 0) {
        read_switch(key, value, &settings.mod_weld);
    } else if (strcasecmp(key, "hd_layer_bias") == 0) {
        read_switch(key, value, &settings.hd_layer_bias);
    } else if (strcasecmp(key, "room_prefetch") == 0) {
        read_switch(key, value, &settings.room_prefetch);
    } else if (strcasecmp(key, "gpu_skin_static") == 0) {
        read_switch(key, value, &settings.gpu_skin_static);
    } else if (strcasecmp(key, "gpu_skin_guard") == 0) {
        read_switch(key, value, &settings.gpu_skin_guard);
    } else if (strcasecmp(key, "skin_noblank") == 0) {
        read_switch(key, value, &settings.skin_noblank);
    } else if (strcasecmp(key, "near_clip") == 0) {
        read_switch(key, value, &settings.near_clip);
    } else if (strcasecmp(key, "probe_cycle") == 0) {
        read_switch(key, value, &settings.probe_cycle);
    } else if (strcasecmp(key, "tt_test") == 0) {
        read_switch(key, value, &settings.tt_test);
    } else if (strcasecmp(key, "depth_prepass") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.depth_prepass = 2;
        } else {
            read_switch(key, value, &settings.depth_prepass);
        }
    } else if (strcasecmp(key, "boot_first") == 0) {
        read_switch(key, value, &settings.boot_first);
    } else if (strcasecmp(key, "room_layers") == 0) {
        read_switch(key, value, &settings.room_layers);
    } else if (strcasecmp(key, "room_static") == 0) {
        read_switch(key, value, &settings.room_static);
    } else if (strcasecmp(key, "skin_flat") == 0) {
        read_switch(key, value, &settings.skin_flat);
    } else if (strcasecmp(key, "skin_fast") == 0) {
        read_switch(key, value, &settings.skin_fast);
    } else if (strcasecmp(key, "skin_list") == 0) {
        read_switch(key, value, &settings.skin_list);
    } else if (strcasecmp(key, "rom_readers") == 0) {
        settings.rom_readers = atoi(value);
    } else if (strcasecmp(key, "player_ahead") == 0) {
        read_switch(key, value, &settings.player_ahead);
    } else if (strcasecmp(key, "hud_first") == 0) {
        read_switch(key, value, &settings.hud_first);
    } else if (strcasecmp(key, "room_floor_decals") == 0) {
        read_switch(key, value, &settings.room_floor_decals);
    } else if (strcasecmp(key, "skin_carry") == 0) {
        read_switch(key, value, &settings.skin_carry);
    } else if (strcasecmp(key, "gpu_skin_runs") == 0) {
        read_switch(key, value, &settings.gpu_skin_runs);
    } else if (strcasecmp(key, "room_keep") == 0) {
        read_switch(key, value, &settings.room_keep);
    } else if (strcasecmp(key, "gpu_skin_chunks") == 0) {
        read_switch(key, value, &settings.gpu_skin_chunks);
    } else if (strcasecmp(key, "cull_frustum") == 0) {
        read_switch(key, value, &settings.cull_frustum);
    } else if (strcasecmp(key, "room_preload") == 0) {
        read_switch(key, value, &settings.room_preload);
    } else if (strcasecmp(key, "room_preload_first") == 0) {
        read_switch(key, value, &settings.room_preload_first);
    } else if (strcasecmp(key, "room_early") == 0) {
        read_switch(key, value, &settings.room_early);
    } else if (strcasecmp(key, "autosave") == 0) {
        int autosave = 1;
        read_switch(key, value, &autosave);
        khdays_savelist_set_settings(1, autosave ? 1 : 0); /* 1: file 99 after a cleared mission (the default) */
        log_present("settings: autosave=%s", autosave ? "on (file 99)" : "off");
    } else if (strcasecmp(key, "hd_save_list") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.hd_save_list = 2;
        } else {
            read_switch(key, value, &settings.hd_save_list);
        }
        log_present("settings: hd_save_list=%s",
                    settings.hd_save_list == 2 ? "ab" : settings.hd_save_list != 0 ? "on" : "off");
    } else if (strcasecmp(key, "hd_pic_walk") == 0) {
        read_switch(key, value, &settings.hd_pic_walk);
    } else if (strcasecmp(key, "gpu_skin_needed") == 0) {
        read_switch(key, value, &settings.gpu_skin_needed);
    } else if (strcasecmp(key, "hd_2d_dirty") == 0) {
        read_switch(key, value, &settings.hd_2d_dirty);
    } else if (strcasecmp(key, "room_cache") == 0) {
        read_switch(key, value, &settings.room_cache);
    } else if (strcasecmp(key, "gpu2d_hoists") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.gpu2d_hoists = 2;
        } else {
            read_switch(key, value, &settings.gpu2d_hoists);
        }
    } else if (strcasecmp(key, "hd_2d_gl") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.hd_2d_gl = 2;
        } else if (strcasecmp(value, "diag") == 0 || strcmp(value, "8") == 0) {
            settings.hd_2d_gl = 8; /* the fault's self-running diagnosis (the bisect ladder) */
        } else {
            /* the numeric bisect modes pass straight through: 3 draws alone, 4 the stack alone,
             * 5/6/7 the layers/sprites/elements part-draws + the stack (the box's bisect),
             * 9-13 the ladder's stages. Anything else stays read_switch's honest on/off */
            int n = 0, digits = value[0] != '\0';
            for (const char *p = value; *p != '\0'; ++p) {
                if (*p < '0' || *p > '9') {
                    digits = 0;
                }
                n = n * 10 + (*p - '0');
            }
            if (digits && n >= 3 && n <= 13) {
                settings.hd_2d_gl = n;
            } else {
                read_switch(key, value, &settings.hd_2d_gl);
            }
        }
    } else if (strcasecmp(key, "hd_2d_dump") == 0) {
        if (strcasecmp(value, "capture") == 0 || strcmp(value, "2") == 0) {
            settings.hd_2d_dump = 2; /* the SwitchGL migration's capture mode: a frame every
                                       * ~900 composes for the offline frame-diff harness */
        } else {
            read_switch(key, value, &settings.hd_2d_dump);
        }
    } else if (strcasecmp(key, "hd_2d_pre3d") == 0) {
        read_switch(key, value, &settings.hd_2d_pre3d);
    } else if (strcasecmp(key, "hd_serial") == 0) {
        if (strcasecmp(value, "ab") == 0) {
            settings.hd_serial = 2;
        } else {
            read_switch(key, value, &settings.hd_serial);
        }
    } else if (strcasecmp(key, "hd_pipeline") == 0) {
        read_switch(key, value, &settings.hd_pipeline);
    } else if (strcasecmp(key, "hd_2d_once") == 0) {
        read_switch(key, value, &settings.hd_2d_once);
    } else if (strcasecmp(key, "upscale") == 0) {
        if (strcasecmp(value, "fsr") == 0) {
            settings.upscale = 1;
        } else if (strcasecmp(value, "linear") == 0) {
            settings.upscale = 0;
        } else {
            log_present("settings: upscale \"%s\" is not fsr or linear; kept %s", value,
                        settings.upscale ? "fsr" : "linear");
        }
    } else if (strcasecmp(key, "gpu_front_to_back") == 0) {
        read_switch(key, value, &settings.gpu_front_to_back);
    } else {
        log_present("settings: \"%s\" is not understood by this version; kept as it is", key);
    }
}

/* The file's lines as profile.c's read_text walks them: each cut at its '\n' and trimmed, the
 * blank and comment lines ('#' or ';') skipped, the rest cut at '=' into key and value, the
 * value's own '#' comment cut off first. A line with no '=' is said and skipped (the PC calls
 * the whole file broken for one; here one typo costs its own setting, not the file). */
static void read_text(char *text)
{
    for (char *line = text, *next; line != NULL; line = next) {
        char *equals;
        next = strchr(line, '\n');
        if (next != NULL) {
            *next++ = '\0';
        }
        line = trim(line);
        if (*line == '\0' || *line == '#' || *line == ';') {
            continue;
        }
        equals = strchr(line, '=');
        if (equals == NULL) {
            log_present("settings: \"%s\" is not a setting; the line is skipped", line);
            continue;
        }
        *equals = '\0';
        cut_comment(equals + 1);
        read_setting(trim(line), trim(equals + 1));
    }
}

/* files_switch.c's make_folders: the folders above `path` that are missing are made, so the
 * default file (and present.log beside it) has a place to be written. */
static void make_folders(const char *path)
{
    char copy[1024];
    const size_t length = strlen(path);
    if (length >= sizeof(copy)) {
        return;
    }
    memcpy(copy, path, length + 1);
    for (char *c = copy + 1; *c != '\0'; ++c) {
        if (*c == '/') {
            const char keep = *c;
            *c = '\0';
            mkdir(copy, 0777);
            *c = keep;
        }
    }
}

/* NSP builds may be granted all four CPU cores (main.npdm core mask 0-3, scripts/package-nsp.sh); an NRO under
 * hbmenu gets three. One short thread on core 3 proves it: a thread on a core the process lacks cannot start. */
static void core3_test_thread(void *arg)
{
    (void)arg;
    log_present("cores: core 3 available, test thread ran on core %d", (int)svcGetCurrentProcessorNumber());
}

static void core3_probe(void)
{
    u64 mask = 0;
    Thread thread;

#ifdef KHDAYS_CODE_ORDER /* port/switch/code_order.ld */
    log_present("code_order: on");
#else
    log_present("code_order: off");
#endif
    if (R_FAILED(svcGetInfo(&mask, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0)) || !(mask & (1ull << 3))) {
        log_present("cores: core 3 not granted (mask 0x%x)", (unsigned)mask);
        return;
    }
    if (R_SUCCEEDED(threadCreate(&thread, core3_test_thread, NULL, NULL, 0x4000, 0x2C, 3))) {
        if (R_SUCCEEDED(threadStart(&thread))) {
            threadWaitForExit(&thread);
        }
        threadClose(&thread);
    } else {
        log_present("cores: core 3 in the mask but the test thread did not start");
    }
}

void khdays_switch_settings_load(void)
{
    static int done; /* the one read: khdays_host_start, before any thread asks */
    FILE *file;
    long size;
    char *text;

    if (done) {
        return;
    }
    done = 1;
    khdays_switch_sys_save_hooks(); /* HITCH_IO: the queued save flushed when the console takes the focus */
    file = fopen(settings_path, "rb");
    if (file == NULL) {
        /* no file yet: the card gets one with the defaults, the menu there to be edited */
        make_folders(settings_path);
        file = fopen(settings_path, "wb");
        if (file == NULL) {
            log_present("settings: %s is not there and would not be written; the defaults are used", settings_path);
            return;
        }
        fwrite(settings_default_file, 1, sizeof(settings_default_file) - 1, file);
        fclose(file);
        log_present("settings: %s was not there; one with the defaults is written", settings_path);
        return;
    }
    size = 0;
    if (fseek(file, 0, SEEK_END) == 0) {
        size = ftell(file);
    }
    if (size <= 0) {
        fclose(file);
        log_present("settings: %s is empty; the defaults are used", settings_path);
        return;
    }
    if (size > 64 * 1024) {
        fclose(file);
        log_present("settings: %s is too long to be a settings file; the defaults are used", settings_path);
        return;
    }
    text = (char *)malloc((size_t)size + 1);
    if (text == NULL || fseek(file, 0, SEEK_SET) != 0 || fread(text, 1, (size_t)size, file) != (size_t)size) {
        log_present("settings: %s could not be read; the defaults are used", settings_path);
        free(text);
        fclose(file);
        return;
    }
    fclose(file);
    if (memchr(text, '\0', (size_t)size) != NULL) {
        log_present("settings: %s holds a zero byte, not a text file; the defaults are used", settings_path);
    } else {
        char *start = text;
        if (size >= 3 && (unsigned char)text[0] == 0xef && (unsigned char)text[1] == 0xbb && (unsigned char)text[2] == 0xbf) {
            start += 3; /* the UTF-8 byte order mark, as profile.c's reader skips it */
            size -= 3;
        }
        start[size] = '\0';
        read_text(start);
        core3_probe();
        log_present("settings: cpu_trim=%s cpu_census=%s cpu2=%s",
                    settings.cpu_trim == 2 ? "ab" : settings.cpu_trim ? "on" : "off",
                    settings.cpu_census ? "on" : "off",
                    settings.cpu2 == 2 ? "ab" : settings.cpu2 ? "on" : "off");
        log_present("settings: %s: screens=%s pad_layout=%s button_icons=%s diagnostics=%s camera_speed=%d "
                    "camera_invert_x=%s camera_invert_y=%s camera_dead_zone=%d",
                    settings_path, settings.two_screens ? "two" : "one", settings.ds_layout ? "ds" : "kh2",
                    button_icon_words[settings.button_icons], settings.diagnostics ? "on" : "off", settings.camera_speed,
                    settings.camera_invert_x ? "on" : "off", settings.camera_invert_y ? "on" : "off",
                    settings.camera_dead_zone);
        log_present("settings: gpu3d=%s gpu2d=%s hd_graphics=%s native3d=%s gpu_front_to_back=%s fast_clocks=%s session_log=%s",
                    settings.gpu3d ? "on" : "off", settings.gpu2d ? "on" : "off", settings.hd_graphics ? "on" : "off",
                    settings.native3d ? "on" : "off", settings.gpu_front_to_back ? "on" : "off",
                    settings.fast_clocks ? "on" : "off",
                    settings.session_log ? "on" : "off");
        log_present("settings: hd_picture=%s hd_scale=%d/%d hd_3d=%s hd_cull=%s hd_2d=%s hd_3d_keep=%s seq_late=%s hd_texcache=%s hd_2d_once=%s upscale=%s hd_2d_scale=%d hd_pipeline=%s hd_serial=%s hd_depth24=%s hd_2d_rows=%s hd_2d_ab=%s hd_3d_once=%s hd_zcull=%s hd_3d_cache=%s hd_3d_probe=%s hd_3d_early=%s hd_3d_slim=%s hd_3d_cutout=%s hd_2d_probe=%s hd_3d_split=%s hd_3d_slim_ds=%s hd_3d_ds_decode=%s hd_3d_ds_probe=%s hd_3d_ds_lean=%s hd_3d_ds_cache=%s hd_bench=%s hd_2d_quads=%s hd_2d_bands=%s hd_2d_dump=%s hd_2d_bilinear=%s hd_2d_texcache=%s hd_2d_fast=%s hd_2d_split=%s hd_2d_gl=%s hd_3d_ds_wrap=%s hd_3d_clip_tiles=%s hd_2d_drop=%s hd_2d_text=%s kh2_pause=%s seq_split=%s seq_gpu=%s seq_async=%s seq_every=%d hd_2d_precise=%s probe_log=%s hd_2d_reuse=%s hd_rgb16=%s gpu2d_split=%s gpu2d_screen_rows=%s gpu2d_hoists=%s",
                    settings.hd_picture ? "on" : "off", settings.hd_scale, settings.hd_scale_docked, settings.hd_3d ? "on" : "off",
                    settings.hd_cull == 2 ? "cpu" : settings.hd_cull ? "on" : "off", settings.hd_2d == 2 ? "all" : settings.hd_2d ? "on" : "off", settings.hd_3d_keep ? "on" : "off",
                    settings.seq_late ? "on" : "off", settings.hd_texcache ? "on" : "off",
                    settings.hd_2d_once ? "on" : "off", settings.upscale ? "fsr" : "linear", settings.hd_2d_scale,
                    settings.hd_pipeline ? "on" : "off",
                    settings.hd_serial == 2 ? "ab" : settings.hd_serial ? "on" : "off",
                    settings.hd_depth24 ? "on" : "off", settings.hd_2d_rows ? "on" : "off",
                    settings.hd_2d_ab ? "on" : "off", settings.hd_3d_once ? "on" : "off",
                    settings.hd_zcull ? (settings.hd_depth24 ? "on" : "off (needs hd_depth24)") : "off",
                    settings.hd_3d_cache == 2 ? "ab" : settings.hd_3d_cache ? "on" : "off",
                    settings.hd_3d_probe == 2 ? "ab" : settings.hd_3d_probe ? "on" : "off",
                    settings.hd_3d_early == 2 ? "ab" : settings.hd_3d_early ? "on" : "off",
                    settings.hd_3d_slim == 2 ? "ab" : settings.hd_3d_slim ? "on" : "off",
                    settings.hd_3d_cutout == 2 ? "ab" : settings.hd_3d_cutout ? "on" : "off",
                    settings.hd_2d_probe == 2 ? "ab" : settings.hd_2d_probe ? "on" : "off",
                    settings.hd_3d_split == 2 ? "ab" : settings.hd_3d_split ? "on" : "off",
                    settings.hd_3d_slim_ds == 2 ? "ab" : settings.hd_3d_slim_ds ? "on" : "off",
                    settings.hd_3d_ds_decode == 2 ? "ab" : settings.hd_3d_ds_decode ? "on" : "off",
                    settings.hd_3d_ds_probe == 2 ? "ab" : settings.hd_3d_ds_probe ? "on" : "off",
                    settings.hd_3d_ds_lean ? "on" : "off", settings.hd_3d_ds_cache ? "on" : "off",
                    settings.hd_bench ? "on" : "off", settings.hd_2d_quads ? "on" : "off",
                    settings.hd_2d_bands ? "on" : "off",
                    settings.hd_2d_dump == 2 ? "capture" : settings.hd_2d_dump ? "on" : "off",
                    settings.hd_2d_bilinear ? "on" : "off", settings.hd_2d_texcache == 2 ? "ab" : settings.hd_2d_texcache ? "on" : "off",
                    settings.hd_2d_fast == 2 ? "ab" : settings.hd_2d_fast ? "on" : "off",
                    settings.hd_2d_split == 2 ? "ab" : settings.hd_2d_split ? "on" : "off",
                    settings.hd_2d_gl == 2 ? "ab" : settings.hd_2d_gl ? "on" : "off",
                    settings.hd_3d_ds_wrap == 2 ? "ab" : settings.hd_3d_ds_wrap ? "on" : "off",
                    settings.hd_3d_clip_tiles == 3   ? "skip"
                    : settings.hd_3d_clip_tiles == 2 ? "ab"
                    : settings.hd_3d_clip_tiles      ? "on"
                                                     : "off",
                    settings.hd_2d_drop ? "on" : "off", settings.hd_2d_text ? "on" : "off",
                    settings.kh2_pause ? "on" : "off", settings.seq_split ? "on" : "off",
                    settings.seq_gpu ? "on" : "off", settings.seq_async ? "on" : "off", settings.seq_every,
                    settings.hd_2d_precise ? "on" : "off",
                    settings.probe_log ? "on" : "off", settings.hd_2d_reuse ? "on" : "off",
                    settings.hd_rgb16 ? "on" : "off",
                    settings.gpu2d_split == 2 ? "ab" : settings.gpu2d_split ? "on" : "off",
                    settings.gpu2d_screen_rows == 2 ? "ab" : settings.gpu2d_screen_rows ? "on" : "off",
                    settings.gpu2d_hoists == 2 ? "ab" : settings.gpu2d_hoists ? "on" : "off");
        log_present("settings: hd_pic_split=%s hd_pic_fast=%s reuse2d=%s frame_interp=%s present60=%s shape_cache=%s piece_cache=%s key_cache=%s frame_gen=%s frame_gen_dump=%s frame_gen_lean=%s hd_bc=%s hd_pic_walk=%s gpu_skin_needed=%s hd_2d_dirty=%s hd_layer_bias=%s gpu_overlap=%s dyn_res=%s dyn_res_target=%d dyn_res_min=%.2f dyn_res_fsr=%s gpu2d_empty=%s gpu2d_scroll=%s",
                    settings.hd_pic_split == 2 ? "ab" : settings.hd_pic_split ? "on" : "off",
                    settings.hd_pic_fast == 2 ? "ab" : settings.hd_pic_fast ? "on" : "off",
                    settings.reuse2d ? "on" : "off", settings.frame_interp ? "on" : "off",
                    settings.present60 ? "on" : "off", settings.shape_cache ? "on" : "off",
                    settings.piece_cache ? "on" : "off", settings.key_cache ? "on" : "off",
                    settings.frame_gen ? "on" : "off", settings.frame_gen_dump ? "on" : "off",
                    settings.frame_gen_lean ? "on" : "off",
                    settings.hd_bc ? "on" : "off", settings.hd_pic_walk ? "on" : "off",
                    settings.gpu_skin_needed ? "on" : "off", settings.hd_2d_dirty ? "on" : "off",
                    settings.hd_layer_bias ? "on" : "off", settings.gpu_overlap ? "on" : "off",
                    settings.dyn_res ? "on" : "off", settings.dyn_res_target, settings.dyn_res_min / 4.0,
                    settings.dyn_res_fsr == 2 ? "sharp" : settings.dyn_res_fsr ? "on" : "off",
                    settings.gpu2d_empty == 2 ? "ab" : settings.gpu2d_empty ? "on" : "off",
                    settings.gpu2d_scroll == 2 ? "ab" : settings.gpu2d_scroll ? "on" : "off");
        log_present("settings: gpu3d_probe=%s probe_tiny_viewport=%s probe_flat_tex=%s probe_skip_skinned=%s "
                    "probe_skip_rooms=%s probe_skip_ds=%s",
                    settings.gpu3d_probe ? "on" : "off", settings.probe_tiny_viewport ? "on" : "off",
                    settings.probe_flat_tex ? "on" : "off", settings.probe_skip_skinned ? "on" : "off",
                    settings.probe_skip_rooms ? "on" : "off", settings.probe_skip_ds ? "on" : "off");
        log_present("settings: hd_bc_more=%s hd_hw_tex=%s gpu2d_dirty=%s gpu2d_dirty3d=%s gpu2d_partial=%s gpu2d_bgpart=%s",
                    settings.hd_bc_more ? "on" : "off",
                    settings.hd_hw_tex == 2 ? "ab" : settings.hd_hw_tex ? "on" : "off",
                    settings.gpu2d_dirty == 2 ? "ab" : settings.gpu2d_dirty ? "on" : "off",
                    settings.gpu2d_dirty3d == 2 ? "ab" : settings.gpu2d_dirty3d ? "on" : "off",
                    settings.gpu2d_partial == 2 ? "ab" : settings.gpu2d_partial ? "on" : "off",
                    settings.gpu2d_bgpart == 2 ? "ab" : settings.gpu2d_bgpart ? "on" : "off");
        log_present("settings: gpu2d_sprites=%s", settings.gpu2d_sprites == 2 ? "ab" : settings.gpu2d_sprites ? "on" : "off");
        log_present("settings: pic_overlay=%s", settings.pic_overlay == 2 ? "ab" : settings.pic_overlay ? "on" : "off");
        log_present("settings: fsr3d=%s", settings.fsr3d == 2 ? "ab" : settings.fsr3d ? "on" : "off");
        log_present("settings: pic_piece_lean=%s", settings.pic_piece_lean == 2 ? "ab" : settings.pic_piece_lean ? "on" : "off");
        log_present("settings: pic_quads=%s", settings.pic_quads == 2 ? "ab" : settings.pic_quads ? "on" : "off");
        log_present("settings: hd_pool_mb=%d", settings.hd_pool_mb);
        log_present("settings: fsr_mask=%s", settings.fsr_mask == 2 ? "ab" : settings.fsr_mask ? "on" : "off");
        log_present("settings: mem_onescreen=%s", settings.mem_onescreen ? "on" : "off");
        log_present("settings: raster2d_probe=%s", settings.raster2d_probe ? "on" : "off");
        log_present("settings: hd_3d_once_skin=%s", settings.hd_3d_once_skin == 2 ? "ab" : settings.hd_3d_once_skin ? "on" : "off");
        log_present("settings: mem_roxas_only=%s", settings.mem_roxas_only ? "on" : "off");
        log_present("settings: raster2d=%s", settings.raster2d == 2 ? "ab" : settings.raster2d ? "on" : "off");
        log_present("settings: hd_pool_smart=%s", settings.hd_pool_smart ? "on" : "off");
        log_present("settings: hd_pool_lru=%s", settings.hd_pool_lru ? "on" : "off");
        log_present("settings: models_evict=%s", settings.models_evict ? "on" : "off");
        log_present("settings: room_keep=%s", settings.room_keep ? "on" : "off");
        log_present("settings: hw_compress=%s", settings.hw_compress == 2 ? "ab (on: flags are fixed at creation)"
                                                : settings.hw_compress ? "on" : "off");
        log_present("settings: hd_tex_ram_mb=%d%s", settings.hd_tex_ram_mb, settings.hd_tex_ram_mb == 0 ? " (no cap)" : "");
        log_present("settings: render_prio=%s", settings.render_prio ? "on" : "off");
        log_present("settings: clear_skip=%s", settings.clear_skip ? "on" : "off");
        log_present("settings: shader_harden=%s", settings.shader_harden ? "on" : "off");
        log_present("settings: occl_probe=%s", settings.occl_probe ? "on" : "off");
        log_present("settings: screens_join=%s", settings.screens_join ? "on" : "off");
        log_present("settings: raster2d_skip_screens=%s raster2d_lists=%s", settings.raster2d_skip_screens ? "on" : "off",
                    settings.raster2d_lists ? "on" : "off");
        log_present("settings: raster2d_camp=%s", settings.raster2d_camp ? "on" : "off");
        log_present("settings: gpu2d_follow=%s", settings.gpu2d_follow ? "on" : "off");
        log_present("settings: raster2d_blend3d=%s", settings.raster2d_blend3d ? "on" : "off");
        log_present("settings: raster2d_gather=%s", settings.raster2d_gather ? "on" : "off");
        log_present("settings: native3d_lean=%s", settings.native3d_lean == 2 ? "ab" : settings.native3d_lean ? "on" : "off");
        log_present("settings: room_line=%s", settings.room_line ? "on" : "off");
        log_present("settings: vram_direct=%s hd_3d_whole=%s", settings.vram_direct ? "on" : "off",
                    settings.hd_3d_whole ? "on" : "off");
        log_present("settings: kh2_camera=%s auto_lock=%s pic_overlay_images=%s hd_load_late=%s hd_ahead=%s capture_live=%s seq_worker_core=%d cloth_core=%d dual_capture_every=%d dual_ds_models=%s gpu_skin_runs=%s skin_carry=%s skin_noblank=%s near_clip=%s room_floor_decals=%s", settings.kh2_camera ? "on" : "off",
                    settings.auto_lock ? "on" : "off", settings.pic_overlay_images ? "on" : "off", settings.hd_load_late ? "on" : "off",
                    settings.hd_ahead ? "on" : "off", settings.capture_live ? "on" : "off", settings.seq_worker_core,
                    settings.cloth_core, settings.dual_capture_every,
                    settings.dual_ds_models ? "on" : "off", settings.gpu_skin_runs ? "on" : "off",
                    settings.skin_carry ? "on" : "off", settings.skin_noblank ? "on" : "off", settings.near_clip ? "on" : "off",
                    settings.room_floor_decals ? "on" : "off");
        log_present("settings: dual_upper_skip=%s dual_copy_thread=%s", settings.dual_upper_skip ? "on" : "off",
                    settings.dual_copy_thread ? "on" : "off");
        log_present("settings: skin_list=%s", settings.skin_list ? "on" : "off");
        log_present("settings: steady_pace=%s hd_model_wait=%s sheets_ahead=%s room_list_ahead=%s", settings.steady_pace ? "on" : "off",
                    settings.hd_model_wait ? "on" : "off",
                    settings.sheets_ahead ? "on" : "off", settings.room_list_ahead ? "on" : "off");
        log_present("settings: core_share=%s models_keep=%s", settings.core_share ? "on" : "off",
                    settings.models_keep ? "on" : "off");
        log_present("settings: raster2d_keep=%s", settings.raster2d_keep == 2 ? "ab" : settings.raster2d_keep ? "on" : "off");
        log_present("settings: raster2d_cells=%s", settings.raster2d_cells == 2 ? "ab" : settings.raster2d_cells ? "on" : "off");
        log_present("settings: gpu2d_partial_quads=%s gpu2d_partial_hud=%s gpu2d_partial_b=%s",
                    settings.gpu2d_partial_quads == 2 ? "ab" : settings.gpu2d_partial_quads ? "on" : "off",
                    settings.gpu2d_partial_hud == 2 ? "ab" : settings.gpu2d_partial_hud ? "on" : "off",
                    settings.gpu2d_partial_b == 2 ? "ab" : settings.gpu2d_partial_b ? "on" : "off");
        log_present("settings: gpu2d_full_every=%d", settings.gpu2d_full_every);
        log_present("settings: gpu2d_settle=%d hd_reload_ahead=%s hd_pool_ahead=%s", settings.gpu2d_settle,
                    settings.hd_reload_ahead ? "on" : "off", settings.hd_pool_ahead ? "on" : "off");
        log_present("settings: hud_map_every=%d hud_slow_every=%d gpu2d_blocky=%s gpu2d_shown=%s hitch_text=%s",
                    settings.hud_map_every, settings.hud_slow_every,
                    settings.gpu2d_blocky == 2 ? "ab" : settings.gpu2d_blocky ? "on" : "off",
                    settings.gpu2d_shown == 2 ? "ab" : settings.gpu2d_shown ? "on" : "off",
                    settings.hitch_text == 2 ? "ab" : settings.hitch_text ? "on" : "off");
        log_present("settings: hitch_io=%s hitch_vram=%s", settings.hitch_io == 2 ? "ab" : settings.hitch_io ? "on" : "off",
                    settings.hitch_vram == 2 ? "ab" : settings.hitch_vram ? "on" : "off");
        log_present("settings: gpu2d_slice=%s",
                    settings.gpu2d_slice == 2 ? "ab" : settings.gpu2d_slice ? "on" : "off");
        log_present("settings: unpack_cache=%s unpack_cache_mb=%d",
                    settings.unpack_cache == 2 ? "ab" : settings.unpack_cache ? "on" : "off",
                    settings.unpack_cache_mb);
        log_present("settings: file_cache=%s file_cache_mb=%d",
                    settings.file_cache == 2 ? "ab" : settings.file_cache ? "on" : "off",
                    settings.file_cache_mb);
        log_present("settings: ram_preload=%s ram_preload_mb=%d",
                    settings.ram_preload == 2 ? "ab" : settings.ram_preload ? "on" : "off",
                    settings.ram_preload_mb);
        log_present("settings: load_freeze=%s",
                    settings.load_freeze == 2 ? "ab" : settings.load_freeze ? "on" : "off");
        log_present("settings: gpu3d_trim=%s",
                    settings.gpu3d_trim == 2 ? "ab" : settings.gpu3d_trim ? "on" : "off");
        log_present("settings: pic_fold=%s pic_buckets=%s pic_slim_anim=%s",
                    settings.pic_fold == 2 ? "ab" : settings.pic_fold ? "on" : "off",
                    settings.pic_buckets == 2 ? "ab" : settings.pic_buckets ? "on" : "off",
                    settings.pic_slim_anim == 2 ? "ab" : settings.pic_slim_anim ? "on" : "off");
        log_present("settings: pic_raster=%s picture_fast=%s pic_full_fast=%s",
                    settings.pic_raster == 2 ? "ab" : settings.pic_raster ? "on" : "off",
                    settings.picture_fast == 2 ? "ab" : settings.picture_fast ? "on" : "off",
                    settings.pic_full_fast == 3 ? "probe" : settings.pic_full_fast == 2 ? "ab" : settings.pic_full_fast ? "on" : "off");
        log_present("settings: frame_skip=%s frame_skip_max=%d arm7_fast_reply=%s",
                    settings.frame_skip == 2 ? "ab" : settings.frame_skip ? "on" : "off",
                    settings.frame_skip_max,
                    settings.arm7_fast_reply == 2 ? "ab" : settings.arm7_fast_reply ? "on" : "off");
        log_present("settings: load_boost=%s%s", settings.load_boost ? "on" : "off",
                    settings.load_boost && settings.fast_clocks ? " (skipped: fast_clocks on)" : "");
    }
    free(text);
}
