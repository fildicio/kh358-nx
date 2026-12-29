/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* hd_reload_ahead: which of a frame's missing 3D pictures the reload worker (core 2) reads while the render thread reads
 * the others. The render thread goes up the ids and still waits for every one, so nothing is drawn without its picture;
 * the worker is given them from the top down, and the two meet once. Pure: tools/tests/reload_ahead_test.sh. */
#ifndef KHDAYS_RELOAD_AHEAD_H
#define KHDAYS_RELOAD_AHEAD_H
#include <stdint.h>

#define KHDAYS_RELOAD_AHEAD_MOST 16u
#define KHDAYS_RELOAD_AHEAD_BYTES (24ull << 20) /* read and not placed yet: held in memory, whatever hd_tex_ram_mb says */

/* The bytes of picture `id` when this frame still has to place it, 0 when not; *freed whether it must be read again. */
typedef uint64_t (*KhdaysReloadWanted)(void *ctx, uint32_t id, int *freed);
/* Asks the worker for `id`: 1 queued now, 0 already queued or being read, -1 it would not take it. */
typedef int (*KhdaysReloadAsk)(void *ctx, uint32_t id);

/* Pictures above `id` (the one about to be read by the caller) asked of the worker. Those already read and waiting to
 * be placed count towards the bound, so asking again further up the ids never piles up more. Returns how many were new. */
static inline uint32_t khdays_reload_ahead(uint32_t id, uint32_t entries, KhdaysReloadWanted wanted, KhdaysReloadAsk ask,
                                           void *ctx)
{
    uint64_t bytes = 0u;
    uint32_t held = 0u, asked = 0u;
    for (uint32_t k = entries; k > id + 1u && held < KHDAYS_RELOAD_AHEAD_MOST; --k) {
        int freed = 0;
        const uint64_t n = wanted(ctx, k - 1u, &freed);
        if (n == 0u) {
            continue;
        }
        if (bytes + n > KHDAYS_RELOAD_AHEAD_BYTES) {
            break;
        }
        bytes += n;
        ++held;
        if (freed) {
            const int a = ask(ctx, k - 1u);
            if (a < 0) {
                break;
            }
            asked += (uint32_t)a;
        }
    }
    return asked;
}
#endif
