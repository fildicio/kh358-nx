/* The names of the game's graphics, from where their bytes came from (origin.h): a file as origin.c
 * names it ("mi/wd/wd_tt@1600": the packed entry at 0x1600; a plain path: the whole file), read and
 * decompressed as the game reads it, and the dictionaries of its NitroSystem resources. A texture's
 * name: "<file>[#<entry>]/tex/<texture>[@<palette>]" (a second of the same name in the same data gets
 * "~2"). */
#ifndef KHDAYS_NAMES_H
#define KHDAYS_NAMES_H

#include "../../hal/hal.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The texture whose data starts at `offset` into `file`'s data (for a 4x4
 * compressed one, format 5, its 4x4 data), with the palette that starts at
 * `pltt_offset` into `pltt_file`'s (`pltt_file` NULL: no palette, or none
 * known), named into `out`. 0 if no texture starts there. */
int khdays_names_texture(const char *file, u32 offset, int format, const char *pltt_file, u32 pltt_offset, char *out,
                         int size);

/* Every texture `file` holds (DECODE_AHEAD), each named without its palette's "@..." as
 * khdays_names_texture names it: "<file>[#<entry>]/tex/<texture>" -- the name a mod's PNG for it
 * may carry (textures.c's fallback name). How many were given to `each`. */
int khdays_names_file_textures(const char *file, void (*each)(void *ctx, const char *name), void *ctx);

/* Every palette `file` holds (DECODE_AHEAD), each as khdays_names_texture suffixes a texture's
 * name with it ("@<palette>"): a mod's PNG named "<texture>@<palette>.png" is the form the dump
 * writes and textures.c's replacement_for asks FIRST. How many were given to `each`. */
int khdays_names_file_palettes(const char *file, void (*each)(void *ctx, const char *name), void *ctx);

/* A 2D tile sheet: an NCGR's `tiles` of `tile_bytes` (32 or 64) from `tiles_at` into its file's data,
 * `columns` to a row of its image (the NCGR's width when it holds them all, else 16 or fewer); `data`
 * its tiles' bytes as the ROM holds them, kept while the port runs. */
typedef struct KhdaysTileSheet {
    u32 tiles_at, tile_bytes, tiles, columns;
    const u8 *data;
} KhdaysTileSheet;

/* The tile sheet whose tiles hold `offset` into `file`'s data, named into
 * `out`: "<file>[#<entry>]/chr/<n>", the data's n-th NCGR (from 0). 0 if
 * none does. */
int khdays_names_tiles(const char *file, u32 offset, char *out, int size, KhdaysTileSheet *sheet);

/* Every tile sheet `file` holds, as khdays_names_tiles names it (any thread; the file read if it was not yet). How many
 * were given to `each`. */
int khdays_names_file_sheets(const char *file, void (*each)(void *ctx, const char *name), void *ctx);
/* The same for every file packed in `archive` (a .p2), whether the game has loaded it or not. */
int khdays_names_archive_sheets(const char *archive, void (*each)(void *ctx, const char *name), void *ctx);

/* That sheet written out as the dump writes it, under `directory`; 0 if
 * none or it could not be written. */
int khdays_names_dump_sheet(const char *file, u32 offset, const char *directory);

/* The model whose data (NNSG3dResMdl) starts at `offset` into `file`'s data,
 * named into `out`: "<file>[#<entry>]/mdl/<model>", the model's name as its
 * MDL0 dictionary gives it -- the name the dump writes it under. 0 if no
 * model starts there. */
int khdays_names_model(const char *file, u32 offset, char *out, int size);

/* Every model the world's P2 archive ("mi/wd/wd_tt", its packed members as
 * the game reads them, the mod's own file where one replaces it) holds, one
 * `each` call a model: the room's name as khdays_names_model names it
 * ("mi/wd/wd_tt#14/mdl/tt_06_1"), the file that holds it as origin names it
 * ("mi/wd/wd_tt@<its member's offset>") and the model's offset in that file's
 * data -- the two the models' key is made of. The members are read and their
 * BMD0 dictionaries parsed as the game's own loads are (file_data's cache:
 * a later read of one takes it parsed). Returns how many models were named;
 * 0 when the archive is not there, not a P2 one, or holds no models. The
 * game's thread's alone (names.cpp's reader and cache). */
int khdays_names_world_models(const char *world, void (*each)(void *ctx, const char *room, const char *file, u32 offset),
                              void *ctx);

/* The name origin.c gives a packed file's member ("Ms/00.p@200"): 0 when it has none such. Any thread. */
int khdays_names_member_file(const char *file, unsigned member, char *out, int out_size);

/* Every model `file` holds, named as khdays_names_model names it, with its data's place: how many. */
int khdays_names_file_models(const char *file, void (*each)(void *ctx, const char *name, u32 offset), void *ctx);

/* The joint animation whose data (NNSG3dResJntAnm) starts at `offset` into `file`'s data: its name as its
 * BCA0's JNT0 dictionary gives it ("b_ro_A001"), or the texture pattern animation starting there as its
 * BTP0's PAT0 names it ("e_ro_eye02"), into `out`. 0 if none starts there. */
int khdays_names_animation(const char *file, u32 offset, char *out, int size);

/* khdays-native --dump-graphics [DIR] (default saves/dump/graphics), without the game running: every
 * texture of every NitroSystem resource in the ROM as DIR/<name>.png (with each palette the models'
 * materials use, else the first), every model as <name>.gltf, every 2D tile sheet as an indexed
 * <name>.png. Inside a repository only under its saves/. Returns the exit code. */
#define KHDAYS_GRAPHICS_DUMP_DIRECTORY "saves/dump/graphics"
int khdays_graphics_dump(const char *directory);

#ifdef __cplusplus
}

#include <cstddef>
#include <vector>

/* For the models (models.cpp): the BMD0 that holds the model at `offset`
 * into `file`'s data, read from the ROM, and the model's index in it. */
bool khdays_names_model_bmd0(const char *file, u32 offset, std::vector<unsigned char> &bmd0, std::size_t &index);
#endif

#endif
