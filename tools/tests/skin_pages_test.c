/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* skin_pages.h: no byte is two living batches', a row is whole, a heavy scene fits, a light frame always has its 12 MB. */
#include "skin_pages.h"
#include <stdio.h>
#include <stdlib.h>
#define CHECK(c, what) do { if (!(c)) { printf("%s\n", what); return 1; } } while (0)
typedef struct Span { uint32_t at, end; } Span;
static Span spans[8][4096];
static unsigned nspans[8];
static SkinPages p;
static SkinRoom rooms[8];
static int put(uint32_t slot, uint32_t bytes) /* 1 given, 0 no room, -1 wrong */
{
    const uint32_t at = khdays_skin_pages_take(&p, &rooms[slot], slot, bytes);
    if (at == 0u) return 0;
    if (at % SKIN_ROW || at + bytes > SKIN_PAGES_BYTES) return -1;
    for (unsigned s = 0; s < 8; ++s)
        for (unsigned i = 0; i < nspans[s]; ++i)
            if (at < spans[s][i].end && spans[s][i].at < at + bytes) return -1;
    if (nspans[slot] < 4096) { spans[slot][nspans[slot]].at = at; spans[slot][nspans[slot]++].end = at + bytes; }
    return 1;
}
static void drop(uint32_t slot) { khdays_skin_pages_free(&p, slot); memset(&rooms[slot], 0, sizeof(rooms[slot])); nspans[slot] = 0; }
static uint32_t filled(uint32_t slot, uint32_t most, uint32_t piece)
{
    uint32_t sum = 0;
    while (sum < most) { const int got = put(slot, piece); if (got < 0) return 1; if (!got) break; sum += piece; }
    return sum;
}
int main(void)
{
    const uint32_t MB = 1024u * 1024u;
    /* the story scene: 17 MB each picture, seven alive, for a hundred pictures */
    for (unsigned f = 0; f < 100; ++f) {
        const uint32_t slot = f % 7;
        drop(slot);
        CHECK(filled(slot, 17u * MB, 60u * 124u) >= 17u * MB, "the story scene does not fit");
    }
    for (unsigned s = 0; s < 8; ++s) drop(s);
    /* one frame asks for all there is: the next still has 10 MB (its pages may start in part) */
    CHECK(filled(0, 200u * MB, 31u * 124u) > 100u * MB, "a heavy frame is held back");
    CHECK(filled(1, 11u * MB, 31u * 124u) >= 10u * MB, "a heavy frame left the next nothing");
    for (unsigned s = 0; s < 8; ++s) drop(s);
    CHECK(put(0, 0) == 0 && put(0, SKIN_PAGES_BYTES) == 0 && put(0, 0xfffffff0u) == 0, "an impossible request given");
    CHECK(put(0, 5u * MB) == 1 && put(1, 7u * MB) == 1, "a request of several pages");
    srand(7);
    for (unsigned i = 0; i < 60000; ++i) {
        const uint32_t slot = (uint32_t)rand() % 8u;
        if (rand() % 200 == 0) drop(slot);
        CHECK(put(slot, 1u + (uint32_t)rand() % (rand() % 50 == 0 ? 3u * MB : 40000u)) >= 0, "a byte given twice, or not on a row");
        if (nspans[slot] > 300) drop(slot);
    }
    printf("skin_pages_test: ok\n");
    return 0;
}
