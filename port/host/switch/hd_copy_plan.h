/* hd_hw_tex's copies: what one picture's level copies read and where (hd_deko3d.c's
 * khdays_hd_nx_images_record), and where its image sits (khdays_hd_nx_image) -- pure C, no deko3d:
 * tools/tests/hd_copy_test.c proves the copy engine's rules over a wide grid of sizes and formats.
 *
 * Each level's tightly packed bytes (hd_image_plan.h, native3d_hd.frag's walk) are copied into that
 * level's mip of the tiled image. MAXWELL_DMA_COPY_A (third-party/deko3d/source/maxwell/gpu_transfer.cpp
 * BlitCopyEngine) reads the source as rows of bytes at a 4-byte-word granularity: every source offset and
 * size must be whole words, and a BC level's copy must start at a whole block of the picture's stream
 * (8 bytes BC1, 16 BC3) or the blocks are fed shifted. The destination is the image's tiled layout:
 * dkImageInitialize requires the image's offset to be a multiple of dkImageLayoutGetAlignment (512 for
 * RGBA8/BC1/BC3 2D images, NvKind_Generic_16BX2; third-party/deko3d/source/dk_image.cpp), and every mip
 * level's offset inside the image is a multiple of the 512-byte gob (its calcLevelOffset sums tiles of
 * 512 << shifts bytes), so a whole-block source and a gob-aligned image keep every copy aligned.
 *
 * HDCOPY_SABOTAGE (test builds only): one case's copy starts mid-block -- tools/tests/hd_copy_test.c
 * must FAIL and exit non-zero on it. */
#ifndef KHDAYS_HD_COPY_PLAN_H
#define KHDAYS_HD_COPY_PLAN_H

#include "hd_image_plan.h"

/* deko3d's dkCmdBufCopyBufferToImage block math (dk_image.cpp adjustBlockSize: whole 4x4 blocks, partial
 * at the edges): the bytes one level's rect copies -- equal to hd_image_level_words' words * 4 */
static inline uint32_t hd_copy_level_bytes(uint32_t kind, uint32_t width, uint32_t height)
{
    if (kind == HD_IMAGE_RGBA8) {
        return width * height * 4u;
    }
    return ((width + 3u) / 4u) * ((height + 3u) / 4u) * (kind == HD_IMAGE_BC1 ? 8u : 16u);
}

/* one level's copy: its first byte in the HD block, its byte count, its rect */
typedef struct HdCopyLevel {
    uint32_t src_bytes, bytes, width, height;
} HdCopyLevel;

static inline void hd_copy_level(const HdImagePlan *plan, uint32_t l, HdCopyLevel *copy)
{
    copy->src_bytes = plan->level_word[l] * 4u;
    copy->width = plan->level_width[l];
    copy->height = plan->level_height[l];
    copy->bytes = hd_copy_level_bytes(plan->kind, copy->width, copy->height);
#ifdef HDCOPY_SABOTAGE
    if (plan->kind == HD_IMAGE_BC1 && copy->width == 6u && copy->height == 5u && l == 1u) {
        copy->src_bytes += 4u; /* one copy starts mid-block: the test must catch it */
    }
#endif
}

/* khdays_hd_nx_image's placement: the first offset >= used at which dkImageInitialize accepts the image
 * (a multiple of dkImageLayoutGetAlignment -- a power of two in deko3d) */
static inline uint32_t hd_copy_place(uint32_t used, uint32_t alignment)
{
    return (used + alignment - 1u) & ~(alignment - 1u);
}

/* hd_bc_align: a BC picture's place in whole blocks of its format (BC1: 8 bytes = 2 words, BC3: 4 words),
 * so every copy's source offset is a whole block's from the buffer's base too (a word is 4 bytes); off:
 * the place is the next free word, as before */
static inline uint32_t hd_copy_align_words(uint32_t end, uint32_t block_words, int on)
{
    return on ? (end + block_words - 1u) & ~(block_words - 1u) : end;
}

#endif
