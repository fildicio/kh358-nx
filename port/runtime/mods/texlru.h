/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* texlru: which replacement's CPU texels to free when the bytes the CPU keeps pass the cap (hd_tex_ram_mb).
 * Pure bookkeeping, no memory of the texels' own and no locks (textures.c holds its lock around every call):
 * per id its byte count, the tick it was last needed on the CPU, whether it may be freed (`cand`: the GPU has
 * has had a copy) and whether its texels are in memory now. tools/tests/texlru_test.sh. */
#ifndef KHDAYS_TEXLRU_H
#define KHDAYS_TEXLRU_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* An entry just read (first or again) waits for its place on the GPU: it is not freed before this many later uses of
 * others. Read again and freed at once, it would be read from its file every frame and never drawn; never freed at all,
 * a room's pictures nobody looked at would stay for the whole session. */
#define KHDAYS_TEXLRU_FRESH 512u

/* Reading one again costs about 10 ms whatever its size (29 Dec: 158 of them, 88 KB each, 1659 ms, up to 1.1 s of it in
 * one frame), so the small ones stay and the big ones go first, until the small fill half of the cap by themselves. */
#define KHDAYS_TEXLRU_SMALL (64u << 10)

typedef struct KhdaysTexLruSlot {
    uint64_t bytes, last;
    uint8_t known, cand, resident;
    uint8_t card; /* the GPU has a copy now: freeing the CPU's costs no read unless the GPU's goes too */
} KhdaysTexLruSlot;

typedef struct KhdaysTexLru {
    KhdaysTexLruSlot *s;
    uint32_t room;
    uint64_t tick;
    uint64_t resident_bytes; /* of every known entry in memory */
    uint64_t evicted_n, evicted_bytes, reloaded_n;
} KhdaysTexLru;

static inline int khdays_texlru_room(KhdaysTexLru *l, uint32_t id)
{
    if (id >= l->room) {
        uint32_t n = l->room ? l->room : 256u;
        KhdaysTexLruSlot *grown;
        while (n <= id) {
            n *= 2u;
        }
        grown = (KhdaysTexLruSlot *)realloc(l->s, (size_t)n * sizeof(*grown));
        if (grown == NULL) {
            return 0;
        }
        memset(grown + l->room, 0, (size_t)(n - l->room) * sizeof(*grown));
        l->s = grown;
        l->room = n;
    }
    return 1;
}

/* `id` with `bytes` of texels in memory, just made (it was needed now). 0: no memory (then it is never freed). */
static inline int khdays_texlru_add(KhdaysTexLru *l, uint32_t id, uint64_t bytes)
{
    if (!khdays_texlru_room(l, id)) {
        return 0;
    }
    l->s[id].bytes = bytes;
    l->s[id].last = ++l->tick;
    l->s[id].known = l->s[id].resident = 1;
    l->s[id].cand = l->s[id].card = 0;
    l->resident_bytes += bytes;
    return 1;
}

static inline void khdays_texlru_touch(KhdaysTexLru *l, uint32_t id)
{
    if (id < l->room && l->s[id].known) {
        l->s[id].last = ++l->tick;
    }
}

/* The GPU holds `id`'s texels: its CPU copy may now be freed. */
static inline void khdays_texlru_release_ok(KhdaysTexLru *l, uint32_t id)
{
    if (id < l->room && l->s[id].known) {
        l->s[id].cand = l->s[id].card = 1;
    }
}

/* The GPU's copy is gone (its room given to another): the CPU's, if there is one, is the last before the file. */
static inline void khdays_texlru_card_lost(KhdaysTexLru *l, uint32_t id)
{
    if (id < l->room && l->s[id].known) {
        l->s[id].card = 0;
    }
}

/* The entry to free next while the kept bytes are over `cap` (0: no cap): the least recently needed one that is
 * in memory and may be freed, a small one only when no big one may be or the small ones hold over half of the cap;
 * -1 when under the cap or none may be. Those the GPU holds go before any it does not: 29 Dec, a room walked into again
 * read up to 140 pictures from the card, 1.8 s at worst, for its CPU copies had been freed and the GPU's were gone. */
static inline int64_t khdays_texlru_victim(const KhdaysTexLru *l, uint64_t cap)
{
    int64_t best = -1, big = -1, card_best = -1, card_big = -1;
    uint64_t small_bytes = 0;
    if (cap == 0u || l->resident_bytes <= cap) {
        return -1;
    }
    for (uint32_t id = 0; id < l->room; ++id) {
        const KhdaysTexLruSlot *e = &l->s[id];
        if (!e->known || !e->resident) {
            continue;
        }
        small_bytes += e->bytes <= KHDAYS_TEXLRU_SMALL ? e->bytes : 0u;
#ifndef TEXLRU_SABOTAGE_FRESH
        if (!e->cand && l->tick - e->last < KHDAYS_TEXLRU_FRESH) {
            continue;
        }
#endif
#ifdef TEXLRU_SABOTAGE
        if (best < 0 || e->last > l->s[best].last) { /* the most recently used first: the test must fail */
#else
        if (best < 0 || e->last < l->s[best].last) {
#endif
            best = (int64_t)id;
        }
        if (e->bytes > KHDAYS_TEXLRU_SMALL && (big < 0 || e->last < l->s[big].last)) {
            big = (int64_t)id;
        }
#ifndef TEXLRU_SABOTAGE_CARD
        if (e->card) {
            if (card_best < 0 || e->last < l->s[card_best].last) {
                card_best = (int64_t)id;
            }
            if (e->bytes > KHDAYS_TEXLRU_SMALL && (card_big < 0 || e->last < l->s[card_big].last)) {
                card_big = (int64_t)id;
            }
        }
#endif
    }
    if (card_best >= 0) {
        best = card_best;
        big = card_big;
    }
#ifndef TEXLRU_SABOTAGE_SMALL
    if (big >= 0 && small_bytes <= cap / 2u) {
        return big;
    }
#endif
    (void)small_bytes;
    return best;
}

/* The bytes read for a first draw still to come: in memory, not on the GPU yet, and not so old that they go first. */
static inline uint64_t khdays_texlru_unseen(const KhdaysTexLru *l)
{
    uint64_t bytes = 0;
    for (uint32_t id = 0; id < l->room; ++id) {
        const KhdaysTexLruSlot *e = &l->s[id];
        if (e->known && e->resident && !e->cand && l->tick - e->last < KHDAYS_TEXLRU_FRESH) {
            bytes += e->bytes;
        }
    }
    return bytes;
}

/* `id`'s texels were freed / read again (or could not be: forget it, `lost`). */
static inline void khdays_texlru_evicted(KhdaysTexLru *l, uint32_t id)
{
    KhdaysTexLruSlot *e = &l->s[id];
    if (e->resident) {
        e->resident = 0;
        l->resident_bytes -= e->bytes;
        ++l->evicted_n;
        l->evicted_bytes += e->bytes;
    }
}

static inline void khdays_texlru_reloaded(KhdaysTexLru *l, uint32_t id)
{
    KhdaysTexLruSlot *e = &l->s[id];
    if (!e->resident) {
        e->resident = 1;
        e->cand = 0; /* until the GPU has it (again) */
        e->last = ++l->tick;
        l->resident_bytes += e->bytes;
        ++l->reloaded_n;
    }
}

/* The cap with the console's memory running out: half of it under LOW free, the whole again only over ENOUGH (a gap,
 * so a session at the edge does not free and read the same pictures in turns). 400 and 600 until 29 Dec: a session
 * passed 400 after 19 minutes, half of the cap gave it 480 free and never 600, and the 96 MB were read again and again
 * to its end. With the whole cap it would have had some 390. */
#define KHDAYS_TEXLRU_LOW (300ull << 20)
#define KHDAYS_TEXLRU_ENOUGH (450ull << 20)
static inline int khdays_texlru_low(int was_low, unsigned long long free_bytes)
{
#ifdef TEXLRU_SABOTAGE_LOW
    (void)free_bytes;
    return was_low;
#else
    return free_bytes < (was_low ? KHDAYS_TEXLRU_ENOUGH : KHDAYS_TEXLRU_LOW);
#endif
}

#endif
