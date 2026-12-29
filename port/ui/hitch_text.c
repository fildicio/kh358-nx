/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
#include "hitch_text.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif

#ifndef HITCH_TEXT_TEST
#include "../runtime/core/session_log.h"
#endif

volatile int khdays_hitch_text = 0;

static unsigned counters[KHT_COUNTERS];
static uint64_t timers[KHT_TIMERS];
static unsigned frames;
/* runtime/menus/camp.c's font-scope memo (it has no header of ours: its test builds link camp.c alone) */
extern volatile int khdays_camp_scope_memo;
extern unsigned khdays_camp_scope_hits, khdays_camp_scope_misses;

uint64_t khdays_hitch_now_us(void)
{
#ifdef _WIN32
    LARGE_INTEGER f, n;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&n);
    return (uint64_t)(n.QuadPart * 1000000ll / f.QuadPart);
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
#endif
}

void khdays_hitch_count(int which)
{
    if (which >= 0 && which < KHT_COUNTERS)
        ++counters[which];
}

void khdays_hitch_add_us(int which, uint64_t us)
{
    if (which >= 0 && which < KHT_TIMERS)
        timers[which] += us;
}

void khdays_hitch_text_frame(void)
{
    khdays_camp_scope_memo = khdays_hitch_text == 1;
    counters[KHT_FONT_HIT] += khdays_camp_scope_hits;
    counters[KHT_FONT_MISS] += khdays_camp_scope_misses;
    khdays_camp_scope_hits = khdays_camp_scope_misses = 0;
    if (!khdays_hitch_text || ++frames < 300)
        return;
    frames = 0;
    char line[480];
    snprintf(line, sizeof(line),
             "hitch_text: glyph tiles hit %u miss %u | font path hit %u miss %u | kh2 art preloaded %u sync %u | "
             "ms in these paths: glyph %.2f font %.2f art %.2f | %u letters taken %.2f | shop list %u times: %.2f, rows %.2f, "
             "description %.2f",
             counters[KHT_TILE_HIT], counters[KHT_TILE_MISS], counters[KHT_FONT_HIT], counters[KHT_FONT_MISS],
             counters[KHT_ART_PRELOADED], counters[KHT_ART_SYNC], timers[KHT_MS_GLYPH] / 1000.0,
             timers[KHT_MS_FONT] / 1000.0, timers[KHT_MS_ART] / 1000.0, counters[KHT_LETTERS],
             timers[KHT_MS_LETTERS] / 1000.0, counters[KHT_SHOP], timers[KHT_MS_SHOP] / 1000.0,
             timers[KHT_MS_SHOP_ROWS] / 1000.0, timers[KHT_MS_SHOP_ABOUT] / 1000.0);
    memset(counters, 0, sizeof(counters));
    memset(timers, 0, sizeof(timers));
#ifdef KHDAYS_SWITCH
    {
        extern void log_present(const char *format, ...);
        log_present("%s", line);
    }
#endif
#ifndef HITCH_TEXT_TEST
    khdays_log("%s", line);
#else
    puts(line);
#endif
}

/* ---- the painted-tile cache -------------------------------------------------------------------- */

typedef struct Entry {
    struct Entry *chain, *prev, *next; /* hash chain; LRU list (head = newest) */
    uint32_t hash;
    size_t len, bytes;
    int n;
    unsigned char *key;
    uint32_t *pixels;
} Entry;

#define BUCKETS 4096
static Entry *table[BUCKETS];
static Entry *head, *tail;
static size_t used, limit_bytes = 8u << 20;
static int count, limit_entries = 4096;

static uint32_t hash_of(const void *key, size_t len)
{
    const unsigned char *p = key;
    uint64_t h = 1469598103934665603ull;
#ifdef TILECACHE_SABOTAGE
    if (len > 8)
        len = 8; /* sabotage: the hash looks at the first eight bytes only too */
#endif
    for (; len >= 8; len -= 8, p += 8) { /* a word at a time: a tile's key is some 400 bytes */
        uint64_t word;
        memcpy(&word, p, 8);
        h = (h ^ word) * 0x9e3779b97f4a7c15ull;
        h ^= h >> 32;
    }
    for (; len; --len, ++p)
        h = (h ^ *p) * 1099511628211ull;
    return (uint32_t)(h ^ h >> 32);
}

static int same_key(const Entry *e, const void *key, size_t len)
{
#ifdef TILECACHE_SABOTAGE
    /* sabotage: only the first eight bytes of a key are compared (the test must catch it) */
    return e->len == len && memcmp(e->key, key, len < 8 ? len : 8) == 0;
#else
    return e->len == len && memcmp(e->key, key, len) == 0;
#endif
}

static void unlink_lru(Entry *e)
{
    if (e->prev)
        e->prev->next = e->next;
    else
        head = e->next;
    if (e->next)
        e->next->prev = e->prev;
    else
        tail = e->prev;
    e->prev = e->next = NULL;
}

static void push_front(Entry *e)
{
    e->prev = NULL;
    e->next = head;
    if (head)
        head->prev = e;
    head = e;
    if (!tail)
        tail = e;
}

static void drop(Entry *e)
{
    Entry **at = &table[e->hash % BUCKETS];
    while (*at && *at != e)
        at = &(*at)->chain;
    if (*at)
        *at = e->chain;
    unlink_lru(e);
    used -= e->bytes;
    --count;
    free(e->key);
    free(e->pixels);
    free(e);
}

void khdays_tile_cache_clear(void)
{
    while (head)
        drop(head);
}

void khdays_tile_cache_limits(size_t max_bytes, int max_entries)
{
    limit_bytes = max_bytes;
    limit_entries = max_entries;
}

int khdays_tile_cache_get(const void *key, size_t len, uint32_t *dst, int stride, int n)
{
    const uint32_t h = hash_of(key, len);
    for (Entry *e = table[h % BUCKETS]; e; e = e->chain) {
        if (e->hash != h || e->n != n || !same_key(e, key, len))
            continue;
        for (int y = 0; y < n; ++y)
            memcpy(dst + (size_t)y * stride, e->pixels + (size_t)y * n, (size_t)n * sizeof(uint32_t));
        if (e != head) {
            unlink_lru(e);
            push_front(e);
        }
        return 1;
    }
    return 0;
}

void khdays_tile_cache_put(const void *key, size_t len, const uint32_t *src, int stride, int n)
{
    const size_t pixel_bytes = (size_t)n * n * sizeof(uint32_t);
    const size_t bytes = pixel_bytes + len + sizeof(Entry);
    if (n <= 0 || bytes > limit_bytes)
        return;
    const uint32_t h = hash_of(key, len);
    for (Entry *e = table[h % BUCKETS]; e; e = e->chain)
        if (e->hash == h && e->n == n && same_key(e, key, len))
            return;
    while (head && (used + bytes > limit_bytes || count >= limit_entries))
        drop(tail);
    Entry *e = calloc(1, sizeof(*e));
    if (!e)
        return;
    e->key = malloc(len ? len : 1);
    e->pixels = malloc(pixel_bytes);
    if (!e->key || !e->pixels) {
        free(e->key);
        free(e->pixels);
        free(e);
        return;
    }
    memcpy(e->key, key, len);
    for (int y = 0; y < n; ++y)
        memcpy(e->pixels + (size_t)y * n, src + (size_t)y * stride, (size_t)n * sizeof(uint32_t));
    e->hash = h;
    e->len = len;
    e->n = n;
    e->bytes = bytes;
    e->chain = table[h % BUCKETS];
    table[h % BUCKETS] = e;
    push_front(e);
    used += bytes;
    ++count;
}

void khdays_hitch_slow_letters(const KhdaysSlowLetters *s, uint64_t total_us)
{
    static int said;
    if (total_us < 8000u || said >= 200) {
        return;
    }
    ++said;
#ifdef KHDAYS_SWITCH
    extern void log_present(const char *format, ...);
    log_present("slow letters: %.1f ms: image %.1f, tiles looked at %.1f, painted %.1f, mask and art %.1f, handed over "
                "%.1f; %dx%d, %d tiles drawn again (%d with art, %d not kept), %d letters, %d icons painted",
                total_us / 1000.0, s->image_us / 1000.0, s->check_us / 1000.0, s->paint_us / 1000.0, s->art_us / 1000.0,
                s->end_us / 1000.0, s->width, s->height, s->tiles, s->art, s->uncached, s->letters, s->buttons);
#else
    (void)s;
#endif
}
