/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* See memory_regions.h. */
#include "memory_regions.h"

#include <stdio.h>
#include <string.h>

static const char *const kind_names[KHDAYS_MEMKINDS] = {"heap", "code", "stack", "shared", "transfer",
                                                         "io",   "ipc",  "normal", "other"};

void khdays_memory_regions_begin(KhdaysMemoryRegions *m)
{
    memset(m, 0, sizeof(*m));
}

int khdays_memory_regions_kind(unsigned t)
{
    switch (t) {
    case 0: return -1;
    case 5: return KHDAYS_MEMKIND_HEAP;
    case 3: case 4: case 8: case 9: case 20: case 21: return KHDAYS_MEMKIND_CODE;
    case 11: case 12: return KHDAYS_MEMKIND_STACK;
    case 6: return KHDAYS_MEMKIND_SHARED;
    case 13: case 14: return KHDAYS_MEMKIND_TRANSFER;
    case 1: case 7: return KHDAYS_MEMKIND_IO;
    case 10: case 17: case 18: return KHDAYS_MEMKIND_IPC;
    case 2: return KHDAYS_MEMKIND_NORMAL;
    default: return KHDAYS_MEMKIND_OTHER;
    }
}

void khdays_memory_regions_add(KhdaysMemoryRegions *m, unsigned memory_type, unsigned perm,
                               unsigned long long size, unsigned device_refcount)
{
    const int k = khdays_memory_regions_kind(memory_type);
    if (k < 0) {
        return;
    }
    m->bytes[k] += size;
    m->regions[k]++;
    m->total_regions++;
    if (device_refcount != 0u) {
        m->device_bytes += size;
    }
    if ((perm & 2u) != 0u) {
        m->writable_bytes += size;
    }
}

const char *khdays_memory_regions_name(int kind)
{
    return (kind >= 0 && kind < KHDAYS_MEMKINDS) ? kind_names[kind] : "?";
}

void khdays_memory_regions_format(const KhdaysMemoryRegions *m, char *out, size_t size)
{
    size_t n = 0;
    if (size == 0u) {
        return;
    }
    out[0] = '\0';
    for (int k = 0; k < KHDAYS_MEMKINDS && n < size; k++) {
        if (m->regions[k] == 0u) {
            continue;
        }
        const int w = snprintf(out + n, size - n, "%s%s %.1f MB in %u", n ? ", " : "", kind_names[k],
                               (double)m->bytes[k] / 1048576.0, m->regions[k]);
        if (w < 0 || (size_t)w >= size - n) {
            n = size - 1u;
            break;
        }
        n += (size_t)w;
    }
    if (n < size) {
        snprintf(out + n, size - n, " (device-mapped %.1f MB, writable %.1f MB, %u regions)",
                 (double)m->device_bytes / 1048576.0, (double)m->writable_bytes / 1048576.0, m->total_regions);
    }
}

int khdays_memory_regions_grown(unsigned long long allocated, unsigned long long last, unsigned long long step)
{
#ifdef MEMORY_REGIONS_SABOTAGE
    return allocated != last; /* every wobble logs: the test's growth cases must catch it */
#else
    return allocated >= last && allocated - last >= step;
#endif
}
