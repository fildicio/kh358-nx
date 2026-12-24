/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* alloc_ledger.c's table against a plain list: random adds, removes, recalls. */
#include "alloc_ledger.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MOST 3000
static struct { uintptr_t at; uint64_t size; uintptr_t caller; } live[MOST];
static unsigned count;

static int same(void)
{
    static KhdaysLedgerCaller out[KHDAYS_LEDGER_CALLERS];
    uint64_t total, sum = 0;
    unsigned dropped, i, j;
    const unsigned n = khdays_ledger_take(out, KHDAYS_LEDGER_CALLERS, &total, &dropped);
    for (i = 0; i < count; ++i) sum += live[i].size;
    if (total != sum || dropped != 0) return 0;
    for (i = 0; i < n; ++i) {
        uint64_t b = 0; unsigned k = 0;
        for (j = 0; j < count; ++j) if (live[j].caller == out[i].caller) { b += live[j].size; ++k; }
        if (b != out[i].bytes || k != out[i].blocks || (i && out[i - 1].bytes < out[i].bytes)) return 0;
    }
    return 1;
}

int main(void)
{
    unsigned step, i;
    srand(5);
    for (step = 0; step < 400000; ++step) {
        const int what = rand() % 10;
        if ((what < 5 && count < MOST) || count == 0) {
            /* few distinct places close together: long runs in the table, places used again */
            const uintptr_t at = 0x100000u + (uintptr_t)(rand() % 20000) * 16u;
            for (i = 0; i < count && live[i].at != at; ++i) { }
            if (i < count) continue;
            live[count].at = at; live[count].size = 65536u + (unsigned)rand() % 100000u; live[count].caller = 0x4000u + (unsigned)rand() % 40u;
            khdays_ledger_add(at, live[count].size, live[count].caller);
            ++count;
        } else if (what < 9) {
            i = (unsigned)rand() % count;
            khdays_ledger_remove(live[i].at);
            live[i] = live[--count];
        } else {
            i = (unsigned)rand() % count;
            live[i].caller = 0x4000u + (unsigned)rand() % 40u;
            khdays_ledger_recall(live[i].at, live[i].caller);
        }
        khdays_ledger_remove(0x99u); /* never written down */
        if (step % 500 == 0 && !same()) { fprintf(stderr, "alloc_ledger_test: FAILED at %u\n", step); return 1; }
    }
    while (count) { khdays_ledger_remove(live[count - 1].at); --count; }
    if (!same()) { fprintf(stderr, "alloc_ledger_test: FAILED empty\n"); return 1; }
    printf("alloc_ledger_test: PASS\n");
    return 0;
}
