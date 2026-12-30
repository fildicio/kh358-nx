/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gpu2d_follow: which HD pictures an engine's 2D shows that are not as its last compose read them.
 *
 * Any picture placed anywhere (hd_deko3d.c's layout) or refilled asked for a whole compose of both engines (dirty2d.h's
 * DIRTY2D_OTHER, ~23 ms for the lower screen): a line of text drawn again did. Here each picture is followed by its own
 * signature (khdays_hd_nx_sig: its entry and its fills), per engine: an element's by its record, a tile's by the maps'
 * words, so dirty2d.c finds the dots it is shown at. Pure C: tools/tests/dirty2d_test.c. Window's thread only. */
#ifndef KHDAYS_PIC_MARKS_H
#define KHDAYS_PIC_MARKS_H

#include <stdint.h>
#include <string.h>

#define KHDAYS_PIC_TILES 4096u    /* a map word names one of these (its bits 20-31 the picture + 1) */
#define KHDAYS_PIC_ELEMENTS 1024u /* write_desc takes no more */

typedef struct KhdaysPicMarks {
    uint32_t tile[KHDAYS_PIC_TILES];  /* the signature of each picture a map word named at the last compose */
    uint32_t el[KHDAYS_PIC_ELEMENTS]; /* and of each element's */
    uint32_t el_n;                    /* over KHDAYS_PIC_ELEMENTS: not kept */
} KhdaysPicMarks;

typedef uint32_t (*KhdaysPicSig)(uint32_t id);

/* One memory's maps (`pages` pages of `page_words`): every word the same as at the last compose whose picture is not is
 * made to differ in `was` (the last compose's copy), so the finder sees its unit changed. Returns the pages it did so
 * in: the caller copies them again after. Words that differ already, or of a page in `moved`, are the finder's own. */
static inline uint32_t khdays_pic_marks_tiles(const KhdaysPicMarks *m, uint32_t *was, const uint32_t *now,
                                              uint32_t pages, uint32_t page_words, KhdaysPicSig sig)
{
    uint32_t marked = 0, last = 0, last_moved = 0; /* runs of words name one picture */
    for (uint32_t n = 0; n < pages; ++n) {
        for (uint32_t k = n * page_words; k < (n + 1u) * page_words; ++k) {
            const uint32_t id1 = now[k] >> 20;
            if (id1 == 0u || was[k] != now[k]) {
                continue;
            }
            if (id1 != last) {
                last = id1;
                last_moved = m->tile[id1 - 1u] != sig(id1 - 1u);
            }
            if (last_moved) {
                was[k] = ~now[k];
                marked |= 1u << n;
            }
        }
    }
    return marked;
}

/* The pictures one memory's maps name, kept for the next compose. */
static inline void khdays_pic_marks_keep(KhdaysPicMarks *m, const uint32_t *now, uint32_t words, KhdaysPicSig sig)
{
    uint32_t last = 0;
    for (uint32_t k = 0; k < words; ++k) {
        const uint32_t id1 = now[k] >> 20;
        if (id1 != 0u && id1 != last) {
            last = id1;
            m->tile[id1 - 1u] = sig(id1 - 1u);
        }
    }
}

#endif
