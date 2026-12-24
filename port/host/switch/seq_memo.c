/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* seq_memo.h's, moved out of sequence_switch.c so the 3D worker's pictures share it and the host
 * test (tools/tests/seq_memo_test.sh) drives it with vanishing and moving quads. */
#include "seq_memo.h"

#include <stdlib.h>
#include <string.h>

static int room_for(uint32_t **buffer, size_t *cap, size_t texels)
{
    if (texels > *cap) {
        uint32_t *grown = (uint32_t *)realloc(*buffer, texels * 4u);
        if (grown == NULL) {
            return 0;
        }
        *buffer = grown;
        *cap = texels;
    }
    return 1;
}

KhdaysSeqMemo *khdays_seq_memo_for(KhdaysSeqMemoSet *set, uint32_t output)
{
    for (int i = 0; i < KHDAYS_SEQ_MEMOS; ++i) {
        if (set->memos[i].pixels != NULL && set->memos[i].output == output) {
            return &set->memos[i];
        }
    }
    KhdaysSeqMemo *m = &set->memos[set->next++ % KHDAYS_SEQ_MEMOS];
    m->output = 0xffffffffu;
    m->width = 0;
    return m;
}

int khdays_seq_memo_box(KhdaysSeqMemoSet *set, const KhdaysSeqMemo *m, uint32_t key, const uint32_t *words,
                        const uint32_t *versions, const int (*boxes)[4], int width, int height, int box_w, int box_h,
                        int box[4])
{
    const uint32_t count = words[KSI_COUNT];
    box[0] = box[1] = box[2] = box[3] = 0;
    if (set->off || m->output != key || m->width != width || m->height != height ||
        memcmp(m->versions, versions, sizeof(m->versions)) != 0) {
        return 0;
    }
    for (uint32_t i = 0; i < KSI_HEADER; ++i) {
        if (i != KSI_CLEAR && i != KSI_ANCHOR_X && i != KSI_ANCHOR_Y && i != KSI_ANCHORED &&
            i != KSI_PANEL_ANCHOR && words[i] != m->words[i]) {
            return 0; /* where and how everything draws, the text, the faces: all of it */
        }
    }
    int x0 = box_w, y0 = box_h, x1 = 0, y1 = 0;
    for (uint32_t q = 0; q < count; ++q) {
        const uint32_t base = KSI_HEADER + q * KSI_QUAD_WORDS;
        if (memcmp(&words[base], &m->words[base], KSI_QUAD_WORDS * 4u) == 0) {
            continue;
        }
        int pair[2][4];
#ifdef UI_FIXES_SABOTAGE
        /* the sabotage: the changed quad's own box twice -- its old box left out of the union, so a
         * moved quad ghosts and a vanished one leaves its blend outside the redrawn box */
        for (int b = 0; b < 2; ++b)
            memcpy(pair[b], boxes[q], sizeof(pair[b]));
#else
        memcpy(pair[0], m->boxes[q], sizeof(pair[0]));
        memcpy(pair[1], boxes[q], sizeof(pair[1]));
#endif
        for (int b = 0; b < 2; ++b) {
            if (pair[b][0] > pair[b][2]) {
                continue; /* an empty quad (sample() never draws it) */
            }
            x0 = pair[b][0] < x0 ? pair[b][0] : x0;
            y0 = pair[b][1] < y0 ? pair[b][1] : y0;
            x1 = pair[b][2] + 1 > x1 ? pair[b][2] + 1 : x1;
            y1 = pair[b][3] + 1 > y1 ? pair[b][3] + 1 : y1;
        }
    }
    box[0] = x0 < 0 ? 0 : x0;
    box[1] = y0 < 0 ? 0 : y0;
    box[2] = x1 > box_w ? box_w : x1;
    box[3] = y1 > box_h ? box_h : y1;
    if (box[0] >= box[2] || box[1] >= box[3]) {
        box[0] = box[1] = box[2] = box[3] = 0; /* nothing changed that draws: the last drawing as it is */
    }
    return 1;
}

void khdays_seq_memo_keep(KhdaysSeqMemoSet *set, KhdaysSeqMemo *m, uint32_t key, const uint32_t *words,
                          const uint32_t *versions, const int (*boxes)[4], const uint32_t *pixels, int width,
                          int height)
{
    const uint32_t count = words[KSI_COUNT];
    if (set->off || !room_for(&m->pixels, &m->pixels_cap, (size_t)width * (size_t)height)) {
        m->output = 0xffffffffu;
        return;
    }
    memcpy(m->pixels, pixels, (size_t)width * (size_t)height * 4u);
    memcpy(m->words, words, (KSI_HEADER + count * KSI_QUAD_WORDS) * 4u);
    memcpy(m->versions, versions, sizeof(m->versions));
    for (uint32_t q = 0; q < count; ++q) {
        m->boxes[q][0] = boxes[q][0];
        m->boxes[q][1] = boxes[q][1];
        m->boxes[q][2] = boxes[q][2];
        m->boxes[q][3] = boxes[q][3];
    }
    m->output = key;
    m->width = width;
    m->height = height;
}

int khdays_seq_memo_check(KhdaysSeqMemoSet *set, KhdaysSeqMemo *m, const uint32_t *pixels, int width, int height,
                          void (*draw_whole)(void *ctx, uint32_t *out), void *ctx)
{
    (void)set;
    const unsigned n = m->checks++;
    if (n >= 16u && n % 64u != 0u) {
        return 0;
    }
    if (!room_for(&m->scratch, &m->scratch_cap, (size_t)width * (size_t)height)) {
        return 0;
    }
    draw_whole(ctx, m->scratch);
    return memcmp(m->scratch, pixels, (size_t)width * (size_t)height * 4u) != 0;
}

void khdays_seq_memo_disable(KhdaysSeqMemoSet *set)
{
    set->off = 1;
}

int khdays_seq_memo_off(const KhdaysSeqMemoSet *set)
{
    return set->off;
}
