/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* skin_keep.h: the window held on a picture for any number of lists finds its two batches, and the game always a free slot. */
#include "../../port/host/switch/skin_keep.h"
#include <stdio.h>
#include <string.h>
enum { SLOTS = 8 };
static uint32_t slot[SLOTS];
static int seal(uint32_t now, uint32_t held)
{
    int at = -1;
    for (int i = 0; i < SLOTS; ++i) {
        at = slot[i] == 0 ? i : at;
    }
    if (at < 0) {
        return 0;
    }
    slot[at] = now;
    for (int i = 0; i < SLOTS; ++i) {
        if (slot[i] != 0 && khdays_skin_batch_done(slot[i], now, held)) {
            slot[i] = 0;
        }
    }
    return 1;
}
static int has(uint32_t serial)
{
    for (int i = 0; i < SLOTS; ++i) {
        if (slot[i] == serial) {
            return 1;
        }
    }
    return 0;
}
int main(void)
{
    int lost = 0, full = 0;
    for (uint32_t behind = 0; behind < 80; ++behind) { /* the lists the game shows while the window is held */
        uint32_t now = 0, held = 0;
        memset(slot, 0, sizeof(slot));
        for (int picture = 0; picture < 40; ++picture) {
            const uint32_t lists = picture % 7 == 3 ? behind : 1u + (uint32_t)picture % 2u;
            full += !seal(++now, held);
            held = now; /* the window takes the newest picture */
            for (uint32_t i = 0; i < lists; ++i) {
                full += !seal(++now, held);
            }
            lost += !has(held) || (held > 1u && !has(held - 1u)); /* its 3D recorded only now */
        }
    }
    printf("skin_keep_test: %s (%d pictures lost their rows, %d lists found no slot)\n", lost || full ? "FAIL" : "PASS", lost, full);
    return lost || full;
}
