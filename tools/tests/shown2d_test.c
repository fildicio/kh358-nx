/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gpu2d_shown's proof (port/host/switch/shown2d.c): the tile set engine B is composed over must hold every DS
 * dot the one-screen pass reads of it, and never be empty while a shape reads engine B. The reference below
 * replays onescreen.h's ko_pixel source arithmetic (destination -> fx/fy, repeat wrap, mirror, the taps'
 * footprint, KO_SOURCE's clamp to the screen) over many output texels of random shape layouts, and takes a
 * dot's 3 x 3 neighbourhood as read (a bilinear read's margin). Also: the rects are non-overlapping, on the
 * tiles' grid and cover exactly the tiles (a bounding box only when over the room, then a superset), the
 * subset rule, and shapes that read no screen (3D, image) or the other engine add nothing.
 * Out: -DSHOWN2D_SABOTAGE (shown2d.c: the margin's edge tiles left out) must FAIL this test.
 *     tools/tests/shown2d_test.sh builds both and the ab-gate greps. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../port/gfx/onescreen.h"
#include "../../port/host/switch/shown2d.h"

static uint32_t rnd_state = 987654321u;
static uint32_t rnd(void)
{
    rnd_state ^= rnd_state << 13;
    rnd_state ^= rnd_state >> 17;
    rnd_state ^= rnd_state << 5;
    return rnd_state;
}
static uint32_t rn(uint32_t n)
{
    return rnd() % n;
}
static float rf(float lo, float hi)
{
    return lo + (hi - lo) * (float)(rnd() & 0xffffu) / 65535.0f;
}

static int fails;
#define CHECK(cond, ...)               \
    do {                               \
        if (!(cond)) {                 \
            ++fails;                   \
            if (fails < 12) {          \
                printf("FAIL: ");      \
                printf(__VA_ARGS__);   \
                printf("\n");          \
            }                          \
        }                              \
    } while (0)

static void put(uint32_t *w, int word, float v)
{
    memcpy(&w[word], &v, 4);
}

static uint32_t taps(float s)
{
    return s > 0.0f && s < 1.0f ? (uint32_t)(1.0f / s + 0.999f) : 1u;
}

/* every dot the pass reads of one shape, marked (with the 3 x 3 margin) into `read` */
static void reference(const uint32_t *w, float texel, uint8_t read[192][256])
{
    float src_x, src_y, sw, sh, x1, y1, x2, y2, sx, sy;
    const uint32_t flags = w[KO_FLAGS];
    memcpy(&src_x, &w[KO_SRC_X], 4);
    memcpy(&src_y, &w[KO_SRC_Y], 4);
    memcpy(&sw, &w[KO_SRC_W], 4);
    memcpy(&sh, &w[KO_SRC_H], 4);
    memcpy(&x1, &w[KO_DST_X1], 4);
    memcpy(&y1, &w[KO_DST_Y1], 4);
    memcpy(&x2, &w[KO_DST_X2], 4);
    memcpy(&y2, &w[KO_DST_Y2], 4);
    memcpy(&sx, &w[KO_SCALE_X], 4);
    memcpy(&sy, &w[KO_SCALE_Y], 4);
    const float rx0 = (flags & KOF_REPEAT_X) ? x1 - 40.0f : x1, rx1 = (flags & KOF_REPEAT_X) ? x2 + 40.0f : x2;
    const float ry0 = (flags & KOF_REPEAT_Y) ? y1 - 40.0f : y1, ry1 = (flags & KOF_REPEAT_Y) ? y2 + 40.0f : y2;
    const uint32_t nx = taps(sx), ny = taps(sy);
    const float step = texel > 0.0f ? texel : 1.0f;
    for (float py = ry0 + step * 0.5f; py <= ry1 + 0.001f; py += step) {
        for (float px = rx0 + step * 0.5f; px <= rx1 + 0.001f; px += step) {
            float fx = (px - x1) / sx, fy = (py - y1) / sy;
            float ax = texel / sx, by = texel / sy;
            if (flags & KOF_REPEAT_X) {
                const float lx = (x2 - x1) / sx;
                fx = fx - lx * floorf(fx / lx);
            }
            if (flags & KOF_REPEAT_Y) {
                const float ly = (y2 - y1) / sy;
                fy = fy - ly * floorf(fy / ly);
            }
            if (flags & KOF_MIRROR_X) {
                fx = sw - fx;
                ax = -ax;
            }
            if (flags & KOF_MIRROR_Y) {
                fy = sh - fy;
                by = -by;
            }
            for (uint32_t j = 0; j < nx; ++j) {
                for (uint32_t m = 0; m < ny; ++m) {
                    const float u = ((float)j + 0.5f) / (float)nx - 0.5f, v = ((float)m + 0.5f) / (float)ny - 0.5f;
                    float qx = fx + u * ax, qy = fy + v * by;
                    if (nx * ny > 1u) {
                        qx = qx < 0.0f ? 0.0f : qx > sw - 0.001f ? sw - 0.001f : qx;
                        qy = qy < 0.0f ? 0.0f : qy > sh - 0.001f ? sh - 0.001f : qy;
                    }
                    const int dx = (int)floorf(src_x + qx), dy = (int)floorf(src_y + qy);
                    for (int oy = -1; oy <= 1; ++oy) {
                        for (int ox = -1; ox <= 1; ++ox) {
                            int cx = dx + ox, cy = dy + oy;
                            cx = cx < 0 ? 0 : cx > 255 ? 255 : cx; /* KO_SOURCE clamps to the screen */
                            cy = cy < 0 ? 0 : cy > 191 ? 191 : cy;
                            read[cy][cx] = 1;
                        }
                    }
                }
            }
        }
    }
}

static void make_shape(uint32_t *w, int lower_only_b)
{
    const float sx = (float)(1 + rn(8)) * 0.5f * (rn(4) == 0 ? 0.5f : 1.0f), sy = rn(2) ? sx : (float)(1 + rn(8)) * 0.5f;
    float srcw = rf(4.0f, 90.0f), srch = rf(4.0f, 60.0f);
    float srcx = rf(-10.0f, 250.0f), srcy = rf(-10.0f, 190.0f);
    float dx = rf(0.0f, 240.0f), dy = rf(0.0f, 180.0f);
    float dw = srcw * sx, dh = srch * sy;
    memset(w, 0, KO_WORDS * 4);
    switch (rn(6)) {
    case 0: dw *= rf(1.0f, 2.0f); break; /* a destination longer than its source */
    case 1: dh *= rf(1.0f, 2.0f); break;
    default: break;
    }
    w[KO_FLAGS] = (rn(5) ? 0u : KOF_MIRROR_X) | (rn(5) ? 0u : KOF_MIRROR_Y) | (rn(8) ? 0u : KOF_REPEAT_X) |
                  (rn(8) ? 0u : KOF_REPEAT_Y) | (rn(2) || lower_only_b ? KOF_LOWER : 0u);
    put(w, KO_SRC_X, srcx);
    put(w, KO_SRC_Y, srcy);
    put(w, KO_SRC_W, srcw);
    put(w, KO_SRC_H, srch);
    put(w, KO_DST_X1, dx);
    put(w, KO_DST_Y1, dy);
    put(w, KO_DST_X2, dx + dw);
    put(w, KO_DST_Y2, dy + dh);
    put(w, KO_SCALE_X, sx);
    put(w, KO_SCALE_Y, sy);
    if (rn(10) == 0) {
        w[KO_FLAGS] |= rn(2) ? KOF_3D : KOF_IMAGE;
    }
}

int main(void)
{
    static uint8_t read[192][256];
    static uint32_t shapes[12 * KO_WORDS];
    uint32_t covered_dots = 0, layouts_with_b = 0;
    for (int round = 0; round < 3000; ++round) {
        const int count = 1 + (int)rn(10), upper = (int)rn(2);
        const float texel = rn(3) == 0 ? 1.0f : rn(2) ? 0.5f : 0.25f;
        KhdaysShown2dTiles tiles;
        int expect_readers = 0;
        memset(read, 0, sizeof(read));
        for (int i = 0; i < count; ++i) {
            make_shape(shapes + i * KO_WORDS, 0);
            const uint32_t f = shapes[i * KO_WORDS + KO_FLAGS];
            if (!(f & (KOF_3D | KOF_IMAGE)) && (((f & KOF_LOWER) ? !upper : upper) == 1)) {
                ++expect_readers;
                reference(shapes + i * KO_WORDS, texel, read);
            }
        }
        const int readers = khdays_shown2d_tiles(shapes, count, upper, 1, &tiles);
        CHECK(readers == expect_readers, "round %d: %d readers, expected %d", round, readers, expect_readers);
        if (expect_readers > 0) {
            ++layouts_with_b;
            CHECK(khdays_shown2d_count(&tiles) > 0, "round %d: a shape reads engine B and the tile set is empty", round);
        } else {
            CHECK(khdays_shown2d_count(&tiles) == 0, "round %d: nothing reads engine B, tiles not empty", round);
        }
        for (int y = 0; y < 192; ++y) {
            for (int x = 0; x < 256; ++x) {
                if (read[y][x]) {
                    ++covered_dots;
                    CHECK(tiles.t[y / 8][x / 8], "round %d: dot %d,%d read by the pass, its tile not composed", round, x, y);
                }
            }
        }
        /* the rects: on the grid, not overlapping, exactly the tiles (or a superset bounding box over the room) */
        for (uint32_t room = 64; room >= 2; room /= 32) {
            KhdaysGpu2dDirtyRect rects[64];
            KhdaysShown2dTiles back;
            uint32_t n = 0;
            const int bbox = khdays_shown2d_rects(&tiles, rects, room, &n);
            uint8_t seen[SHOWN2D_TY][SHOWN2D_TX];
            memset(seen, 0, sizeof(seen));
            CHECK(khdays_shown2d_count(&tiles) == 0 ? n == 0 : n >= 1, "round %d: rect count %u for %d tiles", round, n,
                  khdays_shown2d_count(&tiles));
            for (uint32_t k = 0; k < n; ++k) {
                CHECK(rects[k].x0 % 8 == 0 && rects[k].y0 % 8 == 0 && rects[k].x1 % 8 == 0 && rects[k].y1 % 8 == 0 &&
                          rects[k].x1 > rects[k].x0 && rects[k].y1 > rects[k].y0,
                      "round %d: rect %u off the grid or empty", round, k);
                for (int y = rects[k].y0 / 8; y < rects[k].y1 / 8; ++y) {
                    for (int x = rects[k].x0 / 8; x < rects[k].x1 / 8; ++x) {
                        CHECK(!seen[y][x], "round %d: rects overlap at tile %d,%d", round, x, y);
                        seen[y][x] = 1;
                    }
                }
            }
            khdays_shown2d_from_rects(rects, n, &back);
            CHECK(khdays_shown2d_subset(&tiles, &back), "round %d: rects miss a tile (room %u)", round, room);
            CHECK(bbox || khdays_shown2d_subset(&back, &tiles), "round %d: rects cover a tile that is not shown", round);
            CHECK(!bbox || n == 1, "round %d: bounding box answer with %u rects", round, n);
        }
    }
    /* the subset rule */
    {
        KhdaysShown2dTiles a, b;
        memset(&a, 0, sizeof(a));
        memset(&b, 0, sizeof(b));
        a.t[3][4] = 1;
        b.t[3][4] = b.t[5][5] = 1;
        CHECK(khdays_shown2d_subset(&a, &b) && !khdays_shown2d_subset(&b, &a), "the subset rule");
    }
    /* shapes of a screen not read, the 3D and the images read nothing; unusable numbers say whole (-1) */
    {
        uint32_t w[KO_WORDS];
        KhdaysShown2dTiles t;
        make_shape(w, 1);
        w[KO_FLAGS] = KOF_LOWER | KOF_3D;
        CHECK(khdays_shown2d_tiles(w, 1, 0, 1, &t) == 0 && khdays_shown2d_count(&t) == 0, "a 3D shape read a screen");
        w[KO_FLAGS] = KOF_LOWER | KOF_IMAGE;
        CHECK(khdays_shown2d_tiles(w, 1, 0, 1, &t) == 0, "an image shape read a screen");
        w[KO_FLAGS] = 0; /* the upper engine's: engine B's when `upper` is 1 */
        CHECK(khdays_shown2d_tiles(w, 1, 0, 1, &t) == 0 && khdays_shown2d_tiles(w, 1, 1, 1, &t) == 1,
              "an upper shape's engine");
        put(w, KO_SRC_X, NAN);
        CHECK(khdays_shown2d_tiles(w, 1, 1, 1, &t) == -1, "a NaN source did not say whole");
        make_shape(w, 1);
        w[KO_FLAGS] = 0;
        put(w, KO_SCALE_X, 0.0f);
        CHECK(khdays_shown2d_tiles(w, 1, 1, 1, &t) == -1, "a zero scale did not say whole");
        CHECK(khdays_shown2d_tiles(NULL, 0, 0, 1, &t) == -1, "no shapes did not say whole");
    }
    if (fails) {
        printf("shown2d_test: %d FAILURES\n", fails);
        return 1;
    }
    printf("shown2d_test: PASS (3000 layouts, %u with a shape reading engine B, %u dots read, all inside the tiles)\n",
           layouts_with_b, covered_dots);
    return 0;
}
