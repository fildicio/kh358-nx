/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* skin_list.h: random meshes with random triangles left out. The kernel is stood in for by "row r of a request holds the
 * corner its index list names"; the draw's walk (models.cpp's, runs and all) must reach the same corners, in the same order
 * and the same ordinal places, from the kept triangles' rows as from the whole mesh's. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../port/host/switch/skin_list.h"
#define MOST 700
static uint32_t indices[MOST * 3], list[MOST * 3 + 3];
static unsigned char out[MOST], none[MOST];
typedef struct { uint32_t corner[MOST * 3], place[MOST], n; } Drawn;

/* the draw: runs of triangles whose rows follow one another, broken where one has no place (none) or no record (out) */
static int walk(Drawn *d, const uint32_t *asked, uint32_t rows, int listed, uint32_t triangles)
{
    int32_t next = 0, from = -1, run = 0;
    uint32_t place = 0, at_place = 0;
    d->n = 0;
    for (uint32_t t = 0; t <= triangles; ++t) {
        const int end = t == triangles;
        const int left = !end && out[t] != 0;
        const int32_t row = end ? 0 : khdays_skin_list_row(listed, left, (int32_t)t, &next);
        if (end || none[t] || left) {
            for (int32_t k = 0; k < run; ++k) {
                for (int32_t c = 0; c < 3; ++c) {
                    if ((uint32_t)(from + k * 3 + c) >= rows) return 0;
                    d->corner[d->n * 3 + (uint32_t)c] = asked[from + k * 3 + c];
                }
                d->place[d->n++] = at_place + (uint32_t)k;
            }
            run = 0;
            place += !end && !none[t]; /* khdays_g3d_mod_skip */
            continue;
        }
        if (run == 0) { from = row; at_place = place; }
        ++run;
        ++place;
    }
    return 1;
}

int main(void)
{
    static Drawn whole, kept;
    srand(1230);
    for (int round = 0; round < 20000; ++round) {
        const uint32_t n = 1u + (uint32_t)rand() % MOST;
        const int cut = rand() % 101, gone = rand() % 30;
        uint32_t want = 0;
        for (uint32_t t = 0; t < n; ++t) {
            out[t] = rand() % 100 < cut;
            none[t] = rand() % 100 < gone;
            want += !out[t];
            for (int c = 0; c < 3; ++c) indices[t * 3 + (uint32_t)c] = (uint32_t)rand();
        }
        list[want * 3] = 0xfeedu;
        if (khdays_skin_list(list, want, indices, out, n) != want || list[want * 3] != 0xfeedu) {
            printf("the count or the end is wrong\n");
            return 1;
        }
        if (!walk(&whole, indices, n * 3, 0, n) || !walk(&kept, list, want * 3, 1, n) || whole.n != kept.n ||
            memcmp(whole.corner, kept.corner, whole.n * 12u) != 0 || memcmp(whole.place, kept.place, whole.n * 4u) != 0) {
            printf("round %d: the kept rows draw something else\n", round);
            return 1;
        }
        if (want > 1) { /* never past what it is given */
            list[(want - 1) * 3] = 0xfeedu;
            if (khdays_skin_list(list, want - 1, indices, out, n) != want || list[(want - 1) * 3] != 0xfeedu) {
                printf("written past its room\n");
                return 1;
            }
        }
    }
    return 0;
}
