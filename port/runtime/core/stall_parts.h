/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* STALLPARTS (13 Dec): what the game's thread spent its long runs without a wait on (a room's load): the
 * pieces timed where they run, summed until the next wait; a stall's log line names each piece's ms. Plain
 * types: the host's files include it too.
 * late_parts (24 Dec): the same pieces, the game's thread's alone, also summed over one frame of the game's: a `late:'
 * frame of 50 ms or more names them. A piece may hold another (a file loaded holds its reads), so they do not add up. */
#ifndef KHDAYS_STALL_PARTS_H
#define KHDAYS_STALL_PARTS_H
#ifdef __cplusplus
extern "C" {
#endif
enum {
    KHDAYS_STALL_PNG,     /* a PNG decoded (png_io.c) */
    KHDAYS_STALL_MOD,     /* a mod's replacement looked up and made (textures.c's replacement_for: its PNG too) */
    KHDAYS_STALL_DSTEX,   /* a DS texture decoded to RGBA (textures.c) */
    KHDAYS_STALL_NAMES,   /* a graphics file read and its textures', models' and sheets' names found (names.cpp) */
    KHDAYS_STALL_LISTS,   /* a mod's folder listed off the card (rom.cpp) */
    KHDAYS_STALL_ROOMS,   /* a replaced world's rooms found (room_preload.cpp, room_list_ahead off) */
    KHDAYS_STALL_READS,   /* the game's own reads of its files (rom.cpp) */
    KHDAYS_STALL_UNPACK,  /* the game's files unpacked (unpack_cache.c) */
    KHDAYS_STALL_HD2D,    /* the HD 2D sheets' map (tiles2d.c), a sheet's read in it */
    KHDAYS_STALL_COLLECT, /* the text and the HUD collected (ui/elements.c) */
    KHDAYS_STALL_SHOWN,   /* a 3D list's textures named, a missing one read (textures.c) */
    KHDAYS_STALL_MODEL,   /* a mod's model begun or taken at a draw (models.cpp) */
    KHDAYS_STALL_HEART,   /* the heart counter's files (heart_points.cpp) */
    KHDAYS_STALL_PARTS
};
unsigned long long khdays_stall_part_now(void); /* the clock's cycles */
void khdays_stall_part_add(int part, unsigned long long since);
#ifdef __cplusplus
}
#endif
#endif
