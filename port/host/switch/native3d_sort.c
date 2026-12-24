/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* native3d_sort.h's helpers (the header says what each is). Plain C, no deko3d: the host's
 * tools/tests/native3d_sort_test.c compiles this file too, so the sort it proves is the sort the
 * Switch runs. */
#include "native3d_sort.h"

int khdays_native3d_draw_sortable(const Draw *d)
{
#ifdef KHDAYS_SORT_SABOTAGE
    /* the test's deliberate sabotage, never defined in the Switch's build: a translucent draw (the
     * plain kind, STENCIL_SAME_ID) sorted among the opaque ones -- its colour depends on what lies
     * under it, so tools/tests/native3d_sort_test.c's picture test must FAIL with this on */
    if (d->key >= 0 && !d->skinned && ((d->key >> 3) & 7) == STENCIL_SAME_ID) {
        return 1;
    }
#endif
    return d->key >= 0 && !d->skinned && (d->key & 3) == DEPTH_LESS && ((d->key >> 2) & 1) != 0 &&
           ((d->key >> 3) & 7) == STENCIL_OPAQUE && ((d->key >> 12) & 15) == EFFECT_NONE &&
           (d->key & KEY_BLENDS) == 0;
}

int khdays_native3d_sort_front_to_back(Draw *list, int count)
{
    int moved = 0;
    for (int i = 0; i < count;) {
        int j;
        if (!khdays_native3d_draw_sortable(&list[i])) {
            ++i;
            continue;
        }
        j = i + 1;
        while (j < count && khdays_native3d_draw_sortable(&list[j])) {
            ++j;
        }
        /* the draws i..j-1 are all of the sortable kind: an insertion sort by zmin, stable (a NaN's
         * comparisons are false, so a draw whose depth was not read stays where it is) */
        for (int a = i + 1; a < j; ++a) {
            const Draw keep = list[a];
            int b = a - 1;
            while (b >= i && list[b].zmin > keep.zmin) {
                list[b + 1] = list[b];
                --b;
            }
            list[b + 1] = keep;
        }
        if (j - i > 1) {
            moved += j - i; /* the stretch's draws, each now at its nearest-first place */
        }
        i = j;
    }
    return moved;
}
