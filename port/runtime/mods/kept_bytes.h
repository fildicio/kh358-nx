/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* kept_bytes: what a replacement (textures.h) keeps in the CPU's heap, for the 5-minute "mem: consumers:" line.
 * Pure: the same words the renderer reads at `rgba` (RGBA8 words, with their smaller copies when KHDAYS_REPLACEMENT_SMALLER,
 * or BC1/BC3 blocks). tools/tests/kept_bytes_test.sh. */
#ifndef KHDAYS_KEPT_BYTES_H
#define KHDAYS_KEPT_BYTES_H

#include <stdint.h>

#include "../../gfx/mips.h"

#define KHDAYS_KEPT_INFO_SMALLER 0x40u
#define KHDAYS_KEPT_INFO_BC1 0x80u
#define KHDAYS_KEPT_INFO_BC3 0x100u

static inline uint64_t khdays_replacement_bytes(int width, int height, uint32_t info)
{
    uint64_t words;
    if (width <= 0 || height <= 0) {
        return 0;
    }
    if (info & KHDAYS_KEPT_INFO_BC1) {
        words = khdays_bc_words((uint32_t)width, (uint32_t)height, 2u);
    } else if (info & KHDAYS_KEPT_INFO_BC3) {
        words = khdays_bc_words((uint32_t)width, (uint32_t)height, 4u);
    } else {
        words = (uint64_t)width * (uint64_t)height;
        if (info & KHDAYS_KEPT_INFO_SMALLER) {
            words += khdays_mips_words((uint32_t)width, (uint32_t)height);
        }
    }
#ifdef KEPT_BYTES_SABOTAGE
    return words * 2u; /* a wrong word size: the test must fail */
#endif
    return words * 4u;
}

#endif
