/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* What the console's address space is made of: the regions svcQueryMemory walks (memory_switch.c), added up
 * by kind for the session log's memory breakdown. Idea from sonofskywalker3/khdays-358-android (memory_parts.c,
 * which reads Linux's smaps; Horizon has no smaps, so the regions come from the kernel's query instead).
 * Only the summing and the line's wording are here, so a host test can run them; nothing allocates. */
#ifndef KHDAYS_RUNTIME_CORE_MEMORY_REGIONS_H
#define KHDAYS_RUNTIME_CORE_MEMORY_REGIONS_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The kinds a Horizon MemoryType is put into. */
enum {
    KHDAYS_MEMKIND_HEAP,     /* MemoryType_Heap (5): what svcSetHeapSize gave, newlib's malloc lives here */
    KHDAYS_MEMKIND_CODE,     /* the program's and modules' code, read-only data and data (3, 4, 8, 9, 20, 21) */
    KHDAYS_MEMKIND_STACK,    /* stacks and thread-local areas (11, 12) */
    KHDAYS_MEMKIND_SHARED,   /* shared memory (6) */
    KHDAYS_MEMKIND_TRANSFER, /* transfer memory and its alias (13, 14) */
    KHDAYS_MEMKIND_IO,       /* memory-mapped I/O and weird-mapped memory (1, 7) */
    KHDAYS_MEMKIND_IPC,      /* IPC buffers (10, 17, 18) */
    KHDAYS_MEMKIND_NORMAL,   /* Normal (2): svcMapMemory aliases, libnx's virtmem mappings */
    KHDAYS_MEMKIND_OTHER,    /* anything else mapped (process memory, reserved, kernel stack...) */
    KHDAYS_MEMKINDS
};

typedef struct KhdaysMemoryRegions {
    unsigned long long bytes[KHDAYS_MEMKINDS];
    unsigned regions[KHDAYS_MEMKINDS];
    unsigned long long device_bytes; /* of any kind: the pages a device (the GPU) has mapped, device_refcount > 0 */
    unsigned long long writable_bytes; /* of any kind: the pages with the write permission */
    unsigned total_regions;          /* the regions added, unmapped ones left out */
} KhdaysMemoryRegions;

void khdays_memory_regions_begin(KhdaysMemoryRegions *m);

/* A MemoryType's kind, or -1 for Unmapped (0), which holds nothing. */
int khdays_memory_regions_kind(unsigned memory_type);

/* One region of the walk: its MemoryType, Perm bits (R 1, W 2, X 4), size, and its device_refcount. */
void khdays_memory_regions_add(KhdaysMemoryRegions *m, unsigned memory_type, unsigned perm,
                               unsigned long long size, unsigned device_refcount);

/* The kind's name for the line ("heap", "code"...). */
const char *khdays_memory_regions_name(int kind);

/* "mem: regions: heap 3012.0 MB in 3, code 20.1 MB in 9, ... (device-mapped 700.0 MB, writable 3100.0 MB, 41
 * regions)": the kinds that hold something, the largest not first (fixed order, so lines compare). */
void khdays_memory_regions_format(const KhdaysMemoryRegions *m, char *out, size_t size);

/* The rule for logging a breakdown between the 5-minute lines: the heap's allocated bytes are at least `step`
 * over the last logged ones (last = 0: none logged, so any allocation over `step` counts). Wrap-safe: the
 * values are unsigned counters that may have wrapped, a smaller one is not growth. */
int khdays_memory_regions_grown(unsigned long long allocated, unsigned long long last, unsigned long long step);

#ifdef __cplusplus
}
#endif

#endif
