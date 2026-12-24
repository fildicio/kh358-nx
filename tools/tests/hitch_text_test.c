/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* hitch_text's painted-tile cache (port/ui/hitch_text.c): the same key gives the same pixels back, a key that
 * differs in any one byte misses, a different tile size misses, the bounds hold (LRU), the frame tick logs. The
 * -DTILECACHE_SABOTAGE build (keys compared on their first eight bytes only) must FAIL here. */
#include "hitch_text.h"
#include <stdio.h>
#include <string.h>

/* camp.c's memo (hitch_text.c reads it) */
volatile int khdays_camp_scope_memo;
unsigned khdays_camp_scope_hits, khdays_camp_scope_misses;

static int failures;
#define CHECK(c)                                                                                                    \
    do {                                                                                                            \
        if (!(c)) {                                                                                                 \
            printf("FAIL line %d: %s\n", __LINE__, #c);                                                             \
            ++failures;                                                                                             \
        }                                                                                                           \
    } while (0)

enum { N = 16, STRIDE = 40, KEY = 96 };

static void fill(uint32_t *px, unsigned seed)
{
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x)
            px[y * STRIDE + x] = seed * 2654435761u + (unsigned)(y * N + x);
}

static int same(const uint32_t *a, const uint32_t *b)
{
    for (int y = 0; y < N; ++y)
        if (memcmp(a + y * STRIDE, b + y * STRIDE, N * sizeof(uint32_t)))
            return 0;
    return 1;
}

int main(void)
{
    unsigned char key[KEY];
    uint32_t src[N * STRIDE] = {0}, out[N * STRIDE];
    for (int i = 0; i < KEY; ++i)
        key[i] = (unsigned char)(i * 7 + 3);
    fill(src, 1);

    /* same key -> the same pixels */
    khdays_tile_cache_clear();
    memset(out, 0, sizeof(out));
    CHECK(!khdays_tile_cache_get(key, KEY, out, STRIDE, N));
    khdays_tile_cache_put(key, KEY, src, STRIDE, N);
    CHECK(khdays_tile_cache_get(key, KEY, out, STRIDE, N));
    CHECK(same(src, out));

    /* any one differing byte (every position, a bit flipped) -> a miss, and the original entry is intact */
    for (int i = 0; i < KEY; ++i) {
        unsigned char other[KEY];
        memcpy(other, key, KEY);
        other[i] ^= 0x01;
        if (khdays_tile_cache_get(other, KEY, out, STRIDE, N)) {
            printf("FAIL: a key differing at byte %d hit\n", i);
            ++failures;
        }
    }
    CHECK(!khdays_tile_cache_get(key, KEY - 1, out, STRIDE, N)); /* a shorter key */
    CHECK(!khdays_tile_cache_get(key, KEY, out, STRIDE, N / 2)); /* the same key at another tile size */
    CHECK(khdays_tile_cache_get(key, KEY, out, STRIDE, N) && same(src, out));

    /* a second key keeps its own pixels */
    unsigned char key2[KEY];
    memcpy(key2, key, KEY);
    key2[KEY - 1] ^= 0x40;
    uint32_t src2[N * STRIDE] = {0};
    fill(src2, 2);
    khdays_tile_cache_put(key2, KEY, src2, STRIDE, N);
    CHECK(khdays_tile_cache_get(key2, KEY, out, STRIDE, N) && same(src2, out));
    CHECK(khdays_tile_cache_get(key, KEY, out, STRIDE, N) && same(src, out));

    /* bounded: three entries' room; the least recently used goes first */
    khdays_tile_cache_clear();
    khdays_tile_cache_limits(1u << 20, 3);
    for (unsigned k = 0; k < 3; ++k) {
        unsigned char kk[KEY];
        memcpy(kk, key, KEY);
        kk[0] = (unsigned char)k;
        fill(src, k);
        khdays_tile_cache_put(kk, KEY, src, STRIDE, N);
    }
    unsigned char k0[KEY];
    memcpy(k0, key, KEY);
    k0[0] = 0;
    CHECK(khdays_tile_cache_get(k0, KEY, out, STRIDE, N)); /* key 0 is now the newest; key 1 the oldest */
    unsigned char k3[KEY], k1[KEY];
    memcpy(k3, key, KEY);
    k3[0] = 3;
    memcpy(k1, key, KEY);
    k1[0] = 1;
    khdays_tile_cache_put(k3, KEY, src, STRIDE, N);
    CHECK(!khdays_tile_cache_get(k1, KEY, out, STRIDE, N));
    CHECK(khdays_tile_cache_get(k0, KEY, out, STRIDE, N));
    CHECK(khdays_tile_cache_get(k3, KEY, out, STRIDE, N));

    /* bounded in bytes: a tile bigger than the limit is not kept */
    khdays_tile_cache_clear();
    khdays_tile_cache_limits(512, 100);
    khdays_tile_cache_put(key, KEY, src, STRIDE, N);
    CHECK(!khdays_tile_cache_get(key, KEY, out, STRIDE, N));
    khdays_tile_cache_limits(8u << 20, 4096);

    /* the frame tick: off, silent; on, one line per 300 frames with the counts */
    khdays_hitch_text = 1;
    khdays_hitch_count(KHT_TILE_HIT);
    for (int i = 0; i < 299; ++i)
        khdays_hitch_text_frame();
    khdays_hitch_text_frame(); /* prints the line */
    khdays_hitch_text = 0;

    if (failures) {
        printf("hitch_text_test: %d FAILED\n", failures);
        return 1;
    }
    printf("hitch_text_test: PASS\n");
    return 0;
}
