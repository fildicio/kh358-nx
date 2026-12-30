/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The sequence programs' partial redraws' memory (seq_memo.c), pure C so both the worker's 2D and
 * its 3D pictures use it and tools/tests/seq_memo_test.sh can drive it on the host: each output's
 * last drawing, its program and its inputs' versions. A texel depends only on the quads whose box
 * holds it, the header's words and the inputs; when only some quads changed (the INFORMATION bar's
 * blinking "?", the heart counter's rows), the texels outside the old and new boxes of the changed
 * quads are the last drawing's, so only that box is drawn again. */
#ifndef KHDAYS_SWITCH_SEQ_MEMO_H
#define KHDAYS_SWITCH_SEQ_MEMO_H

#include <stddef.h>
#include <stdint.h>

#include "../../gfx/sequence_image.h" /* KSI_WORDS, KSI_QUAD_WORDS, KSI_MAX_QUADS */

enum { KHDAYS_SEQ_MEMOS = 16 }; /* a fight's HUD has over 8 pictures: with 8 they threw each other out, drawn whole again */

typedef struct KhdaysSeqMemo {
    uint32_t output; /* 0xffffffff: unused */
    int width, height;
    uint32_t versions[5];
    uint32_t words[KSI_WORDS];
    int boxes[KSI_MAX_QUADS][4]; /* each quad's box as the last drawing saw it (x0, y0, x1, y1) */
    uint32_t *pixels, *scratch;
    size_t pixels_cap, scratch_cap;
    unsigned checks;
} KhdaysSeqMemo;

typedef struct KhdaysSeqMemoSet {
    KhdaysSeqMemo memos[KHDAYS_SEQ_MEMOS];
    unsigned next;
    int off; /* a partial differed from the whole once: never partial again */
} KhdaysSeqMemoSet;

KhdaysSeqMemo *khdays_seq_memo_for(KhdaysSeqMemoSet *set, uint32_t output);

/* The box of the changed quads (old and new boxes united) in `box`: 1 if a partial redraw is
 * right (the box already clamped, empty when nothing changed that draws), 0 to draw it whole.
 * width/height are the kept picture's (the memo's); box_w/box_h the space the quads' boxes are
 * in (the same, or the full program space of a half-size 3D picture). The key is what identifies
 * the drawing (the 2D output, the 3D program's tagged id): never the words' own address. */
int khdays_seq_memo_box(KhdaysSeqMemoSet *set, const KhdaysSeqMemo *m, uint32_t key, const uint32_t *words,
                        const uint32_t *versions, const int (*boxes)[4], int width, int height, int box_w, int box_h,
                        int box[4]);

void khdays_seq_memo_keep(KhdaysSeqMemoSet *set, KhdaysSeqMemo *m, uint32_t key, const uint32_t *words,
                          const uint32_t *versions, const int (*boxes)[4], const uint32_t *pixels, int width,
                          int height);

/* The proof, while playing: the first 16 partial redraws of each output, then every 64th, are drawn
 * whole too (draw_whole into the memo's scratch) and compared. 1 if they differ. */
int khdays_seq_memo_check(KhdaysSeqMemoSet *set, KhdaysSeqMemo *m, const uint32_t *pixels, int width, int height,
                          void (*draw_whole)(void *ctx, uint32_t *out), void *ctx);

void khdays_seq_memo_disable(KhdaysSeqMemoSet *set);
int khdays_seq_memo_off(const KhdaysSeqMemoSet *set);

#endif
