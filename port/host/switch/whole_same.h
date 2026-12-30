/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The two whole screens (a mission's results: onescreen_switch.c's whole_compose) are drawn by the CPU, ~38 ms for both, over
 * a frame's 33: 20 pictures a second even with nothing moving. A screen whose every input is the last drawing's keeps
 * that drawing. All that compose_cpu.c reads of an engine is compared: its description, its palette, its memory pages'
 * versions (display.c's, moved by any changed byte), its elements and their pictures' versions, what is left out, and
 * for engine A the software 3D's picture. The versions are read before the screen is drawn: a picture written meanwhile has
 * another one at the next frame. tools/tests/whole_same_test.sh */
#ifndef KHDAYS_WHOLE_SAME_H
#define KHDAYS_WHOLE_SAME_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "../../runtime/display/frame_package.h"
#include "../../gfx/elements.h"

typedef struct KhdaysWholeKey {
    int valid;
    uint32_t desc[KHDAYS_DESC_WORDS];
    uint8_t palette[0x400];
    uint32_t pages[KHDAYS_FRAME_2D_PAGES];
    uint32_t cells[KE_LEFT_CELL_WORDS], obj[KE_LEFT_OBJ_WORDS];
    uint32_t layer3d[KHDAYS_FRAME_PIXELS];
    uint32_t *elements; /* KE_WORDS each, then two words each: its picture's version and whether its texels are there */
    uint32_t count, room;
} KhdaysWholeKey;

/* A picture's version; *there: its texels are in memory (freed ones draw nothing) */
typedef uint32_t KhdaysWholeVersion(uint32_t image, uint32_t *there);

static inline int khdays_whole_page(int engine, int page)
{
    const int b = (page >= KHDAYS_2D_BBG && page < KHDAYS_2D_ABGEXT) || (page >= KHDAYS_2D_BBGEXT && page < KHDAYS_2D_VRAM);
    return b == engine;
}

static inline int khdays_whole_put(void *kept, const void *now, size_t bytes)
{
    if (memcmp(kept, now, bytes) == 0) {
        return 0;
    }
    memcpy(kept, now, bytes);
    return 1;
}

/* 1: engine `e`'s screen of `p` is the one `k` was last given. Otherwise `k` takes this one's inputs, to be drawn now. */
static inline int khdays_whole_same(KhdaysWholeKey *k, const KhdaysFramePackage *p, int e, KhdaysWholeVersion *version)
{
    const uint32_t n = p->elements[e].count, words = n * (KE_WORDS + 2u);
    uint32_t pages[KHDAYS_FRAME_2D_PAGES];
    int moved = !k->valid || k->count != n;
    if (words > k->room) {
        uint32_t *grown = (uint32_t *)realloc(k->elements, (size_t)words * sizeof(uint32_t));
        if (grown == NULL) {
            k->valid = 0;
            return 0;
        }
        memset(grown + k->room, 0, (size_t)(words - k->room) * sizeof(uint32_t));
        k->elements = grown;
        k->room = words;
    }
    for (int i = 0; i < KHDAYS_FRAME_2D_PAGES; ++i) {
        pages[i] = khdays_whole_page(e, i) ? p->mem2d_version[i] : 0u;
    }
    moved |= khdays_whole_put(k->desc, p->desc2d[e], sizeof(k->desc));
    moved |= khdays_whole_put(k->palette, p->palette2d + (e ? 0x400 : 0), sizeof(k->palette));
    moved |= khdays_whole_put(k->pages, pages, sizeof(k->pages));
    moved |= khdays_whole_put(k->cells, p->left_out_cells[e], sizeof(k->cells));
    moved |= khdays_whole_put(k->obj, p->left_out_obj[e], sizeof(k->obj));
    if (e == 0) {
        moved |= khdays_whole_put(k->layer3d, p->layer3d, sizeof(k->layer3d));
    }
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t *record = p->elements[e].records + i * KE_WORDS;
        uint32_t state[2] = {0, 0};
        state[0] = version(record[KE_IMAGE], &state[1]);
        moved |= khdays_whole_put(k->elements + i * (KE_WORDS + 2u), record, KE_WORDS * sizeof(uint32_t));
        moved |= khdays_whole_put(k->elements + i * (KE_WORDS + 2u) + KE_WORDS, state, sizeof(state));
    }
    k->count = n;
    k->valid = 1;
    return !moved;
}
#endif
