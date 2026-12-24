/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* RAM_PRELOAD's primer (ram_preload.h): filling the file cache's kept bytes with the head of a
 * file before the game asks for it. No host calls of its own: malloc aside, everything it
 * touches is the cache and the caller's source callbacks. */
#include "ram_preload.h"

#include <stdlib.h>

/* One kept range per chunk; file_cache.c merges touching ranges, so the head becomes one range.
 * 64 KB: big enough that the merge bookkeeping is cheap, small enough that a partial cap leaves
 * a useful piece (and that one chunk fits any malloc the cache's own reads already make). */
#define CHUNK ((size_t)64 * 1024)

void khdays_ram_preload_init(KhdaysRamPreload *p, size_t budget)
{
    p->budget = budget;
    p->primed = 0;
}

size_t khdays_ram_preload_head(KhdaysRamPreload *p, KhdaysFileCache *cache, const char *path,
                               size_t file_size, size_t want, const KhdaysFileCacheSource *source)
{
#ifdef RAM_PRELOAD_SABOTAGE
    /* The test's sabotage build: the bytes are primed under a name no load ever asks for (so the
     * primed RAM is never used -- the loads all read on demand) and the budget is thrown away
     * (so the cap does not hold). Both must make tools/tests/ram_preload_test.c FAIL. */
    path = "sabotage/never-asked.bin";
    p->budget = (size_t)-1;
#endif
    if (want > file_size) {
        want = file_size; /* never more than the file holds */
    }
    if (want > p->budget - p->primed) {
        want = p->budget - p->primed; /* the hard cap: the rest reads on demand */
    }
    if (want == 0) {
        return 0;
    }
    unsigned char *scratch = (unsigned char *)malloc(CHUNK);
    if (scratch == NULL) {
        return 0; /* no memory to read through: the loads read on demand */
    }
    size_t done = 0;
    while (done < want) {
        size_t n = want - done < CHUNK ? want - done : CHUNK;
        khdays_file_cache_read(cache, path, done, scratch, n, source);
        done += n;
    }
    free(scratch);
    p->primed += done;
    return done;
}
