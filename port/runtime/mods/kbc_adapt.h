/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* hd_bc_more (settings.ini): a .kbc the material would otherwise refuse, adapted at load instead of the
 * texture falling back to RGBA8 (4 bytes a texel in the HD buffer, read uncompressed by the 3D shaders).
 * textures.c take_kbc uses it; tools/tests/kbc_adapt_test.c proves it against bc_decode.hlsli.
 *
 * - An opaque material's BC3 (its PNG had some alpha the material ignores): the colour blocks kept as
 *   BC1 (half the bytes again), exactly: BC3's colour block always takes the four-colour palette, BC1
 *   takes it only when c0 > c1, so c0 < c1 swaps the endpoints and flips each index's low bit (the
 *   palette's order reversed), and c0 == c1 (one colour; BC1 would turn index 3 clear) sends every
 *   index to 0.
 * - A cut-out material's BC3 whose alphas are not all 0 or 255: the base level's alpha blocks rewritten
 *   as 255 where the decoded alpha is >= `least`, else 0 (what model_load.cpp does to a PNG's texels
 *   before their smaller copies), so the cut-out test sees what the RGBA8 path would; the smaller levels'
 *   alphas are the averages of the cut ones, as that path's (to a seventh). They kept their own until 28 Dec:
 *   Twilight Town's clock tower has its walls' picture at 88 of 255 under a cutoff of 32, and its walls went
 *   see-through as soon as they were far enough for a smaller level. */
#ifndef KHDAYS_KBC_ADAPT_H
#define KHDAYS_KBC_ADAPT_H

#include <stdint.h>

#define KHDAYS_KBC_TAKE 0       /* the blocks as they are */
#define KHDAYS_KBC_TO_BC1 1     /* an opaque material's BC3: khdays_kbc_bc3_to_bc1 */
#define KHDAYS_KBC_CUT_BASE 2   /* a cut-out's soft BC3: khdays_kbc_bc3_cut_base, then _cut_smaller */
#define KHDAYS_KBC_REFUSE (-1)  /* `why` says why; the caller draws the PNG's texels */

/* What take_kbc does with a .kbc (`bc1`: its format is BC1, `binary`: its flag bit 0, every base alpha
 * 0 or 255) for a material taking the alpha as `alpha` (0 kept, 1 all opaque, 2 cut out at `least`);
 * `more` is hd_bc_more. With it off: hd_bc's own rules. */
static inline int khdays_kbc_choice(int bc1, int binary, int alpha, int least, int more, const char **why)
{
    *why = 0;
    if (bc1 || alpha == 0) {
        return KHDAYS_KBC_TAKE;
    }
    if (alpha == 1) {
        if (more) {
            return KHDAYS_KBC_TO_BC1;
        }
        *why = "opaque material, BC3 .kbc (its PNG has alpha)";
        return KHDAYS_KBC_REFUSE;
    }
    if (least < 1 || least > 255) {
        *why = "cut-out at a cutoff of 0 or past 255";
        return KHDAYS_KBC_REFUSE;
    }
    if (binary) {
        return KHDAYS_KBC_TAKE;
    }
    if (more) {
        return KHDAYS_KBC_CUT_BASE;
    }
    *why = "cut-out material, BC3 .kbc with soft alpha";
    return KHDAYS_KBC_REFUSE;
}

/* `blocks` BC3 blocks (4 words each) to BC1 (2 words each), `out` holding blocks * 2 words. */
static inline void khdays_kbc_bc3_to_bc1(const uint32_t *bc3, uint32_t *out, uint32_t blocks)
{
    for (uint32_t b = 0; b < blocks; ++b) {
        const uint32_t cw0 = bc3[b * 4u + 2u], cw1 = bc3[b * 4u + 3u];
        const uint32_t c0 = cw0 & 0xFFFFu, c1 = cw0 >> 16;
        if (c0 > c1) {
            out[b * 2u] = cw0;
            out[b * 2u + 1u] = cw1;
        } else if (c0 < c1) {
            out[b * 2u] = c1 | c0 << 16;
#ifdef KHDAYS_KBC_SABOTAGE_SWAP
            out[b * 2u + 1u] = cw1;
#else
            out[b * 2u + 1u] = cw1 ^ 0x55555555u;
#endif
        } else {
            out[b * 2u] = cw0;
            out[b * 2u + 1u] = 0u;
        }
    }
}

/* One BC3 alpha block's texel k (0-15): bc_decode.hlsli's bc3_alpha, the 48 index bits as one integer. */
static inline uint32_t khdays_kbc_bc3_alpha(uint32_t aw0, uint32_t aw1, uint32_t k)
{
    const uint32_t a0 = aw0 & 255u, a1 = (aw0 >> 8) & 255u;
    const uint64_t bits = (uint64_t)(aw0 >> 16) | (uint64_t)aw1 << 16;
    const uint32_t i = (uint32_t)(bits >> (3u * k)) & 7u;
    if (a0 > a1) {
        return i == 0u ? a0 : i == 7u ? a1 : ((7u - i) * a0 + i * a1) / 7u;
    }
    return i == 0u ? a0 : i == 5u ? a1 : i == 6u ? 0u : i == 7u ? 255u : ((5u - i) * a0 + i * a1) / 5u;
}

/* The first `blocks` BC3 blocks' alphas cut at `least` (1-255): a0 = 255, a1 = 0 (the eight-value
 * mode), index 0 (255) where the decoded alpha is >= least, else 7 (0). The colour words untouched. */
static inline void khdays_kbc_bc3_cut_base(uint32_t *bc3, uint32_t blocks, uint32_t least)
{
    for (uint32_t b = 0; b < blocks; ++b) {
        uint32_t *w = bc3 + b * 4u;
        uint64_t bits = 0;
        for (uint32_t k = 0; k < 16u; ++k) {
#ifdef KHDAYS_KBC_SABOTAGE_CUT
            const int kept = khdays_kbc_bc3_alpha(w[0], w[1], k) > least;
#else
            const int kept = khdays_kbc_bc3_alpha(w[0], w[1], k) >= least;
#endif
            if (!kept) {
                bits |= (uint64_t)7u << (3u * k);
            }
        }
        w[0] = 255u | (uint32_t)(bits & 0xFFFFu) << 16;
        w[1] = (uint32_t)(bits >> 16);
    }
}

/* The smaller levels of a w x h BC3 picture (khdays_bc_words' layout) whose base is cut: each texel's alpha the
 * average of the four under it (gfx/mips.c's rule), in sevenths of 255. `plane`: w * h bytes to work in. */
static inline void khdays_kbc_bc3_cut_smaller(uint32_t *bc3, uint32_t w, uint32_t h, uint8_t *plane)
{
    const uint32_t across = (w + 3u) / 4u;
    for (uint32_t y = 0; y < h; ++y) {
        for (uint32_t x = 0; x < w; ++x) {
            const uint32_t *b = bc3 + (y / 4u * across + x / 4u) * 4u;
            plane[y * w + x] = (uint8_t)khdays_kbc_bc3_alpha(b[0], b[1], (y & 3u) * 4u + (x & 3u));
        }
    }
#ifdef KHDAYS_KBC_SABOTAGE_SMALLER
    return;
#endif
    bc3 += across * ((h + 3u) / 4u) * 4u;
    while (w > 1u || h > 1u) {
        const uint32_t nw = w > 1u ? w / 2u : 1u, nh = h > 1u ? h / 2u : 1u;
        const uint32_t bw = (nw + 3u) / 4u, bh = (nh + 3u) / 4u;
        /* in place: a texel is written at or before the first of the four it is made of */
        for (uint32_t y = 0; y < nh; ++y) {
            const uint32_t y0 = y * 2u < h ? y * 2u : h - 1u, y1 = y0 + 1u < h ? y0 + 1u : y0;
            for (uint32_t x = 0; x < nw; ++x) {
                const uint32_t x0 = x * 2u < w ? x * 2u : w - 1u, x1 = x0 + 1u < w ? x0 + 1u : x0;
                plane[y * nw + x] = (uint8_t)(((uint32_t)plane[y0 * w + x0] + plane[y0 * w + x1] + plane[y1 * w + x0] +
                                               plane[y1 * w + x1] + 2u) / 4u);
            }
        }
        for (uint32_t b = 0; b < bw * bh; ++b) {
            uint64_t bits = 0;
            for (uint32_t k = 0; k < 16u; ++k) {
                uint32_t x = b % bw * 4u + (k & 3u), y = b / bw * 4u + k / 4u;
                x = x < nw ? x : nw - 1u;
                y = y < nh ? y : nh - 1u;
                /* index i stands for (7 - i) / 7 of 255 */
                bits |= (uint64_t)(7u - (plane[y * nw + x] * 7u + 127u) / 255u) << (3u * k);
            }
            bc3[b * 4u] = 255u | (uint32_t)(bits & 0xFFFFu) << 16;
            bc3[b * 4u + 1u] = (uint32_t)(bits >> 16);
        }
        bc3 += bw * bh * 4u;
        w = nw;
        h = nh;
    }
}

#endif
