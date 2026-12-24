/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* cutblack2: a replacement texture that is plainly blank where the game's own texture is not is refused at
 * resolution (the polygon then draws the DS texture), whatever made the pack's file or the slot's name wrong
 * (a stale name, a palette that is a placeholder, a bad export): no texture pack can turn a lit world into solid
 * black. Only the two clear cases are refused (all black, all clear) so a good replacement, including a darker
 * or recoloured one, is taken exactly as before. Pure C: tools/tests/replacement_vet_test.c. */
#ifndef KHDAYS_REPLACEMENT_VET_H
#define KHDAYS_REPLACEMENT_VET_H

#include <stdint.h>

#define KHDAYS_VET_OK 0
#define KHDAYS_VET_DARK 1  /* every solid texel black, the game's has light ones */
#define KHDAYS_VET_CLEAR 2 /* (nearly) no solid texel, the game's has them */

/* Whether the replacement alone is blank: OK (not blank: it is never refused, whatever the game's texture), CLEAR or
 * DARK (refused where the game's is lit: khdays_vet_replacement). `info_bc`: 0 RGBA8 words (R in the low byte), 1 BC1,
 * 3 BC3 (the base level's blocks first, w x h). It stops as soon as 2% of all the texels are seen solid and lit. */
static inline int khdays_vet_blank(int info_bc, const uint32_t *words, uint32_t w, uint32_t h)
{
    uint32_t solid = 0, lit = 0, total = 0;
    if (words == NULL || w == 0u || h == 0u) {
        return KHDAYS_VET_OK;
    }
    const uint32_t all = info_bc == 0 ? w * h : ((w + 3u) / 4u) * ((h + 3u) / 4u) * 16u;
    if (info_bc == 0) {
        for (uint32_t i = 0; i < w * h; ++i) {
            const uint32_t v = words[i];
            const uint32_t m = (v & 255u) > ((v >> 8) & 255u) ? (v & 255u) : ((v >> 8) & 255u);
            const uint32_t mx = m > ((v >> 16) & 255u) ? m : ((v >> 16) & 255u);
            ++total;
            if ((v >> 24) >= 128u) {
                ++solid;
                lit += mx >= 24u;
            }
            if (lit * 50u >= all) {
                return KHDAYS_VET_OK;
            }
        }
    } else {
        const uint32_t per = info_bc == 1 ? 2u : 4u, bw = (w + 3u) / 4u, bh = (h + 3u) / 4u;
        for (uint32_t k = 0; k < bw * bh; ++k) {
            const uint32_t *blk = words + (size_t)k * per;
            const uint32_t cw = blk[per == 2u ? 0 : 2];
            uint32_t solid_texels = 16u;
            uint32_t mx = 0;
            for (uint32_t e = 0; e < 2u; ++e) {
                const uint32_t c = (cw >> (16u * e)) & 0xffffu;
                const uint32_t r = (c >> 11) << 3, g = ((c >> 5) & 63u) << 2, b = (c & 31u) << 3;
                const uint32_t m = r > g ? (r > b ? r : b) : (g > b ? g : b);
                mx = m > mx ? m : mx;
            }
            if (per == 4u) {
                /* BC3: the alpha endpoints stand for the block (both under 128: a clear block) */
                const uint32_t a0 = blk[0] & 255u, a1 = (blk[0] >> 8) & 255u;
                solid_texels = (a0 >= 128u || a1 >= 128u) ? 16u : 0u;
            }
            total += 16u;
            solid += solid_texels;
            lit += mx >= 24u ? solid_texels : 0u;
            if (lit * 50u >= all) {
                return KHDAYS_VET_OK;
            }
        }
    }
    if (solid * 50u < total) {
        return KHDAYS_VET_CLEAR; /* under 2% solid: the game's has a quarter or more */
    }
    if (lit * 50u < solid) {
        return KHDAYS_VET_DARK; /* under 2% of the solid texels lit */
    }
    return KHDAYS_VET_OK;
}

/* `ds`: the game's texture decoded (texdecode.h: 5-bit r,g,b in bits 0-14, alpha 0-31 in bits 16-20), `n` texels;
 * `blank`: khdays_vet_blank's answer for the replacement. */
static inline int khdays_vet_replacement(int blank, const uint32_t *ds, uint32_t n)
{
    uint32_t ds_solid = 0, ds_lit = 0;
    if (blank == KHDAYS_VET_OK || ds == NULL || n == 0u) {
        return KHDAYS_VET_OK;
    }
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t v = ds[i], r = v & 31u, g = (v >> 5) & 31u, b = (v >> 10) & 31u;
        if (((v >> 16) & 31u) >= 16u) {
            ++ds_solid;
            ds_lit += (r > g ? (r > b ? r : b) : (g > b ? g : b)) >= 6u;
        }
    }
    if (ds_solid * 4u < n || ds_lit * 4u < ds_solid) {
        return KHDAYS_VET_OK; /* the game's own is mostly clear or dark: nothing to compare against */
    }
    return blank;
}

#endif
