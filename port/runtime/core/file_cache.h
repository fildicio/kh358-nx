/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* An in-RAM cache of the game's file bytes (file_cache.c), behind settings.ini's file_cache.
 * The game loads the same files again and again (the fonts, the UI's archives, the field's
 * pieces), every load a read off the SD and a stall at 460 MHz: a load whose bytes a previous
 * load already read is answered from memory. Whole small/medium files are kept after their
 * first load (a read of any part of one hits); a big file (sound_data.sdat and kin, never
 * cached whole) is kept as the ranges its loads read. The least recently used bytes go first
 * when the budget (settings.ini's file_cache_mb) is full, and a write to a file drops all that
 * is kept for it -- a save is never read stale. Plain C with no host calls of its own: the
 * source is the caller's callbacks, so the host test can diff every read against a straight
 * one (tools/tests/file_cache_test.c). */
#ifndef KHDAYS_FILE_CACHE_H
#define KHDAYS_FILE_CACHE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct KhdaysFileCache KhdaysFileCache;

/* The file the cache reads through on a miss, and writes through. A read of `size` bytes at
 * `offset` fills `out` with what the file holds there and returns how many bytes that was
 * (a short count at the file's end; the bytes past it left as they were, as a stream's read
 * leaves them). `size` is the file's size. `write` (may be NULL) puts `size` bytes at
 * `offset`. */
typedef struct KhdaysFileCacheSource {
    size_t (*size)(void *self);
    size_t (*read)(void *self, size_t offset, unsigned char *out, size_t size);
    size_t (*write)(void *self, size_t offset, const unsigned char *data, size_t size);
    void *self;
} KhdaysFileCacheSource;

/* A cache holding at most `budget` bytes of file data, the least recently used let go first.
 * NULL out of memory. */
KhdaysFileCache *khdays_file_cache_new(size_t budget);
void khdays_file_cache_free(KhdaysFileCache *cache);

/* The threads that read the cache take `lock`/`unlock` around every call (the game's thread and
 * the sound's); with none set the cache is the caller's alone. */
void khdays_file_cache_set_lock(KhdaysFileCache *cache, void (*lock)(void *), void (*unlock)(void *),
                                void *gate);

/* `size` bytes of `path` at `offset`, through the cache: from a kept copy when one covers every
 * byte, else read through `source` and kept (a small/medium file whole, a big one as the range
 * read) within the budget. The bytes are exactly what reading `source` straight would have
 * returned -- past the file's end the destination is left untouched, as a stream's read does. */
void khdays_file_cache_read(KhdaysFileCache *cache, const char *path, size_t offset,
                            unsigned char *out, size_t size, const KhdaysFileCacheSource *source);

/* A write to `path` from outside (a save): it goes straight through to `source` and nothing
 * kept for `path` stands after it (writes bypass the cache; a written file is read again). */
void khdays_file_cache_write(KhdaysFileCache *cache, const char *path, size_t offset,
                             const unsigned char *data, size_t size,
                             const KhdaysFileCacheSource *source);

/* Nothing kept for `path` stands (a file changed outside the cache). `path` may be a full disk
 * path or the game's own: both name the same file as far as the drop cares. */
void khdays_file_cache_drop(KhdaysFileCache *cache, const char *path);

/* What the cache holds and how it has answered, for the log and the test. */
size_t khdays_file_cache_used(const KhdaysFileCache *cache);
unsigned long long khdays_file_cache_hits(const KhdaysFileCache *cache);
unsigned long long khdays_file_cache_misses(const KhdaysFileCache *cache);

#ifdef __cplusplus
}
#endif

#endif
