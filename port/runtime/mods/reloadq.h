/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* reloadq: the queue of replacement ids whose freed CPU texels (hd_tex_ram_mb) the reload worker reads again.
 * Pure bookkeeping, no locks and no thread (textures.c holds its queue lock around every call): a bounded ring,
 * deduped by id (an id queued or being reloaded is not queued twice), and per id the frame it was first asked for,
 * so the frames a picture waited for its texels can be counted. tools/tests/reloadq_test.sh. */
#ifndef KHDAYS_RELOADQ_H
#define KHDAYS_RELOADQ_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define KHDAYS_RELOADQ_CAP 64u

typedef struct KhdaysReloadQ {
    uint32_t ring[KHDAYS_RELOADQ_CAP];
    uint32_t head, count;
    uint8_t *busy;    /* per id: 1 queued or being reloaded */
    uint64_t *since;  /* per id: the frame first asked for + 1 (0: nobody waits) */
    uint32_t room;
    uint64_t waits_n, waits_sum, waits_max; /* frames waited, one per picture the caller then found ready */
    uint64_t full_n;                        /* asks refused because the ring was full (asked again next frame) */
} KhdaysReloadQ;

static inline int khdays_reloadq_room(KhdaysReloadQ *q, uint32_t id)
{
    if (id >= q->room) {
        uint32_t n = q->room ? q->room : 256u;
        uint8_t *b;
        uint64_t *s;
        while (n <= id) {
            n *= 2u;
        }
        b = (uint8_t *)realloc(q->busy, n);
        if (b == NULL) {
            return 0;
        }
        q->busy = b;
        s = (uint64_t *)realloc(q->since, (size_t)n * sizeof(*s));
        if (s == NULL) {
            return 0;
        }
        q->since = s;
        memset(q->busy + q->room, 0, n - q->room);
        memset(q->since + q->room, 0, (size_t)(n - q->room) * sizeof(*s));
        q->room = n;
    }
    return 1;
}

/* Asks for `id` on `frame`. 1: queued now, 0: already queued/being reloaded (the wait goes on), -1: no room (ask again). */
static inline int khdays_reloadq_push(KhdaysReloadQ *q, uint32_t id, uint64_t frame)
{
    if (!khdays_reloadq_room(q, id)) {
        return -1;
    }
    if (q->since[id] == 0u) {
        q->since[id] = frame + 1u;
    }
    if (q->busy[id]) {
        return 0;
    }
    if (q->count >= KHDAYS_RELOADQ_CAP) {
        ++q->full_n;
        return -1;
    }
    q->ring[(q->head + q->count++) % KHDAYS_RELOADQ_CAP] = id;
    q->busy[id] = 1;
    return 1;
}

/* The oldest id to reload (it stays `busy` until _done), or -1. */
static inline int64_t khdays_reloadq_pop(KhdaysReloadQ *q)
{
#ifdef RELOADQ_SABOTAGE
    if (q->count == 0u) {
        return -1;
    }
    {
        const uint32_t id = q->ring[(q->head + --q->count) % KHDAYS_RELOADQ_CAP]; /* newest first: starves the oldest */
        return id;
    }
#else
    uint32_t id;
    if (q->count == 0u) {
        return -1;
    }
    id = q->ring[q->head];
    q->head = (q->head + 1u) % KHDAYS_RELOADQ_CAP;
    --q->count;
    return id;
#endif
}

/* The worker is through with `id` (reloaded or lost): it may be asked for again. */
static inline void khdays_reloadq_done(KhdaysReloadQ *q, uint32_t id)
{
    if (id < q->room) {
        q->busy[id] = 0;
    }
}

/* A caller found `id` ready on `frame`: the frames it waited are counted (once). */
static inline void khdays_reloadq_seen(KhdaysReloadQ *q, uint32_t id, uint64_t frame)
{
    if (id < q->room && q->since[id] != 0u) {
        const uint64_t w = frame + 1u - q->since[id];
        q->since[id] = 0u;
        ++q->waits_n;
        q->waits_sum += w;
        q->waits_max = w > q->waits_max ? w : q->waits_max;
    }
}

#endif
