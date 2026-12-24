/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* clear_skip.h -- clear_skip's rule (the idea of Ounce2NX's clearskip.h, MIT, reimplemented smaller): a clear is
 * left out when it repeats the armed one and nothing was drawn to the targets since. The caller packs every
 * input that decides what the clear writes (targets in use, values, masks, the cleared area) into `key`.
 * Pure C, host-tested (tools/tests/clear_skip_test.c); the render thread only. */
#ifndef KHDAYS_CLEAR_SKIP_H
#define KHDAYS_CLEAR_SKIP_H

#include <stdint.h>
#include <string.h>

#define KH_CS_KEY_MAX 192

typedef struct KhClearSkip {
    int armed;
    uint32_t size;
    uint8_t key[KH_CS_KEY_MAX];
    uint64_t skipped, sent;
} KhClearSkip;

static inline void kh_cs_reset(KhClearSkip *s) { s->armed = 0; }

/* something was drawn to (or may have written) the targets: the armed clear no longer holds */
static inline void kh_cs_drawn(KhClearSkip *s)
{
#ifndef KH_CS_SABOTAGE /* the test's sabotage: a drawn-to target still counts as cleared */
    s->armed = 0;
#else
    (void)s;
#endif
}

/* 1: leave the clear out (it repeats the armed one). 0: send it; it becomes the armed clear (a key too long to
 * hold arms nothing). */
static inline int kh_cs_clear(KhClearSkip *s, const void *key, uint32_t size)
{
    if (s->armed && s->size == size && memcmp(s->key, key, size) == 0) {
        ++s->skipped;
        return 1;
    }
    ++s->sent;
    if (size > KH_CS_KEY_MAX) {
        s->armed = 0;
        return 0;
    }
    memcpy(s->key, key, size);
    s->size = size;
    s->armed = 1;
    return 0;
}

#endif
