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

/* the shader's handle: the image's descriptor in the bound set, the sampler's index above it */
static inline uint32_t hd_image_handle(uint32_t descriptor, uint32_t sampler)
{
    return (descriptor & ((1u << HD_IMAGE_SAMPLER_SHIFT) - 1u)) | (sampler << HD_IMAGE_SAMPLER_SHIFT);
}

/* hd_565_image (hd_deko3d.c's staging): one packed RGB565 halfword expanded to the RGBA8 word
 * nx_texel returns for it -- a line-faithful twin of gen-switch-compute.py's nx_texel body (the
 * bit-replicated channels, opaque alpha); if either side changes, the other must follow it. The
 * staged stream is these words in texel order, so the texture unit's sample answers exactly what
 * the walk decodes from the packed halfwords. */
static inline uint32_t hd_565_expand(uint32_t h)
{
    const uint32_t r = (h >> 11u) & 31u, g = (h >> 5u) & 63u, b = h & 31u;
#ifdef HD_IMAGE_PLAN_SABOTAGE
    /* no bit replication (compr_565_test's expansion cases catch it) */
    return (r << 3) | ((g << 2) << 8) | ((b << 3) << 16) | 0xff000000u;
#else
    return ((r << 3) | (r >> 2)) | (((g << 2) | (g >> 4)) << 8) | (((b << 3) | (b >> 2)) << 16) |
           0xff000000u;
#endif
}

/* hd_565_image (hd_deko3d.c's staging): a packed RGB565 picture's entry (format 1; entry[0]'s low
 * bits the first texel's SLOTS) as an RGBA8 plan over its STAGING stream -- the packed slots
 * expanded one word each (hd_565_expand), level by level as hd_deko3d.c's pack_mips packs them.
 * level_word[l] is the level's first word in the staging (the levels before it summed, w x h words
 * a level), so every copy's source offset and size are whole words -- hd_copy_plan.h's rule, which
 * the packed halfwords' own level places do not meet. Returns the staging's words (0: no plan --
 * a bad entry, or one whose slots run past the block). */
static inline uint32_t hd_image_plan_packed(const uint32_t entry[4], uint32_t words, HdImagePlan *plan)
{
    const uint32_t first = entry[0] & HD_IMAGE_WORD_MASK; /* the first texel's SLOTS */
    uint32_t w = entry[1], h = entry[2], at = 0u;
    plan->kind = HD_IMAGE_NONE;
    plan->width = w;
    plan->height = h;
    plan->levels = 0;
    plan->words = 0;
    if ((entry[0] >> HD_IMAGE_FORMAT_SHIFT) != 1u || w == 0u || h == 0u || w > 16384u || h > 16384u) {
        return 0;
    }
    plan->kind = HD_IMAGE_RGBA8;
    /* native3d_hd.vert's maxLevel: findMSB(max(w, h)) with SMALLER, else only the first */
    plan->levels = (entry[3] & HD_IMAGE_SMALLER) ? hd_image_msb(w > h ? w : h) + 1u : 1u;
    for (uint32_t l = 0; l < plan->levels; ++l) {
        plan->level_word[l] = at;
        plan->level_width[l] = w;
        plan->level_height[l] = h;
        at += w * h;
        w = w > 1u ? w >> 1 : 1u;
        h = h > 1u ? h >> 1 : 1u;
    }
    plan->words = at;
    if ((uint64_t)first + (uint64_t)at > (uint64_t)words * 2u) { /* the slots past the block */
        plan->kind = HD_IMAGE_NONE;
        plan->levels = 0;
        return 0;
    }
    return at;
}

#endif
