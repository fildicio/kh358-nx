/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* Who holds the memory (alloc_ledger.h).
 *
 * The linker sends the heap's functions here (port/switch/CMakeLists.txt, --wrap). Only blocks of 64 KB or more are
 * written down: a few thousand live ones hold nearly all of the heap, and a small malloc or free pays one compare on the
 * size the heap already keeps before the block. A caller is a code address: scripts/decode-ledger.py names it from the
 * build's ELF. Counted only; no block is changed. */
#include "alloc_ledger.h"

#include <string.h>

#ifdef KHDAYS_LEDGER_TEST
#define LOCK() ((void)0)
#define UNLOCK() ((void)0)
#else
typedef uint32_t LedgerMutex; /* libnx's Mutex */
void mutexLock(LedgerMutex *m);
void mutexUnlock(LedgerMutex *m);
static LedgerMutex lock;
#define LOCK() mutexLock(&lock)
#define UNLOCK() mutexUnlock(&lock)
#endif

#define SLOTS 16384u /* a power of two */

static struct Block {
    uintptr_t at; /* 0: free */
    uint64_t size;
    uint32_t caller;
} blocks[SLOTS];
static unsigned block_count, dropped_count;
static KhdaysLedgerCaller callers[KHDAYS_LEDGER_CALLERS]; /* the last one: every caller past the table */
static unsigned caller_count;

static unsigned home(uintptr_t at)
{
    return (unsigned)(((uint64_t)at >> 4) * 0x9e3779b97f4a7c15ull >> 40) & (SLOTS - 1u);
}

static unsigned find(uintptr_t at)
{
    unsigned i = home(at);
    while (blocks[i].at != 0u && blocks[i].at != at) {
        i = (i + 1u) & (SLOTS - 1u);
    }
    return i;
}

static uint32_t caller_index(uintptr_t caller)
{
    unsigned i;
    for (i = 0; i < caller_count; ++i) {
        if (callers[i].caller == caller) {
            return i;
        }
    }
    if (caller_count < KHDAYS_LEDGER_CALLERS - 1u) {
        callers[caller_count].caller = caller;
        return caller_count++;
    }
    return KHDAYS_LEDGER_CALLERS - 1u;
}

static void count(uint32_t caller, uint64_t size, int add)
{
    if (add) {
        callers[caller].bytes += size;
        ++callers[caller].blocks;
    } else {
        callers[caller].bytes -= size;
        --callers[caller].blocks;
    }
}

static void take_out(uintptr_t block)
{
    unsigned i = find(block), j;
    if (blocks[i].at == 0u) {
        return;
    }
    count(blocks[i].caller, blocks[i].size, 0);
    --block_count;
    /* the ones after it in its run moved back, so no search stops early at the hole */
    for (j = (i + 1u) & (SLOTS - 1u); blocks[j].at != 0u; j = (j + 1u) & (SLOTS - 1u)) {
        const unsigned want = home(blocks[j].at);
        if (((j - want) & (SLOTS - 1u)) >= ((j - i) & (SLOTS - 1u))) {
            blocks[i] = blocks[j];
            i = j;
        }
    }
    blocks[i].at = 0u;
}

void khdays_ledger_add(uintptr_t block, uint64_t size, uintptr_t caller)
{
    LOCK();
    take_out(block);
    if (block_count >= SLOTS / 4u * 3u) {
        ++dropped_count;
    } else {
        struct Block *b = &blocks[find(block)];
        b->at = block;
        b->size = size;
        b->caller = caller_index(caller);
        count(b->caller, size, 1);
        ++block_count;
    }
    UNLOCK();
}

void khdays_ledger_remove(uintptr_t block)
{
    LOCK();
    take_out(block);
    UNLOCK();
}

void khdays_ledger_recall(uintptr_t block, uintptr_t caller)
{
    LOCK();
    {
        struct Block *b = &blocks[find(block)];
        if (b->at != 0u) {
            count(b->caller, b->size, 0);
            b->caller = caller_index(caller);
            count(b->caller, b->size, 1);
        }
    }
    UNLOCK();
}

unsigned khdays_ledger_take(KhdaysLedgerCaller *out, unsigned most, uint64_t *total, unsigned *dropped)
{
    unsigned n = 0, i, j;
    *total = 0;
    LOCK();
    for (i = 0; i < KHDAYS_LEDGER_CALLERS; ++i) {
        KhdaysLedgerCaller *c = &callers[i];
        *total += c->bytes;
        if (c->bytes != 0u || c->last_bytes != 0u) {
            /* kept in order, the smallest falling off the end */
            for (j = n; j > 0u && out[j - 1u].bytes < c->bytes; --j) {
                if (j < most) {
                    out[j] = out[j - 1u];
                }
            }
            if (j < most) {
                out[j] = *c;
                if (n < most) {
                    ++n;
                }
            }
        }
        c->last_bytes = c->bytes;
    }
    *dropped = dropped_count;
    UNLOCK();
    return n;
}

#ifndef KHDAYS_LEDGER_TEST
#include <malloc.h>

void log_present(const char *format, ...); /* present_deko3d.cpp's queue */
uint32_t khdays_io_load(uint32_t address, int size); /* the anchor decode-stall.py uses too */

void *__real_malloc(size_t size);
void *__real_calloc(size_t count, size_t size);
void *__real_realloc(void *block, size_t size);
void __real_free(void *block);
void *__real_memalign(size_t alignment, size_t size);
void *__real_aligned_alloc(size_t alignment, size_t size);
void *__real__Znwm(size_t size);

#define CALLER ((uintptr_t)__builtin_return_address(0))

static inline void *made(void *block, size_t size, uintptr_t caller)
{
    if (size >= KHDAYS_LEDGER_LEAST && block != NULL) {
        khdays_ledger_add((uintptr_t)block, size, caller);
    }
    return block;
}

/* the heap's own size of a block is never below what was asked, so a written-down block is always looked for */
static inline int large(void *block)
{
    return block != NULL && malloc_usable_size(block) >= KHDAYS_LEDGER_LEAST;
}

void *__wrap_malloc(size_t size)
{
    return made(__real_malloc(size), size, CALLER);
}

void *__wrap_calloc(size_t n, size_t size)
{
    void *block = __real_calloc(n, size); /* NULL when n * size does not fit */
    return made(block, n * size, CALLER);
}

void *__wrap_realloc(void *block, size_t size)
{
    void *grown;
    const int was = large(block);
    const size_t before = was ? malloc_usable_size(block) : 0u;
    if (was) {
        khdays_ledger_remove((uintptr_t)block); /* before: another thread may be given its place */
    }
    grown = __real_realloc(block, size);
    if (grown == NULL && was && size != 0u) {
        khdays_ledger_add((uintptr_t)block, before, CALLER); /* it stays as it was */
        return NULL;
    }
    return made(grown, size, CALLER);
}

void __wrap_free(void *block)
{
    if (large(block)) {
        khdays_ledger_remove((uintptr_t)block);
    }
    __real_free(block);
}

void *__wrap_memalign(size_t alignment, size_t size)
{
    return made(__real_memalign(alignment, size), size, CALLER);
}

void *__wrap_aligned_alloc(size_t alignment, size_t size)
{
    return made(__real_aligned_alloc(alignment, size), size, CALLER);
}

void *__wrap__Znwm(size_t size)
{
    void *block = __real__Znwm(size); /* through __wrap_malloc: written down as operator new's */
    if (size >= KHDAYS_LEDGER_LEAST) {
        khdays_ledger_recall((uintptr_t)block, CALLER);
    }
    return block;
}

void khdays_ledger_report(const char *when)
{
    KhdaysLedgerCaller top[24];
    uint64_t total;
    unsigned dropped, i;
    const unsigned n = khdays_ledger_take(top, 24u, &total, &dropped);
    log_present("ledger: %s: %.1f MB in blocks of 64 KB or more, %u not written down, anchor %llx", when,
                (double)total / 1048576.0, dropped, (unsigned long long)(uintptr_t)&khdays_io_load);
    for (i = 0; i < n; ++i) {
        const double mb = (double)top[i].bytes / 1048576.0, was = (double)top[i].last_bytes / 1048576.0;
        if (mb >= 1.0 || was - mb >= 1.0) {
            log_present("ledger[%u] %llx %.1f MB in %u (%+.1f)", i, (unsigned long long)top[i].caller, mb, top[i].blocks,
                        mb - was);
        }
    }
}
#endif
