/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The file cache (file_cache.h): kept file bytes, keyed by path+offset+size, the least recently
 * used gone first when the budget is full. A read stitches a hit from the kept ranges of its
 * file that cover it (a file loaded whole is one range, and any later read of any part of it
 * hits); a gap is read through the source and kept as exactly the range read -- a peek at a big
 * file's header never reads, or keeps, more than the peek. Ranges that touch are merged, so a
 * file read in pieces becomes whole kept bytes. Writes go through and leave nothing kept. */
#include "file_cache.h"

#include <stdlib.h>
#include <string.h>

/* Past this many kept ranges the oldest goes, whatever the budget says: the bookkeeping's own
 * bound. */
#define MAX_ENTRIES 4096

typedef struct Entry {
    char *path;
    size_t offset, length;
    unsigned char *bytes;
    unsigned long long used;
} Entry;

struct KhdaysFileCache {
    Entry entries[MAX_ENTRIES];
    size_t count;
    size_t used_bytes, budget;
    unsigned long long stamp;
    unsigned long long hits, misses;
    void (*lock)(void *), (*unlock)(void *);
    void *gate;
};

static void held(KhdaysFileCache *cache)
{
    if (cache->lock != NULL)
        cache->lock(cache->gate);
}

static void released(KhdaysFileCache *cache)
{
    if (cache->unlock != NULL)
        cache->unlock(cache->gate);
}

/* Whether two names say the same file: equal, or one is the other's tail from a separator (a
 * written save's full disk path and a cached game path naming the same file). */
static int same_file(const char *a, const char *b)
{
    const size_t na = strlen(a), nb = strlen(b);
    const char *long_ = na > nb ? a : b;
    const char *short_ = na > nb ? b : a;
    const size_t nl = na > nb ? na : nb, ns = na > nb ? nb : na;
    if (na == nb)
        return strcmp(a, b) == 0;
    return nl > ns && (long_[nl - ns - 1] == '/' || long_[nl - ns - 1] == '\\') &&
           strcmp(long_ + nl - ns, short_) == 0;
}

/* The entry holding `at` of `path`, the best (the furthest reaching) of any that do. */
static Entry *find(KhdaysFileCache *cache, const char *path, size_t at)
{
    Entry *best = NULL;
    for (size_t n = 0; n < cache->count; ++n) {
        Entry *e = &cache->entries[n];
        if (e->offset <= at && at < e->offset + e->length && same_file(e->path, path) &&
            (best == NULL || e->offset + e->length > best->offset + best->length))
            best = e;
    }
    return best;
}

static void discard(KhdaysFileCache *cache, size_t n)
{
    Entry *e = &cache->entries[n];
    cache->used_bytes -= e->length;
    free(e->path);
    free(e->bytes);
    cache->entries[n] = cache->entries[cache->count - 1];
    --cache->count;
}

/* The least recently used entry's place, or (size_t)-1 when there is none. */
static size_t oldest(KhdaysFileCache *cache)
{
    size_t at = (size_t)-1;
    for (size_t n = 0; n < cache->count; ++n) {
        if (at == (size_t)-1 || cache->entries[n].used < cache->entries[at].used)
            at = n;
    }
    return at;
}

static void evict_for(KhdaysFileCache *cache, size_t coming)
{
    while (cache->count > 0 && cache->used_bytes + coming > cache->budget) {
        const size_t at = oldest(cache);
        if (at == (size_t)-1)
            break;
        discard(cache, at);
    }
    while (cache->count >= MAX_ENTRIES) {
        const size_t at = oldest(cache);
        if (at == (size_t)-1)
            break;
        discard(cache, at);
    }
}

/* Keep [offset, offset+length) of `path`, `bytes` (length bytes of it, already read): merged
 * into the ranges of that file already kept that touch it. Nothing kept goes over the budget. */
static void keep(KhdaysFileCache *cache, const char *path, size_t offset, unsigned char *bytes,
                 size_t length)
{
    if (length == 0) {
        free(bytes);
        return;
    }
    if (length > cache->budget) {
        free(bytes);
        return;
    }
    for (;;) { /* the kept ranges of this file that touch the new one, merged into it */
        size_t found = (size_t)-1;
        for (size_t n = 0; n < cache->count; ++n) {
            Entry *e = &cache->entries[n];
            const size_t from = e->offset, to = e->offset + e->length;
            if (same_file(e->path, path) && from <= offset + length && offset <= to) {
                found = n;
                break;
            }
        }
        if (found == (size_t)-1)
            break;
        Entry *e = &cache->entries[found];
        const size_t from = e->offset < offset ? e->offset : offset;
        const size_t to = e->offset + e->length > offset + length ? e->offset + e->length
                                                                  : offset + length;
        unsigned char *joined = (unsigned char *)malloc(to - from);
        if (joined == NULL)
            break; /* the new range alone, below */
        if (from < offset)
            memcpy(joined, e->bytes, offset - from);
        memcpy(joined + (offset - from), bytes, length);
        if (to > offset + length)
            memcpy(joined + (offset + length - from), e->bytes + (offset + length - e->offset),
                   to - (offset + length));
        free(bytes);
        bytes = joined;
        offset = from;
        length = to - from;
        discard(cache, found);
    }
    evict_for(cache, length);
    if (cache->count == MAX_ENTRIES || length > cache->budget) {
        free(bytes);
        return;
    }
    Entry *e = &cache->entries[cache->count++];
    e->path = (char *)malloc(strlen(path) + 1);
    if (e->path == NULL) {
        --cache->count;
        free(bytes);
        return;
    }
    strcpy(e->path, path);
    e->offset = offset;
    e->length = length;
    e->bytes = bytes;
    e->used = ++cache->stamp;
    cache->used_bytes += length;
}

/* Whether the kept ranges of `path` cover [offset, offset+wanted), the bytes copied out of
 * them as they are found (each range's own piece). */
static int covered(KhdaysFileCache *cache, const char *path, size_t offset, size_t wanted,
                   unsigned char *out)
{
    size_t done = 0;
    while (done < wanted) {
        Entry *e = find(cache, path, offset + done);
        if (e == NULL)
            return 0;
        const size_t at = offset + done - e->offset;
        size_t n = e->length - at;
        if (n > wanted - done)
            n = wanted - done;
        memcpy(out + done, e->bytes + at, n);
        e->used = ++cache->stamp;
        done += n;
    }
    return 1;
}

KhdaysFileCache *khdays_file_cache_new(size_t budget)
{
    KhdaysFileCache *cache = (KhdaysFileCache *)calloc(1, sizeof(*cache));
    if (cache != NULL)
        cache->budget = budget;
    return cache;
}

void khdays_file_cache_free(KhdaysFileCache *cache)
{
    if (cache == NULL)
        return;
    while (cache->count > 0)
        discard(cache, cache->count - 1);
    free(cache);
}

void khdays_file_cache_set_lock(KhdaysFileCache *cache, void (*lock)(void *),
                                void (*unlock)(void *), void *gate)
{
    cache->lock = lock;
    cache->unlock = unlock;
    cache->gate = gate;
}

void khdays_file_cache_read(KhdaysFileCache *cache, const char *path, size_t offset,
                            unsigned char *out, size_t size, const KhdaysFileCacheSource *source)
{
    const size_t file_size = source->size(source->self);
    const size_t wanted = offset < file_size ? (size < file_size - offset ? size : file_size - offset) : 0;
    if (cache == NULL) {
        source->read(source->self, offset, out, size);
        return;
    }
    held(cache);
    if (covered(cache, path, offset, wanted, out)) {
        ++cache->hits;
        released(cache);
        return;
    }
    ++cache->misses;
    released(cache);
    unsigned char *bytes = (unsigned char *)malloc(size != 0 ? size : 1);
    if (bytes == NULL) { /* no room to keep it: the straight read */
        source->read(source->self, offset, out, size);
        return;
    }
    const size_t got = source->read(source->self, offset, bytes, size);
    if (got != 0)
        memcpy(out, bytes, got); /* the same bytes the straight read would have put there */
    held(cache);
    keep(cache, path, offset, bytes, got); /* takes bytes, kept or freed */
    released(cache);
}

void khdays_file_cache_write(KhdaysFileCache *cache, const char *path, size_t offset,
                             const unsigned char *data, size_t size,
                             const KhdaysFileCacheSource *source)
{
#ifndef FILE_CACHE_SABOTAGE /* the test's sabotage build keeps the old bytes (a stale read) */
    khdays_file_cache_drop(cache, path);
#endif
    if (source != NULL && source->write != NULL)
        source->write(source->self, offset, data, size);
}

void khdays_file_cache_drop(KhdaysFileCache *cache, const char *path)
{
    if (cache == NULL)
        return;
    held(cache);
    for (size_t n = 0; n < cache->count;) {
        if (same_file(cache->entries[n].path, path))
            discard(cache, n);
        else
            ++n;
    }
    released(cache);
}

size_t khdays_file_cache_used(const KhdaysFileCache *cache)
{
    return cache->used_bytes;
}

unsigned long long khdays_file_cache_hits(const KhdaysFileCache *cache)
{
    return cache->hits;
}

unsigned long long khdays_file_cache_misses(const KhdaysFileCache *cache)
{
    return cache->misses;
}
