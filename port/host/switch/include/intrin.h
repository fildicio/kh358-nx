/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* intrin.h for the Switch build (port/host/switch): the MSVC intrinsics the portable sources
 * call, each mapped to the compiler's own builtins. */
#ifndef KHDAYS_SWITCH_INTRIN_H
#define KHDAYS_SWITCH_INTRIN_H

#ifdef __cplusplus
extern "C" {
#endif

/* Searches the mask for its highest set bit: 1 with its index, 0 when none is set. `unsigned long`
 * is 64 bits here (MSVC's is 32), so the index counts down from the width the builtin counts in:
 * 31 - clzl gave -32 for 1, and textures.c indexed its blocks with that. */
static inline unsigned char _BitScanReverse(unsigned long *index, unsigned long value)
{
    if (value == 0) {
        return 0;
    }
    *index = (unsigned long)(sizeof(unsigned long) * 8u - 1u - (unsigned)__builtin_clzl(value));
    return 1;
}

/* ... and for its lowest. */
static inline unsigned char _BitScanForward(unsigned long *index, unsigned long value)
{
    if (value == 0) {
        return 0;
    }
    *index = (unsigned long)__builtin_ctzl(value);
    return 1;
}

#ifdef __cplusplus
}
#endif

#endif
