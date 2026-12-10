/* hd_565_image (wip-compress): a packed RGB565 picture's staging for hd_hw_tex / hd_hw_tex2d's
 * texture unit -- port/host/switch/hd_image_plan.h's hd_565_expand and hd_image_plan_packed, and the
 * fill loop hd_deko3d.c's hw_stage_fill runs (copied below, as hwtex2d_test.c copies the walk).
 *
 * What must hold:
 *  (a) expansion: hd_565_expand decodes every one of the 65536 halfwords to the very RGBA8 word
 *      nx_texel returns for it (scripts/gen-switch-compute.py's body: bit-replicated channels,
 *      opaque alpha) -- checked against an independently spelled decoder (v*8 + v/4, the same
 *      bits in arithmetic);
 *  (b) plan: hd_image_plan_packed lays a packed entry's levels out one RGBA8 word a texel, level by
 *      level as pack_mips packs the halfwords (w x h slots a level), and refuses an entry whose
 *      slots run past the block or whose format bits are not packed's;
 *  (c) fill: the staging's words are exactly nx_texel's answers for the slots in order -- the
 *      sample the texture unit takes reads the very words the walk would decode (byte for byte).
 *
 * Build and run (the host's cc; no game data, no GPU), from the repository root:
 *   mkdir -p build/tests && cc -std=c11 -O2 -Wall -Wextra -Werror -I port/host/switch \
 *      -o build/tests/compr_565_test tools/tests/compr_565_test.c && build/tests/compr_565_test
 * Sabotage (must print FAIL and exit 1): the same with -DHD_IMAGE_PLAN_SABOTAGE (the expansion
 * drops the bit replication; (a) catches it).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hd_copy_plan.h" /* its own hd_image_plan.h, plus hd_copy_level_bytes */

static int failures;

static void check(int ok, const char *what, unsigned long long a, unsigned long long b)
{
    if (!ok) {
        if (failures < 20) {
            printf("FAIL %s: %llu vs %llu\n", what, a, b);
        }
        ++failures;
    }
}

/* the shader's own answer, spelled out fresh from nx_texel's spec (gen-switch-compute.py): each
 * channel the halfword's bits replicated to 8 (5 bits abcde -> abcdeabc: v*8 + v/4; 6 bits -> v*4 +
 * v/16), alpha 255 -- multiplication and division here against hd_565_expand's shifts and ORs, so a
 * transcription slip in either shows */
static uint32_t reference_decode(uint32_t h)
{
    const uint32_t r = (h >> 11) & 31u, g = (h >> 5) & 63u, b = h & 31u;
    return (r * 8u + r / 4u) | ((g * 4u + g / 16u) << 8) | ((b * 8u + b / 4u) << 16) | 0xff000000u;
}

/* the fill loop, copied from hd_deko3d.c's hw_stage_fill (the table's words -> the staging's) */
static void stage_fill(uint32_t *out, const uint32_t *table, uint32_t first, uint32_t stage_words)
{
    for (uint32_t k = 0; k < stage_words; ++k) {
        const uint32_t slot = first + k;
        out[k] = hd_565_expand((table[slot >> 1] >> ((slot & 1u) << 4)) & 0xffffu);
    }
}

int main(void)
{
    /* (a) every halfword decodes as nx_texel decodes it */
    for (uint32_t h = 0; h < 65536u; ++h) {
        check(hd_565_expand(h) == reference_decode(h), "expand", hd_565_expand(h), reference_decode(h));
        if (failures) {
            return 1;
        }
    }

    /* (b) the plan's levels: one word a texel, w x h slots a level, the slots' bounds enforced */
    static const uint32_t sizes[][2] = {{1, 1}, {2, 1}, {1, 2}, {6, 6}, {3, 5}, {512, 256}, {1024, 1024}};
    for (unsigned s = 0; s < sizeof(sizes) / sizeof(sizes[0]); ++s) {
        const uint32_t w = sizes[s][0], h = sizes[s][1];
        for (int smaller = 0; smaller < 2; ++smaller) {
            uint32_t entry[4] = {(4096u << 1) | (1u << 28), w, h, smaller ? HD_IMAGE_SMALLER : 0u};
            HdImagePlan plan;
            const uint32_t words = hd_image_plan_packed(entry, 4096u + w * h * 2u, &plan);
            uint32_t want = 0u, levels = 0u;
            if (smaller) {
                for (uint32_t m = w > h ? w : h; m != 0u; m >>= 1) {
                    ++levels; /* findMSB(max(w, h)) + 1, counted here not borrowed */
                }
            } else {
                levels = 1u;
            }
            for (uint32_t l = 0; l < levels; ++l) {
                want += (w >> l > 0u ? w >> l : 1u) * (h >> l > 0u ? h >> l : 1u);
            }
            check(plan.kind == HD_IMAGE_RGBA8, "plan kind", plan.kind, HD_IMAGE_RGBA8);
            check(words == want, "plan words", words, want);
            check(plan.levels == levels, "plan levels", plan.levels, levels);
            for (uint32_t l = 0, at = 0u; l < plan.levels; ++l) {
                check(plan.level_word[l] == at, "level place", plan.level_word[l], at);
                check(plan.level_width[l] * plan.level_height[l] * 4u ==
                          hd_copy_level_bytes(HD_IMAGE_RGBA8, plan.level_width[l], plan.level_height[l]),
                      "level bytes", plan.level_width[l] * plan.level_height[l] * 4u,
                      hd_copy_level_bytes(HD_IMAGE_RGBA8, plan.level_width[l], plan.level_height[l]));
                at += plan.level_width[l] * plan.level_height[l];
            }
            /* the slots past the block: no plan */
            entry[0] = ((4096u + w * h) << 1) | (1u << 28);
            check(hd_image_plan_packed(entry, 4096u + w * h, &plan) == 0, "past the block", 0, 1);
            /* a plain (format 0) entry: no plan */
            entry[0] = (4096u << 1);
            check(hd_image_plan_packed(entry, 4096u + w * h * 2u, &plan) == 0, "format 0", 0, 1);
        }
    }

    /* (c) the fill: nx_texel's answers, slot by slot (an odd first slot: the words' halves swap) */
    for (uint32_t first = 100u; first < 106u; ++first) {
        uint32_t table[64], staging[32];
        for (unsigned i = 0; i < 64; ++i) {
            table[i] = (uint32_t)rand() << 16 ^ (uint32_t)rand();
        }
        memset(staging, 0xcd, sizeof(staging));
        stage_fill(staging, table, first, 32u);
        for (uint32_t k = 0; k < 32u; ++k) {
            const uint32_t slot = first + k;
            const uint32_t h = (table[slot >> 1] >> ((slot & 1u) << 4)) & 0xffffu;
            check(staging[k] == reference_decode(h), "stage word", staging[k], reference_decode(h));
        }
    }

    if (failures) {
        printf("FAIL compr_565: %d checks\n", failures);
        return 1;
    }
    printf("PASS compr_565\n");
    return 0;
}
