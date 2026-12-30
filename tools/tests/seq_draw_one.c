/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* One way of drawing a program for seq_draw_test.c: seq_draw.h's, or with -DREF the plain one's. */
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "sequence_image.h"
#define KHDAYS_SEQ_YIELD() (void)0
#define svcSleepThread(x) (void)0
#ifdef REF
#include "seq_draw_ref.h"
#define DRAW draw_ref
#else
#include "seq_draw.h"
#define DRAW draw_new
#endif
typedef struct { int width, height, stride, half, shrink, part, box[4]; } How;
extern uint32_t test_pics[5][256 * 256];
extern const int test_w[5], test_h[5];
static Pic pic(uint32_t id)
{
    Pic p = {&white, 1, 1};
    if (id < 5u) {
        /* a copy its exact size: AddressSanitizer sees a read past it */
        static uint32_t *copy[5];
        const size_t n = (size_t)test_w[id] * (size_t)test_h[id];
        if (copy[id] == NULL) {
            copy[id] = malloc(n * 4u);
            memcpy(copy[id], test_pics[id], n * 4u);
        }
        p.rgba = copy[id], p.w = test_w[id], p.h = test_h[id];
    }
    return p;
}
void DRAW(const unsigned *words, const How *how, uint32_t *out);
void DRAW(const unsigned *words, const How *how, uint32_t *out)
{
    program = words;
    prepare(words[KSI_COUNT]);
    memset(&rows, 0, sizeof(rows));
    rows.face = pic(words[KSI_FACE]), rows.hd_face = pic(words[KSI_HD_FACE]);
    rows.radar = words[KSI_RADAR_MASK], rows.mask = pic(rows.radar - 1u), rows.scale = number(KSI_SCALE);
    rows.out = out, rows.width = how->width, rows.height = how->height, rows.stride = how->stride;
    rows.count = words[KSI_COUNT], rows.insert = words[KSI_TEXT_INSERT];
    rows.half = how->half, rows.shrink = how->shrink, rows.part = how->part;
    rows.x0 = how->box[0], rows.y0 = how->box[1], rows.x1 = how->box[2], rows.y1 = how->box[3];
    draw_rows(0, 1);
}
