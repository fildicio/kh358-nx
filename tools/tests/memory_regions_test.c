/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* memory_regions's host test (memory_regions_test.sh): kinds, sums and the growth rule. */
#include "../../port/runtime/core/memory_regions.h"

#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

int main(void)
{
    KhdaysMemoryRegions m;
    khdays_memory_regions_begin(&m);
    khdays_memory_regions_add(&m, 0, 0, 1ull << 30, 0); /* unmapped: ignored */
    khdays_memory_regions_add(&m, 5, 3, 2ull << 30, 0); /* heap, rw */
    khdays_memory_regions_add(&m, 5, 3, 1ull << 30, 1); /* heap, rw, GPU-mapped */
    khdays_memory_regions_add(&m, 3, 5, 1ull << 20, 0); /* code r-x */
    khdays_memory_regions_add(&m, 4, 3, 1ull << 20, 0); /* code rw */
    khdays_memory_regions_add(&m, 14, 3, 1ull << 20, 0);
    khdays_memory_regions_add(&m, 99, 1, 4096, 0); /* unknown type: other */
    CHECK(m.total_regions == 6);
    CHECK(m.bytes[KHDAYS_MEMKIND_HEAP] == 3ull << 30);
    CHECK(m.regions[KHDAYS_MEMKIND_HEAP] == 2);
    CHECK(m.bytes[KHDAYS_MEMKIND_CODE] == 2ull << 20);
    CHECK(m.bytes[KHDAYS_MEMKIND_TRANSFER] == 1ull << 20);
    CHECK(m.bytes[KHDAYS_MEMKIND_OTHER] == 4096);
    CHECK(m.device_bytes == 1ull << 30);
    CHECK(m.writable_bytes == (3ull << 30) + (2ull << 20));
    CHECK(khdays_memory_regions_kind(0) == -1);
    CHECK(khdays_memory_regions_kind(11) == KHDAYS_MEMKIND_STACK);

    char line[256];
    khdays_memory_regions_format(&m, line, sizeof(line));
    CHECK(strstr(line, "heap 3072.0 MB in 2") != NULL);
    CHECK(strstr(line, "device-mapped 1024.0 MB") != NULL);
    CHECK(strstr(line, "6 regions") != NULL);
    CHECK(strstr(line, "ipc") == NULL);
    char tiny[16];
    khdays_memory_regions_format(&m, tiny, sizeof(tiny));
    CHECK(strlen(tiny) < sizeof(tiny));

    const unsigned long long mb = 1048576ull, step = 200 * mb;
    CHECK(!khdays_memory_regions_grown(2800 * mb, 2700 * mb, step));
    CHECK(khdays_memory_regions_grown(2900 * mb, 2700 * mb, step));
    CHECK(!khdays_memory_regions_grown(2600 * mb, 2700 * mb, step)); /* shrank */
    CHECK(!khdays_memory_regions_grown(2700 * mb + 5, 2700 * mb, step)); /* a wobble */
    CHECK(khdays_memory_regions_grown(300 * mb, 0, step));           /* none logged yet */
    CHECK(!khdays_memory_regions_grown(0, 3000 * mb, step));         /* counter wrapped low */
    if (fails) {
        return 1;
    }
    printf("memory_regions_test: PASS\n");
    return 0;
}
