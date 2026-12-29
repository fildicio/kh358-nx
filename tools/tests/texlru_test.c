/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* texlru_test: the cap/LRU logic of hd_tex_ram_mb (port/runtime/mods/texlru.h) and a reload-after-evict model of how
 * textures.c uses it: texels freed under the cap are made again from their "file" byte for byte, never garbage. */
#include "../../port/runtime/mods/texlru.h"

#include <stdio.h>

static int failures;
#define CHECK(c)                                                                                                      \
    do {                                                                                                              \
        if (!(c)) {                                                                                                   \
            printf("FAIL line %d: %s\n", __LINE__, #c);                                                               \
            ++failures;                                                                                               \
        }                                                                                                             \
    } while (0)

/* a model of textures.c: per id a buffer (NULL when freed) read from a "file" (a pattern of the id) */
#define N 8
#define BYTES 1000u
static uint8_t *buf[N];
static KhdaysTexLru lru;
static unsigned file_reads;

static void file_read(uint32_t id, uint8_t *out)
{
    ++file_reads;
    for (uint32_t i = 0; i < BYTES; ++i) {
        out[i] = (uint8_t)(id * 31u + i);
    }
}
static void make(uint32_t id)
{
    buf[id] = (uint8_t *)malloc(BYTES);
    file_read(id, buf[id]);
    CHECK(khdays_texlru_add(&lru, id, BYTES));
}
static void trim(uint64_t cap)
{
    for (;;) {
        const int64_t v = khdays_texlru_victim(&lru, cap);
        if (v < 0) {
            break;
        }
        free(buf[v]);
        buf[v] = NULL;
        khdays_texlru_evicted(&lru, (uint32_t)v);
    }
}
static const uint8_t *need(uint32_t id, uint64_t cap) /* read_begin: reloaded when freed */
{
    if (buf[id] == NULL) {
        buf[id] = (uint8_t *)malloc(BYTES);
        file_read(id, buf[id]);
        khdays_texlru_reloaded(&lru, id);
        trim(cap);
    }
    khdays_texlru_touch(&lru, id);
    return buf[id];
}

int main(void)
{
    const uint64_t cap = 3u * BYTES;
    for (uint32_t id = 0; id < 6; ++id) {
        make(id);
    }
    /* nothing may go before the GPU has it */
    trim(cap);
    CHECK(lru.resident_bytes == 6u * BYTES && lru.evicted_n == 0);
    for (uint32_t id = 0; id < 6; ++id) {
        khdays_texlru_release_ok(&lru, id);
    }
    khdays_texlru_touch(&lru, 0); /* 0 was needed last: 1,2,3 are the least recent, so they go */
    trim(cap);
    CHECK(lru.resident_bytes == cap);
    CHECK(buf[1] == NULL && buf[2] == NULL && buf[3] == NULL);
    CHECK(buf[0] != NULL && buf[4] != NULL && buf[5] != NULL);
    CHECK(lru.evicted_n == 3 && lru.evicted_bytes == 3u * BYTES);
    /* no cap: nothing goes */
    CHECK(khdays_texlru_victim(&lru, 0) < 0);
    /* reload after evict: the same bytes the first read made, and the cap holds again */
    {
        uint8_t want[BYTES];
        const uint8_t *got;
        const unsigned reads = file_reads;
        file_read(2, want);
        got = need(2, cap);
        CHECK(got != NULL && memcmp(got, want, BYTES) == 0);
        CHECK(file_reads == reads + 2); /* the check's own read and the reload's */
        CHECK(lru.reloaded_n == 1);
        CHECK(lru.resident_bytes == cap); /* another one went to make room */
        CHECK(buf[2] != NULL && buf[4] == NULL && buf[0] != NULL && buf[5] != NULL); /* 4: needed longest ago */
    }
    /* one read again is not freed before it has been placed, whatever else is kept (it would be read every frame) */
    CHECK(khdays_texlru_victim(&lru, 1u) != 2);
    khdays_texlru_release_ok(&lru, 2);
    khdays_texlru_release_ok(&lru, 0);
    khdays_texlru_release_ok(&lru, 5);
    {
        const uint8_t *again = need(1, 1u); /* a cap smaller than one: all the others go, this one stays */
        CHECK(again != NULL && buf[1] == again && buf[0] == NULL && buf[2] == NULL && buf[5] == NULL);
        trim(1u);
        CHECK(buf[1] == again);
    }
    /* one that is never placed goes all the same, once enough others were used since */
    CHECK(need(3, 0) != NULL);
    /* little memory left: low under 300 MB, and only over 450 is it past */
    CHECK(!khdays_texlru_low(0, 390ull << 20) && khdays_texlru_low(0, 299ull << 20));
    CHECK(khdays_texlru_low(1, 400ull << 20) && !khdays_texlru_low(1, 451ull << 20));
    khdays_texlru_release_ok(&lru, 3);
    for (unsigned k = 0; k < KHDAYS_TEXLRU_FRESH; ++k) {
        khdays_texlru_touch(&lru, 3);
    }
    trim(1u);
    CHECK(buf[1] == NULL);
    for (uint32_t id = 0; id < 6; ++id) {
        free(buf[id]);
    }
    free(lru.s);
    /* the small ones stay while they hold no more than half of the cap, however long ago they were needed */
    {
        KhdaysTexLru l = {0};
        const uint64_t small = KHDAYS_TEXLRU_SMALL, large = 4u * KHDAYS_TEXLRU_SMALL;
        for (uint32_t id = 0; id < 8u; ++id) { /* 0-3 small and oldest, 4-7 big */
            CHECK(khdays_texlru_add(&l, id, id < 4u ? small : large));
            khdays_texlru_release_ok(&l, id);
        }
        CHECK(khdays_texlru_victim(&l, 8u * small) == 4);
        CHECK(khdays_texlru_victim(&l, 7u * small) == 0); /* over half of the cap: the oldest of all */
        khdays_texlru_touch(&l, 4);
        CHECK(khdays_texlru_victim(&l, 8u * small) == 5);
        for (uint32_t id = 4; id < 8u; ++id) {
            khdays_texlru_evicted(&l, id);
        }
        CHECK(khdays_texlru_victim(&l, 3u * small) == 0 && khdays_texlru_victim(&l, 4u * small) < 0);
        free(l.s);
    }
    /* what the GPU no longer holds goes last, however old; the small-ones rule holds among those it does */
    {
        KhdaysTexLru l = {0};
        for (uint32_t id = 0; id < 4u; ++id) {
            CHECK(khdays_texlru_add(&l, id, 1000u));
            khdays_texlru_release_ok(&l, id);
        }
        khdays_texlru_card_lost(&l, 0);
        khdays_texlru_card_lost(&l, 1);
        khdays_texlru_card_lost(&l, 99); /* not known: nothing */
        CHECK(khdays_texlru_victim(&l, 1u) == 2);
        khdays_texlru_evicted(&l, 2);
        CHECK(khdays_texlru_victim(&l, 1u) == 3);
        khdays_texlru_evicted(&l, 3);
        CHECK(khdays_texlru_victim(&l, 1u) == 0); /* the cap still holds */
        khdays_texlru_release_ok(&l, 0);          /* back on the GPU, 1 is not */
        khdays_texlru_touch(&l, 0);
        CHECK(khdays_texlru_victim(&l, 1u) == 0);
        free(l.s);
    }
    if (failures != 0) {
        return 1;
    }
    printf("texlru_test: PASS\n");
    return 0;
}
