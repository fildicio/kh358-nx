/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
#ifndef KHDAYS_SKIN_PAGES_H
#define KHDAYS_SKIN_PAGES_H
/* The skin output's room given to the frames' batches (skin_deko3d.c) in pages. It was eight fixed slices of 12 MB: a story
 * scene with the HD Organization in an HD room asked for more (30 Dec, frames 126398-126411), a quarter of its pieces were
 * skinned by the CPU (frames of 80-187 ms) and their polygons took 161 MB of memory for good, while the other slices held
 * next to nothing. A batch takes the pages it fills, side by side for one request; no page is ever two batches'. The last
 * KEPT pages go only to a batch with few of its own, so that a heavy frame cannot leave the next with nothing.
 * Pure C: tools/tests/skin_pages_test.c. */
#include <stdint.h>
#include <string.h>

#define SKIN_PAGES 72u       /* 144 MB */
#define SKIN_PAGES_FEW 6u    /* 12 MB: what every batch had */
#define SKIN_PAGES_KEPT 6u
#define SKIN_ROW 40u         /* SKIN_CLIP_BYTES: a page is whole rows (the draws name a place by its row) */
#define SKIN_PAGE_BYTES ((2u * 1024u * 1024u / SKIN_ROW) * SKIN_ROW)
#define SKIN_PAGES_BYTES (SKIN_PAGES * SKIN_PAGE_BYTES)

typedef struct SkinPages {
    uint8_t owner[SKIN_PAGES]; /* the batch's slot + 1, 0 free */
} SkinPages;

typedef struct SkinRoom { /* a batch's: zeroed when it starts */
    uint32_t at, end;     /* the free bytes of its last run */
    uint32_t pages;
} SkinRoom;

/* `bytes` for batch `slot`, on a whole row. Returns the byte, 0 when there is no room (byte 0 is never given: a request's row
 * 0 says it was not taken). */
static inline uint32_t khdays_skin_pages_take(SkinPages *p, SkinRoom *r, uint32_t slot, uint32_t bytes)
{
    const uint32_t mine = slot + 1u;
    uint32_t at = r->at, want, i, n, free_pages = 0u, first = SKIN_PAGES;
    if (bytes == 0u || bytes > SKIN_PAGES_BYTES - SKIN_ROW) {
        return 0u;
    }
    bytes = (bytes + SKIN_ROW - 1u) / SKIN_ROW * SKIN_ROW;
    if (r->end - at >= bytes) {
        r->at = at + bytes;
        return at;
    }
    for (i = 0; i < SKIN_PAGES; ++i) {
        free_pages += p->owner[i] == 0u;
    }
    /* the run made longer, when the pages after it are free */
    if (r->end != 0u) {
        want = (bytes - (r->end - at) + SKIN_PAGE_BYTES - 1u) / SKIN_PAGE_BYTES;
        i = r->end / SKIN_PAGE_BYTES;
        for (n = 0; n < want && i + n < SKIN_PAGES && p->owner[i + n] == 0u; ++n) {
        }
        if (n == want) {
            first = i;
        }
    }
    if (first == SKIN_PAGES) { /* else the first run of free pages long enough */
        for (i = 0; i < SKIN_PAGES && first == SKIN_PAGES; ++i) {
            const uint32_t skip = i == 0u ? SKIN_ROW : 0u;
            want = (bytes + skip + SKIN_PAGE_BYTES - 1u) / SKIN_PAGE_BYTES;
            for (n = 0; n < want && i + n < SKIN_PAGES && p->owner[i + n] == 0u; ++n) {
            }
            if (n == want) {
                first = i;
                at = i * SKIN_PAGE_BYTES + skip;
            }
        }
        if (first == SKIN_PAGES) {
            return 0u;
        }
    }
    if (r->pages + want > SKIN_PAGES_FEW && free_pages < want + SKIN_PAGES_KEPT) {
        return 0u;
    }
    memset(p->owner + first, (int)mine, want);
    r->pages += want;
    r->end = (first + want) * SKIN_PAGE_BYTES;
    r->at = at + bytes;
    return at;
}

static inline void khdays_skin_pages_free(SkinPages *p, uint32_t slot)
{
    uint32_t i;
    for (i = 0; i < SKIN_PAGES; ++i) {
        if (p->owner[i] == slot + 1u) {
            p->owner[i] = 0u;
        }
    }
}
#endif
