/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The BC1/BC3 decode's exactness harness (port/shaders/bc_decode.hlsli, scripts/bc_encode.py).
 *
 * bc_decode.hlsli is one source compiled two ways: as HLSL in the shaders that read a replacement's
 * texels (g3d_polygon.hlsli's hd_at), and as C here. This harness feeds it -- and the whole path the
 * shaders take, hd_bc_word with the entry's first block's word and the format in bits 28-29, the
 * blocks laid out level by level as hd_deko3d.c places them -- against a reference written again from
 * the BC1/BC3 spec: palettes as arrays, the alpha indices through one 48-bit integer (the shader's
 * 32-bit split is its own), the word layouts spelled out. Every difference is a decode the GPU would
 * get wrong; every agreement is what bc_encode.py's encoder may rely on. A deterministic corpus (the
 * same words every run): random blocks, and the edge cases the modes hang on (c0 > c1, c0 <= c1,
 * c0 == c1, a0 > a1, a0 <= a1, constant blocks, partial blocks at a level's edge).
 *
 * Build and run (the host's clang; no game data, no GPU):
 *   cc -std=c11 -O2 -Wall -Wextra -Wno-unused-function -I port -o /tmp/bc_decode_exactness \
 *      tools/tests/bc_decode_exactness.c && /tmp/bc_decode_exactness
 */

#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t uint;

/* The test's HD buffer: the block words read by their bytes, as hd_bc_word's HD_WORD does. */
static uint32_t mem[65536];
#define HD_WORD(byte) mem[(byte) >> 2]

#include "shaders/bc_decode.hlsli"
#include "gfx/mips.c" /* khdays_bc_words: what the loader and hd_deko3d.c size the blocks with */

/* ---- the reference: the BC1/BC3 spec again, its own way ---- */

static void ref_565(uint h, uint rgb[3])
{
    rgb[0] = ((h >> 11) & 31u) << 3 | ((h >> 11) & 31u) >> 2;
    rgb[1] = ((h >> 5) & 63u) << 2 | ((h >> 5) & 63u) >> 4;
    rgb[2] = (h & 31u) << 3 | (h & 31u) >> 2;
}

static void ref_palette4(uint c0, uint c1, int four, uint pal[4][3])
{
    uint p0[3], p1[3];
    ref_565(c0, p0);
    ref_565(c1, p1);
    for (int c = 0; c < 3; ++c) {
        pal[0][c] = p0[c];
        pal[1][c] = p1[c];
        pal[2][c] = four ? (2u * p0[c] + p1[c]) / 3u : (p0[c] + p1[c]) / 2u;
        pal[3][c] = four ? (p0[c] + 2u * p1[c]) / 3u : 0u;
    }
}

static void ref_palettea(uint a0, uint a1, int eight, uint pal[8])
{
    if (eight) {
        pal[0] = a0;
        for (uint i = 1; i <= 6; ++i) {
            pal[i] = ((7u - i) * a0 + i * a1) / 7u;
        }
        pal[7] = a1;
    } else {
        pal[0] = a0;
        for (uint i = 1; i <= 4; ++i) {
            pal[i] = ((5u - i) * a0 + i * a1) / 5u;
        }
        pal[5] = a1;
        pal[6] = 0u;
        pal[7] = 255u;
    }
}

/* One texel's RGBA 0-255 from a BC1 block's two words (c0 | c1 << 16, then the indices). */
static void ref_bc1(uint w0, uint w1, uint x, uint y, uint rgba[4])
{
    const uint c0 = w0 & 65535u, c1 = w0 >> 16;
    const int four = c0 > c1;
    uint pal[4][3];
    const uint i = (w1 >> (2u * (y * 4u + x))) & 3u;
    ref_palette4(c0, c1, four, pal);
    rgba[0] = pal[i][0];
    rgba[1] = pal[i][1];
    rgba[2] = pal[i][2];
    rgba[3] = four || i != 3u ? 255u : 0u; /* the three-colour mode's fourth texel is clear */
}

/* One texel's RGBA 0-255 from a BC3 block's four words (the alpha's a0 | a1 << 8 | 16 index bits <<
 * 16 and the other 32, then the colour's two -- the colour always takes the four colours). */
static void ref_bc3(uint aw0, uint aw1, uint cw0, uint cw1, uint x, uint y, uint rgba[4])
{
    const uint a0 = aw0 & 255u, a1 = (aw0 >> 8) & 255u;
    const uint64_t bits = ((uint64_t)(aw0 >> 16) | ((uint64_t)aw1 << 16)) & 0xffffffffffffull;
    const uint ai = (uint)(bits >> (3u * (y * 4u + x))) & 7u;
    const uint i = (cw1 >> (2u * (y * 4u + x))) & 3u;
    uint pal[4][3], apal[8];
    ref_palette4(cw0 & 65535u, cw0 >> 16, 1, pal);
    ref_palettea(a0, a1, a0 > a1, apal);
    rgba[0] = pal[i][0];
    rgba[1] = pal[i][1];
    rgba[2] = pal[i][2];
    rgba[3] = apal[ai];
}

/* ---- the corpus: the same words every run ---- */

static uint32_t seed = 0x12345678u;
static uint32_t next(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
}

static int fails;

static void same(uint got, uint want, const char *what, uint a, uint b)
{
    if (got != want) {
        ++fails;
        if (fails < 20) {
            printf("FAIL %s: %08x %08x: got %u, want %u\n", what, a, b, got, want);
        }
    }
}

int main(void)
{
    /* random blocks and the edge cases the modes hang on */
    for (uint k = 0; k < 20000; ++k) {
        uint w0 = next(), w1 = next();
        uint aw0 = next(), aw1 = next();
        if (k < 8) { /* constants, both modes' equal endpoints, and the mode boundary */
            static const uint fixed[8][2] = {{0, 0},
                                             {0xffffffffu, 0xffffffffu},
                                             {0x00010001u, 0x00010001u},
                                             {0x00010002u, 0x00010002u},
                                             {0x00020001u, 0x00020001u},
                                             {0x07e0f800u, 0x07e0f800u},
                                             {0x0000ffffu, 0x55555555u},
                                             {0xffff0000u, 0xaaaaaaaau}};
            w0 = aw0 = fixed[k][0];
            w1 = aw1 = fixed[k][1];
        }
        for (uint y = 0; y < 4; ++y) {
            for (uint x = 0; x < 4; ++x) {
                uint got[4], want[4];
                uint word = bc1_texel(w0, w1, x, y);
                ref_bc1(w0, w1, x, y, want);
                got[0] = word & 255u;
                got[1] = (word >> 8) & 255u;
                got[2] = (word >> 16) & 255u;
                got[3] = word >> 24;
                for (int c = 0; c < 4; ++c) {
                    same(got[c], want[c], "bc1_texel", w0, w1);
                }
                word = bc3_texel(aw0, aw1, w0, w1, x, y);
                ref_bc3(aw0, aw1, w0, w1, x, y, want);
                got[0] = word & 255u;
                got[1] = (word >> 8) & 255u;
                got[2] = (word >> 16) & 255u;
                got[3] = word >> 24;
                for (int c = 0; c < 4; ++c) {
                    same(got[c], want[c], "bc3_texel", aw0, aw1);
                }
                same(bc3_alpha(aw0, aw1, x, y), want[3], "bc3_alpha", aw0, aw1);
            }
        }
    }

    /* the whole shader path: blocks laid out level by level (hd_deko3d.c's fill), entries' first
     * block words with the format 2 (BC1) or 3 (BC3) in bits 28-29 (write_entry) */
    for (uint kind = 0; kind < 2; ++kind) {
        const uint w = kind == 0 ? 13 : 8, h = kind == 0 ? 7 : 8;
        const uint fmt = kind == 0 ? 3u : 2u, per = kind == 0 ? 4u : 2u;
        const uint first = 64u | (fmt << 28);
        const uint base = first & 268435455u;
        for (uint i = 0; i < sizeof(mem) / sizeof(mem[0]); ++i) {
            mem[i] = next();
        }
        /* the reference's own walk: each level's blocks, the base first (mips.c's own) */
        uint lw = w, lh = h, total = 0;
        for (;;) {
            total += ((lw + 3u) / 4u) * ((lh + 3u) / 4u) * per;
            if (lw <= 1 && lh <= 1) {
                break;
            }
            lw = lw > 1 ? lw / 2 : 1;
            lh = lh > 1 ? lh / 2 : 1;
        }
        same(total, khdays_bc_words(w, h, per), "khdays_bc_words", w, h);
        /* every texel of the base level through hd_bc_word, against the reference's block math */
        for (uint y = 0; y < h; ++y) {
            for (uint x = 0; x < w; ++x) {
                const uint block = (y / 4u) * ((w + 3u) / 4u) + x / 4u;
                const uint at = base + block * per;
                uint want[4];
                if (fmt == 2u) {
                    ref_bc1(mem[at], mem[at + 1u], x % 4u, y % 4u, want);
                } else {
                    ref_bc3(mem[at], mem[at + 1u], mem[at + 2u], mem[at + 3u], x % 4u, y % 4u, want);
                }
                const uint word = hd_bc_word(first, w, (int)x, (int)y);
                same(word & 255u, want[0], "hd_bc_word r", w, h);
                same((word >> 8) & 255u, want[1], "hd_bc_word g", w, h);
                same((word >> 16) & 255u, want[2], "hd_bc_word b", w, h);
                same(word >> 24, want[3], "hd_bc_word a", w, h);
            }
        }
        /* the level walk: hd_next_first level by level, where the reference's walk puts each level */
        uint lw2 = w, lh2 = h, at2 = first, ref_at = base;
        for (uint level = 0; lw2 > 1 || lh2 > 1; ++level) {
            ref_at += ((lw2 + 3u) / 4u) * ((lh2 + 3u) / 4u) * per;
            at2 = hd_next_first(at2, lw2, lh2);
            lw2 = lw2 > 1 ? lw2 / 2 : 1;
            lh2 = lh2 > 1 ? lh2 / 2 : 1;
            same(at2 & 268435455u, ref_at, "hd_next_first level", level, lw2);
            uint want[4];
            if (fmt == 2u) {
                ref_bc1(mem[ref_at], mem[ref_at + 1u], 0, 0, want);
            } else {
                ref_bc3(mem[ref_at], mem[ref_at + 1u], mem[ref_at + 2u], mem[ref_at + 3u], 0, 0, want);
            }
            const uint word = hd_bc_word(at2, lw2, 0, 0);
            same(word >> 24, want[3], "hd_bc_word level", level, lw2);
        }
    }

    if (fails != 0) {
        printf("bc_decode_exactness: FAIL (%d differences)\n", fails);
        return 1;
    }
    printf("bc_decode_exactness: PASS (0 differences; 20000 blocks x 16 texels, both paths)\n");
    return 0;
}
