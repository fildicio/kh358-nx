/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
#ifndef KHDAYS_ALPHA_KIND_H
#define KHDAYS_ALPHA_KIND_H
#include <stddef.h>
#include <stdint.h>

/* What a picture's alpha is, in the shaders' 5 bits (native3d_deko3d.c's opaque_replacement, hd_3d_once): solid
 * at every texel, a cut-out (each texel clear or solid), or mixed (drawn a second time, translucent). Looked at
 * once, at the picture's first draw -- a room's first picture asks for a hundred at a time, and decoding each
 * texel's alpha held that picture for 220-330 ms (1222z, Twilight Town). A block compressed picture is answered
 * by its blocks here: a BC1 block's texels are all solid or clear by its index 3 alone, a BC3 block's are solid
 * when both its ends are, and the first texel that settles the answer ends the look.
 * tools/tests/alpha_kind_test.c holds it to the texel by texel answer. */
enum { KHDAYS_ALPHA_SOLID = 1, KHDAYS_ALPHA_MIXED = 2, KHDAYS_ALPHA_CUT = 3 };

/* the texels of a w x h picture inside the 4x4 block at (bx, by), a bit each */
static inline uint32_t khdays_alpha_inside(uint32_t w, uint32_t h, uint32_t bx, uint32_t by)
{
    const uint32_t cols = w - bx * 4u, rows = h - by * 4u;
    const uint32_t row = cols >= 4u ? 15u : (1u << cols) - 1u;
    uint32_t in = 0u;
    for (uint32_t y = 0; y < 4u && y < rows; ++y) {
        in |= row << (4u * y);
    }
    return in;
}

static inline int khdays_alpha_kind_bc1(const uint32_t *words, uint32_t w, uint32_t h)
{
    const uint32_t across = (w + 3u) / 4u, down = (h + 3u) / 4u;
    for (uint32_t by = 0; by < down; ++by) {
        for (uint32_t bx = 0; bx < across; ++bx) {
            const uint32_t *b = words + ((size_t)by * across + bx) * 2u;
            uint32_t threes;
            if ((b[0] & 0xffffu) > (b[0] >> 16)) {
                continue; /* the four-colour mode: no clear texel */
            }
            threes = b[1] & (b[1] >> 1) & 0x55555555u; /* index 3, the clear texel: its low bit */
            if (threes == 0u) {
                continue;
            }
#ifndef ALPHA_KIND_SABOTAGE_EDGE
            if ((bx + 1u) * 4u > w || (by + 1u) * 4u > h) { /* only those inside the picture */
                const uint32_t in = khdays_alpha_inside(w, h, bx, by);
                int any = 0;
                for (uint32_t k = 0; k < 16u; ++k) {
                    any |= ((threes >> (2u * k)) & 1u) != 0u && ((in >> k) & 1u) != 0u;
                }
                if (!any) {
                    continue;
                }
            }
#endif
            return KHDAYS_ALPHA_CUT; /* BC1 has no alpha between */
        }
    }
    return KHDAYS_ALPHA_SOLID;
}

/* Never CUT: a BC3 picture's smaller copies keep averaged alpha (opaque_replacement says why), so one clear
 * texel is as good as mixed */
static inline int khdays_alpha_kind_bc3(const uint32_t *words, uint32_t w, uint32_t h)
{
    const uint32_t across = (w + 3u) / 4u, down = (h + 3u) / 4u;
    for (uint32_t by = 0; by < down; ++by) {
        for (uint32_t bx = 0; bx < across; ++bx) {
            const uint32_t *b = words + ((size_t)by * across + bx) * 4u;
            const uint32_t a0 = b[0] & 255u, a1 = (b[0] >> 8) & 255u;
            const uint64_t bits = (uint64_t)(b[0] >> 16) | (uint64_t)b[1] << 16;
            uint32_t in;
#ifdef ALPHA_KIND_SABOTAGE_ENDS
            if (a0 >= 248u && a1 >= 248u) { /* the six-value mode's own clear texel forgotten */
#else
            if (a0 > a1 && a1 >= 248u) {
#endif
                continue; /* every value lies between the ends */
            }
            if (a0 >= 248u && bits == 0u) {
                continue; /* every texel a0 */
            }
            in = khdays_alpha_inside(w, h, bx, by);
            for (uint32_t k = 0; k < 16u; ++k) {
                const uint32_t i = (uint32_t)(bits >> (3u * k)) & 7u;
                uint32_t a;
                if (((in >> k) & 1u) == 0u) {
                    continue;
                }
                if (a0 > a1) {
                    a = i == 0u ? a0 : i == 7u ? a1 : ((7u - i) * a0 + i * a1) / 7u;
                } else {
                    a = i == 0u ? a0 : i == 5u ? a1 : i == 6u ? 0u : i == 7u ? 255u : ((5u - i) * a0 + i * a1) / 5u;
                }
                if (a < 248u) {
                    return KHDAYS_ALPHA_MIXED;
                }
            }
        }
    }
    return KHDAYS_ALPHA_SOLID;
}

static inline int khdays_alpha_kind_rgba(const uint32_t *rgba, size_t n)
{
    int clear = 0;
    for (size_t k = 0; k < n; ++k) {
        const uint32_t a = rgba[k] >> 24;
        if (a < 8u) {
            clear = 1;
        } else if (a < 248u) {
            return KHDAYS_ALPHA_MIXED;
        }
    }
    return clear ? KHDAYS_ALPHA_CUT : KHDAYS_ALPHA_SOLID;
}

#endif
