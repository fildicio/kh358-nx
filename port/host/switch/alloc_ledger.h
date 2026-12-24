/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* Who holds the memory: every live heap block of 64 KB or more, by the code that asked for it (alloc_ledger.c). */
#ifndef KHDAYS_ALLOC_LEDGER_H
#define KHDAYS_ALLOC_LEDGER_H

#include <stddef.h>
#include <stdint.h>

#define KHDAYS_LEDGER_LEAST 65536u
#define KHDAYS_LEDGER_CALLERS 256u

typedef struct KhdaysLedgerCaller {
    uintptr_t caller;
    uint64_t bytes, last_bytes; /* now, and at the last report */
    uint32_t blocks;
} KhdaysLedgerCaller;

void khdays_ledger_add(uintptr_t block, uint64_t size, uintptr_t caller);
void khdays_ledger_remove(uintptr_t block);
/* The block's caller, one call further out (operator new's own caller). */
void khdays_ledger_recall(uintptr_t block, uintptr_t caller);
/* The callers, most bytes first; the last report's bytes are then these. `dropped`: blocks the table had no room for. */
unsigned khdays_ledger_take(KhdaysLedgerCaller *out, unsigned most, uint64_t *total, unsigned *dropped);
/* The log's lines (Switch). */
void khdays_ledger_report(const char *when);

#endif
