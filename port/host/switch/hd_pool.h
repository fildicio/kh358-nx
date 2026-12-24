/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* hd_pool_smart (settings.ini, HDPOOLSMART): when to empty the HD block that is full (hd_deko3d.c, pure C,
 * tools/tests/hd_pool_test.sh). 15 Dec hardware (run82/run83): the pictures the game keeps (537 "changing"
 * ones, 171 MB, growing with every room) filled the 256 MB block, so a picture nothing drew was missing at
 * every sync, and every sync emptied the block and copied ~250 MB again: 200 ms of "HD pictures upload", the
 * window thread's 450 ms frames, the images' recopy counts reaching the software-shader latch, and pictures
 * with no room drawn untextured (the HUD's white banner, the missing character).
 * The rule: empty only when a picture THIS frame draws has no room (`left_drawn`), and not again for
 * QUIET_SYNCS syncs after an emptying that still left a drawn picture without room (the block is too small
 * for what is drawn: a refill every sync would not help). The caller places the drawn pictures first. */
#ifndef KHDAYS_HD_POOL_H
#define KHDAYS_HD_POOL_H

#include <stdlib.h>

#ifdef __cplusplus
extern "C" {
#endif

#define KHDAYS_HD_POOL_QUIET_SYNCS 30u

typedef struct KhdaysHdPool {
    unsigned quiet_until; /* no emptying before this sync (0: none) */
} KhdaysHdPool;

/* 1: empty the block now. `left_all`: pictures wanted with no room, `left_drawn`: of them the ones this frame draws. */
static inline int khdays_hd_pool_empty_now(const KhdaysHdPool *s, unsigned sync, unsigned left_all, unsigned left_drawn)
{
    if (left_all == 0u) {
        return 0;
    }
#ifdef HD_POOL_SABOTAGE_EVERY
    (void)s;
    (void)sync;
    (void)left_drawn;
    return 1; /* the old rule: any picture without room empties the block, every sync */
#else
    if (left_drawn == 0u) {
        return 0;
    }
#ifndef HD_POOL_SABOTAGE_NOQUIET
    if (sync < s->quiet_until) {
        return 0;
    }
#else
    (void)s;
    (void)sync;
#endif
    return 1;
#endif
}

/* After an emptying: `still_drawn` drawn pictures still have no room. */
static inline void khdays_hd_pool_emptied(KhdaysHdPool *s, unsigned sync, unsigned still_drawn)
{
    s->quiet_until = still_drawn != 0u ? sync + KHDAYS_HD_POOL_QUIET_SYNCS : 0u;
}


/* hd_pool_lru (settings.ini): the block is a bump allocator (places[id] = hd.end; hd.end += n), nothing frees one
 * picture. 20 Dec hardware: a full block emptied EVERYTHING for one drawn picture (700-780 ms, 8 times in 4
 * minutes). Instead the least-recently-drawn pictures are evicted (their span becomes a hole, reused first-fit by
 * the next placement; a hole at the end gives hd.end back) until the drawn pictures fit. A picture drawn in the
 * current or the previous frame is never evicted. Holes can fragment: the caller then falls back to emptying all. */
#define KHDAYS_HD_HOLES_MAX 2048u
#define KHDAYS_HD_LRU_PROTECT 1u /* frames: a picture drawn within this many frames of `now` stays */

typedef struct KhdaysHdHoles {
    unsigned n;
    unsigned at[KHDAYS_HD_HOLES_MAX]; /* sorted by `at`, never touching each other */
    unsigned len[KHDAYS_HD_HOLES_MAX];
} KhdaysHdHoles;

static inline void khdays_hd_holes_reset(KhdaysHdHoles *h)
{
    h->n = 0u;
}

/* first fit: 1 and *at set, the hole shrunk; 0 when no hole holds `words` */
static inline int khdays_hd_holes_take(KhdaysHdHoles *h, unsigned words, unsigned *at)
{
    for (unsigned i = 0; i < h->n; ++i) {
        if (h->len[i] >= words) {
            *at = h->at[i];
            h->at[i] += words;
            h->len[i] -= words;
            if (h->len[i] == 0u) {
                for (unsigned j = i + 1u; j < h->n; ++j) {
                    h->at[j - 1u] = h->at[j];
                    h->len[j - 1u] = h->len[j];
                }
                --h->n;
            }
            return 1;
        }
    }
    return 0;
}

/* A span [at, at + words) is free again. Joins its neighbours; a hole reaching `*end` (the bump pointer) lowers
 * it. 0 when the table is full (the span stays lost until the next reset: correct, only wasted). */
static inline int khdays_hd_holes_release(KhdaysHdHoles *h, unsigned at, unsigned words, unsigned *end)
{
    unsigned i = 0;
    while (i < h->n && h->at[i] < at) {
        ++i;
    }
    const int join_prev = i > 0u && h->at[i - 1u] + h->len[i - 1u] == at;
    const int join_next = i < h->n && at + words == h->at[i];
    if (join_prev && join_next) {
        h->len[i - 1u] += words + h->len[i];
        for (unsigned j = i + 1u; j < h->n; ++j) {
            h->at[j - 1u] = h->at[j];
            h->len[j - 1u] = h->len[j];
        }
        --h->n;
        i = i - 1u;
    } else if (join_prev) {
        h->len[i - 1u] += words;
        i = i - 1u;
    } else if (join_next) {
        h->at[i] = at;
        h->len[i] += words;
    } else {
        if (h->n >= KHDAYS_HD_HOLES_MAX) {
            return 0;
        }
        for (unsigned j = h->n; j > i; --j) {
            h->at[j] = h->at[j - 1u];
            h->len[j] = h->len[j - 1u];
        }
        h->at[i] = at;
        h->len[i] = words;
        ++h->n;
    }
    if (h->at[i] + h->len[i] == *end) { /* the last hole touches the bump pointer: give it back */
        *end = h->at[i];
        for (unsigned j = i + 1u; j < h->n; ++j) {
            h->at[j - 1u] = h->at[j];
            h->len[j - 1u] = h->len[j];
        }
        --h->n;
    }
    return 1;
}

/* Picks the pictures to evict: placed ones (`words[id]` != 0) not drawn within KHDAYS_HD_LRU_PROTECT frames of
 * `now` (`stamp[id]`: the frame it was last drawn, 0 never), least recently drawn first, until their words reach
 * `need`. Fills out[0..max_out). Returns how many; *freed their words, *oldest the age (frames) of the oldest. */
typedef struct KhdaysHdLruCand {
    unsigned age, id;
} KhdaysHdLruCand;

static inline int khdays_hd_lru_cmp(const void *a, const void *b)
{
    const KhdaysHdLruCand *x = (const KhdaysHdLruCand *)a, *y = (const KhdaysHdLruCand *)b;
#ifdef HD_POOL_SABOTAGE_NEWEST
    if (x->age != y->age) return x->age < y->age ? -1 : 1; /* youngest first: wrong */
#else
    if (x->age != y->age) return x->age > y->age ? -1 : 1;
#endif
    return x->id < y->id ? -1 : x->id > y->id;
}

static inline unsigned khdays_hd_lru_pick(const unsigned *stamp, const unsigned *words, unsigned count,
                                          unsigned now, unsigned long long need, unsigned *out, unsigned max_out,
                                          unsigned long long *freed, unsigned *oldest)
{
    unsigned n = 0, picked = 0;
    KhdaysHdLruCand *c = (KhdaysHdLruCand *)malloc((count ? count : 1u) * sizeof(KhdaysHdLruCand));
    *freed = 0u;
    *oldest = 0u;
    if (c == NULL) {
        return 0u;
    }
    for (unsigned id = 0; id < count; ++id) {
        if (words[id] == 0u) {
            continue;
        }
        const unsigned age = stamp[id] == 0u ? now : now - stamp[id]; /* never drawn: as old as the run */
#ifndef HD_POOL_SABOTAGE_NOPROTECT
        if (stamp[id] != 0u && age <= KHDAYS_HD_LRU_PROTECT) {
            continue;
        }
#endif
        c[n].age = age;
        c[n].id = id;
        ++n;
    }
    qsort(c, n, sizeof(c[0]), khdays_hd_lru_cmp);
    for (unsigned i = 0; i < n && picked < max_out && *freed < need; ++i) {
        out[picked++] = c[i].id;
        *freed += words[c[i].id];
        if (i == 0u) {
            *oldest = c[i].age;
        }
    }
    free(c);
    return picked;
}

#ifdef __cplusplus
}
#endif

#endif
