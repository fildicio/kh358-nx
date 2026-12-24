/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* LOAD_FREEZE's read-ahead (load_freeze.c): a game load's bytes kept in the file cache's kept
 * ranges (file_cache.h) BEFORE the load asks for the rest of them, so a file the game loads
 * again and again (the UI's small archives, the fonts, a save's files) is read off the SD once
 * whole and every later load of any piece of it is answered from RAM. This is the evidence log's
 * long tail: file_cache saw 116-134 distinct small files loaded thousands of times a window
 * (sd-1214-run48.log 'file_cache on:' lines) that RAM_PRELOAD's boot primer (ram_preload.h, a
 * fixed list of seven files) does not name. Where ram_preload primes a known hot few ahead of the
 * game, load_freeze fills whatever the game actually touches, lazily and once per file.
 *
 * The fill reuses the primer's own read (khdays_ram_preload_head): one kept range per chunk that
 * file_cache merges into the head, the same bytes reading the source straight returns. A fill and
 * an on-demand read answer the same bytes -- this changes WHEN a file's bytes are read, never
 * WHICH bytes -- so the game's results are identical and the host test diffs every read bit for
 * bit (tools/tests/load_freeze_test.c). Plain C with no host calls of its own, as file_cache and
 * ram_preload are. */
#ifndef KHDAYS_LOAD_FREEZE_H
#define KHDAYS_LOAD_FREEZE_H

#include <stddef.h>

#include "file_cache.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The reader's bookkeeping: a hard byte cap shared by every fill (the rest of any file, and any
 * file after the cap, reads on demand) and one flag per file id already filled. The window's
 * counters count what the fills read ahead since the last khdays_load_freeze_window (one log line
 * per 300-frame window). */
typedef struct KhdaysLoadFreeze {
    size_t budget, filled;
    unsigned char *done; /* one byte per file id: non-zero once that file was filled */
    size_t done_count;
    size_t window_files, window_bytes; /* read ahead since the last window's read */
} KhdaysLoadFreeze;

void khdays_load_freeze_init(KhdaysLoadFreeze *z, size_t budget);
void khdays_load_freeze_free(KhdaysLoadFreeze *z);

/* The files read ahead whole since the last call, and (through `bytes`) their bytes; both reset to
 * zero. One call per log window. */
size_t khdays_load_freeze_window(KhdaysLoadFreeze *z, size_t *bytes);

/* Read a whole file's head (at most `want`, at most the file's size, at most the budget left)
 * into `cache` the first time this `id` is offered; later calls for the same `id` do nothing and
 * return 0. Returns the bytes read ahead. `id` keys "already filled" -- two ids never share a
 * file, and one id is always the same file. The kept bytes are exactly reading `source` straight
 * returns. */
size_t khdays_load_freeze_fill(KhdaysLoadFreeze *z, KhdaysFileCache *cache, int id, const char *path,
                               size_t file_size, size_t want, const KhdaysFileCacheSource *source);

#ifdef __cplusplus
}
#endif

#endif
