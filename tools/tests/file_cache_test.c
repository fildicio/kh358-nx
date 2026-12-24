/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The file cache's host test (file_cache_test.sh): every read through the cache must be
 * byte-for-byte the straight read's (random offsets and sizes, past the file's end included),
 * a repeated read must stop touching the source, eviction must keep the budget, and a write
 * must leave nothing kept (the next read is the new bytes). The -DFILE_CACHE_SABOTAGE build
 * keeps the old bytes after a write (stale reads) and must be caught: case 5 FAILs, exit 1. */
#include "../../port/runtime/core/file_cache.h"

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

/* The files: deterministic pseudo-random bytes, one big enough that the cache keeps its reads
 * as ranges rather than whole. */
#define FILES 4
static unsigned char *content[FILES];
static size_t length_of[FILES];
static unsigned long long source_reads; /* how often the source was touched */

static unsigned long long step(unsigned long long *state)
{
    *state = *state * 6364136223846793005ULL + 1442695040888963407ULL;
    return *state >> 11;
}

typedef struct One {
    int file;
} One;

static size_t one_size(void *self)
{
    return length_of[((One *)self)->file];
}

static size_t one_read(void *self, size_t offset, unsigned char *out, size_t size)
{
    One *one = (One *)self;
    ++source_reads;
    const size_t have = length_of[one->file];
    size_t got = 0;
    if (offset < have) {
        got = have - offset < size ? have - offset : size;
        memcpy(out, content[one->file] + offset, got);
    }
    return got; /* past the end: nothing written, as a stream's read leaves it */
}

static size_t one_write(void *self, size_t offset, const unsigned char *data, size_t size)
{
    One *one = (One *)self;
    const size_t have = length_of[one->file];
    size_t put = 0;
    if (offset < have) {
        put = have - offset < size ? have - offset : size;
        memcpy(content[one->file] + offset, data, put);
    }
    return put;
}

static KhdaysFileCacheSource source_for(One *one)
{
    KhdaysFileCacheSource source;
    source.size = one_size;
    source.read = one_read;
    source.write = one_write;
    source.self = one;
    return source;
}

/* The straight read's answer is what the cache must reproduce, destination bytes past the
 * file's end untouched (both sides are filled with 0xa5 before each read to see that). */
static const char *names[FILES] = {"text/font_eu_10.nftr", "ba/ch/cp.z", "snd/sound_data.sdat",
                                   "UI/btl/main.p2"};

int main(void)
{
    unsigned long long state = 1;
    for (int f = 0; f < FILES; ++f) {
        length_of[f] = f == 2 ? 9u * 1024u * 1024u : (size_t)(32u << (4 * f)); /* 32 B .. 2 MB */
        content[f] = (unsigned char *)malloc(length_of[f]);
        for (size_t n = 0; n < length_of[f]; ++n)
            content[f][n] = (unsigned char)(step(&state) >> 24);
    }

    /* 1: random reads through the cache == the straight reads, bit for bit. */
    {
        KhdaysFileCache *cache = khdays_file_cache_new(64u * 1024u * 1024u);
        unsigned char *reference = (unsigned char *)malloc(64 * 1024);
        unsigned char *through = (unsigned char *)malloc(64 * 1024);
        int same = 1;
        for (int n = 0; n < 5000; ++n) {
            const int f = (int)(step(&state) % FILES);
            const size_t size = (size_t)(step(&state) % (32u * 1024u)) + 1;
            const size_t offset = (size_t)(step(&state) % (length_of[f] + 4096)); /* some past the end */
            One one = {f};
            KhdaysFileCacheSource source = source_for(&one);
            memset(reference, 0xa5, size);
            memset(through, 0xa5, size);
            one_read(&one, offset, reference, size);
            khdays_file_cache_read(cache, names[f], offset, through, size, &source);
            if (memcmp(reference, through, size) != 0)
                same = 0;
        }
        check(same, "random reads: the cache's bytes are the straight read's, bit for bit");
        khdays_file_cache_free(cache);
    }

    /* 2: a repeated read answers from the cache (the source is not touched again). */
    {
        KhdaysFileCache *cache = khdays_file_cache_new(64u * 1024u * 1024u);
        unsigned char a[4096], b[4096];
        One one = {2};
        KhdaysFileCacheSource source = source_for(&one);
        khdays_file_cache_read(cache, names[2], 100000, a, sizeof(a), &source);
        const unsigned long long after_first = source_reads;
        khdays_file_cache_read(cache, names[2], 100000, b, sizeof(b), &source);
        check(source_reads == after_first && memcmp(a, b, sizeof(a)) == 0,
              "a repeated read comes from the cache, byte for byte");
        /* 3: a file read whole is kept whole: a read of another part hits too. */
        One small = {0};
        KhdaysFileCacheSource small_source = source_for(&small);
        khdays_file_cache_read(cache, names[0], 0, a, length_of[0], &small_source); /* all 32 bytes */
        const unsigned long long after_whole = source_reads;
        khdays_file_cache_read(cache, names[0], 4, b, 8, &small_source);
        check(source_reads == after_whole && memcmp(a + 4, b, 8) == 0,
              "a small file kept whole: any later read of it hits");
        khdays_file_cache_free(cache);
    }

    /* 4: eviction keeps the budget, and the bytes stay right after it. */
    {
        const size_t budget = 64 * 1024;
        KhdaysFileCache *cache = khdays_file_cache_new(budget);
        unsigned char *reference = (unsigned char *)malloc(32 * 1024);
        unsigned char *through = (unsigned char *)malloc(32 * 1024);
        int in_budget = 1, same = 1;
        for (int n = 0; n < 400; ++n) {
            const size_t size = (size_t)(step(&state) % (32u * 1024u)) + 1;
            const size_t offset = (size_t)(step(&state) % (length_of[2] - size));
            One one = {2};
            KhdaysFileCacheSource source = source_for(&one);
            memset(reference, 0xa5, size);
            memset(through, 0xa5, size);
            one_read(&one, offset, reference, size);
            khdays_file_cache_read(cache, names[2], offset, through, size, &source);
            if (khdays_file_cache_used(cache) > budget)
                in_budget = 0;
            if (memcmp(reference, through, size) != 0)
                same = 0;
        }
        check(in_budget, "eviction keeps the cache within its budget");
        check(same, "reads stay byte for byte after evictions");
        khdays_file_cache_free(cache);
    }

    /* 5: writes bypass the cache: after a write the read is the new bytes (the SABOTAGE build
     * serves the kept old ones and must fail here). */
    {
        KhdaysFileCache *cache = khdays_file_cache_new(64u * 1024u * 1024u);
        unsigned char first[256], fresh[256], written[256];
        One one = {1};
        KhdaysFileCacheSource source = source_for(&one);
        khdays_file_cache_read(cache, names[1], 0, first, sizeof(first), &source);
        for (size_t n = 0; n < sizeof(written); ++n)
            written[n] = (unsigned char)(0xc3 ^ n);
        khdays_file_cache_write(cache, names[1], 0, written, sizeof(written), &source);
        khdays_file_cache_read(cache, names[1], 0, fresh, sizeof(fresh), &source);
        check(memcmp(fresh, written, sizeof(fresh)) == 0,
              "a written file is read again (writes bypass the cache)");
        khdays_file_cache_free(cache);
    }

    /* 6: an outside change dropped by name: nothing kept for it stands. */
    {
        KhdaysFileCache *cache = khdays_file_cache_new(64u * 1024u * 1024u);
        unsigned char a[128], b[128];
        One one = {3};
        KhdaysFileCacheSource source = source_for(&one);
        khdays_file_cache_read(cache, names[3], 16, a, sizeof(a), &source);
        memcpy(content[3] + 16, "changed outside the cache   ", 28);
        khdays_file_cache_drop(cache, names[3]);
        khdays_file_cache_read(cache, names[3], 16, b, sizeof(b), &source);
        check(memcmp(a, b, sizeof(a)) != 0 && memcmp(content[3] + 16, b, sizeof(b)) == 0,
              "after a drop the read is the file's new bytes");
        khdays_file_cache_free(cache);
    }

    printf("%s (%d failures)\n", failures == 0 ? "PASS" : "FAIL", failures);
    return failures == 0 ? 0 : 1;
}
