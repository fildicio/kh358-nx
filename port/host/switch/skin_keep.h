/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
#ifndef KHDAYS_SKIN_KEEP_H
#define KHDAYS_SKIN_KEEP_H
/* Which sealed batches of skinning requests may go (skin_deko3d.c khdays_skin_nx_shown). A picture's list names the rows of
 * its own batch and of the one before (its first models are drawn before the VBlank seals that one). The window can be held
 * on a picture (24 Dec: 299 ms on its 2D, a cutscene starting) while the game shows six lists more: its batch went, five
 * lists behind, before the picture's 3D was recorded, and the room was blank with the sky alone behind it: the green flash.
 * So the picture the window has (`held`, 0 none) keeps both however far the game gets; then the others go sooner, so that of
 * the eight slots one is always free for the next list. tools/tests/skin_keep_test.c. */
#include <stdint.h>

static inline int khdays_skin_batch_done(uint32_t serial, uint32_t now, uint32_t held)
{
#ifndef SKIN_KEEP_SABOTAGE
    if (held != 0u && (serial == held || serial + 1u == held)) {
        return 0;
    }
    if (held != 0u && now - held > 5u) {
        return now - serial > 3u;
    }
#endif
    (void)held;
    return now - serial > 5u;
}
#endif
