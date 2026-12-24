/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* hd_bc_more's .kbc adaptation (port/runtime/mods/kbc_adapt.h) against the shaders' own decode
 * (port/shaders/bc_decode.hlsli compiled as C):
 * - khdays_kbc_choice with hd_bc_more off is take_kbc's old rule, case for case; on, an opaque
 *   material's BC3 becomes TO_BC1 and a cut-out's soft BC3 CUT_BASE (everything else unchanged);
 * - khdays_kbc_bc3_to_bc1: every texel of the BC1 decodes to the BC3's colour, opaque (random blocks and
 *   the c0 > c1, c0 < c1, c0 == c1 edges);
 * - khdays_kbc_bc3_cut_base: every texel's alpha becomes 255 where the BC3's was >= least, else 0, the
 *   colour words untouched (both alpha modes, cutoffs 1..255).
 *
 *   cc -std=c11 -O2 -Wall -Wextra -Wno-unused-function -I port -o build/kbc_adapt_test \
 *      tools/tests/kbc_adapt_test.c && build/kbc_adapt_test
 * Sabotage (each must FAIL): add -DKHDAYS_KBC_SABOTAGE_SWAP or -DKHDAYS_KBC_SABOTAGE_CUT. */
#include <stdint.h>
#include <stdio.h>

typedef uint32_t uint;
#include "shaders/bc_decode.hlsli"
#include "runtime/mods/kbc_adapt.h"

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
                    check(khdays_kbc_bc3_alpha(bc3[b * 4], bc3[b * 4 + 1], y * 4 + x) == a, "alpha = the shader's");
                }
        }
    }
    printf("kbc_adapt_test: %d choices, %d BC3 blocks x %u cutoffs: %s (%d failures)\n", choices, N,
           (unsigned)(sizeof(leasts) / sizeof(leasts[0])), fails ? "FAIL" : "PASS", fails);
    return fails ? 1 : 0;
}
