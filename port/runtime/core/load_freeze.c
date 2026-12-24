/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* LOAD_FREEZE's read-ahead (load_freeze.h): filling a game file's head into the file cache the
 * first time a load touches it, so its later loads are RAM hits. No host calls of its own: the
 * fill is the primer's own read (ram_preload.h) and the caller's source callbacks. */
#include "load_freeze.h"

#include <stdlib.h>

#include "ram_preload.h" /* khdays_ram_preload_head: the same chunked fill through the source */

void khdays_load_freeze_init(KhdaysLoadFreeze *z, size_t budget)
{
    z->budget = budget;
    z->filled = 0;
    z->done = NULL;
    z->done_count = 0;
    z->window_files = 0;
    z->window_bytes = 0;
}

void khdays_load_freeze_free(KhdaysLoadFreeze *z)
{
    free(z->done);
    z->done = NULL;
    z->done_count = 0;
}

size_t khdays_load_freeze_window(KhdaysLoadFreeze *z, size_t *bytes)
{
    const size_t files = z->window_files;
    *bytes = z->window_bytes;
    z->window_files = 0;
    z->window_bytes = 0;
    return files;
}

/* The "already filled" flag for `id`, growing the map to cover it. Returns NULL out of memory (the
 * file then reads on demand, as before). */
static unsigned char *slot_for(KhdaysLoadFreeze *z, int id)
{
    if (id < 0)
        return NULL;
    if ((size_t)id >= z->done_count) {
        size_t want = (size_t)id + 1;
        if (want < 64)
            want = 64;
        unsigned char *grown = (unsigned char *)realloc(z->done, want);
        if (grown == NULL)
            return NULL;
        for (size_t n = z->done_count; n < want; ++n)
            grown[n] = 0;
        z->done = grown;
        z->done_count = want;
    }
    return &z->done[id];
}

size_t khdays_load_freeze_fill(KhdaysLoadFreeze *z, KhdaysFileCache *cache, int id, const char *path,
                               size_t file_size, size_t want, const KhdaysFileCacheSource *source)
{
#ifdef LOAD_FREEZE_SABOTAGE
    /* The test's sabotage build: the head is filled under a name no load ever asks for (so the
     * filled RAM is never used -- every load reads on demand) and the shared budget is thrown
     * away (so the cap does not hold). Both must make tools/tests/load_freeze_test.c FAIL: a load
     * inside the head must stop touching the source and the cap must hold. */
    path = "sabotage/never-asked.bin";
    z->budget = (size_t)-1;
#endif
    unsigned char *flag = slot_for(z, id);
    if (flag == NULL || *flag)
        return 0; /* no room to remember it, or already filled */
    *flag = 1;

    if (want > file_size)
        want = file_size; /* never more than the file holds */
    /* The hard cap, shared by every fill: past it the rest of the file reads on demand. */
    if (want > z->budget - z->filled)
        want = z->budget - z->filled;
    if (want == 0)
        return 0;

    /* The primer's read: chunks kept as ranges that merge into the head. A per-file primer that
     * tracks only this fill's bytes against the shared budget above. */
    KhdaysRamPreload one;
    khdays_ram_preload_init(&one, (size_t)-1);
    const size_t did = khdays_ram_preload_head(&one, cache, path, file_size, want, source);
    z->filled += did;
    if (did != 0) {
        z->window_files += 1;
        z->window_bytes += did;
    }
    return did;
}
