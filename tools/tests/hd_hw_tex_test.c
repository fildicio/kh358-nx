/* hd_hw_tex: hd_image_plan.h (port/host/switch) against native3d_hd.vert/frag's own walk through the HD block.
 *
 * For each fake table entry (laid out as hd_deko3d.c's write_entry does: RGBA8, BC1 and BC3 with and without
 * SMALLER, odd sizes, the WHITE texel, an hd_rgb16 565 slot, a picture past the block) and every level the
 * vertex shader can pick, the texel word the software shader reads at (x, y) must be the plan's level start
 * plus the texel's (or 4x4 block's) place in a tightly packed level -- the bytes dkCmdBufCopyBufferToImage
 * copies into that mip of the image. Also the levels, each level's size and the shader handle's bits.
 *
 *   cc -std=c11 -Wall -Wextra -Werror -O2 -o build/hd_hw_tex_test tools/tests/hd_hw_tex_test.c && \
 *       build/hd_hw_tex_test                                                   # prints PASS
 *   cc -std=c11 -Wall -Wextra -O2 -DHD_IMAGE_PLAN_SABOTAGE -o build/hd_hw_tex_sabotage \
 *       tools/tests/hd_hw_tex_test.c && build/hd_hw_tex_sabotage              # must print FAIL, exit 1
 */
#include "../../port/host/switch/hd_image_plan.h"

#include <stdio.h>

#define TABLE 4096u
#define WHITE (TABLE * 4u)
#define BLOCK_WORDS (1u << 20)

static int failures;

static void check(int ok, const char *what, unsigned a, unsigned b)
{
    if (!ok) {
        if (failures < 20) {
            printf("FAIL %s: %u vs %u\n", what, a, b);
        }
        ++failures;
    }
}

static unsigned msb(unsigned v)
{
    unsigned n = 0;
    while (v >>= 1u) {
        ++n;
    }
    return n;
}

/* native3d_hd.vert: the most levels the polygon may pick (findMSB(max(w, h)) with SMALLER, else 0) */
static unsigned shader_max_lod(const unsigned e[4])
{
    return (e[3] & HD_IMAGE_SMALLER) ? msb(e[1] > e[2] ? e[1] : e[2]) : 0u;
}

/* native3d_hd.frag's walk to level `lod` (its loop stops at 1x1), then the texel word it reads at (x, y) */
static unsigned shader_word(const unsigned e[4], unsigned lod, unsigned x, unsigned y, unsigned *lw, unsigned *lh)
{
    unsigned at = e[0], w = e[1], h = e[2], fmt = e[0] >> 28;
    for (unsigned i = 0; i < lod && (w > 1u || h > 1u); ++i) {
        at += fmt < 2u ? w * h : ((w + 3u) / 4u) * ((h + 3u) / 4u) * (fmt == 2u ? 2u : 4u);
        w = w >> 1 > 1u ? w >> 1 : 1u;
        h = h >> 1 > 1u ? h >> 1 : 1u;
    }
    *lw = w;
    *lh = h;
    x = x < w ? x : w - 1u;
    y = y < h ? y : h - 1u;
    if (fmt >= 2u) {
        return (at & 0x0fffffffu) + ((y >> 2) * ((w + 3u) >> 2) + (x >> 2)) * (fmt == 2u ? 2u : 4u);
    }
    return (at & 0x0fffffffu) + y * w + x;
}

/* the tight copy: the texel's (or its block's) word within its level */
static unsigned copy_index(const HdImagePlan *p, unsigned lod, unsigned x, unsigned y)
{
    const unsigned w = p->level_width[lod], h = p->level_height[lod];
    x = x < w ? x : w - 1u;
    y = y < h ? y : h - 1u;
    if (p->kind == HD_IMAGE_RGBA8) {
        return y * w + x;
    }
    return ((y / 4u) * ((w + 3u) / 4u) + x / 4u) * (p->kind == HD_IMAGE_BC1 ? 2u : 4u);
}

static void one(unsigned fmt, unsigned w, unsigned h, unsigned info, unsigned first)
{
    const unsigned e[4] = {(fmt << 28) | first, w, h, info};
    HdImagePlan p;
    hd_image_plan(e, WHITE, BLOCK_WORDS, &p);
    check(p.kind == (fmt == 0u ? HD_IMAGE_RGBA8 : fmt == 2u ? HD_IMAGE_BC1 : HD_IMAGE_BC3), "kind", p.kind, fmt);
    check(p.levels == shader_max_lod(e) + 1u, "levels", p.levels, shader_max_lod(e) + 1u);
    for (unsigned lod = 0; lod < p.levels; ++lod) {
        for (unsigned y = 0; y < h + 2u; ++y) {
            for (unsigned x = 0; x < w + 2u; ++x) {
                unsigned lw, lh;
                const unsigned want = shader_word(e, lod, x, y, &lw, &lh);
                check(p.level_width[lod] == lw && p.level_height[lod] == lh, "level size", p.level_width[lod], lw);
                check(p.level_word[lod] + copy_index(&p, lod, x, y) == want, "texel word",
                      p.level_word[lod] + copy_index(&p, lod, x, y), want);
            }
        }
    }
    /* the next picture starts where this one's walk ends (write_entry's packing) */
    {
        const unsigned last = p.levels - 1u;
        const unsigned end = p.level_word[last] + hd_image_level_words(p.kind, p.level_width[last], p.level_height[last]);
        check(end == first + p.words, "words", end, first + p.words);
    }
}

/* deko3d 0.5.0's adjustTileSize (dk_image.cpp): the tile a level of `rows` rows takes */
static unsigned dk_adjust(unsigned shift, unsigned rows)
{
    unsigned x;
    if (shift == 0u) {
        return 0u;
    }
    x = 8u << (shift - 1u);
    if (x >= rows) {
        while (--shift != 0u) {
            x >>= 1;
            if (x < rows) {
                break;
            }
        }
    }
    return shift;
}

/* the first level's GOBs: where a copy writes each (the image's tile as given) and where the size and the level offsets
 * have it (calcLevelOffset's adjusted tile): the same place, inside the first level's bytes */
static void tiles(unsigned kind, unsigned w, unsigned h)
{
    const unsigned block = kind == HD_IMAGE_RGBA8 ? 1u : 4u;
    const unsigned bytes = kind == HD_IMAGE_BC1 ? 8u : kind == HD_IMAGE_BC3 ? 16u : 4u;
    const unsigned rows = (h + block - 1u) / block, wide = ((w + block - 1u) / block * bytes + 63u) / 64u;
    const unsigned tile = hd_image_tile(kind, h), laid = dk_adjust(tile, rows);
    const unsigned size = (wide * (((rows + 7u) / 8u + (1u << laid) - 1u) >> laid)) << (9u + laid);
    for (unsigned gy = 0; gy < (rows + 7u) / 8u; ++gy) {
        for (unsigned gx = 0; gx < wide; ++gx) {
            const unsigned at = ((gx + wide * (gy >> tile)) << (9u + tile)) + ((gy & ((1u << tile) - 1u)) << 9);
            const unsigned read = ((gx + wide * (gy >> laid)) << (9u + laid)) + ((gy & ((1u << laid) - 1u)) << 9);
            check(at == read, "tile place", at, read);
            check(at + 512u <= size, "tile past the level", at + 512u, size);
        }
    }
}

int main(void)
{
    static const unsigned sizes[][2] = {{6, 6}, {5, 3}, {1, 1}, {2, 1}, {1, 7}, {64, 32}, {13, 50}, {256, 4}};
    HdImagePlan p;
    for (unsigned s = 0; s < sizeof(sizes) / sizeof(sizes[0]); ++s) {
        for (unsigned fmt = 0; fmt < 4u; ++fmt) {
            if (fmt == 1u) {
                continue;
            }
            one(fmt, sizes[s][0], sizes[s][1], HD_IMAGE_SMALLER, 4096u * 4u + 4u + s * 9000u);
            one(fmt, sizes[s][0], sizes[s][1], 0u, 4096u * 4u + 4u + s * 9000u);
        }
    }
    {
        const unsigned white[4] = {WHITE, 1, 1, 0}, rgb16[4] = {(1u << 28) | 20000u, 8, 8, HD_IMAGE_SMALLER},
                       past[4] = {BLOCK_WORDS - 10u, 8, 8, 0}, empty[4] = {20000u, 0, 8, 0};
        hd_image_plan(white, WHITE, BLOCK_WORDS, &p);
        check(p.kind == HD_IMAGE_WHITE, "white", p.kind, HD_IMAGE_WHITE);
        hd_image_plan(rgb16, WHITE, BLOCK_WORDS, &p);
        check(p.kind == HD_IMAGE_NONE, "rgb16 slot", p.kind, HD_IMAGE_NONE);
        hd_image_plan(past, WHITE, BLOCK_WORDS, &p);
        check(p.kind == HD_IMAGE_NONE, "past the block", p.kind, HD_IMAGE_NONE);
        hd_image_plan(empty, WHITE, BLOCK_WORDS, &p);
        check(p.kind == HD_IMAGE_NONE, "no width", p.kind, HD_IMAGE_NONE);
    }
    for (unsigned h = 1; h <= 1100u; ++h) {
        static const unsigned widths[] = {1, 16, 20, 32, 64, 100, 256, 1024};
        for (unsigned k = 0; k < sizeof(widths) / sizeof(widths[0]); ++k) {
            tiles(HD_IMAGE_RGBA8, widths[k], h);
            tiles(HD_IMAGE_BC1, widths[k], h);
            tiles(HD_IMAGE_BC3, widths[k], h);
        }
    }
    check(hd_image_tile(HD_IMAGE_BC3, 32u) == 0u, "smog_d's tile", hd_image_tile(HD_IMAGE_BC3, 32u), 0u);
    check(hd_image_tile(HD_IMAGE_BC3, 128u) == 2u, "deko3d's pick kept", hd_image_tile(HD_IMAGE_BC3, 128u), 2u);
    /* deko3d's dkMakeTextureHandle: (image & 0xFFFFF) | (sampler << 20) */
    check(hd_image_handle(16u + 4095u, 0u) == 16u + 4095u, "handle", hd_image_handle(16u + 4095u, 0u), 4111u);
    check(hd_image_handle(17u, 3u) == (17u | (3u << 20)), "handle sampler", hd_image_handle(17u, 3u), 17u | 3u << 20);
    printf("%s (%d failures)\n", failures ? "FAIL" : "PASS", failures);
    return failures != 0;
}
