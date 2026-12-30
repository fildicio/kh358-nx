/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* hd_bc_more's .kbc adaptation (port/runtime/mods/kbc_adapt.h) against the shaders' own decode
 * (port/shaders/bc_decode.hlsli compiled as C):
 * - khdays_kbc_choice with hd_bc_more off is take_kbc's old rule, case for case; on, an opaque
 *   material's BC3 becomes TO_BC1 and a cut-out's soft BC3 CUT_BASE (everything else unchanged);
 * - khdays_kbc_bc3_to_bc1: every texel of the BC1 decodes to the BC3's colour, opaque (random blocks and
 *   the c0 > c1, c0 < c1, c0 == c1 edges);
 * - khdays_kbc_bc3_cut_base: every texel's alpha becomes 255 where the BC3's was >= least, else 0, the
 *   colour words untouched (both alpha modes, cutoffs 1..255);
 * - khdays_kbc_bc3_cut_smaller: every smaller level's alpha is the one the RGBA8 path makes (gfx/mips.c over the cut
 *   texels), near in both numberings, and exactly 255 or 0 where that is; a wall kept whole is solid at every size.
 * - khdays_kbc_bc3_agree: the shaders' numbering and the texture unit's (BC3's own) read the same picture.
 *
 *   cc -std=c11 -O2 -Wall -Wextra -Wno-unused-function -I port -o build/kbc_adapt_test \
 *      tools/tests/kbc_adapt_test.c port/gfx/mips.c && build/kbc_adapt_test   (tools/tests/kbc_adapt_test.sh)
 * Sabotage (each must FAIL): add -DKHDAYS_KBC_SABOTAGE_SWAP, _CUT, _SMALLER or _AGREE. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint32_t uint;
#include "shaders/bc_decode.hlsli"
#include "runtime/mods/kbc_adapt.h"
#include "gfx/mips.h"

static int fails;

static void check(int ok, const char *what)
{
    if (!ok) {
        ++fails;
        if (fails < 20)
            printf("FAIL %s\n", what);
    }
}

static uint32_t rng = 12345u;
static uint32_t next(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

/* take_kbc's refusal before hd_bc_more, as it was written */
static int old_refuses(int bc1, int binary, int alpha, int least)
{
    if (alpha == 1 && !bc1)
        return 1;
    if (alpha == 2 && !bc1 && !(binary && least >= 1 && least <= 255))
        return 1;
    return 0;
}

int main(void)
{
    const char *why;
    int choices = 0;
    for (int bc1 = 0; bc1 < 2; ++bc1)
        for (int binary = 0; binary < 2; ++binary)
            for (int alpha = 0; alpha < 3; ++alpha)
                for (int least = -1; least <= 256; ++least) {
                    const int off = khdays_kbc_choice(bc1, binary, alpha, least, 0, &why);
                    check(off == (old_refuses(bc1, binary, alpha, least) ? KHDAYS_KBC_REFUSE : KHDAYS_KBC_TAKE),
                          "choice off = the old rule");
                    check((off == KHDAYS_KBC_REFUSE) == (why != 0), "a refusal says why");
                    const int on = khdays_kbc_choice(bc1, binary, alpha, least, 1, &why);
                    const int want = !bc1 && alpha == 1                                           ? KHDAYS_KBC_TO_BC1
                                     : !bc1 && alpha == 2 && (least < 1 || least > 255)            ? KHDAYS_KBC_REFUSE
                                     : !bc1 && alpha == 2 && !binary                               ? KHDAYS_KBC_CUT_BASE
                                                                                                   : KHDAYS_KBC_TAKE;
                    check(on == want, "choice on");
                    ++choices;
                }

    enum { N = 20000 };
    static uint32_t bc3[N * 4], bc1[N * 2];
    for (int b = 0; b < N; ++b) {
        for (int k = 0; k < 4; ++k)
            bc3[b * 4 + k] = next();
        const uint32_t c = next() & 0xFFFFu;
        if (b % 4 == 1)
            bc3[b * 4 + 2] = c | c << 16; /* c0 == c1 */
        if (b % 4 == 2)
            bc3[b * 4 + 2] = (c & 0x7FFFu) | (uint32_t)((c & 0x7FFFu) + 1u + (next() & 0x7FFFu)) << 16; /* c0 < c1 */
        if (b % 8 == 3)
            bc3[b * 4] = (bc3[b * 4] & 0xFFFF0000u) | 0x00FFu; /* a0 255, a1 0 */
        if (b % 8 == 5)
            bc3[b * 4] = (bc3[b * 4] & 0xFFFF0000u) | 0x4020u; /* the six-value mode (a0 <= a1) */
    }
    khdays_kbc_bc3_to_bc1(bc3, bc1, N);
    for (int b = 0; b < N; ++b)
        for (uint y = 0; y < 4; ++y)
            for (uint x = 0; x < 4; ++x) {
                const uint want = bc3_texel(bc3[b * 4], bc3[b * 4 + 1], bc3[b * 4 + 2], bc3[b * 4 + 3], x, y) |
                                  0xFF000000u;
                check(bc1_texel(bc1[b * 2], bc1[b * 2 + 1], x, y) == want, "BC3 -> BC1 texel");
            }

    static uint32_t cut[N * 4];
    const uint32_t leasts[] = {1u, 2u, 64u, 127u, 128u, 200u, 254u, 255u};
    for (unsigned l = 0; l < sizeof(leasts) / sizeof(leasts[0]); ++l) {
        for (int i = 0; i < N * 4; ++i)
            cut[i] = bc3[i];
        khdays_kbc_bc3_cut_base(cut, N, leasts[l]);
        for (int b = 0; b < N; ++b) {
            check(cut[b * 4 + 2] == bc3[b * 4 + 2] && cut[b * 4 + 3] == bc3[b * 4 + 3], "cut keeps the colour");
            for (uint y = 0; y < 4; ++y)
                for (uint x = 0; x < 4; ++x) {
                    const uint a = bc3_alpha(bc3[b * 4], bc3[b * 4 + 1], x, y);
                    const uint got = bc3_alpha(cut[b * 4], cut[b * 4 + 1], x, y);
                    check(got == (a >= leasts[l] ? 255u : 0u), "cut alpha");
                    check(khdays_kbc_bc3_alpha_unit(cut[b * 4], cut[b * 4 + 1], y * 4 + x) == got, "cut alpha, the texture unit's");
                    check(khdays_kbc_bc3_alpha(bc3[b * 4], bc3[b * 4 + 1], y * 4 + x) == a, "alpha = the shader's");
                }
        }
    }
    /* khdays_kbc_bc3_agree: the picture our encoder meant, read the same by the shaders and by the texture unit */
    static uint32_t same[N * 4];
    memcpy(same, bc3, sizeof(same));
    khdays_kbc_bc3_agree(same, N);
    double miss = 0, unit_was = 0;
    for (int b = 0; b < N; ++b) {
        int lo = 255, hi = 0;
        for (uint32_t k = 0; k < 16; ++k) {
            const int a = (int)khdays_kbc_bc3_alpha(bc3[b * 4], bc3[b * 4 + 1], k);
            lo = a < lo ? a : lo, hi = a > hi ? a : hi;
        }
        for (uint32_t k = 0; k < 16; ++k) {
            const int want = (int)khdays_kbc_bc3_alpha(bc3[b * 4], bc3[b * 4 + 1], k);
            const int ours = (int)khdays_kbc_bc3_alpha(same[b * 4], same[b * 4 + 1], k);
            const int unit = (int)khdays_kbc_bc3_alpha_unit(same[b * 4], same[b * 4 + 1], k);
            check((want != 0 && want != 255) || (ours == want && unit == want), "agree: clear and solid exact in both");
            check(abs(ours - want) <= (hi - lo) / 4 + 2 && abs(unit - want) <= (hi - lo) / 4 + 2, "agree: near in both");
            miss += abs(unit - want), unit_was += abs((int)khdays_kbc_bc3_alpha_unit(bc3[b * 4], bc3[b * 4 + 1], k) - want);
        }
        check(same[b * 4 + 2] == bc3[b * 4 + 2] && same[b * 4 + 3] == bc3[b * 4 + 3], "agree keeps the colour");
    }
    printf("the texture unit's alphas: %.1f off on average, %.1f before (random blocks)\n", miss / (N * 16.0), unit_was / (N * 16.0));
    static const uint32_t sizes[][2] = {{128, 256}, {64, 64}, {16, 4}, {4, 16}, {1, 8}, {8, 1}, {2, 2}, {1, 1}, {12, 20}, {5, 7}};
    for (unsigned z = 0; z < sizeof(sizes) / sizeof(sizes[0]); ++z)
        for (int kind = 0; kind < 3; ++kind) { /* noise; a wall at 88 all over (its clear texels in a corner); all clear */
            const uint32_t w = sizes[z][0], h = sizes[z][1], n = khdays_bc_words(w, h, 4u);
            uint32_t *pic = malloc(n * 4u), *was = malloc(n * 4u);
            uint8_t *plane = malloc(w * h), *rgba = calloc(w * h, 4), *small = malloc(khdays_mips_words(w, h) * 4u + 4u);
            for (uint32_t i = 0; i < n; ++i)
                pic[i] = next();
            for (uint32_t i = 0; kind != 0 && i < n; i += 4u) { /* the smaller ones too, as their file has them */
                pic[i] = kind == 1 ? 88u | 88u << 8 : 0u;
                pic[i + 1u] = 0u;
            }
            memcpy(was, pic, n * 4u);
            khdays_kbc_bc3_cut_base(pic, (w + 3u) / 4u * ((h + 3u) / 4u), 32u);
            for (uint32_t y = 0; y < h; ++y)
                for (uint32_t x = 0; x < w; ++x) {
                    const uint32_t *b = pic + (y / 4u * ((w + 3u) / 4u) + x / 4u) * 4u;
                    rgba[(y * w + x) * 4u + 3u] = (uint8_t)bc3_alpha(b[0], b[1], x & 3u, y & 3u);
                }
            khdays_mips_make(rgba, w, h, small);
            khdays_kbc_bc3_cut_smaller(pic, w, h, plane);
            const uint8_t *s = small;
            const uint32_t *level = pic + (w + 3u) / 4u * ((h + 3u) / 4u) * 4u;
            uint32_t lw = w, lh = h;
            while (lw > 1u || lh > 1u) {
                lw = lw > 1u ? lw / 2u : 1u, lh = lh > 1u ? lh / 2u : 1u;
                for (uint32_t y = 0; y < lh; ++y)
                    for (uint32_t x = 0; x < lw; ++x) {
                        const uint32_t *b = level + (y / 4u * ((lw + 3u) / 4u) + x / 4u) * 4u;
                        const int got = (int)bc3_alpha(b[0], b[1], x & 3u, y & 3u), want = s[(y * lw + x) * 4u + 3u];
                        const int unit = (int)khdays_kbc_bc3_alpha_unit(b[0], b[1], (y & 3u) * 4u + (x & 3u));
                        check(abs(got - want) <= 60 && abs(unit - want) <= 60, "a smaller level's alpha is the RGBA8 path's");
                        check((want != 255 || (got == 255 && unit == 255)) && (want != 0 || (got == 0 && unit == 0)), "solid stays solid, clear clear");
                        check(kind != 1 || got == 255, "a wall at 88 is solid at every size");
                    }
                s += lw * lh * 4u;
                level += (lw + 3u) / 4u * ((lh + 3u) / 4u) * 4u;
            }
            check(level == pic + n, "every level walked");
            for (uint32_t i = 0; i < n; ++i)
                check((i & 2u) == 0u || pic[i] == was[i], "the smaller levels' colours untouched");
            free(pic), free(was), free(plane), free(rgba), free(small);
        }

    printf("kbc_adapt_test: %d choices, %d BC3 blocks x %u cutoffs: %s (%d failures)\n", choices, N,
           (unsigned)(sizeof(leasts) / sizeof(leasts[0])), fails ? "FAIL" : "PASS", fails);
    return fails ? 1 : 0;
}
