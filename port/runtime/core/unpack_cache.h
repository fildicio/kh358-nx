/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* unpack_cache (UNPACK_CACHE): the game's LZ unpacking (the streaming decoder MI_ReadUncompLZ8, port/hal/sdk_mi.c's
 * func_02004484, which Archive_LoadFile, FileLoader_LoadSync and FileLoader_ThreadMain feed one 0x200-byte sector at a
 * time) answered from RAM when the same input has been unpacked before.
 *
 * Why this level: the decoder is incremental -- each call consumes one chunk and carries (flags, flagIndex, length,
 * lengthFlg, destCount) to the next, back-references read the bytes written earlier. So the unit cached is one call:
 * a node in a trie, keyed by (the parent node = every chunk fed before it, the chunk's exact bytes; a stream's first
 * call by the decoder's whole carried state instead). A node holds the bytes that call wrote, the state after it and
 * the return value. The parent is named by a never-reused id, the chunk is compared byte for byte, a root's state
 * field by field: a hit needs the same input prefix and the same chunk exactly, with no hash collision to trust.
 * Only a call whose back-references stayed inside what the stream itself wrote since the node's root is kept (a
 * malformed stream reaching earlier bytes of the destination is run, never kept), so the output depends on nothing
 * the key does not hold. A hit writes those bytes to the same destination and gives the same state and result; the
 * game cannot tell.
 *
 * Plain C over host pointers (the port's side; the rewritten HAL passes it the destination and the chunk). */
#ifndef KHDAYS_UNPACK_CACHE_H
#define KHDAYS_UNPACK_CACHE_H

#ifdef __cplusplus
extern "C" {
#endif

/* settings.ini's unpack_cache (profile_switch.c; ab: compose2d's turn): 0 off (every call decoded, only counted), 1 on */
extern volatile int khdays_unpack_cache;
/* unpack_cache_mb: the budget of kept bytes (inputs + outputs + nodes), MB */
extern volatile int khdays_unpack_cache_mb;

/* The decoder's entry. `context` only names the stream (its address). Returns 1 on a hit: the bytes are already in
 * `dest`, the state after and the result are read with khdays_unpack_out(0..6) (below) on this thread; 0: the
 * caller runs the decoder, then calls khdays_unpack_leave. */
int khdays_unpack_enter(const void *context, unsigned char *dest, const unsigned char *data, unsigned int len,
                        int dest_count, unsigned int flags, unsigned int flag_index, int length,
                        unsigned int length_flg, unsigned int ex_format);
/* 0: bytes written (destp advance), 1: destCount, 2: flags, 3: flagIndex, 4: length, 5: lengthFlg, 6: the result */
int khdays_unpack_out(int which);
/* the decoder ran (a miss, or the cache off): its state after and result; keeps the call when it can be */
void khdays_unpack_leave(const void *context, unsigned char *dest, const unsigned char *data, unsigned int len,
                         int dest_count, unsigned int flags, unsigned int flag_index, int length,
                         unsigned int length_flg, int result);
/* the decoder's own note: how many bytes before the call's destination its back-references reached (0 = none),
 * set by the decoder just before khdays_unpack_leave on the same thread */
void khdays_unpack_reach(int bytes);

/* the line for the last 300 frames, counters reset: always 1 */
int khdays_unpack_stats_line(char *line, unsigned int room);

/* host tests: forget everything kept (and the open streams) */
void khdays_unpack_cache_reset(void);

#ifdef __cplusplus
}
#endif

#endif
