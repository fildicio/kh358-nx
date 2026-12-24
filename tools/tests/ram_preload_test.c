/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* RAM_PRELOAD's host test (ram_preload_test.sh): the primed bytes must be the on-demand bytes
 * bit for bit, a load inside the primed head must stop touching the source (the primed RAM is
 * what answers), a load past the head (and past the cap) must fall back to on-demand reads with
 * the same bytes, and the hard cap must hold. The -DRAM_PRELOAD_SABOTAGE build primes under a
 * name no load asks for (the primed RAM never used) and throws the budget away (the cap lost);
 * case 2 and case 3 must catch it: FAIL, exit 1. */
#include "../../port/runtime/core/ram_preload.h"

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

/* The file: deterministic pseudo-random bytes, big enough that the cache keeps the primer's
 * chunks as ranges rather than the whole file. */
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

    /* Case 1: the primed bytes are the on-demand bytes, bit for bit. */
    {
        void *self;
        KhdaysFileCacheSource s = source(&self);
        KhdaysFileCache *cache = khdays_file_cache_new(1024 * 1024);
        KhdaysRamPreload p;
        khdays_ram_preload_init(&p, 1024 * 1024);
        const size_t got = khdays_ram_preload_head(&p, cache, "snd/sound_data.sdat", LENGTH,
                                                   200000, &s);
        check(got == 200000, "the primer keeps the head it was asked for");
        int all = 1;
        unsigned long long state2 = 999;
        for (int n = 0; n < 200; ++n) {
            size_t offset = (size_t)(step(&state2) % 299000);
            size_t size = 1 + (size_t)(step(&state2) % 64000);
            if (offset + size > LENGTH + 1000)
                offset = LENGTH + 500; /* past the end too */
            all = all && load_is(cache, "snd/sound_data.sdat", offset, size, &s);
        }
        check(all, "every primed read is the straight read, bit for bit");
        khdays_file_cache_free(cache);
    }

    /* Case 2: the primed head answers from RAM (the source is not touched again), and a load
     * past the head falls back to on-demand with the same bytes. */
    {
        void *self;
        KhdaysFileCacheSource s = source(&self);
        KhdaysFileCache *cache = khdays_file_cache_new(1024 * 1024);
        KhdaysRamPreload p;
        khdays_ram_preload_init(&p, 1024 * 1024);
        khdays_ram_preload_head(&p, cache, "snd/sound_data.sdat", LENGTH, 200000, &s);
        source_reads = 0;
        int inside = 1;
        for (size_t at = 0; at + 300 <= 200000; at += 7777)
            inside = inside && load_is(cache, "snd/sound_data.sdat", at, 300, &s);
        check(inside && source_reads == 0,
              "a load inside the primed head answers from RAM, not the source");
        const unsigned long long before = source_reads;
        int outside = load_is(cache, "snd/sound_data.sdat", 250000, 300, &s);
        check(outside && source_reads > before,
              "a load past the primed head falls back to on-demand, the same bytes");
        khdays_file_cache_free(cache);
    }

    /* Case 3: the hard cap holds; past it the primer keeps nothing and the loads read on
     * demand. */
    {
        void *self;
        KhdaysFileCacheSource s = source(&self);
        KhdaysFileCache *cache = khdays_file_cache_new(1024 * 1024);
        KhdaysRamPreload p;
        khdays_ram_preload_init(&p, 8192);
        const size_t got = khdays_ram_preload_head(&p, cache, "snd/sound_data.sdat", LENGTH,
                                                   65536, &s);
        check(got <= 8192 && p.primed <= 8192, "the primer never primes past its cap");
        check(khdays_file_cache_used(cache) <= 1024 * 1024, "the cache stays inside its budget");
        check(khdays_ram_preload_head(&p, cache, "snd/sound_data.sdat", LENGTH, 65536, &s) == 0,
              "at the cap the primer keeps nothing more (the loads read on demand)");
        int capped = load_is(cache, "snd/sound_data.sdat", 0, 64, &s) &&
                     load_is(cache, "snd/sound_data.sdat", 40000, 64, &s) &&
                     load_is(cache, "snd/sound_data.sdat", 299000, 200, &s);
        check(capped, "reads at and past the cap still answer the file's own bytes");
        /* a small file's whole head: clamped to the file's size, and any part of it hits */
        KhdaysRamPreload q;
        khdays_ram_preload_init(&q, 1024 * 1024);
        check(khdays_ram_preload_head(&q, cache, "text/font.nftr", 100, 4096, &s) == 100,
              "want past the file's end clamps to the file's size");
        khdays_file_cache_free(cache);
    }

    if (failures != 0) {
        printf("ram_preload_test: %d FAIL\n", failures);
        return 1;
    }
    printf("ram_preload_test: PASS\n");
    return 0;
}
