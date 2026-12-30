/* The 3D's textures by name: each texture a shown list uses, named from where its bytes came from
 * (origin.h, names.h), written out as a PNG the first time it is seen while the dump is on
 * (KHDAYS_DUMP_GRAPHICS=DIR, or the setting), and drawn from a mod's PNG of that name
 * (mods/<Mod>/graphics/<name>.png, any size) while HD graphics are on. */
#ifndef KHDAYS_TEXTURES_H
#define KHDAYS_TEXTURES_H

#include "../../gfx/g3d.h"
#include "../../gpu/vram_map.h"

#include <stddef.h>
#include <stdint.h>

/* Whether anything wants the textures' names (then origin.c follows the
 * game's data). */
int khdays_textures_wanted(void);

/* A new list is shown: its polygons' textures, named, dumped, their
 * replacements found. */
void khdays_textures_shown(const KhdaysG3dList *list);
/* hd_load_late (the Switch's): a mod's texture shown for the first time is read on core 3, the game's own drawn until
 * then -- but what is asked for while the screen is unseen (all black or white: a fade) is waited for by the first list
 * after it. Off by default. */
void khdays_textures_set_load_late(int on);
void khdays_textures_screen_unseen(int unseen);
/* hd_ahead (the Switch's): a file the game just loaded holds these textures and palettes (names.h's, a line each):
 * every mod's texture named "<texture>@<palette>" is read on the same worker, after what a list waits for. */
void khdays_textures_ahead(const char *textures, const char *palettes);
void khdays_textures_ahead_file(const char *file); /* the same, the file's names listed by the worker */
int khdays_textures_loading(void); /* one of either is being read or waits to be */

/* The frame package's copy of the shown list: each polygon's `replacement`,
 * the texture drawn instead, or -1. */
void khdays_textures_mark(KhdaysG3dList *list);

/* A texture drawn instead of the game's: 8-bit RGBA in a word each (red in
 * the low byte), rows top to bottom. */
typedef struct KhdaysTextureReplacement {
    int width, height;
    const uint32_t *rgba;
    uint32_t info; /* what it is: 0 a picture, else KHDAYS_REPLACEMENT_* */
} KhdaysTextureReplacement;

/* A 2D tile sheet (tiles2d.h): its tiles in rows of `columns` (bits 16-31),
 * each `scale` times the DS's 8x8 (bits 8-15); INDEXED when its texels are
 * the game's palette indices (in their low byte) rather than colours. */
#define KHDAYS_REPLACEMENT_INDEXED 0x1u
#define KHDAYS_REPLACEMENT_TILES 0x2u

/* A bitmap the game wrote (a movie's frame, video.c): its picture drawn in
 * place of the bitmap's pixels at the picture's own size, the bitmap's rows
 * of `units` 32-byte units (bits 8-15) and `rows` rows (bits 16-31). The
 * units drawn instead are numbered from the bitmap's start (tiles2d.h). */
#define KHDAYS_REPLACEMENT_BITMAP 0x4u
/* The 2D's words (tiles2d.h) hold a picture's id + 1 in 12 bits, so a tile sheet's or a bitmap's id must be below
 * this. A long session registers more pictures than that (25 Dec: 4352 before Aladdin's face, which was then lost), so
 * the first KHDAYS_WORD_IDS_KEPT ids are kept for those two kinds: blank (no size, no texels) until one takes them. */
#define KHDAYS_WORD_IDS 4095
#define KHDAYS_WORD_IDS_KEPT 1024
#define KHDAYS_REPLACEMENT_NO_MIPS 0x10u /* atlas regions are sampled explicitly at their logical size */
/* A 3D texture (a mod's for the game's, a mod's model's or room's, a texture bank's): drawn only by the 3D's
 * polygons, so the graphics card holds it while the polygons drawn use it and may let it go past the most
 * its memory holds (host/render/gpu_hd.c). Every other picture stays on the card once there. */
#define KHDAYS_REPLACEMENT_ON_DEMAND 0x20u
/* A still picture whose texels are followed by their smaller copies (gfx/mips.h), made as it was read: the
 * renderer copies them instead of making them as it uploads it. */
#define KHDAYS_REPLACEMENT_SMALLER 0x40u

/* A 3D texture's texels kept as BC1 (opaque) / BC3 (alpha) blocks' words (scripts/bc_encode.py's .kbc,
 * stage-switch-mods.py): the base level's blocks then each smaller copy's, 2 or 4 words a block
 * (gfx/mips.h khdays_bc_words). Read instead of the PNG while hd_bc is on (KHDAYS_HOST_HD_BC), decoded
 * by the shaders (port/shaders/bc_decode.hlsli) -- the words at `rgba` are the blocks', not RGBA8. */
#define KHDAYS_REPLACEMENT_BC1 0x80u
#define KHDAYS_REPLACEMENT_BC3 0x100u

/* A texture from a file's data, as the port draws it, into `rgba` (width x
 * height x 4 bytes, the sizes of `param`): `param` its TEXIMAGE_PARAM (the
 * place is ignored), `texels` its data, `index4x4` a 4x4 texture's palette
 * indices (format 5; else NULL), `palette` its palette (NULL for format 7).
 * For the dump without a game (--dump-graphics). */
void khdays_textures_decode(uint32_t param, const uint8_t *texels, uint32_t texel_bytes, const uint8_t *index4x4,
                            uint32_t index_bytes, const uint8_t *palette, uint32_t palette_bytes, uint8_t *rgba);

/* The texture TEXIMAGE_PARAM `param` and PLTT_BASE `pltt` place in `pages`, as the port draws it: its
 * texels as 8-bit RGBA words (red low, rows top to bottom; the caller frees them), NULL without memory. */
uint32_t *khdays_textures_decode_pages(const KhdaysVramPages *pages, uint32_t param, uint32_t pltt);

/* A mod's texture for `name` (mods/<Mod>/graphics/<name>.png, read once), drawn instead of one with
 * TEXIMAGE_PARAM `param`; -1 if there is none. */
int khdays_textures_mod_replacement(const char *name, uint32_t param);

/* `rgba` (width x height) as a PNG at `path`, its directories made; says why
 * not. */
int khdays_textures_write_png(const char *path, const uint8_t *rgba, int width, int height);

/* Where what is drawn is written out now (KHDAYS_DUMP_GRAPHICS=DIR, or the
 * video settings' "Dump graphics"), or "" when nothing is. */
const char *khdays_textures_dump_dir(void);

/* Whether the replacements are drawn: the video settings' "HD graphics",
 * or KHDAYS_HD_GRAPHICS=1 without a window. */
int khdays_textures_hd(void);

/* `rgba` (8-bit RGBA, red first, rows top to bottom; kept, never freed) as
 * a texture drawn instead under `name` -- a mod's model's own (models.h), a 3D
 * texture (KHDAYS_REPLACEMENT_ON_DEMAND): its id, the one already added under
 * that name, or -1 when there is no room. */
int khdays_textures_add(const char *name, int width, int height, const uint8_t *rgba);

/* The same for texels of any kind, with what they are (`info`). */
int khdays_textures_add_info(const char *name, int width, int height, const uint32_t *texels, uint32_t info);

/* The .kbc beside a mod's model's PNG (`png_path` with its extension swapped: scripts/bc_encode.py's
 * BC1/BC3 blocks) instead of its texels while hd_bc is on; `alpha` how the material takes the PNG's
 * alpha (0 kept, 1 all opaque, 2 cut out at `least` 0-255), taken only where that is the blocks' own
 * alpha too; `width`/`height` the PNG beside it, 0,0 when it was never opened (room_preload's defer:
 * the .kbc's own size stands). -1: no .kbc to take, and the caller registers the PNG's texels. */
int khdays_textures_add_kbc(const char *name, const char *png_path, int width, int height, int alpha, int least);

/* The same from a .kbc file's bytes already in memory (`kbc`, `size`: room_cache's .kmc carries them,
 * model_load.cpp), copied: the same checks, the same registration as khdays_textures_add_kbc. */
int khdays_textures_add_kbc_bytes(const char *name, const uint8_t *kbc, size_t size, int width, int height, int alpha,
                                  int least);

/* The two above, `why` (when not NULL) told why -1 came back: no .kbc, a refused one (kbc_adapt.h's
 * reasons), hd_bc off... (hd_bc_more's RGBA8 log, model_load.cpp). `png_path`: the picture the bytes' own file lies
 * beside, read again from there once its texels were freed (NULL: they are kept for good). */
int khdays_textures_add_kbc_why(const char *name, const char *png_path, int width, int height, int alpha, int least,
                                const char **why);
int khdays_textures_add_kbc_bytes_why(const char *name, const char *png_path, const uint8_t *kbc, size_t size,
                                      int width, int height, int alpha, int least, const char **why);

/* Indices (one a pixel) as an indexed PNG at `path`, its directories made,
 * with `colours` RGB entries of `palette`, index 0 transparent; says why
 * not. */
int khdays_textures_write_indexed_png(const char *path, const uint8_t *indices, int width, int height,
                                      const uint8_t *palette, int colours);

/* How many there are, and each one -- for the renderer, on any thread: one
 * counted here never changes, but for a changing one's texels. */
int khdays_textures_replacements(void);
/* cutblack2: how many times a slot's palette bytes changed under it (a fade), ever: the 3D's kept decoded
 * textures are decoded again when it moves. */
unsigned khdays_textures_palette_epoch(void);
const KhdaysTextureReplacement *khdays_textures_replacement(int id);
/* The name replacement `id` was found under (the texture's: names.h), or NULL. */
const char *khdays_textures_name(int id);

/* A replacement whose texels the runtime changes as the game runs (a movie's frame: video.c), zero at
 * first: written between khdays_textures_change_begin and _end, which moves its version; read on
 * another thread between khdays_textures_read_begin and _end. One that never changes has version 0. */
int khdays_textures_add_changing(const char *name, int width, int height, uint32_t info);
/* Whether nothing has a use for the picture until it is written again: its room on the card may be taken back
 * (the Switch's hd_deko3d.c). Any thread; no picture is until said so. */
void khdays_textures_set_idle(int id, int idle);
int khdays_textures_idle(int id);
/* The renderer's: it has no copy of the idle picture `id` and has not drawn it for long. Its texels are then freed by the
 * game's thread (khdays_textures_release_idle, once a frame), and made again, all 0, by khdays_textures_change_begin. */
void khdays_textures_let_go(int id);
void khdays_textures_release_idle(void);
unsigned khdays_textures_released(void); /* how many so far */
uint32_t *khdays_textures_change_begin(int id);
void khdays_textures_change_end(int id);
/* khdays_textures_change_end when only the rows [from, to) were written. */
void khdays_textures_change_end_rows(int id, int from, int to);
/* The rows written since the last take (none: from >= to), taken. Between khdays_textures_read_begin and _end of
 * one that changes, by the one thread that uploads it. */
void khdays_textures_take_rows(int id, int *from, int *to);
uint32_t khdays_textures_version(int id);
void khdays_textures_read_begin(int id);
void khdays_textures_read_end(int id);

/* hd_tex_ram_mb (switch_sys.h): the most MB of CPU texels the textures read from a file (a mod's PNG / .kbc, the
 * 3D's on-demand ones) keep once the GPU has them (khdays_textures_gpu_has); the least recently needed are freed
 * and read again from their file by read_begin (or khdays_textures_reload). 0: no cap (the default here). A freed
 * entry has rgba NULL, and khdays_textures_evicted says so; every reader of such an entry's texels holds
 * read_begin/_end (it reloads and keeps them), none keeps the pointer past read_end. */
void khdays_textures_set_cpu_cap_mb(unsigned mb);
/* The memory the console has free (every few seconds): with little left the cap above is halved. */
void khdays_textures_memory_free(unsigned long long bytes);
/* Memory has run out for something that must be made now (any thread): up to `bytes` of the texels above freed, those the
 * GPU holds first, as when the cap is passed. Returns the bytes freed. */
unsigned long long khdays_textures_make_room(unsigned long long bytes);
/* The replacement already registered as `name`, whose picture can still be drawn, or -1. */
int khdays_textures_known(const char *name);
/* The GPU's copy of `id` is gone (khdays_textures_gpu_has said it was there): the CPU's is kept before the others'. */
void khdays_textures_gpu_lost(int id);
void khdays_textures_gpu_has(int id);
int khdays_textures_evicted(int id); /* 1: texels freed, to be read again on demand */
/* Render-thread callers that can wait a frame (hd_deko3d.c's place_wanted, native3d's opaque scan): 1 texels in memory,
 * 0 freed and asked of the reload worker (a thread pinned to core 3; the caller does without the picture this frame
 * and asks again next), -1 lost (its file would not read again). Without a worker (the PC, or it did not start) a
 * freed one is read on the calling thread, as khdays_textures_reload. Callers that cannot wait (read_begin itself,
 * between place and fill) still read on their own thread; the stats count both. */
int khdays_textures_try_resident(int id);
void khdays_textures_set_frame(uint64_t frame); /* the render thread's frame number: the wait is counted in frames */
void khdays_textures_reload_stop(void);         /* joins the worker (the host closing); later asks read on the caller */
/* A compressed picture's blocks checked just before they are uploaded, and read from the file again when something wrote
 * over them (1; textures.c). Not between read_begin and read_end. */
int khdays_textures_mend(int id);
void khdays_textures_reload_stats(unsigned long long *worker, unsigned long long *sync, unsigned long long *waits,
                                  unsigned long long *wait_sum, unsigned long long *wait_max);
/* hd_reload_ahead: a freed one asked of the worker while the caller reads others; 1: queued now, 0: already
 * queued or being read, -1: it will not be (not freed, no worker, or its queue is full).
 * The caller still calls khdays_textures_reload, which waits for the worker when it is on that one. */
int khdays_textures_reload_ask(int id);
int khdays_textures_reload(int id);  /* texels in memory now (read again if freed)? 0: lost, it cannot be drawn */
void khdays_textures_lru_stats(unsigned long long *evicted_n, unsigned long long *evicted_bytes,
                               unsigned long long *reloaded_n, unsigned long long *resident_bytes);

/* What the replacements keep in memory, for the 5-minute "mem: consumers:" line: all texels' bytes, of those the 3D's
 * on-demand textures, of those the changing ones' (movie frames, atlases), and how many are registered. Never freed but by hd_tex_ram_mb's eviction (textures.h above: counted down when freed, up when read again). */
void khdays_textures_kept(unsigned long long *total, unsigned long long *on_demand, unsigned long long *changing,
                          unsigned *registered);

#endif
