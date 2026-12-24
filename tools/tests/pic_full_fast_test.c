/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* pic_full_fast (PICFULL): pic_fast.h's li class routing -- the rest tiles blocked from the slim only by KOF_LOWER
 * take the slim walk's own dispatch. Checked over EVERY flag word (all 18 bits) x pieces x animated
 * x unreadable against an independent oracle written here from literals, plus: li tiles are always tiles the old
 * rules sent to the generated shader (the slim's own set never changes), the lever off routes nothing, the ab
 * turn gates it, and the guard fact agrees with the routing.
 * Built with -DPIC_FULL_FAST_SABOTAGE (3D / unnamed / piece / animated tiles in the li slice, the ab never turning)
 * this must FAIL. */
#include <stdint.h>
#include <stdio.h>

#include "pic_fast.h"

static int failures;
#define CHECK(c)                                                                  \
    do {                                                                          \
        if (!(c) && failures++ < 10)                                              \
            fprintf(stderr, "CHECK failed line %d: %s\n", __LINE__, #c);          \
        else if (!(c))                                                            \
            ;                                                                     \
    } while (0)

/* the oracle: the slim's ten bits (mirror x/y, repeat x/y, force, round, weight, see-through, dim, native fade)
 * plus KOF_LOWER (never KOF_IMAGE), spelled as literals */
#define ORACLE_OK 0x26dcdu /* 15 Dec: KOF_IMAGE (0x10000) is out again */
static int oracle_li(uint32_t placed, int animated_blocks, int unreadable, uint32_t flags)
{
    return placed == 0u && !animated_blocks && !unreadable && (flags & ~ORACLE_OK) == 0u &&
           (flags & 0x1u) != 0u;
}

int main(void)
{
    static const uint32_t placeds[] = {0u, 1u, 7u};
    uint64_t li_count = 0, checked = 0;
    CHECK(KHDAYS_PIC_LI_FLAGS == ORACLE_OK);
    for (uint32_t flags = 0; flags < (1u << KHDAYS_PIC_FLAG_BITS); ++flags) {
        for (unsigned pi = 0; pi < 3; ++pi) {
            for (int anim = 0; anim < 2; ++anim) {
                for (int slim_anim = 0; slim_anim < 2; ++slim_anim) {
                    for (int unread = 0; unread < 2; ++unread) {
                        const uint32_t placed = placeds[pi];
                        const int animated_blocks = anim && !slim_anim;
                        /* the old routing: the tile's flagged fact as split_tiles derives it */
                        const int flagged = khdays_pic_rest_flagged(flags) || unread;
                        const int old_full = khdays_pic_rest_full_anim(placed, anim, flagged, slim_anim);
                        const int li = khdays_pic_li_tile(1, placed, animated_blocks, unread, flags);
                        const int off = khdays_pic_li_tile(0, placed, animated_blocks, unread, flags);
                        ++checked;
                        CHECK(li == oracle_li(placed, animated_blocks, unread, flags));
                        CHECK(off == 0);
                        if (li) {
                            ++li_count;
                            CHECK(old_full == 1);                /* carved out of the generated's set */
                            CHECK(khdays_pic_li_needs_full(placed, animated_blocks, unread, flags) == 0);
                        }
                        if ((flags & 0x10000u) != 0u)
                            CHECK(li == 0); /* a tile holding an HD image is never li (15 Dec hardware) */
                        if (!old_full)
                            CHECK(li == 0); /* the slim's own tiles are never li (so never move) */
                        if (placed != 0u || (flags & ~ORACLE_OK) != 0u)
                            CHECK(li == 0 && khdays_pic_li_needs_full(placed, animated_blocks, unread, flags) == 1);
                    }
                }
            }
        }
    }
    /* the lever: off never, on needs the slim in play, ab follows the turn */
    CHECK(khdays_pic_full_fast_active(0, 1, 1) == 0);
    CHECK(khdays_pic_full_fast_active(1, 0, 1) == 1);
    CHECK(khdays_pic_full_fast_active(1, 0, 0) == 0);
    CHECK(khdays_pic_full_fast_active(2, 1, 1) == 1);
    CHECK(khdays_pic_full_fast_active(2, 0, 1) == 0);
    CHECK(khdays_pic_full_fast_active(2, 1, 0) == 0);
    /* the ab label names the window that just ran (the turn after the flip is the other one) */
    CHECK(khdays_pic_fast_ab_says(1)[1] == 'f' && khdays_pic_fast_ab_says(0)[1] == 'n');
    printf("pic_full_fast routing: %llu combinations, %llu li\n", (unsigned long long)checked,
           (unsigned long long)li_count);
    if (failures != 0) {
        fprintf(stderr, "FAIL: %d checks\n", failures);
        return 1;
    }
    printf("PASS: li class = piece-free, static, only slim bits + lower, never an image (all flag words)\n");
    return 0;
}
