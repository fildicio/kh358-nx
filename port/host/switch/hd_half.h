/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* hd_half: a mod's tile sheet at 8 times the DS's size, kept on the card without its full-size level.
 * kd_hd_colour (gfx/compose.h) reads a sheet's smaller copy while two of its texels or more come under a pixel:
 * with the 2D at 4 times the DS's size or less, a sheet at 8 times is never read at its full size (but for a sprite
 * the game itself enlarges). Its smaller copies alone are then the same sheet at 4 times with its own smaller
 * copies: the same texels read, a quarter of the memory (1221zc: 12 sheets, 74 MB). */
#ifndef KHDAYS_HD_HALF_H
#define KHDAYS_HD_HALF_H

#include <stdint.h>

/* Whether the sheet (`info` its entry's word, `tiles`/`indexed` its kinds' bits, `smaller` whether it has smaller
 * copies) can go without its full size, the 2D drawn at up to `most` times the DS's size. */
static inline int khdays_hd_half_can(uint32_t info, uint32_t tiles, uint32_t other_kinds, int smaller, uint32_t w,
                                     uint32_t h, int most)
{
    return smaller && (info & tiles) != 0u && (info & other_kinds) == 0u && ((info >> 8) & 255u) == 8u &&
           most >= 1 && most <= 4 && w >= 2u && h >= 2u && (w & 1u) == 0u && (h & 1u) == 0u;
}

/* The entry's info word of the sheet at half its size. */
static inline uint32_t khdays_hd_half_info(uint32_t info)
{
    return (info & ~0xff00u) | ((info >> 8) & 255u) / 2u << 8;
}

#endif
