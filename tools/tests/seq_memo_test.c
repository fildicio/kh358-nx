/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* UIFIXES's host test for the sequence programs' partial redraws (port/host/switch/seq_memo.c,
 * the draw_3d_job memo the heart counter needs): every partial redraw must be bit-for-bit the
 * whole compose for vanishing and moving quads, and -DUI_FIXES_SABOTAGE (the changed quads' old
 * boxes left out of the union: a moved quad ghosts, a vanished one leaves its blend) must FAIL it.
 * The compositor below obeys draw_rows' invariant -- a texel depends only on the header words and
 * the quads whose box holds it (the words the memo's header check does not exempt) -- so any texel
 * the union box misses shows up as a difference from the whole compose.
 *     cc -O2 -std=c11 -o test tools/tests/seq_memo_test.c port/host/switch/seq_memo.c
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../port/host/switch/seq_memo.h"

static int failures;
#define CHECK(expr)                                                                                                    \
    do {                                                                                                               \
        if (!(expr)) {                                                                                                 \
            fprintf(stderr, "line %d: %s\n", __LINE__, #expr);                                                         \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

enum { W = 24, H = 16, FULL_W = 48, FULL_H = 32, HALF_W = 24, HALF_H = 16, QUADS = 3 };

static uint32_t words[KSI_WORDS];
static uint32_t versions[5]; /* what the draw's inputs were (the 3D pictures': the atlas) */
static int boxes[QUADS][4];  /* the quads' boxes as draw_rows sees them */

static void header(uint32_t view)
{
    memset(words, 0, sizeof(words));
    words[KSI_OUTPUT] = 7;
    words[KSI_COUNT] = QUADS;
    words[KSI_VIEW_X] = view;
}

static void set_quad(int q, int x0, int y0, int x1, int y1, uint32_t paint)
{
    uint32_t *w = &words[KSI_HEADER + (uint32_t)q * KSI_QUAD_WORDS];
    memset(w, 0, KSI_QUAD_WORDS * 4u);
    w[0] = paint;
    /* the box is part of the quad's own words (prepare() reads it from them): a moved quad is a
     * changed quad, which is what the memo compares */
    w[1] = (uint32_t)x0;
    w[2] = (uint32_t)y0;
    w[3] = (uint32_t)x1;
    w[4] = (uint32_t)y1;
    boxes[q][0] = x0;
    boxes[q][1] = y0;
    boxes[q][2] = x1;
    boxes[q][3] = y1;
}

static uint32_t texel_at(int x, int y)
{
    uint32_t v = 0x9e3779b9u ^ words[KSI_VIEW_X]; /* a header word the memo's check does not exempt */
    for (uint32_t q = 0; q < words[KSI_COUNT]; ++q) {
        if (x >= boxes[q][0] && x <= boxes[q][2] && y >= boxes[q][1] && y <= boxes[q][3])
            v = v * 31u + words[KSI_HEADER + q * KSI_QUAD_WORDS] + q;
    }
    return v;
}

/* draw_rows' rule: every texel of the box (or of the whole picture) from the quads covering it. */
static void paint(uint32_t *out, int stride, int x0, int y0, int x1, int y1)
{
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x)
            out[y * stride + x] = texel_at(x, y);
}

/* draw_rows' half+shrink rule (the 3D pictures): one texel per 2x2 block, its even sample, written
   into a half-size picture; the partial box filters whole rows and aligns columns down. */
static void paint_shrink(uint32_t *out, int stride, int full_w, int full_h, int x0, int y0, int x1, int y1)
{
    const int part = x0 < x1 && y0 < y1;
    for (int y = 0; y < full_h; y += 2) {
        if (part && (y + 2 <= y0 || y >= y1))
            continue;
        for (int x = part ? x0 & ~1 : 0; x < (part ? x1 : full_w); x += 2)
            out[(y >> 1) * stride + (x >> 1)] = texel_at(x, y);
    }
}

static struct {
    int width, height, box_w, box_h, half;
} drawing;

static void draw_whole(void *ctx, uint32_t *out)
{
    (void)ctx;
    if (drawing.half)
        paint_shrink(out, drawing.width, drawing.box_w, drawing.box_h, 0, 0, 0, 0);
    else
        paint(out, drawing.width, 0, 0, drawing.width, drawing.height);
}

/* One drawing through the memo's partial path, checked bit-for-bit against the whole compose (the
 * ghost lesson's), and against memo_check's own whole draw (the proof that runs in the game). */
static void step(KhdaysSeqMemoSet *set, int width, int height, int box_w, int box_h, int half, int expect_partial)
{
    drawing.width = width;
    drawing.height = height;
    drawing.box_w = box_w;
    drawing.box_h = box_h;
    drawing.half = half;
    uint32_t *whole = (uint32_t *)calloc((size_t)width * (size_t)height, 4);
    uint32_t *part = (uint32_t *)calloc((size_t)width * (size_t)height, 4);
    if (half)
        paint_shrink(whole, width, box_w, box_h, 0, 0, 0, 0);
    else
        paint(whole, width, 0, 0, width, height);
    KhdaysSeqMemo *m = khdays_seq_memo_for(set, words[KSI_OUTPUT]);
    if (m->pixels != NULL && m->width == width && m->height == height)
        memcpy(part, m->pixels, (size_t)width * (size_t)height * 4u); /* what a partial redraw starts from */
    int box[4];
    const int partial =
        khdays_seq_memo_box(set, m, words[KSI_OUTPUT], words, versions, boxes, width, height, box_w, box_h, box);
    CHECK(partial == expect_partial);
    if (partial) {
        if (half)
            paint_shrink(part, width, box_w, box_h, box[0], box[1], box[2], box[3]);
        else
            paint(part, width, box[0], box[1], box[2], box[3]);
        CHECK(khdays_seq_memo_check(set, m, part, width, height, draw_whole, NULL) == 0); /* the in-game proof */
    } else {
        if (half) /* the caller draws the whole picture */
            paint_shrink(part, width, box_w, box_h, 0, 0, 0, 0);
        else
            paint(part, width, 0, 0, width, height);
    }
    CHECK(memcmp(part, whole, (size_t)width * (size_t)height * 4u) == 0); /* bit-for-bit vs the whole compose */
    khdays_seq_memo_keep(set, m, words[KSI_OUTPUT], words, versions, boxes, whole, width, height);
    free(whole);
    free(part);
}

int main(void)
{
    KhdaysSeqMemoSet set, set3;
    memset(&set, 0, sizeof(set));
    memset(&set3, 0, sizeof(set3));

    /* the 2D pictures (draw_job's own space: the quads' boxes and the picture agree) */
    header(10);
    set_quad(0, 2, 2, 9, 9, 0x1111);
    set_quad(1, 10, 4, 18, 12, 0x2222);
    set_quad(2, 4, 10, 20, 14, 0x3333);
    step(&set, W, H, W, H, 0, 0); /* the first drawing is whole (no memo yet) */
    step(&set, W, H, W, H, 0, 1); /* the same program again: nothing changed that draws */
    set_quad(1, 12, 6, 20, 14, 0x2222);   /* one quad moves: its old and new boxes united */
    step(&set, W, H, W, H, 0, 1);
    set_quad(2, 1, 1, 0, 0, 0x3333);      /* one quad vanishes: its old box drawn again */
    step(&set, W, H, W, H, 0, 1);
    set_quad(0, 2, 2, 9, 9, 0x4444);      /* two quads change at once (one only its bytes) */
    set_quad(2, 6, 1, 22, 6, 0x5555);
    step(&set, W, H, W, H, 0, 1);
    words[KSI_COUNT] = 2;                 /* a quad count change: the whole picture */
    step(&set, W, H, W, H, 0, 0);
    words[KSI_COUNT] = QUADS;
    step(&set, W, H, W, H, 0, 0);
    header(11);                           /* a header word moves everything: the whole picture */
    set_quad(0, 2, 2, 9, 9, 0x4444);
    set_quad(1, 12, 6, 20, 14, 0x2222);
    set_quad(2, 6, 1, 22, 6, 0x5555);
    step(&set, W, H, W, H, 0, 0);
    versions[2] = 5;                      /* an input was reloaded: the whole picture */
    step(&set, W, H, W, H, 0, 0);
    versions[2] = 0;                      /* and back: its own whole draw, then partials again */
    step(&set, W, H, W, H, 0, 0);
    step(&set, W, H, W, H, 0, 1);

    /* the 3D pictures (draw_3d_job's half-size space: the quads' boxes full, the picture half) */
    header(20);
    set_quad(0, 4, 4, 19, 19, 0x6666);
    set_quad(1, 20, 2, 40, 12, 0x7777);
    set_quad(2, 2, 22, 30, 30, 0x8888);
    step(&set3, HALF_W, HALF_H, FULL_W, FULL_H, 1, 0);
    step(&set3, HALF_W, HALF_H, FULL_W, FULL_H, 1, 1);
    set_quad(1, 22, 6, 44, 20, 0x7777);   /* a moving quad across the half picture */
    step(&set3, HALF_W, HALF_H, FULL_W, FULL_H, 1, 1);
    set_quad(2, 2, 22, 30, 30, 0x9999);   /* the same box, new bytes */
    step(&set3, HALF_W, HALF_H, FULL_W, FULL_H, 1, 1);
    set_quad(0, 1, 1, 0, 0, 0x6666);      /* a vanishing quad */
    step(&set3, HALF_W, HALF_H, FULL_W, FULL_H, 1, 1);
    set_quad(0, 47, 31, 47, 31, 0x6666);  /* one corner texel: the box's own edge */
    step(&set3, HALF_W, HALF_H, FULL_W, FULL_H, 1, 1);

    printf("seq memo: %s (%d failures)\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
