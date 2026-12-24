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
 *   before their smaller copies), so the cut-out test sees what the RGBA8 path would; the smaller levels
 *   keep their own alphas (the RGBA8 path averages the cut ones there: the same edge, a little softer). */
#ifndef KHDAYS_KBC_ADAPT_H
#define KHDAYS_KBC_ADAPT_H

#include <stdint.h>

#define KHDAYS_KBC_TAKE 0       /* the blocks as they are */
#define KHDAYS_KBC_TO_BC1 1     /* an opaque material's BC3: khdays_kbc_bc3_to_bc1 */
#define KHDAYS_KBC_CUT_BASE 2   /* a cut-out's soft BC3: khdays_kbc_bc3_cut_base */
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

#endif
