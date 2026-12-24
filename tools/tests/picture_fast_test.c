/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* picture_fast's host test: pic_tilebox.h's tile boxes and "ground only" class (the one truth
 * onescreen_deko3d.c's bin_tiles and split_tiles use). Over random shape and piece layouts it checks that
 * no tile any shape or piece reaches -- a texel centre inside the shape's destination rectangle (any column
 * for a repeating shape), the piece's rectangle -- is ever classed "ground only" (which the picture's cheap
 * accounting and a future 3D-only path rely on), and that the class is not vacuous (plenty of tiles are
 * ground only). The -DPIC_TILEBOX_SABOTAGE build (the boxes' last tile left out, one-shape tiles taken for
 * ground only) must FAIL. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../port/host/switch/pic_tilebox.h"

#define ROWS 24 /* 192 / 8 */

static uint32_t rnd_state = 20261214u;
static uint32_t rnd(void)
{
    rnd_state ^= rnd_state << 13;
    rnd_state ^= rnd_state >> 17;
    rnd_state ^= rnd_state << 5;
    return rnd_state;
}
static float frand(float lo, float hi)
{
    return lo + (hi - lo) * (float)(rnd() & 0xffffffu) / 16777215.0f;
}

static uint32_t shapes_at[2][96 * ROWS]; /* [0] shapes binned per tile, [1] pieces */

static int box_nonempty(int x0, int x1, int y0, int y1)
{
    return x1 >= x0 && y1 >= y0;
}

static void add_box(int k, int tiles_x, int x0, int x1, int y0, int y1)
{
    if (!box_nonempty(x0, x1, y0, y1)) {
        return;
    }
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            ++shapes_at[k][y * tiles_x + x];
        }
    }
}

int main(void)
{
    const float margin = 1.0f / 64.0f;
    uint64_t checked = 0, ground = 0, tiles_all = 0;
    int fail = 0;
    for (int trial = 0; trial < 600 && !fail; ++trial) {
        const int tiles_x = 1 + (int)(rnd() % 96u);
        const int n = 1 + (int)(rnd() % 5u);
        const int shapes = (int)(rnd() % 13u), pieces = (int)(rnd() % 7u);
        const float width = (float)(tiles_x * KHDAYS_PIC_BIN);
        const float bs = frand(0.4f, 3.0f), bx = frand(-40.0f, 40.0f), by = frand(-40.0f, 40.0f);
        uint32_t words[12][KO_WORDS];
        float prect[6][4];
        memset(shapes_at, 0, sizeof(shapes_at));
        for (int i = 0; i < shapes; ++i) {
            float d[4];
            memset(words[i], 0, sizeof(words[i]));
            d[0] = frand(-20.0f, width + 10.0f);
            d[1] = frand(-20.0f, 192.0f + 10.0f);
            d[2] = d[0] + (rnd() % 4u == 0u ? 0.0f : frand(0.0f, 70.0f));
            d[3] = d[1] + (rnd() % 4u == 0u ? 0.0f : frand(0.0f, 70.0f));
            memcpy(words[i] + KO_DST_X1, d, sizeof(d));
            words[i][KO_FLAGS] = (rnd() % 6u == 0u ? KOF_REPEAT_X : 0u) | (rnd() % 6u == 0u ? KOF_REPEAT_Y : 0u) |
                                 (rnd() % 3u == 0u ? KOF_LOWER : 0u);
            int x0, x1, y0, y1;
            khdays_pic_shape_box(words[i], tiles_x, ROWS, margin, &x0, &x1, &y0, &y1);
            add_box(0, tiles_x, x0, x1, y0, y1);
        }
        for (int i = 0; i < pieces; ++i) {
            const float x = frand(-20.0f, width * 2.0f), y = frand(-20.0f, 300.0f);
            prect[i][0] = x;
            prect[i][1] = y;
            prect[i][2] = x + frand(0.0f, 90.0f);
            prect[i][3] = y + frand(0.0f, 90.0f);
            int x0, x1, y0, y1;
            khdays_pic_piece_box(prect[i], bs, bx, by, (float)n, tiles_x, ROWS, margin, &x0, &x1, &y0, &y1);
            add_box(1, tiles_x, x0, x1, y0, y1);
        }
        /* every texel of the picture: the shape or piece that reaches it must have made its tile not ground only */
        const int tex_w = tiles_x * KHDAYS_PIC_BIN * n, tex_h = ROWS * KHDAYS_PIC_BIN * n;
        for (int j = 0; j < tex_h && !fail; ++j) {
            const float py = ((float)j + 0.5f) / (float)n;
            for (int i = 0; i < tex_w; ++i) {
                const float px = ((float)i + 0.5f) / (float)n;
                const int t = (j / (KHDAYS_PIC_BIN * n)) * tiles_x + i / (KHDAYS_PIC_BIN * n);
                int reached = 0;
                for (int k = 0; k < shapes && !reached; ++k) {
                    float d[4];
                    memcpy(d, words[k] + KO_DST_X1, sizeof(d));
                    /* onescreen.h's test: inside the rectangle, or any column/row of a repeating shape */
                    const int in_x = (px >= d[0] && px <= d[2]) || (words[k][KO_FLAGS] & KOF_REPEAT_X) != 0u;
                    const int in_y = (py >= d[1] && py <= d[3]) || (words[k][KO_FLAGS] & KOF_REPEAT_Y) != 0u;
                    reached = in_x && in_y;
                }
                for (int k = 0; k < pieces && !reached; ++k) {
                    const float lo_x = (prect[k][0] * bs + bx) / (float)n, hi_x = (prect[k][2] * bs + bx) / (float)n;
                    const float lo_y = (prect[k][1] * bs + by) / (float)n, hi_y = (prect[k][3] * bs + by) / (float)n;
                    reached = px >= lo_x && px <= hi_x && py >= lo_y && py <= hi_y;
                }
                if (reached) {
                    ++checked;
                    if (khdays_pic_ground_only(shapes_at[0][t], shapes_at[1][t])) {
                        printf("picture_fast_test: FAIL trial %d: a texel (%d,%d) at scale %d is reached by a shape or "
                               "piece but its tile %d is ground only\n", trial, i, j, n, t);
                        fail = 1;
                        break;
                    }
                }
            }
        }
        for (int t = 0; t < tiles_x * ROWS; ++t) {
            ++tiles_all;
            ground += khdays_pic_ground_only(shapes_at[0][t], shapes_at[1][t]) != 0;
        }
    }
    if (!fail && (checked < 1000000u || ground * 10u < tiles_all)) {
        printf("picture_fast_test: FAIL the test is vacuous (%llu texels reached, %llu of %llu tiles ground only)\n",
               (unsigned long long)checked, (unsigned long long)ground, (unsigned long long)tiles_all);
        fail = 1;
    }
    if (!fail) {
        printf("picture_fast_test: PASS (%llu reached texels all in tiles not ground only; %llu of %llu tiles ground only)\n",
               (unsigned long long)checked, (unsigned long long)ground, (unsigned long long)tiles_all);
    }
    return fail;
}
