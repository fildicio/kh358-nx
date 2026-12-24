/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* LOAD_FREEZE's host test (load_freeze_test.sh): the read-ahead's bytes must be the on-demand
 * bytes bit for bit, a load inside a file read ahead must stop touching the source (the kept RAM
 * is what answers), a file must be read ahead at most once, and the shared byte cap must hold.
 * The -DLOAD_FREEZE_SABOTAGE build fills under a name no load asks for (the kept RAM never used)
 * and throws the budget away (the cap lost); case 2 and case 3 must catch it: FAIL, exit 1. */
#include "../../port/runtime/core/load_freeze.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

static void check(int ok, const char *what)
{
    printf("%s: %s\n", ok ? "pass" : "FAIL", what);
    if (!ok)
        ++failures;
}

/* The file: deterministic pseudo-random bytes, big enough that a read-ahead keeps chunks as
 * ranges rather than the whole thing in one breath. */
#define LENGTH (300000u)
static unsigned char content[LENGTH];
static unsigned long long source_reads; /* how often the source was touched */

static unsigned long long step(unsigned long long *state)
{
    *state = *state * 6364136223846793005ULL + 1442695040888963407ULL;
    return *state >> 11;
}

typedef struct One {
    int unused;
} One;

static size_t one_size(void *self)
{
    (void)self;
    return LENGTH;
}

static size_t one_read(void *self, size_t offset, unsigned char *out, size_t size)
{
    (void)self;
    ++source_reads;
    size_t got = 0;
    if (offset < LENGTH) {
        got = LENGTH - offset < size ? LENGTH - offset : size;
        memcpy(out, content + offset, got);
    }
    return got; /* past the end: nothing written, as a stream's read leaves it */
}

static size_t one_write(void *self, size_t offset, const unsigned char *data, size_t size)
{
    (void)self;
    (void)offset;
    (void)data;
    return size;
}

static KhdaysFileCacheSource source(void **self_storage)
{
    static One one;
    KhdaysFileCacheSource s;
    s.size = one_size;
    s.read = one_read;
    s.write = one_write;
    s.self = &one;
    *self_storage = &one;
    return s;
}

/* A game-style load of `size` at `offset` through the cache; 1 when the bytes are exactly the
 * file's there (past the file's end the destination is left alone, as a stream leaves it). */
static int load_is(KhdaysFileCache *cache, const char *path, size_t offset, size_t size,
                   const KhdaysFileCacheSource *s)
{
    static unsigned char out[70000];
    unsigned char before[sizeof(out)];
    if (size > sizeof(out))
        return 0;
    memset(out, 0xa5, size);
    memcpy(before, out, size);
    khdays_file_cache_read(cache, path, offset, out, size, s);
    if (offset >= LENGTH) /* past the end: untouched */
        return memcmp(out, before, size) == 0;
    size_t want = LENGTH - offset < size ? LENGTH - offset : size;
    return memcmp(out, content + offset, want) == 0 &&
           (want == size || memcmp(out + want, before + want, size - want) == 0);
}

int main(void)
{
    unsigned long long state = 12345;
    for (unsigned i = 0; i < LENGTH; ++i)
        content[i] = (unsigned char)step(&state);

    /* Case 1: the file is read ahead whole once, and every later load inside it answers from the
     * kept RAM (the source is not touched) with exactly the file's own bytes. */
    {
        void *self;
        KhdaysFileCacheSource s = source(&self);
        KhdaysFileCache *cache = khdays_file_cache_new(1024 * 1024);
        KhdaysLoadFreeze z;
        khdays_load_freeze_init(&z, 1024 * 1024);
        const size_t got = khdays_load_freeze_fill(&z, cache, 0, "snd/sound_data.sdat", LENGTH,
                                                   LENGTH, &s);
        check(got == LENGTH, "the read-ahead keeps the whole file it was offered");
        check(khdays_load_freeze_fill(&z, cache, 0, "snd/sound_data.sdat", LENGTH, LENGTH, &s) == 0,
              "a file is read ahead at most once (the second fill keeps nothing)");
        source_reads = 0;
        int all = 1;
        unsigned long long state2 = 999;
        for (int n = 0; n < 200; ++n) {
            size_t offset = (size_t)(step(&state2) % 299000);
            size_t size = 1 + (size_t)(step(&state2) % 64000);
            if (offset + size > LENGTH + 1000)
                offset = LENGTH + 500; /* past the end too */
            all = all && load_is(cache, "snd/sound_data.sdat", offset, size, &s);
        }
        check(all, "every read is the straight read, bit for bit");
        check(source_reads == 0,
              "after the read-ahead every load answers from RAM, not the source");
        khdays_file_cache_free(cache);
        khdays_load_freeze_free(&z);
    }

    /* Case 2: a load of a file that was NOT read ahead still answers the file's own bytes (the
     * lever changes where bytes come from, never which bytes). */
    {
        void *self;
        KhdaysFileCacheSource s = source(&self);
        KhdaysFileCache *cache = khdays_file_cache_new(1024 * 1024);
        KhdaysLoadFreeze z;
        khdays_load_freeze_init(&z, 1024 * 1024);
        check(load_is(cache, "text/font.nftr", 40000, 64, &s) &&
                  load_is(cache, "text/font.nftr", 299000, 200, &s),
              "an unread-ahead file reads on demand with the same bytes");
        khdays_file_cache_free(cache);
        khdays_load_freeze_free(&z);
    }

    /* Case 3: the shared byte cap holds; past it a file is not read ahead and its loads read on
     * demand with the same bytes. */
    {
        void *self;
        KhdaysFileCacheSource s = source(&self);
        KhdaysFileCache *cache = khdays_file_cache_new(1024 * 1024);
        KhdaysLoadFreeze z;
        khdays_load_freeze_init(&z, 8192);
        const size_t got = khdays_load_freeze_fill(&z, cache, 0, "snd/sound_data.sdat", LENGTH,
                                                   65536, &s);
        check(got <= 8192 && z.filled <= 8192, "the read-ahead never keeps past its cap");
        check(khdays_load_freeze_fill(&z, cache, 1, "ttl/ttl.p2", LENGTH, 65536, &s) == 0,
              "at the cap a later file is not read ahead (it reads on demand)");
        check(khdays_file_cache_used(cache) <= 1024 * 1024, "the cache stays inside its budget");
        int capped = load_is(cache, "snd/sound_data.sdat", 0, 64, &s) &&
                     load_is(cache, "snd/sound_data.sdat", 250000, 300, &s) &&
                     load_is(cache, "ttl/ttl.p2", 40000, 64, &s);
        check(capped, "reads at and past the cap still answer the file's own bytes");
        khdays_file_cache_free(cache);
        khdays_load_freeze_free(&z);
    }

    if (failures != 0) {
        printf("load_freeze_test: %d FAIL\n", failures);
        return 1;
    }
    printf("load_freeze_test: PASS\n");
    return 0;
}
