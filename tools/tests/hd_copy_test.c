/* hd_hw_tex's image copies (port/host/switch/hd_copy_plan.h): the copy engine's rules proven over a wide
 * grid of texture sizes and formats (RGBA8, BC1 and BC3; odd sizes; mip chains), plus the tiled image
 * placement's dkImageLayoutGetAlignment semantics and the hd_bc_align placer.
 *
 * For every case and every level the copy is checked for:
 * (a) source offset and size whole 4-byte words (MAXWELL_DMA_COPY_A's granularity, the only one deko3d's
 *     copy path imposes: third-party/deko3d/source/maxwell/gpu_transfer.cpp BlitCopyEngine);
 * (b) a BC copy starting at a whole block of the picture's stream (8 bytes BC1, 16 BC3) and covering whole
 *     blocks exactly -- no block straddles a copy's start, and the copies tile the very bytes the software
 *     walk (hd_image_plan.h) reads, gap-free;
 * (c) the tiled image's offset a multiple of dkImageLayoutGetAlignment and every mip level's destination
 *     inside the image gob-aligned (512 bytes), modeled from third-party/deko3d/source/dk_image.cpp
 *     (dkImageLayoutInitialize/calcLevelOffset) and swept for every possible placement remainder.
 * The placer section shows hd_bc_align keeping every BC picture's copies whole blocks from the buffer's
 * base as well, and that without it the blocks start mid-block whenever a picture before them (or the
 * table itself) leaves an odd word -- the case the flag closes.
 *
 * Build and run (the host's cc; no game data, no GPU), from the repository root:
 *   mkdir -p build/tests && cc -std=c11 -O2 -Wall -Wextra -Werror -I port/host/switch \
 *      -o build/tests/hd_copy_test tools/tests/hd_copy_test.c && build/tests/hd_copy_test
 * Sabotage (must print FAIL and exit 1): the same with -DHDCOPY_SABOTAGE (one BC1 copy starts mid-block;
 * (b) catches it).
 */
#include <stdio.h>

#include "hd_copy_plan.h"

static int failures;
static unsigned long long cases, copies;

static void check(int ok, const char *what, unsigned a, unsigned b)
{
    if (!ok) {
        if (failures < 20) {
            printf("FAIL %s: %u vs %u\n", what, a, b);
        }
        ++failures;
    }
}

#define TABLE 32768u              /* hd_deko3d.c's table: the replacements a run may have */
#define BASE_WORDS (TABLE * 4u)   /* the data's word 0 (write_entry's first word) */
#define BLOCK_WORDS (1u << 22)    /* a fake block's words */
#define GOB 512u                  /* deko3d's gob: every tiled level offset is a whole gob */

/* deko3d's dkCmdBufCopyBufferToImage block math, recomputed independently (dk_image.cpp adjustBlockSize:
 * whole 4x4 blocks, partial at the edges; BlitCopyEngine's line length = block columns * bytes per block) */
static unsigned rect_bytes(unsigned kind, unsigned w, unsigned h)
{
    return kind == HD_IMAGE_RGBA8 ? w * h * 4u : ((w + 3u) / 4u) * ((h + 3u) / 4u) * (kind == HD_IMAGE_BC1 ? 8u : 16u);
}

/* every level's words in the block (gfx/mips.c khdays_bc_words' walk) */
static unsigned walk_words(unsigned kind, unsigned w, unsigned h)
{
    unsigned words = 0;
    for (;;) {
        words += rect_bytes(kind, w, h) / 4u;
        if (w <= 1u && h <= 1u) {
            return words;
        }
        w = w > 1u ? w >> 1 : 1u;
        h = h > 1u ? h >> 1 : 1u;
    }
}

/* one case through the same math khdays_hd_nx_images_record uses (hd_copy_plan.h) */
static void one(unsigned fmt, unsigned w, unsigned h, unsigned info, unsigned first)
{
    const unsigned e[4] = {(fmt << 28) | first, w, h, info};
    const unsigned block_bytes = fmt == 2u ? 8u : 16u;
    const unsigned base = first * 4u;
    HdImagePlan p;
    unsigned prev_end = base;
    hd_image_plan(e, BASE_WORDS, BASE_WORDS + BLOCK_WORDS, &p);
    check(p.kind == (fmt == 0u ? HD_IMAGE_RGBA8 : fmt == 2u ? HD_IMAGE_BC1 : HD_IMAGE_BC3), "kind", p.kind, fmt);
    ++cases;
    for (unsigned l = 0; l < p.levels; ++l) {
        HdCopyLevel c;
        hd_copy_level(&p, l, &c);
        ++copies;
        /* (a) the copy's source offset and size are whole words */
        check(c.src_bytes % 4u == 0u, "source word aligned", c.src_bytes % 4u, 0u);
        check(c.bytes % 4u == 0u, "size word aligned", c.bytes % 4u, 0u);
        /* the copy is exactly the level's bytes the walk reads (gap-free and in order) */
        check(c.src_bytes == prev_end, "copy start", c.src_bytes, prev_end);
        check(c.bytes == hd_image_level_words(p.kind, c.width, c.height) * 4u, "copy size vs walk",
              c.bytes, hd_image_level_words(p.kind, c.width, c.height) * 4u);
        check(c.bytes == rect_bytes(p.kind, c.width, c.height), "copy size vs rect", c.bytes,
              rect_bytes(p.kind, c.width, c.height));
        if (p.kind != HD_IMAGE_RGBA8) {
            /* (b) a BC copy starts at a whole block of the picture's stream, whole blocks long */
            check((c.src_bytes - base) % block_bytes == 0u, "start mid-block", (c.src_bytes - base) % block_bytes,
                  0u);
            check(c.bytes % block_bytes == 0u, "size mid-block", c.bytes % block_bytes, 0u);
        }
        prev_end = c.src_bytes + c.bytes;
    }
    check(prev_end == base + p.words * 4u, "stream covered", prev_end - base, p.words * 4u);
}

/* (c) dkImageLayoutInitialize's tiled layout (third-party/deko3d/source/dk_image.cpp), modeled exactly:
 * pickTileSize/adjustTileSize/calcLevelOffset for a 2D non-layered 1x image of the grid's formats
 * (RGBA8/BC1/BC3 take NvKind_Generic_16BX2 without HwCompression: alignment 512). Writes each level's
 * offset; returns the storage size (no layers, big-page rounding not needed for the checks). */
static unsigned long long model_level_offsets(unsigned w, unsigned h, unsigned levels, unsigned kind,
                                              unsigned long long off[HD_IMAGE_MAX_LEVELS])
{
    const unsigned bpb = kind == HD_IMAGE_RGBA8 ? 4u : kind == HD_IMAGE_BC1 ? 8u : 16u;
    const unsigned bh = kind == HD_IMAGE_RGBA8 ? 1u : 4u;
    unsigned log2bpb = 0;
    while ((1u << log2bpb) < bpb) {
        ++log2bpb;
    }
    /* dkImageLayoutInitialize's 2D tile height: block rows + half, in gobs, picked up to 16 */
    const unsigned rows = (h + bh - 1u) / bh;
    const unsigned gobs = (rows + rows / 2u + 7u) / 8u;
    unsigned tile_h = 0; /* pickTileSize */
    if (gobs >= 16u) {
        tile_h = 4u;
    } else if (gobs >= 8u) {
        tile_h = 3u;
    } else if (gobs >= 4u) {
        tile_h = 2u;
    } else if (gobs >= 2u) {
        tile_h = 1u;
    }
    unsigned long long at = 0;
    for (unsigned i = 0; i < levels; ++i) {
        unsigned lw_tex = w >> i ? w >> i : 1u; /* adjustMipSize */
        unsigned lh_tex = h >> i ? h >> i : 1u;
        const unsigned lw = (lw_tex + bpb / 4u * 4u - 1u) / (bpb / 4u * 4u); /* adjustSize: unused below */
        const unsigned lh = (lh_tex + bh - 1u) / bh;
        const unsigned lw_bytes = ((lw_tex + 3u) / 4u) * bpb; /* adjustSize(w, i, blockW=4 or 1) * bpb */
        (void)lw;
        unsigned hshift = tile_h; /* adjustTileSize(tile_h, 8, lh) */
        if (hshift != 0u) {
            unsigned x = 8u << (hshift - 1u);
            if (x >= lh) {
                while (--hshift) {
                    x >>= 1;
                    if (x < lh) {
                        break;
                    }
                }
            }
        }
        off[i] = at;
        {
            const unsigned wgobs = (lw_bytes + 63u) / 64u;
            const unsigned hgobs = (lh + 7u) / 8u;
            const unsigned long long tiles = wgobs * ((hgobs + (1u << hshift) - 1u) >> hshift);
            at += tiles << (9u + hshift); /* each tile is 512 << shifts bytes: a whole gob */
        }
    }
    return at;
}

/* (c) and the placement sweep */
static void placement(void)
{
    static const unsigned sizes[][2] = {{1, 1},   {2, 1},   {1, 2},   {3, 3},   {5, 3},   {6, 5},   {6, 6},
                                        {7, 5},   {8, 8},   {9, 9},   {12, 10}, {13, 11}, {13, 50}, {15, 17},
                                        {31, 31}, {32, 16}, {33, 65}, {64, 32}, {100, 1}, {1, 100}, {256, 4},
                                        {512, 512}, {1023, 513}, {2048, 1024}};
    static const unsigned aligns[] = {4u, 32u, 512u, 32768u, 65536u}; /* deko3d's possible alignments */
    unsigned long long used = 0;
    unsigned long long off[HD_IMAGE_MAX_LEVELS];
    /* dkImageLayoutGetAlignment: always a power of two here (12 is remapped to 4 in dk_image.cpp), so
     * hd_copy_place's mask rounding is the exact round-up for every value deko3d returns */
    for (unsigned a = 0; a < sizeof(aligns) / sizeof(aligns[0]); ++a) {
        const unsigned align = aligns[a];
        check((align & (align - 1u)) == 0u, "alignment power of two", align, 0u);
        for (unsigned u = 0; u < 2u * align; ++u) { /* every remainder of the placement's input */
            const unsigned at = hd_copy_place(u, align);
            check(at % align == 0u && at >= u && at - u < align, "place", at, u);
        }
    }
    for (unsigned s = 0; s < sizeof(sizes) / sizeof(sizes[0]); ++s) {
        for (unsigned fmt = 2u; fmt <= 3u; ++fmt) {
            for (unsigned smaller = 0; smaller < 2u; ++smaller) {
                const unsigned kind = fmt == 2u ? HD_IMAGE_BC1 : HD_IMAGE_BC3;
                const unsigned e[4] = {(fmt << 28) | BASE_WORDS, sizes[s][0], sizes[s][1],
                                       smaller ? HD_IMAGE_SMALLER : 0u};
                HdImagePlan p;
                hd_image_plan(e, BASE_WORDS, BASE_WORDS + BLOCK_WORDS, &p);
                const unsigned long long storage =
                    model_level_offsets(p.width, p.height, p.levels, kind, off);
                /* the whole image at the next offset dkImageInitialize accepts... */
                const unsigned at = hd_copy_place((unsigned)used, GOB);
                check(at % GOB == 0u, "image gob aligned", at % GOB, 0u);
                for (unsigned l = 0; l < p.levels; ++l) {
                    /* ...and every level's copy destination gob-aligned inside it */
                    check((at + off[l]) % GOB == 0u, "level gob aligned", (unsigned)((at + off[l]) % GOB), 0u);
                    ++copies;
                }
                used = (unsigned long long)at + storage;
                ++cases;
            }
        }
    }
    /* RGBA8 too: its placement follows the same rule */
    {
        const unsigned at = hd_copy_place((unsigned)used, GOB);
        check(at % GOB == 0u && at >= used, "rgba8 place", at % GOB, 0u);
    }
}

/* the placer (hd_deko3d.c's place_wanted): mixed pictures at their words (RGBA8 w*h, hd_rgb16 (slots+1)/2,
 * summaries 1+2k and the odd first free word are all odd) and hd_bc_align's whole-block places */
static void placer(void)
{
    static const struct {
        unsigned fmt; /* 1 RGBA8, 2 hd_rgb16, 8 BC1, 9 BC3 */
        unsigned w, h;
        unsigned summary;
    } pictures[] = {{8, 6, 5, 0},  {1, 3, 3, 1}, {8, 12, 10, 0}, {2, 3, 3, 0}, {9, 8, 8, 0},
                    {1, 5, 3, 0}, {8, 1, 1, 0},  {9, 6, 5, 0},   {1, 1, 1, 1}};
    for (int on = 0; on < 2; ++on) {
        unsigned end = 1u; /* first_end(): the WHITE word at 0, the data's first free word 1 (odd) */
        unsigned mid = 0;
        for (unsigned i = 0; i < sizeof(pictures) / sizeof(pictures[0]); ++i) {
            const unsigned fmt = pictures[i].fmt;
            const unsigned kind = fmt >= 8u ? (fmt == 8u ? HD_IMAGE_BC1 : HD_IMAGE_BC3) : HD_IMAGE_RGBA8;
            const unsigned words = fmt == 8u || fmt == 9u ? walk_words(kind, pictures[i].w, pictures[i].h)
                                   : fmt == 2u ? (pictures[i].w * pictures[i].h + 1u) / 2u
                                               : pictures[i].w * pictures[i].h;
            const unsigned n = words + (fmt < 8u ? pictures[i].summary * 5u : 0u); /* 1+2k words each */
            const unsigned at = fmt >= 8u ? hd_copy_align_words(end, fmt == 8u ? 2u : 4u, on) : end;
            if (fmt >= 8u) {
                const unsigned per = fmt == 8u ? 2u : 4u;
                const unsigned src_bytes = (BASE_WORDS + at) * 4u;
                ++copies;
                if (src_bytes % (per * 4u) != 0u) {
                    ++mid;
                }
                if (on) {
                    check(src_bytes % (per * 4u) == 0u, "placer whole blocks", src_bytes % (per * 4u), 0u);
                }
            }
            end = at + n;
        }
        if (on) {
            check(mid == 0u, "aligned placements", mid, 0u);
        } else {
            check(mid > 0u, "unaligned reachable", mid, 0u); /* the flag's reason: without it, mid-block */
        }
    }
}

int main(void)
{
    static const unsigned sizes[][2] = {{1, 1},   {2, 1},   {1, 2},   {3, 3},   {5, 3},   {6, 5},   {6, 6},
                                        {7, 5},   {8, 8},   {9, 9},   {12, 10}, {13, 11}, {13, 50}, {15, 17},
                                        {16, 16}, {31, 31}, {32, 16}, {33, 65}, {64, 32}, {100, 1}, {1, 100},
                                        {129, 341}, {256, 4}, {512, 512}, {1023, 513}, {2048, 1024}};
    static const unsigned firsts[] = {0u, 1u, 2u, 3u, 5u, BASE_WORDS + 1u, 777777u};
    for (unsigned s = 0; s < sizeof(sizes) / sizeof(sizes[0]); ++s) {
        for (unsigned fmt = 0u; fmt <= 3u; ++fmt) {
            if (fmt == 1u) {
                continue; /* hd_rgb16's slots: no image */
            }
            for (unsigned info = 0; info < 2u; ++info) {
                for (unsigned f = 0; f < sizeof(firsts) / sizeof(firsts[0]); ++f) {
                    one(fmt, sizes[s][0], sizes[s][1], info ? HD_IMAGE_SMALLER : 0u, firsts[f]);
                }
            }
        }
    }
    placement();
    placer();
    printf("%s (%d failures; %llu cases, %llu copies)\n", failures ? "FAIL" : "PASS", failures, cases, copies);
    return failures != 0;
}
