/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* STALLPARTS (13 Dec): what the game's thread spent its long runs without a wait on (a room's load): the
 * pieces timed where they run, summed until the next wait; a stall's log line names each piece's ms. Plain
 * types: the host's files include it too. */
#ifndef KHDAYS_STALL_PARTS_H
#define KHDAYS_STALL_PARTS_H
#ifdef __cplusplus
extern "C" {
#endif
enum {
    KHDAYS_STALL_PNG,     /* a PNG decoded (png_io.c) */
    KHDAYS_STALL_MOD,     /* a mod's replacement looked up and made (textures.c's replacement_for: its PNG too) */
    KHDAYS_STALL_DSTEX,   /* a DS texture decoded to RGBA (textures.c) */
    KHDAYS_STALL_PARTS
};
unsigned long long khdays_stall_part_now(void); /* the clock's cycles */
void khdays_stall_part_add(int part, unsigned long long since);
#ifdef __cplusplus
}
#endif
#endif
