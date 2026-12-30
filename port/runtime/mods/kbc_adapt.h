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
 *   see-through as soon as they were far enough for a smaller level.
 * - Every BC3 kept, its alphas put so that both readers agree (khdays_kbc_bc3_agree): our encoder and shaders number
 *   a block's alphas a0, the ones between, a1; BC3 itself, which the texture unit reads (hd_hw_tex), a0, a1, the ones
 *   between. "Clear" (7 of 255..0) came out 36 of 255 there: pale see-through rectangles around Twilight Town's
 *   hills, houses and woods (30 Dec). */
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

/* The same texel as the texture unit reads it: BC3's own numbering. */
static inline uint32_t khdays_kbc_bc3_alpha_unit(uint32_t aw0, uint32_t aw1, uint32_t k)
{
    const uint32_t a0 = aw0 & 255u, a1 = (aw0 >> 8) & 255u;
    const uint64_t bits = (uint64_t)(aw0 >> 16) | (uint64_t)aw1 << 16;
    const uint32_t i = (uint32_t)(bits >> (3u * k)) & 7u;
    if (i < 2u) {
        return i == 0u ? a0 : a1;
    }
    if (a0 > a1) {
        return ((8u - i) * a0 + (i - 1u) * a1) / 7u;
    }
    return i == 6u ? 0u : i == 7u ? 255u : ((6u - i) * a0 + (i - 1u) * a1) / 5u;
}

/* One try of khdays_kbc_bc3_alpha_put: the texels `t` with the ends a0 and a1, each at the index both numberings read
 * nearest to it, 0 and 255 only where both read exactly that. The words in `aw`; how far off it is. */
static inline uint32_t khdays_kbc_bc3_alpha_try(const uint8_t *t, uint32_t a0, uint32_t a1, uint32_t *aw)
{
    int ours[8], unit[8];
    uint64_t bits = 0;
    uint32_t off = 0;
    for (uint32_t i = 0; i < 8u; ++i) {
        ours[i] = (int)khdays_kbc_bc3_alpha(a0 | a1 << 8 | i << 16, 0u, 0u);
        unit[i] = (int)khdays_kbc_bc3_alpha_unit(a0 | a1 << 8 | i << 16, 0u, 0u);
    }
    for (uint32_t k = 0; k < 16u; ++k) {
        const int want = t[k];
        uint32_t best = 0, least = UINT32_MAX;
        for (uint32_t i = 0; i < 8u; ++i) {
            const int d = ours[i] - want, e = unit[i] - want;
            const uint32_t miss = (uint32_t)(d * d + e * e);
            if (miss < least) {
                least = miss;
                best = i;
            }
        }
        bits |= (uint64_t)best << (3u * k);
        off += (want == 0 || want == 255) && least != 0u ? 1u << 24 : least;
    }
    aw[0] = a0 | a1 << 8 | (uint32_t)(bits & 0xFFFFu) << 16;
    aw[1] = (uint32_t)(bits >> 16);
    return off;
}

/* A block's alpha words holding the 16 alphas `t` for both numberings: 0 and 255 exactly, the ones between within a
 * fifth of the block's own spread. The six-value mode (a0 <= a1) has 0 and 255 at 6 and 7 in both; a block with no 0
 * may be nearer in the eight-value one. */
static inline void khdays_kbc_bc3_alpha_put(uint32_t *w, const uint8_t *t)
{
    uint32_t lo = 255u, hi = 0u, clear = 0u, inner = 0u;
    for (uint32_t k = 0; k < 16u; ++k) {
        clear |= t[k] == 0u;
        if (t[k] != 0u && t[k] != 255u) {
            inner = 1u;
            lo = t[k] < lo ? t[k] : lo;
            hi = t[k] > hi ? t[k] : hi;
        }
    }
    if (!inner) { /* 0 and 255 alone */
        lo = 0u;
        hi = 255u;
    }
    /* the last index reads a1 in ours and 4/5 of the way in the unit's: a1 a little past hi, so they fall around it */
    uint32_t end = inner ? lo + ((hi - lo) * 10u + 4u) / 9u : hi, aw[2];
    uint32_t off = khdays_kbc_bc3_alpha_try(t, lo, end < 255u ? end : 255u, w);
    if (off != 0u && !clear) {
        uint32_t top = 0u;
        for (uint32_t k = 0; k < 16u; ++k) {
            top = t[k] > top ? t[k] : top;
        }
        const uint32_t down = ((top - lo) * 14u + 6u) / 13u;
        if (down != 0u && khdays_kbc_bc3_alpha_try(t, top, down < top ? top - down : 0u, aw) < off) {
            w[0] = aw[0];
            w[1] = aw[1];
        }
    }
}

/* Every one of `blocks` BC3 blocks whose alphas the two numberings read differently, put again so that they agree. */
static inline void khdays_kbc_bc3_agree(uint32_t *bc3, uint32_t blocks)
{
#ifdef KHDAYS_KBC_SABOTAGE_AGREE
    return;
#endif
    for (uint32_t b = 0; b < blocks; ++b) {
        uint32_t *w = bc3 + b * 4u;
        const uint32_t a0 = w[0] & 255u, a1 = (w[0] >> 8) & 255u;
        if (((w[0] >> 16) == 0u && w[1] == 0u) || (a0 == a1)) {
            continue; /* one alpha all over (most of a picture), or the same between as at the ends */
        }
        uint8_t t[16];
        uint32_t differ = 0u;
        for (uint32_t k = 0; k < 16u; ++k) {
            t[k] = (uint8_t)khdays_kbc_bc3_alpha(w[0], w[1], k);
            differ |= t[k] ^ khdays_kbc_bc3_alpha_unit(w[0], w[1], k);
        }
        if (differ != 0u) {
            khdays_kbc_bc3_alpha_put(w, t);
        }
    }
}

/* The first `blocks` BC3 blocks' alphas cut at `least` (1-255): the six-value mode, whose
 * 7 is 255 and 6 is 0 in both numberings: 7 where the decoded alpha is >= least, else 6. The colour words untouched. */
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
            bits |= (uint64_t)(kept ? 7u : 6u) << (3u * k);
        }
        w[0] = 255u << 8 | (uint32_t)(bits & 0xFFFFu) << 16;
        w[1] = (uint32_t)(bits >> 16);
    }
}

/* The smaller levels of a w x h BC3 picture (khdays_bc_words' layout) whose base is cut: each texel's alpha the
 * average of the four under it (gfx/mips.c's rule), as khdays_kbc_bc3_alpha_put holds it. `plane`: w * h bytes to work in. */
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
            uint8_t t[16];
            for (uint32_t k = 0; k < 16u; ++k) {
                uint32_t x = b % bw * 4u + (k & 3u), y = b / bw * 4u + k / 4u;
                x = x < nw ? x : nw - 1u;
                y = y < nh ? y : nh - 1u;
                t[k] = plane[y * nw + x];
            }
            khdays_kbc_bc3_alpha_put(bc3 + b * 4u, t);
        }
        bc3 += bw * bh * 4u;
        w = nw;
        h = nh;
    }
}

#endif
