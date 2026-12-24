/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gpu2d_scroll's decisions on the host (gpu2d_scroll.h): the finer census' classes, the shift's rule
 * (what may show while the image moves), and the exposed strips the compose runs. No game data, no GPU.
 *
 * Build and run (the host's cc), from the repository root:
 *   mkdir -p build/tests && cc -std=c11 -O2 -Wall -Wextra -I port/host/switch \
 *      -o build/tests/gpu2d_scroll_test tools/tests/gpu2d_scroll_test.c && build/tests/gpu2d_scroll_test
 * Sabotage (must print FAIL and exit 1): the same with -DGPU2D_SCROLL_SABOTAGE.
 */
#include <stdio.h>

#include "gpu2d_scroll.h"

static int failures;

#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            if (failures < 20) {                                                                                       \
                fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                           \
            }                                                                                                          \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

/* A description: the words the tests read, the rest zero (no sprites, no elements, a display of layers) */
static void desc_base(uint32_t *d)
{
    for (uint32_t i = 0; i < KHDAYS_DESC_WORDS; ++i) {
        d[i] = 0u;
    }
    d[KD_FLAGS] = 1u; /* KDF_DISPLAY_MASK: the layers */
    for (uint32_t b = 0; b < 4u; ++b) {
        d[KD_LAYERS + b * KD_LAYER_WORDS + KDL_WIDTH] = 256u;
        d[KD_LAYERS + b * KD_LAYER_WORDS + KDL_HEIGHT] = 256u;
    }
}

static void layer_on(uint32_t *d, int b, uint32_t kind, uint32_t w, uint32_t h, uint32_t hofs, uint32_t vofs)
{
    d[KD_FLAGS] |= 1u << (KDF_BG_ON_SHIFT + (uint32_t)b);
    d[KD_LAYERS + (uint32_t)b * KD_LAYER_WORDS + KDL_KIND] = kind;
    d[KD_LAYERS + (uint32_t)b * KD_LAYER_WORDS + KDL_WIDTH] = w;
    d[KD_LAYERS + (uint32_t)b * KD_LAYER_WORDS + KDL_HEIGHT] = h;
    d[KD_LAYERS + (uint32_t)b * KD_LAYER_WORDS + KDL_HOFS] = hofs;
    d[KD_LAYERS + (uint32_t)b * KD_LAYER_WORDS + KDL_VOFS] = vofs;
}

static void test_classify(void)
{
    uint32_t was[KHDAYS_DESC_WORDS], now[KHDAYS_DESC_WORDS];
    desc_base(was);
    for (uint32_t i = 0; i < KHDAYS_DESC_WORDS; ++i) {
        now[i] = was[i];
    }
    CHECK(khdays_gpu2d_scroll_classify(was, now, KHDAYS_DESC_WORDS, 0) == GPU2D_SCROLL_NONE);
    CHECK(khdays_gpu2d_scroll_classify(was, now, KHDAYS_DESC_WORDS, 1) == GPU2D_SCROLL_MAPCHAR);

    /* a scroll register alone: scroll-only; with the map/char pages: both */
    now[KD_LAYERS + KDL_HOFS] = was[KD_LAYERS + KDL_HOFS] + 3u;
    CHECK(khdays_gpu2d_scroll_classify(was, now, KHDAYS_DESC_WORDS, 0) == GPU2D_SCROLL_ONLY);
    CHECK(khdays_gpu2d_scroll_classify(was, now, KHDAYS_DESC_WORDS, 1) == GPU2D_SCROLL_BOTH);

    now[KD_LAYERS + KDL_HOFS] = was[KD_LAYERS + KDL_HOFS];
    now[KD_HOFS3D] = 7u;
    CHECK(khdays_gpu2d_scroll_classify(was, now, KHDAYS_DESC_WORDS, 0) == GPU2D_SCROLL_ONLY);

    /* anything else: the finer census calls it so, whatever the pages say */
    now[KD_HOFS3D] = was[KD_HOFS3D];
    now[KD_BACKDROP] = 0x1234u;
    CHECK(khdays_gpu2d_scroll_classify(was, now, KHDAYS_DESC_WORDS, 0) == GPU2D_SCROLL_OTHER);
    now[KD_BACKDROP] = was[KD_BACKDROP];
    now[KD_LAYERS + KD_LAYER_WORDS * 2 + KDL_KIND] = KDK_AFFINE;
    CHECK(khdays_gpu2d_scroll_classify(was, now, KHDAYS_DESC_WORDS, 1) == GPU2D_SCROLL_OTHER);
    now[KD_LAYERS + KD_LAYER_WORDS * 2 + KDL_KIND] = was[KD_LAYERS + KD_LAYER_WORDS * 2 + KDL_KIND];
    now[KD_SPRITES + KDS_X] = 5u;
    CHECK(khdays_gpu2d_scroll_classify(was, now, KHDAYS_DESC_WORDS, 0) == GPU2D_SCROLL_OTHER);
}

static void test_wants(void)
{
    /* off: never; on: always; ab: its turn's bit, as the compose's lever_turn flips it */
    CHECK(!khdays_gpu2d_scroll_wants(0, 0));
    CHECK(!khdays_gpu2d_scroll_wants(0, 1));
    CHECK(khdays_gpu2d_scroll_wants(1, 0));
    CHECK(khdays_gpu2d_scroll_wants(1, 1));
    for (unsigned turn = 0; turn < 8; ++turn) {
        CHECK(khdays_gpu2d_scroll_wants(2, turn) == (int)(turn & 1u));
    }
}

static int shifted(const uint32_t *was, const uint32_t *now, int layer3d_same, KhdaysGpu2dScrollShift *s)
{
    return khdays_gpu2d_scroll_shift(was, now, KHDAYS_DESC_WORDS, layer3d_same, s);
}

static void test_shift(void)
{
    uint32_t was[KHDAYS_DESC_WORDS], now[KHDAYS_DESC_WORDS];
    KhdaysGpu2dScrollShift s;

    /* one text layer moved: the image moves with it (the wrap: 255 to 0 is one dot forward) */
    desc_base(was);
    layer_on(was, 0, KDK_TEXT, 256u, 256u, 100u, 40u);
    for (uint32_t i = 0; i < KHDAYS_DESC_WORDS; ++i) {
        now[i] = was[i];
    }
    now[KD_LAYERS + KDL_HOFS] = 103u;
    CHECK(shifted(was, now, 1, &s) == 1);
    CHECK(s.dx == 3 && s.dy == 0);
    now[KD_LAYERS + KDL_HOFS] = 103u;
    now[KD_LAYERS + KDL_VOFS] = 42u;
    CHECK(shifted(was, now, 1, &s) == 1);
    CHECK(s.dx == 3 && s.dy == 2);
    now[KD_LAYERS + KDL_HOFS] = 0u; /* 100 to 0: -100, or +156 wrapped -- the smaller is it */
    now[KD_LAYERS + KDL_VOFS] = 40u;
    CHECK(shifted(was, now, 1, &s) == 1);
    CHECK(s.dx == -100 && s.dy == 0);
    was[KD_LAYERS + KDL_HOFS] = 255u; /* the wrap itself: 255 to 0 is one dot forward, not -255 */
    now[KD_LAYERS + KDL_HOFS] = 0u;
    CHECK(shifted(was, now, 1, &s) == 1);
    CHECK(s.dx == 1);
    was[KD_LAYERS + KDL_HOFS] = 100u;
    now[KD_LAYERS + KDL_HOFS] = 103u;

    /* two layers, both moved alike: fine; by different deltas (parallax): no one shift fits */
    now[KD_LAYERS + KDL_HOFS] = 103u;
    layer_on(now, 1, KDK_TEXT, 256u, 256u, 7u, 0u);
    layer_on(was, 1, KDK_TEXT, 256u, 256u, 7u, 0u);
    now[KD_LAYERS + KD_LAYER_WORDS + KDL_HOFS] = 10u;
    CHECK(shifted(was, now, 1, &s) == 1 && s.dx == 3);
    now[KD_LAYERS + KD_LAYER_WORDS + KDL_HOFS] = 8u;
    CHECK(shifted(was, now, 1, &s) == 0);

    /* layers wrapping at different widths: the shift both agree on */
    layer_on(was, 2, KDK_TEXT, 512u, 256u, 300u, 0u);
    layer_on(now, 2, KDK_TEXT, 512u, 256u, 303u, 0u);
    now[KD_LAYERS + KD_LAYER_WORDS + KDL_HOFS] = 10u;
    CHECK(shifted(was, now, 1, &s) == 1 && s.dx == 3);
    now[KD_LAYERS + 2 * KD_LAYER_WORDS + KDL_HOFS] = 500u; /* 200 dots on 512, 3 on 256: no shift both take */
    CHECK(shifted(was, now, 1, &s) == 0);

    /* the 3D layer: with the image unchanged and the shift horizontal */
    desc_base(was);
    layer_on(was, 0, KDK_3D, 512u, 256u, 0u, 0u);
    layer_on(was, 1, KDK_TEXT, 256u, 256u, 50u, 20u);
    for (uint32_t i = 0; i < KHDAYS_DESC_WORDS; ++i) {
        now[i] = was[i];
    }
    now[KD_HOFS3D] = 9u;
    now[KD_LAYERS + KD_LAYER_WORDS + KDL_HOFS] = 59u;
    CHECK(shifted(was, now, 1, &s) == 1 && s.dx == 9 && s.dy == 0);
    CHECK(shifted(was, now, 0, &s) == 0); /* the 3D's own pixels moved too */
    now[KD_LAYERS + KD_LAYER_WORDS + KDL_HOFS] = 50u;
    now[KD_LAYERS + KD_LAYER_WORDS + KDL_VOFS] = 24u; /* a vertical move the 3D cannot follow */
    CHECK(shifted(was, now, 1, &s) == 0);

    /* what sits at its own place or samples by its own rules: the whole compose instead (the property on
     * both descriptions, so only the scroll words differ and the rule itself must say no) */
    desc_base(was);
    layer_on(was, 0, KDK_TEXT, 256u, 256u, 100u, 40u);
    for (uint32_t i = 0; i < KHDAYS_DESC_WORDS; ++i) {
        now[i] = was[i];
    }
    now[KD_LAYERS + KDL_HOFS] = 103u;
    CHECK(shifted(was, now, 1, &s) == 1); /* and it shifts with nothing in the way */
    was[KD_FLAGS] = now[KD_FLAGS] = now[KD_FLAGS] | KDF_OBJ_ON;
    CHECK(shifted(was, now, 1, &s) == 0);
    was[KD_FLAGS] = now[KD_FLAGS] = (now[KD_FLAGS] & ~(uint32_t)KDF_OBJ_ON) | (1u << (KDF_WIN_ON_SHIFT + 1));
    CHECK(shifted(was, now, 1, &s) == 0);
    was[KD_FLAGS] = now[KD_FLAGS] = now[KD_FLAGS] & ~(7u << KDF_WIN_ON_SHIFT);
    was[KD_MOSAIC] = now[KD_MOSAIC] = 3u;
    CHECK(shifted(was, now, 1, &s) == 0);
    was[KD_MOSAIC] = now[KD_MOSAIC] = 0u;
    was[KD_ELEMENTS] = now[KD_ELEMENTS] = 2u;
    CHECK(shifted(was, now, 1, &s) == 0);
    was[KD_ELEMENTS] = now[KD_ELEMENTS] = 0u;
    was[KD_FLAGS] = now[KD_FLAGS] = (now[KD_FLAGS] & ~(uint32_t)KDF_DISPLAY_MASK) | 2u;
    CHECK(shifted(was, now, 1, &s) == 0);
    was[KD_FLAGS] = now[KD_FLAGS] = (now[KD_FLAGS] & ~(uint32_t)KDF_DISPLAY_MASK) | 1u;
    CHECK(shifted(was, now, 1, &s) == 1); /* and back: it shifts again */
    layer_on(now, 1, KDK_AFFINE, 256u, 256u, 0u, 0u);
    layer_on(was, 1, KDK_AFFINE, 256u, 256u, 0u, 0u);
    CHECK(shifted(was, now, 1, &s) == 0);
    now[KD_LAYERS + KD_LAYER_WORDS + KDL_KIND] = KDK_BITMAP256;
    was[KD_LAYERS + KD_LAYER_WORDS + KDL_KIND] = KDK_BITMAP256;
    CHECK(shifted(was, now, 1, &s) == 0);

    /* a change that is not a scroll register at all */
    now[KD_BACKDROP] = was[KD_BACKDROP] + 1u;
    CHECK(shifted(was, now, 1, &s) == 0);
}

static void test_rects(void)
{
    KhdaysGpu2dScrollShift s;
    KhdaysGpu2dScrollRect r[2];

    s.dx = 0;
    s.dy = 0;
    CHECK(khdays_gpu2d_scroll_rects(&s, 256, 192, r) == 0);
    s.dx = 300;
    CHECK(khdays_gpu2d_scroll_rects(&s, 256, 192, r) == -1);
    s.dx = -192;
    s.dy = 192;
    CHECK(khdays_gpu2d_scroll_rects(&s, 256, 192, r) == -1);

    /* one axis: one strip on the exposed edge */
    s.dx = 8;
    s.dy = 0;
    CHECK(khdays_gpu2d_scroll_rects(&s, 256, 192, r) == 1);
    CHECK(r[0].x0 == 248 && r[0].x1 == 256 && r[0].y0 == 0 && r[0].y1 == 192);
    s.dx = -8;
    CHECK(khdays_gpu2d_scroll_rects(&s, 256, 192, r) == 1);
    CHECK(r[0].x0 == 0 && r[0].x1 == 8 && r[0].y0 == 0 && r[0].y1 == 192);
    s.dx = 0;
    s.dy = 16;
    CHECK(khdays_gpu2d_scroll_rects(&s, 256, 192, r) == 1);
    CHECK(r[0].x0 == 0 && r[0].x1 == 256 && r[0].y0 == 176 && r[0].y1 == 192);
    s.dy = -16;
    CHECK(khdays_gpu2d_scroll_rects(&s, 256, 192, r) == 1);
    CHECK(r[0].x0 == 0 && r[0].x1 == 256 && r[0].y0 == 0 && r[0].y1 == 16);

    /* every shift a screen can see: the copy's destination and the strips cover every dot, the strips
     * stay on the screen and come as 8-dot groups (the dispatch's own shape) */
    for (int dx = -300; dx <= 300; dx += 7) {
        for (int dy = -220; dy <= 220; dy += 11) {
            const int w = 256, h = 192;
            const int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
            const int x0c = dx < 0 ? -dx : 0, y0c = dy < 0 ? -dy : 0;
            const int wc = w - ax, hc = h - ay;
            int n, rects_aligned = 1, rects_inside = 1, covered = 1;
            s.dx = dx;
            s.dy = dy;
            n = khdays_gpu2d_scroll_rects(&s, w, h, r);
            if (ax >= w || ay >= h) {
                CHECK(n == -1);
                continue;
            }
            CHECK(n >= 0 && n <= 2);
            if ((dx == 0 && dy == 0) != (n == 0)) {
                CHECK(0);
            }
            for (int i = 0; i < n; ++i) {
                if ((r[i].x0 & 7) != 0 || (r[i].y0 & 7) != 0 || (r[i].x1 & 7) != 0 || (r[i].y1 & 7) != 0) {
                    rects_aligned = 0;
                }
                if (r[i].x0 < 0 || r[i].y0 < 0 || r[i].x1 > w || r[i].y1 > h || r[i].x0 >= r[i].x1 ||
                    r[i].y0 >= r[i].y1) {
                    rects_inside = 0;
                }
            }
            CHECK(rects_aligned);
            CHECK(rects_inside);
            for (int y = 0; y < h && covered; ++y) {
                for (int x = 0; x < w; ++x) {
                    const int in_copy = x >= x0c && x < x0c + wc && y >= y0c && y < y0c + hc;
                    int in_rect = 0;
                    for (int i = 0; i < n; ++i) {
                        in_rect |= x >= r[i].x0 && x < r[i].x1 && y >= r[i].y0 && y < r[i].y1;
                    }
                    if (!in_copy && !in_rect) {
                        covered = 0; /* an exposed dot no strip composes: the old edge would stay */
                    }
                }
            }
            CHECK(covered);
        }
    }
}

int main(void)
{
    test_classify();
    test_wants();
    test_shift();
    test_rects();
    if (failures != 0) {
        fprintf(stderr, "gpu2d_scroll_test: %d FAILURES\n", failures);
        return 1;
    }
    printf("gpu2d_scroll_test: pass\n");
    return 0;
}
