/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* hd_hw_tex: how one HD replacement's entry in hd_deko3d.c's table becomes a deko3d image (pure C, no
 * deko3d: tools/tests/hd_hw_tex_test.c checks it on the host).
 *
 * The entry is the one native3d_hd.vert/frag read: entry[0] the first texel's word in the block (format in
 * bits 28-29: 0 RGBA8, 2 BC1, 3 BC3; 1 is hd_rgb16's packed RGB565 slots), entry[1] width, entry[2] height,
 * entry[3] info (HD_IMAGE_SMALLER: every smaller level down to 1x1 follows the first). The plan gives the
 * image's format, size and levels, and where each level's texels start in the block: native3d_hd.frag's
 * walk (a level's words: width x height for RGBA8, its 4x4 blocks x 2 or 4 words for BC1 / BC3), so a level
 * copied tightly into the image holds the very texels that walk reads. */
#ifndef KHDAYS_HD_IMAGE_PLAN_H
#define KHDAYS_HD_IMAGE_PLAN_H

#include <stdint.h>

#define HD_IMAGE_MAX_LEVELS 16u
#define HD_IMAGE_SMALLER 0x8u      /* hd_deko3d.c's SMALLER */
#define HD_IMAGE_FORMAT_SHIFT 28u
#define HD_IMAGE_WORD_MASK 0x0fffffffu
#define HD_IMAGE_SAMPLER_SHIFT 20u /* deko3d's dkMakeTextureHandle: the image's descriptor in bits 0-19 */

enum {
    HD_IMAGE_NONE,  /* no image: the software shader draws it (RGB565 slots, a bad entry) */
    HD_IMAGE_WHITE, /* a picture not on the GPU: its entry reads the WHITE texel, handle 0 in the shader */
    HD_IMAGE_RGBA8,
    HD_IMAGE_BC1,
    HD_IMAGE_BC3,
};

typedef struct HdImagePlan {
    uint32_t kind;
    uint32_t width, height, levels;
    uint32_t level_word[HD_IMAGE_MAX_LEVELS]; /* each level's first word in the block */
    uint32_t level_width[HD_IMAGE_MAX_LEVELS], level_height[HD_IMAGE_MAX_LEVELS];
    uint32_t words; /* every level's, from level_word[0] */
} HdImagePlan;

static inline uint32_t hd_image_msb(uint32_t v)
{
    uint32_t n = 0;
    while (v >>= 1u) {
        ++n;
    }
    return n;
}

/* one level's words in the block (native3d_hd.frag's step from one level to the next) */
static inline uint32_t hd_image_level_words(uint32_t kind, uint32_t width, uint32_t height)
{
#ifdef HD_IMAGE_PLAN_SABOTAGE
    /* the 4x4 blocks rounded down: wrong for a level not a multiple of 4 (the test's 6x6, 2x1, 1x1) */
    const uint32_t blocks = kind == HD_IMAGE_RGBA8 ? 0u : (width / 4u) * (height / 4u);
#else
    const uint32_t blocks = kind == HD_IMAGE_RGBA8 ? 0u : ((width + 3u) / 4u) * ((height + 3u) / 4u);
#endif
    return kind == HD_IMAGE_RGBA8 ? width * height : blocks * (kind == HD_IMAGE_BC1 ? 2u : 4u);
}

/* `white`: the WHITE texel's word (hd_deko3d.c's TABLE * 4); `words`: the block's words (an entry past it: no
 * image). 1: a plan (kind NONE when the picture cannot be one). */
static inline int hd_image_plan(const uint32_t entry[4], uint32_t white, uint32_t words, HdImagePlan *plan)
{
    const uint32_t format = entry[0] >> HD_IMAGE_FORMAT_SHIFT, first = entry[0] & HD_IMAGE_WORD_MASK;
    uint32_t w = entry[1], h = entry[2], at = first;
    plan->kind = HD_IMAGE_NONE;
    plan->width = w;
    plan->height = h;
    plan->levels = 0;
    plan->words = 0;
    if (entry[0] == white) {
        plan->kind = HD_IMAGE_WHITE;
        return 1;
    }
    if (format == 1u || w == 0u || h == 0u || w > 16384u || h > 16384u) {
        return 1; /* hd_rgb16's slots (DkImageFormat_RGB565_Unorm's channel order not proven), or no picture */
    }
    plan->kind = format == 0u ? HD_IMAGE_RGBA8 : format == 2u ? HD_IMAGE_BC1 : HD_IMAGE_BC3;
    /* native3d_hd.vert's maxLevel: findMSB(max(w, h)) with SMALLER, else only the first */
    plan->levels = (entry[3] & HD_IMAGE_SMALLER) ? hd_image_msb(w > h ? w : h) + 1u : 1u;
    for (uint32_t l = 0; l < plan->levels; ++l) {
        plan->level_word[l] = at;
        plan->level_width[l] = w;
        plan->level_height[l] = h;
        at += hd_image_level_words(plan->kind, w, h);
        w = w > 1u ? w >> 1 : 1u;
        h = h > 1u ? h >> 1 : 1u;
    }
    plan->words = at - first;
    if ((uint64_t)first + plan->words > words) {
        plan->kind = HD_IMAGE_NONE;
        plan->levels = 0;
    }
    return 1;
}

/* The height of a picture's tiles, as deko3d's DkTileSize (a power of two of 8-row GOBs), for DkImageFlags_CustomTileSize.
 * deko3d's own pick is by one and a half times the rows, and its size and level offsets then take the smaller tile a
 * level's rows fit in -- the first level's too, while a copy into the first level still writes the pick. For 6 to 8 rows
 * (a BC picture 21 to 32 high, an RGBA8 one 6 to 8) the two differ: past the first 64 bytes of a row the copy landed in
 * the next level's room and the GPU read what was never written (the Twilight Town portal's smog_d, 32x32: the middle
 * of its disc white, purple or clear). The pick already fitted to the rows is the same for both. */
static inline uint32_t hd_image_tile(uint32_t kind, uint32_t height)
{
    const uint32_t rows = kind == HD_IMAGE_RGBA8 ? height : (height + 3u) / 4u;
    const uint32_t gobs = (rows + rows / 2u + 7u) / 8u;
    uint32_t tile = gobs >= 16u ? 4u : gobs >= 8u ? 3u : gobs >= 4u ? 2u : gobs >= 2u ? 1u : 0u;
#ifndef HD_IMAGE_TILE_SABOTAGE
    while (tile != 0u && (8u << (tile - 1u)) >= rows) {
        --tile;
    }
#endif
    return tile;
}

/* The rows of a changing picture written into the block since its image was last copied, [from, to) (none: from >= to):
 * a blink writes some of a 1024x1024 face's, and the whole of it was copied again (4 MB, two pictures a blink). */
typedef struct HdImageRows {
    uint32_t from, to;
} HdImageRows;

static inline void hd_image_rows_add(HdImageRows *rows, uint32_t from, uint32_t to)
{
    if (from >= to) {
        return;
    }
    if (rows->from >= rows->to) {
        rows->from = from;
        rows->to = to;
        return;
    }
    rows->from = from < rows->from ? from : rows->from;
    rows->to = to > rows->to ? to : rows->to;
}

/* The rows of the first level to copy: 1 and [from, to) when only they changed, else 0 (every level whole) -- a new or
 * moved image (`whole`), smaller levels (made from all of it), blocks, or no row known. */
static inline int hd_image_rows_part(const HdImagePlan *plan, const HdImageRows *rows, int whole, uint32_t *from,
                                     uint32_t *to)
{
    if (whole || plan->kind != HD_IMAGE_RGBA8 || plan->levels != 1u || rows->from >= rows->to || rows->to > plan->height ||
        (rows->from == 0u && rows->to == plan->height)) {
        return 0;
    }
    *from = rows->from;
    *to = rows->to;
    return 1;
}

/* the shader's handle: the image's descriptor in the bound set, the sampler's index above it */
static inline uint32_t hd_image_handle(uint32_t descriptor, uint32_t sampler)
{
    return (descriptor & ((1u << HD_IMAGE_SAMPLER_SHIFT) - 1u)) | (sampler << HD_IMAGE_SAMPLER_SHIFT);
}

#endif
