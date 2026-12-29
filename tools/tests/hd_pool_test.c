/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* hd_pool.h's rule (hd_pool_smart): a full HD block is emptied only when a picture the frame draws has no
 * room, and not again for QUIET syncs after an emptying that still left one without. The 15 Dec session's
 * case: pictures nothing draws had no room at every sync and the block was emptied and refilled every sync
 * (200 ms of copying). tools/tests/hd_pool_test.sh builds it plain (must PASS) and with
 * -DHD_POOL_SABOTAGE_EVERY / -DHD_POOL_SABOTAGE_NOQUIET / _NEWEST / _NOPROTECT (each must FAIL). */
#include <stdio.h>
#include <string.h>

#include "hd_pool.h"

static int failures;
#define CHECK(c)                                                                            \
    do {                                                                                    \
        if (!(c)) {                                                                         \
            if (failures < 20) fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            ++failures;                                                                     \
        }                                                                                   \
    } while (0)

static int freed_odd(unsigned id)
{
    return (id & 1u) != 0u;
}

int main(void)
{
    KhdaysHdPool s = {0};
    unsigned sync, empties = 0;
    /* everything fits: never */
    CHECK(!khdays_hd_pool_empty_now(&s, 1, 0, 0));
    /* the session: 40 pictures kept with no room, none drawn: 1000 syncs, no emptying */
    for (sync = 1; sync <= 1000; ++sync) empties += khdays_hd_pool_empty_now(&s, sync, 40, 0);
    CHECK(empties == 0);
    /* a drawn picture has no room: empty at once; the refill placed it (still 0): empty again when it recurs */
    CHECK(khdays_hd_pool_empty_now(&s, 1001, 40, 1));
    khdays_hd_pool_emptied(&s, 1001, 0);
    CHECK(khdays_hd_pool_empty_now(&s, 1002, 40, 1));
    /* the refill could not place it (the block is too small): quiet for 30 syncs, then again */
    khdays_hd_pool_emptied(&s, 1002, 1);
    empties = 0;
    for (sync = 1003; sync < 1002 + KHDAYS_HD_POOL_QUIET_SYNCS; ++sync) empties += khdays_hd_pool_empty_now(&s, sync, 40, 1);
    CHECK(empties == 0);
    CHECK(khdays_hd_pool_empty_now(&s, 1002 + KHDAYS_HD_POOL_QUIET_SYNCS, 40, 1));

    /* hd_pool_lru: holes. A span freed and taken again, neighbours joined, the tail given back */
    {
        KhdaysHdHoles h;
        unsigned end = 1000, at = 0;
        khdays_hd_holes_reset(&h);
        CHECK(khdays_hd_holes_release(&h, 100, 50, &end) && h.n == 1);
        CHECK(khdays_hd_holes_release(&h, 200, 50, &end) && h.n == 2);
        CHECK(khdays_hd_holes_release(&h, 150, 50, &end) && h.n == 1 && h.at[0] == 100 && h.len[0] == 150);
        CHECK(!khdays_hd_holes_take(&h, 151, &at)); /* no hole holds it */
        CHECK(khdays_hd_holes_take(&h, 40, &at) && at == 100 && h.at[0] == 140 && h.len[0] == 110);
        CHECK(khdays_hd_holes_release(&h, 950, 50, &end) && end == 950 && h.n == 1); /* the tail's: end lowered */
        CHECK(khdays_hd_holes_release(&h, 940, 10, &end) && end == 940);
        CHECK(khdays_hd_holes_take(&h, 110, &at) && at == 140 && h.n == 0);
    }
    /* hd_pool_lru: the victims. 6 pictures of 100 words, drawn at frames 1, 5, 9, 10, 0 (never), 3; now = 11 */
    {
        const unsigned stamp[6] = {1, 5, 9, 10, 0, 3}, words[6] = {100, 100, 100, 100, 100, 100};
        unsigned out[6], oldest = 0;
        unsigned long long freed = 0;
        unsigned n = khdays_hd_lru_pick(stamp, words, 6, 11, 250, out, 6, &freed, &oldest);
        /* the never drawn one (age 11) first, then frame 1 (age 10), then frame 3 (age 8): 300 words */
        CHECK(n == 3 && out[0] == 4 && out[1] == 0 && out[2] == 5 && freed == 300 && oldest == 11);
        /* never the current or the previous frame's (10, and 11 itself): ask for everything */
        n = khdays_hd_lru_pick(stamp, words, 6, 11, 10000, out, 6, &freed, &oldest);
        CHECK(n == 5 && freed == 500); /* 4 of the 6 are old enough... stamp 10 (age 1) stays */
        {
            unsigned k, protected_hit = 0;
            for (k = 0; k < n; ++k) protected_hit += out[k] == 3;
            CHECK(protected_hit == 0);
        }
        /* only the placed ones (words != 0) */
        {
            const unsigned w2[6] = {0, 100, 0, 100, 0, 0};
            n = khdays_hd_lru_pick(stamp, w2, 6, 11, 10000, out, 6, &freed, &oldest);
            CHECK(n == 1 && out[0] == 1 && freed == 100 && oldest == 6);
        }
        /* nothing old: nothing evicted */
        {
            const unsigned s3[2] = {11, 10}, w3[2] = {100, 100};
            n = khdays_hd_lru_pick(s3, w3, 2, 11, 100, out, 6, &freed, &oldest);
            CHECK(n == 0 && freed == 0);
        }
    }
    /* hd_pool_ahead: only while less than an eighth is free, holes counted */
    {
        KhdaysHdHoles h;
        unsigned end = 900;
        khdays_hd_holes_reset(&h);
        CHECK(khdays_hd_ahead_wanted(&h, 900, 1000));
        CHECK(!khdays_hd_ahead_wanted(&h, 875, 1000));
        CHECK(khdays_hd_holes_release(&h, 100, 25, &end) && !khdays_hd_ahead_wanted(&h, 900, 1000));
    }
    /* the 3D's, placed, undrawn for 20 s; the oldest first, one still in memory as if twice as old */
    {
        const unsigned now = 10000;
        /*                      freed: no     yes   no    yes   no    yes   no    yes */
        const unsigned stamp[8] = {9500, 1000, 9000, 9000, 8000, 0, 5000, 9999};
        const unsigned spans[8] = {10, 10, 10, 10, 10, 0, 10, 10};
        unsigned char is3d[8] = {1, 1, 1, 1, 1, 1, 1, 1};
        unsigned out[KHDAYS_HD_AHEAD_MOST];
        CHECK(khdays_hd_ahead_pick(stamp, spans, is3d, freed_odd, 8, now, out) == 5);
        CHECK(out[0] == 6 && out[1] == 1 && out[2] == 4 && out[3] == 2 && out[4] == 3); /* 10000 9000 4000 2000 1000 */
        is3d[6] = is3d[1] = is3d[4] = 0;
        CHECK(khdays_hd_ahead_pick(stamp, spans, is3d, freed_odd, 8, now, out) == 2 && out[0] == 2 && out[1] == 3);
        is3d[2] = is3d[3] = 0; /* 0 and 7 are young */
        CHECK(khdays_hd_ahead_pick(stamp, spans, is3d, freed_odd, 8, now, out) == 0);
    }
    /* more than it takes at once: the oldest of them */
    {
        static unsigned stamp[200], spans[200], out[KHDAYS_HD_AHEAD_MOST];
        static unsigned char is3d[200];
        for (unsigned id = 0; id < 200u; ++id) {
            stamp[id] = (id * 73u) % 200u * 2u;
            spans[id] = 10u;
            is3d[id] = 1;
        }
        const unsigned n = khdays_hd_ahead_pick(stamp, spans, is3d, freed_odd, 200, 100000, out);
        CHECK(n == KHDAYS_HD_AHEAD_MOST);
        for (unsigned k = 0; k < n; ++k) { /* the even ids, by stamp: the k-th oldest */
            unsigned older = 0;
            for (unsigned id = 0; id < 200u; id += 2u) {
                older += stamp[id] < stamp[out[k]];
            }
            CHECK((out[k] & 1u) == 0u && older == k);
        }
    }
    if (failures) {
        fprintf(stderr, "hd_pool_test: %d FAILED\n", failures);
        return 1;
    }
    printf("hd_pool_test: PASS\n");
    return 0;
}
