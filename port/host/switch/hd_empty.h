/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gpu2d_empty: where a replacement picture shows nothing, as compose2d_split_empty.hlsl reads it
 * (compose.h's KD_EMPTY_MAP). Built on the CPU when a picture is filled (hd_deko3d.c) and by the host
 * proof (tools/tests/gpu2d_empty_proof.c) from the same texels the shader reads.
 *
 * Why: a DS dot whose replacement tile or element image is read at all is composed again at every
 * place of it (KD_PLACE_USED makes it PRE_EACH), even where every texel it can read is clear -- the
 * HUD's full-screen frames and the HD tile sheets' empty tiles made ~95% of engine A's dots PRE_EACH
 * for nothing. With the map the shader returns the 0 those reads give without marking the dot.
 *
 * A summary: one header word (the kind in bits 28-31, the bits' count in 0-27), then the bits (1: the
 * tile or block holds a texel that can show):
 * - KHDAYS_EMPTY_TILES (a tile sheet kd_hd reads): a bit per tile, the tile's texels at every size
 *   kd_hd_colour can read (its smaller copies while the tile's side stays even); a texel shows when its
 *   alpha is not 0 (an indexed sheet: its palette index is not 0).
 * - KHDAYS_EMPTY_BLOCKS (an element's image): a bit per 8x8 texel block, two bitmaps of `count` words --
 *   the direct elements' (alpha not 0), then the indexed ones' (KET_OPAQUE). */
#ifndef KHDAYS_HD_EMPTY_H
#define KHDAYS_HD_EMPTY_H

#include <stdint.h>
#include <string.h>

#define KHDAYS_EMPTY_TILES 1u
#define KHDAYS_EMPTY_BLOCKS 2u

/* Whether kd_hd reads the picture as a tile sheet (its own test of the info word). */
static inline int khdays_empty_is_sheet(uint32_t info)
{
    return (info & 4u) == 0u && (info >> 16) != 0u && ((info >> 8) & 0xffu) != 0u;
}

/* The summary's words for a w x h picture with entry info `info` (0: none for it). */
static inline uint32_t khdays_empty_words(uint32_t w, uint32_t h, uint32_t info)
{
    if (w == 0u || h == 0u) {
        return 0u;
    }
    if (khdays_empty_is_sheet(info)) {
        const uint32_t side = 8u * ((info >> 8) & 0xffu);
        const uint32_t tiles = (info >> 16) * ((h + side - 1u) / side);
        return tiles >= (1u << 28) ? 0u : 1u + (tiles + 31u) / 32u;
    }
    return 1u + 2u * ((((w + 7u) / 8u) * ((h + 7u) / 8u) + 31u) / 32u);
}

/* Writes the summary (khdays_empty_words words) of the picture whose base texels are `level0` (RGBA8 or
 * indexed words, as the shader reads them) and its smaller copies `mips` (khdays_mips_words' levels, NULL:
 * none), `info` its entry's info word (bit 3: kd_hd_colour may read the smaller copies). */
static inline void khdays_empty_build(uint32_t *out, const uint32_t *level0, const uint32_t *mips, uint32_t w,
                                      uint32_t h, uint32_t info)
{
    const uint32_t words = khdays_empty_words(w, h, info);
    if (words == 0u) {
        return;
    }
    memset(out, 0, (size_t)words * 4u);
    if (khdays_empty_is_sheet(info)) {
        const uint32_t columns = info >> 16;
        uint32_t side = 8u * ((info >> 8) & 0xffu);
        const uint32_t tiles = columns * ((h + side - 1u) / side);
        const uint32_t *texels = level0;
        uint32_t lw = w, lh = h;
        out[0] = (KHDAYS_EMPTY_TILES << 28) | tiles;
        for (;;) {
            for (uint32_t y = 0; y < lh; ++y) {
                const uint32_t *row = texels + (size_t)y * lw;
                uint32_t tile = (y / side) * columns;
                for (uint32_t col = 0, x = 0; col < columns && x < lw && tile < tiles; ++col, ++tile) {
                    const uint32_t end = lw - x < side ? lw : x + side;
                    uint32_t any = 0u; /* a tile's row at once: a texel at a time took divisions (30 Dec: 40 ms a sheet) */
                    if ((out[1u + tile / 32u] >> (tile % 32u) & 1u) != 0u) {
                        x = end; /* known to show */
                        continue;
                    }
                    for (; x < end; ++x) {
                        any |= row[x];
                    }
                    if ((any & ((info & 1u) != 0u ? 0xffu : 0xff000000u)) != 0u) {
                        out[1u + tile / 32u] |= 1u << (tile % 32u);
                    }
                }
            }
            /* kd_hd_colour's walk down the smaller copies: on while the side halves evenly */
#if defined(KHDAYS_EMPTY_SABOTAGE) && KHDAYS_EMPTY_SABOTAGE == 2
            break; /* the test's sabotage: the smaller copies left out */
#endif
            if ((info & 8u) == 0u || mips == NULL || (side & 1u) != 0u) {
                break;
            }
            texels = texels == level0 ? mips : texels + (size_t)lw * lh;
            lw = lw > 1u ? lw >> 1 : 1u;
            lh = lh > 1u ? lh >> 1 : 1u;
            side >>= 1;
        }
        return;
    }
    {
        const uint32_t bw = (w + 7u) / 8u, per = (bw * ((h + 7u) / 8u) + 31u) / 32u;
        out[0] = (KHDAYS_EMPTY_BLOCKS << 28) | per;
        for (uint32_t y = 0; y < h; ++y) {
            uint32_t bit = (y / 8u) * bw;
            for (uint32_t x = 0; x < w; ++bit) {
                const uint32_t end = w - x < 8u ? w : x + 8u;
                uint32_t t = 0u; /* the block's row: any texel's bits */
                for (; x < end; ++x) {
                    t |= level0[(size_t)y * w + x];
                }
                if ((t >> 24) != 0u) {
                    out[1u + bit / 32u] |= 1u << (bit % 32u);
                }
                if ((t & 0x100u) != 0u) { /* KET_OPAQUE */
                    out[1u + per + bit / 32u] |= 1u << (bit % 32u);
                }
            }
        }
    }
}

#endif
