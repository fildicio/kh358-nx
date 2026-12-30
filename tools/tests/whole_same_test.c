/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* whole_same.h: a screen is kept only when nothing its drawing reads changed, and the other engine's changes leave it. */
#include "whole_same.h"
#include <stdio.h>
static uint32_t versions[8] = {1, 1, 1, 1, 1, 1, 1, 1}, there[8] = {1, 1, 1, 1, 1, 1, 1, 1};
static uint32_t version(uint32_t image, uint32_t *t) { *t = there[image]; return versions[image]; }
static KhdaysWholeKey keys[2];
static KhdaysFramePackage *p;
static int bad;
/* after a change: which engines must be drawn; and at the frame after, none */
static void step(const char *what, int a, int b)
{
    const int want[2] = {a, b};
    for (int turn = 0; turn < 2; ++turn)
        for (int e = 0; e < 2; ++e)
            if (khdays_whole_same(&keys[e], p, e, version) != (turn || !want[e])) { printf("%s: engine %d, turn %d\n", what, e, turn); bad = 1; }
}
int main(void)
{
    static uint32_t records[2][3 * KE_WORDS];
    p = calloc(1, sizeof(*p));
    for (int e = 0; e < 2; ++e) {
        p->elements[e].records = records[e], p->elements[e].count = 2;
        for (int i = 0; i < 3; ++i) records[e][i * KE_WORDS + KE_IMAGE] = (uint32_t)(e * 3 + i);
    }
    step("the first", 1, 1);
    step("nothing", 0, 0);
    p->desc2d[0][KHDAYS_DESC_WORDS - 1] ^= 1; step("A's description", 1, 0);
    p->desc2d[1][0] ^= 1; step("B's description", 0, 1);
    p->palette2d[0x3ff] ^= 1; step("A's palette", 1, 0);
    p->palette2d[0x400] ^= 1; step("B's palette", 0, 1);
    for (int i = 0; i < KHDAYS_FRAME_2D_PAGES; ++i) {
        const int b = (i >= 48 && i < 64) || (i >= 67 && i < 70);
        ++p->mem2d_version[i]; step("a page", !b, b);
    }
    p->left_out_cells[0][5] ^= 1; step("A's cells", 1, 0);
    p->left_out_obj[1][3] ^= 1; step("B's sprites", 0, 1);
    p->layer3d[KHDAYS_FRAME_PIXELS - 1] ^= 1; step("the 3D", 1, 0);
    records[0][KE_WORDS + 1] ^= 1; step("A's second element", 1, 0);
    ++versions[4]; step("B's second picture", 0, 1);
    ++versions[5]; step("a picture not shown", 0, 0);
    there[0] = 0; step("A's first picture freed", 1, 0);
    p->elements[1].count = 3; step("B's third element", 0, 1);
    p->elements[1].count = 1; step("two fewer", 0, 1);
    p->elements[1].count = 0; step("none", 0, 1);
    keys[0].valid = keys[1].valid = 0; step("after another path", 1, 1);
    free(p), free(keys[0].elements), free(keys[1].elements);
    printf("whole_same: %s\n", bad ? "FAIL" : "every input told, none too many");
    return bad;
}
