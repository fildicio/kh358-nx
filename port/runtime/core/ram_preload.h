/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* RAM_PRELOAD's primer (ram_preload.c): the mod/HD loads the evidence log shows costing the
 * stalls -- snd/sound_data.sdat's bank index (evidence/run-1213-latest.log: 18,217 loads, 17.6 s
 * in the boot/title window alone), the fonts and the small UI archives -- read into the file
 * cache's kept bytes (file_cache.h) BEFORE the game asks, so a first load is answered from RAM
 * instead of costing an SD seek. Behind settings.ini's ram_preload, its hard cap
 * ram_preload_mb: past the cap (or with the setting off) every load reads on demand, exactly as
 * before. Plain C with no host calls of its own, as file_cache.h is, so the host test can diff
 * every primed read against a straight one (tools/tests/ram_preload_test.c). */
#ifndef KHDAYS_RAM_PRELOAD_H
#define KHDAYS_RAM_PRELOAD_H

#include <stddef.h>

#include "file_cache.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The primer's bookkeeping: its hard cap (settings.ini's ram_preload_mb in bytes) and how many
 * bytes it has primed. One per run; init before the first head. */
typedef struct KhdaysRamPreload {
    size_t budget;
    size_t primed;
} KhdaysRamPreload;

void khdays_ram_preload_init(KhdaysRamPreload *p, size_t budget);

/* Prime the first `want` bytes of `path` into `cache`, read through `source` in chunks and kept
 * as the range read (file_cache.h keeps ranges of a big file; touching ranges merge, so the
 * head ends up one kept range any later load inside it hits). `want` is clamped to the file's
 * size and to the budget left (the hard cap: the rest of the file, and any file after the cap,
 * reads on demand). Returns the bytes primed (0: none kept). The kept bytes are exactly what
 * reading `source` straight returns -- a primed read and an on-demand read answer the same
 * bytes, which is what the host test checks bit for bit. */
size_t khdays_ram_preload_head(KhdaysRamPreload *p, KhdaysFileCache *cache, const char *path,
                               size_t file_size, size_t want, const KhdaysFileCacheSource *source);

#ifdef __cplusplus
}
#endif

#endif
