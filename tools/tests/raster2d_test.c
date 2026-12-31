/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* RASTER2D's host proof (port/host/switch/raster2d_draw.[ch], settings.ini raster2d): the draw list the Switch's
 * single-target raster builds, rasterized on the CPU with the fragment stage's twin (khdays_r2d_shade) in the order
 * the GPU draws it, against the CPU oracle -- gl2d/compose_host.c's kd_pixel, the compose the GPU runs today -- over
 * synthetic frames: text layers (4/8 colours, extended palettes, flips, scroll wrap, 256/512 maps), sprites (sizes,
 * flips, 1D/2D tiling, extended palettes, the vertical wrap), priorities, WIN0/WIN1 incl. wrapping windows,
 * palettes, at 1x/2x/3x, both engines. The picture must match byte for byte, the alpha byte (the 3D mark the
 * picture pass reads: 0 where only the 3D shows through, 1 where the 2D is opaque) included.
 * Elements (the port's own images, port/gfx/elements.h) are drawn in their slots with KD_LEFT_OUT honoured: indexed
 * images in layer and sprite slots, direct images in sprite slots, BLOCKY images of k texels a DS pixel, and (step 6A) direct
 * images in a LAYER's slot, their alpha folded per dot (khdays_r2d_dot) against the oracle's kd_element_layer_walk / kd_through.
 * Step 6B: a 3D engine with 2D behind its 3D and the backdrop a second target, from the 3D's words (section 1h).
 * -DR2D_SABOTAGE_FOLDMIX / _DIRECT2 / _DIRECT3D / _3DMARK / _3DBLEND / _3DFINE (6A, 6B) must make it FAIL too.
 * Brighter / darker (effects 2 and 3, EVY up to 16) are drawn by the fragment: random first targets, windows' effect
 * bit, 5-bit and KDF_FINE arithmetic, elements, and a KD_MASTER set (the one-screen pass applies it, never the picture).
 * Frames the gate refuses (blend effect, EVY past 16, affine, mosaic, mode-1/2 sprites, unmatched elements, 3D, HD tiles) must be counted
 * under their own reason and are never drawn. A fuzz over hostile descriptions runs with exact-size memories (build
 * with -fsanitize=address,undefined: tools/tests/raster2d_test.sh does) to prove no write passes the instance room
 * and no read passes a memory.
 * The Switch's compute pass does not draw back to front: the instances are binned per 8 x 8 cell (khdays_r2d_bin) and each DS dot
 * walks its cell's list from the last entry, the first one that shows a texel winning (model_binned). That picture must equal
 * the back-to-front one on every scene, and on frames padded with overlapping records at random places, partly off every edge.
 * -DR2D_SABOTAGE_BINLAST (in raster2d_draw.c: a straddling record loses its last cells) / _BINORDER (the walk goes first to last)
 * -DR2D_SABOTAGE_AREAS (in raster2d_draw.c: the page's size words are bytes, not words)
 * -DR2D_SABOTAGE_CAUSES (in raster2d_draw.c: a 3D engine is counted as not split)
 * / _PRIORITY / _WINDOW / _BLEND / _MARK / _FLIP / _ELORDER / _LEFTOUT /
 * _ELTEXEL / _DIRECT / _BRIGHT / _EFFWIN / _EFFTARGET / _FINE5 / _EVY / _MASTER / _PACKED / _RGB16 (in raster2d_draw.c) must make it FAIL.
 * hd_rgb16-packed element images are drawn (the oracle reads them decoded); a BC one or one past the HD buffer's end
 * must fall back under "hd". */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "compose_host.h"
#include "gfx/frame.h"
#include "raster2d_draw.h"
#include "hd_empty.h"

static uint64_t rng_state = 0x9e3779b97f4a7c15ull;
static uint32_t rnd(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return (uint32_t)(rng_state >> 16);
}
static uint32_t rn(uint32_t n)
{
    return rnd() % n;
}

#define DESC_ALLOC 0x8000u /* words: the description, its palettes and the room compose_host's left-out reads name */
typedef struct {
    uint32_t *desc;
    uint8_t *bg, *obj, *bgext, *objext;
    uint32_t *hd; /* the elements' images, NULL when the frame has none */
    uint32_t *l3d; /* the 3D layer's 256 x 192 words for the oracle (alpha in bits 24-28), NULL when the frame has none */
    uint32_t *hd_oracle; /* the same decoded (hd_rgb16 images as RGBA8 words) for the oracle, NULL when hd has none packed */
    size_t bg_bytes, obj_bytes, hd_words;
    int engine_b;
    uint32_t sums; /* where hd's summaries are named (khdays_r2d_set_empty), 0: none */
} Frame;

static void frame_alloc(Frame *f, int engine_b)
{
    /* area_bytes() of compose2d_deko3d.c: the pages and a word per 32 bytes of them (the HD maps) */
    const size_t bgp = engine_b ? 8u * 0x4000u : 32u * 0x4000u, objp = engine_b ? 8u * 0x4000u : 16u * 0x4000u;
    f->engine_b = engine_b;
    f->bg_bytes = bgp + bgp / 8u;
    f->obj_bytes = objp + objp / 8u;
    f->desc = calloc(DESC_ALLOC, 4);
    f->sums = 0u;
    f->bg = calloc(f->bg_bytes, 1);
    f->obj = calloc(f->obj_bytes, 1);
    f->bgext = calloc(0x9000, 1);
    f->objext = calloc(0x4800, 1);
    f->hd = NULL;
    f->hd_oracle = NULL;
    f->l3d = NULL;
    f->hd_words = 0u;
}
static void frame_free(Frame *f)
{
    free(f->desc);
    free(f->bg);
    free(f->obj);
    free(f->bgext);
    free(f->objext);
    free(f->hd);
    free(f->hd_oracle);
    free(f->l3d);
}

static void fill_biased(uint8_t *mem, size_t n)
{
    for (size_t i = 0; i < n; ++i) {
        const uint32_t r = rnd();
        mem[i] = (r & 3u) == 0u ? 0u : (uint8_t)(r >> 8); /* a quarter zero bytes: transparent texels are common */
        if ((r & 0x300u) == 0x300u) {
            mem[i] &= 0x0f; /* and half-zero nibbles for the 4-colour tiles */
        }
    }
}

/* a random plain frame: everything the raster takes, at random */
static void make_frame(Frame *f, int engine_b)
{
    uint32_t *d;
    const uint32_t bgmask = engine_b ? 0x1ffffu : 0x7ffffu;
    frame_alloc(f, engine_b);
    d = f->desc;
    fill_biased(f->bg, engine_b ? 8u * 0x4000u : 32u * 0x4000u); /* not the HD maps past them: zero */
    fill_biased(f->obj, engine_b ? 8u * 0x4000u : 16u * 0x4000u);
    fill_biased(f->bgext, 0x8000);
    fill_biased(f->objext, 0x4000);
    for (int m = 0; m < 2; ++m) { /* some DS tiles empty, some only in their first half */
        uint8_t *mem = m == 0 ? f->bg : f->obj;
        const uint32_t units = (engine_b ? 0x20000u : m == 0 ? 0x80000u : 0x40000u) / 32u;
        for (uint32_t u = 0; u < units; ++u) {
            const uint32_t how = rn(8);
            if (how < 3u) {
                memset(mem + u * 32u, 0, how < 2u ? 32u : 16u);
            }
        }
    }
    for (uint32_t i = 0; i < 256u; ++i) {
        d[KHDAYS_DESC_WORDS + i] = rnd() ^ (rnd() << 16);
    }
    d[KD_FLAGS] = 1u | KDF_SPLIT | KDF_FINE | (engine_b ? KDF_ENGINE_B : 0u) | ((rnd() & 0xfu) << KDF_BG_ON_SHIFT) |
                  (rn(4) != 0u ? KDF_OBJ_ON : 0u) | (rn(2) != 0u ? rn(8) << KDF_WIN_ON_SHIFT : 0u);
    d[KD_OBJ] = (rn(2) ? KDO_TILE_1D : 0u) | (rn(4) << KDO_TILE_STEP_SHIFT) | (rn(3) == 0u ? KDO_OBJ_EXT_PAL : 0u);
    d[KD_BACKDROP] = rnd() & 0x7fffu;
    d[KD_MASTER] = rnd(); /* the split form has none: any value must not matter */
    d[KD_BLEND] = rnd() & 0xff3fu & ~0x30000u; /* target bits are set, the effect is OFF */
    d[KD_COEF] = rnd();
    d[KD_WININ] = rnd() & 0x3f3fu;
    d[KD_WINOUT] = rnd() & 0x3f3fu;
    for (int w = 0; w < 2; ++w) {
        const uint32_t x1 = rn(260), x2 = 1u + rn(256), kind = rn(5);
        d[KD_WIN0X + (uint32_t)w] = kind == 0u ? KDW_NONE : kind == 1u ? (x1 & 0x1ffu) | KDW_WRAPS | (x2 << 16)
                                                                      : (x1 & 0x1ffu) | (x2 << 16);
        {
            const uint32_t y1 = rn(192), y2 = y1 + rn(192 - y1 + 1);
            for (uint32_t line = y1; line < y2; ++line) {
                d[KD_WINY + (uint32_t)w * 6u + line / 32u] |= 1u << (line & 31u);
            }
        }
    }
    for (uint32_t b = 0; b < 4u; ++b) {
        const uint32_t base = KD_LAYERS + b * KD_LAYER_WORDS;
        const uint32_t w = 256u << rn(2), h = 256u << rn(2), c256 = rn(2);
        d[base + KDL_KIND] = KDK_TEXT | (rn(4) << 8) | (c256 ? KDL_256COLOURS : 0u) |
                             (c256 && rn(3) == 0u ? (1u + rn(4)) << KDL_EXT_SLOT_SHIFT : 0u);
        d[base + KDL_WIDTH] = w;
        d[base + KDL_HEIGHT] = h;
        d[base + KDL_CHARS] = (rn(8) * 0x4000u) & bgmask;
        d[base + KDL_MAP] = (rn(16) * 0x800u) & bgmask;
        d[base + KDL_HOFS] = rn(1024);
        d[base + KDL_VOFS] = rn(1024);
    }
    for (uint32_t s = 0; s < 128u; ++s) {
        const uint32_t sb = KD_SPRITES + s * KD_SPRITE_WORDS;
        const uint32_t sizes[4] = {8u, 16u, 32u, 64u};
        const uint32_t w = sizes[rn(4)], h = sizes[rn(4)];
        if (s >= 40u && rn(4) != 0u) {
            continue; /* most frames use few sprites */
        }
        d[sb + KDS_SIZE] = w | (h << 8) | KDS_SHOWN | (rn(2) ? KDS_HFLIP : 0u) | (rn(2) ? KDS_VFLIP : 0u) |
                           (rn(2) ? KDS_256COLOURS : 0u) | (rn(4) << KDS_PRIO_SHIFT);
        d[sb + KDS_X] = (uint32_t)((int32_t)rn(340) - 70);
        d[sb + KDS_BOX] = rn(256) | (w << 8) | (h << 16);
        d[sb + KDS_TILE] = rn(1024) | (rn(16) << 12);
    }
}

/* A frame with elements: 1-10 records in the layers' and the sprites' slots, images that are DS-resolution pictures
 * (k = 1) or BLOCKY k x k blocks of one (k = 2, 3), boxes on whole DS pixels (some off the screen), a random left-out
 * set (map cells, sprites), now and then a KES_PICTURE record or a layer of no kind. `cv' counts the kinds made. */
typedef struct {
    uint32_t layer_el, sprite_el, blocky, direct, leftout, picture, packed, layer_direct, partial_px, fine, semi;
} ElCover;
static int g_semi_mode; /* 1: about half the sprites' elements are semi-transparent (KES_SEMI_SHIFT) */
static int g_fold_mode; /* 1: every layer element in one layer's slot, half of them direct, clustered so they overlap each other and the tiles */
static uint32_t g_partial_px; /* pixels whose alpha byte says the 2D lets the 3D through (the mix of a layer that shows what is under it) */
static void make_element_frame(Frame *f, int engine_b, ElCover *cv)
{
    uint32_t *d, nimg = 0u, words = 64u, count = 1u + rn(10), prio = 0u, dlayer = rn(4);
    uint32_t *hd;
    make_frame(f, engine_b);
    d = f->desc;
    d[KD_FLAGS] |= KDF_OBJ_ON | (rn(2) != 0u ? 0xfu << KDF_BG_ON_SHIFT : 0u);
    d[KD_FLAGS] &= ~(KDF_OBJ_ON * (uint32_t)(rn(5) == 0u));
    if (rn(6) == 0u) {
        d[KD_LAYERS + rn(4) * KD_LAYER_WORDS + KDL_KIND] = KDK_NONE;
    }
    hd = calloc(64u + 16u * 24u * 24u * 9u, 4);
    f->hd = hd;
    f->hd_words = 64u + 16u * 24u * 24u * 9u;
    f->hd_oracle = calloc(f->hd_words, 4);
    d[KD_ELEMENTS] = count;
    for (uint32_t e = 0; e < count; ++e) {
        uint32_t *r = d + KHDAYS_DESC_WORDS + 256u + e * KE_WORDS;
        const int sprites = rn(2) != 0u;
        const int fine = rn(4) == 0u; /* an image read by its output place: any size, not tied to the place's (finer, magnified, odd ratios) */
        const uint32_t k = !fine && rn(3) == 0u ? 1u + rn(3) : 1u, w = 1u + rn(24), h = 1u + rn(24);
        const uint32_t iw = fine ? 1u + rn(3u * w) : w * k, ih = fine ? 1u + rn(3u * h) : h * k;
        const uint32_t gw = fine ? iw : w, gh = fine ? ih : h; /* the texels drawn at random: the whole image, or one a block */
        const uint32_t direct = sprites ? rn(2) != 0u : g_fold_mode ? rn(2) != 0u : rn(3) == 0u;
        const int32_t x = g_fold_mode && !sprites ? (int32_t)(40u + rn(30)) : (int32_t)rn(300) - 40,
                      y = g_fold_mode && !sprites ? (int32_t)(40u + rn(30)) : (int32_t)rn(230) - 30;
        float fx = (float)x, fy = (float)y, fw = (float)w, fh = (float)h;
        uint32_t slot = sprites ? KES_SPRITES | prio : direct || g_fold_mode ? dlayer : rn(4); /* the direct images of one layer's slot */
        if (g_fold_mode == 2 && !sprites && rn(2) != 0u) {
            slot = (dlayer + 1u) & 3u; /* a second layer's slot (the gate refuses a frame with direct images in two) */
        }
        if (sprites) {
            prio += rn(2) != 0u && prio < 3u; /* the records stay in priority order */
        }
        if (k > 1u) {
            slot |= KES_BLOCKY;
        }
        if (direct) {
            slot |= KES_DIRECT;
        }
        if (sprites && g_semi_mode && rn(2) != 0u) {
            slot |= 1u << KES_SEMI_SHIFT;
            ++cv->semi;
        }
        if (rn(5) == 0u) {
            slot |= KES_FINE; /* a flag alone: the geometry decides */
        }
        r[KE_SLOT] = slot;
        memcpy(&r[KE_X], &fx, 4);
        memcpy(&r[KE_Y], &fy, 4);
        memcpy(&r[KE_W], &fw, 4);
        memcpy(&r[KE_H], &fh, 4);
        r[KE_IMAGE] = nimg;
        r[KE_IW] = iw;
        r[KE_IH] = ih;
        hd[nimg * 4u] = words;
        hd[nimg * 4u + 1u] = iw;
        hd[nimg * 4u + 2u] = ih;
        for (uint32_t v = 0; v < gh; ++v) {
            for (uint32_t u = 0; u < gw; ++u) {
                uint32_t t = rnd();
                if (direct) {
                    t = (rn(4) == 0u ? 0u : (t & 0xffffffu)) | ((rn(3) == 0u ? rn(256) : rn(2) ? 255u : 0u) << 24);
                } else {
                    const uint32_t c = rn(4);
                    t = c == 0u ? 0u : c == 1u ? KET_OPAQUE | (t & 0xffu)
                                               : KET_OPAQUE | KET_EXTENDED | (t & 0xffu) | ((t >> 8 & 15u) << KET_EXT_PAL_SHIFT);
                }
                for (uint32_t b = 0; b < k * k; ++b) {
                    hd[words + (v * k + b / k) * iw + u * k + b % k] = t;
                }
            }
        }
        memcpy(f->hd_oracle + nimg * 4u, hd + nimg * 4u, 12u);
        memcpy(f->hd_oracle + words, hd + words, (size_t)iw * ih * 4u);
        if (direct && rn(3) == 0u) { /* hd_rgb16: packed two 565 halves a word, the oracle reads them decoded */
            for (uint32_t j = 0; j < iw * ih; ++j) {
                const uint32_t c = hd[words + j];
                const uint32_t r5 = (c >> 3) & 31u, g6 = (c >> 10) & 63u, b5 = (c >> 19) & 31u;
                const uint32_t h = (r5 << 11) | (g6 << 5) | b5;
                f->hd_oracle[words + j] = ((r5 << 3) | (r5 >> 2)) | (((g6 << 2) | (g6 >> 4)) << 8) |
                                          (((b5 << 3) | (b5 >> 2)) << 16) | 0xff000000u;
                hd[words + j / 2u] = (j & 1u) != 0u ? hd[words + j / 2u] | (h << 16) : h;
            }
            hd[nimg * 4u] = (words << 1) | (1u << 28);
            ++cv->packed;
        }
        words += iw * ih;
        ++nimg;
        if (rn(12) == 0u) {
            r[KE_SLOT] |= KES_PICTURE;
            ++cv->picture;
        }
        cv->layer_el += !sprites;
        cv->sprite_el += sprites;
        cv->blocky += k > 1u;
        cv->fine += fine && (iw != w || ih != h);
        cv->direct += direct;
        cv->layer_direct += direct && !sprites;
    }
    if (rn(3) != 0u) { /* what the elements stand for: some map cells and sprites left out */
        uint32_t *lo = d + KHDAYS_DESC_WORDS + 256u + count * KE_WORDS;
        d[KD_LEFT_OUT] = 1u;
        for (uint32_t i = 0; i < KE_LEFT_CELL_WORDS + KE_LEFT_OBJ_WORDS; ++i) {
            lo[i] = rn(3) == 0u ? rnd() & rnd() : 0u;
        }
        ++cv->leftout;
    }
}

/* STEP 9: replaced (HD) tiles in a frame: 1-5 sheets after the elements' images -- 1x to 4x, 1-4 tiles a row, in their own colours (soft,
 * clear and opaque texels, some packed RGB565, some with their smaller copies) or as palette indices, a dead one now and then (a
 * bitmap's, no columns) -- under about a third of the tiles of the layers' and sprites' memories (some past the sheet's end) */
typedef struct {
    uint32_t colour, index, mips, packed, one, empty;
} HdCover;
static void add_hd_tiles(Frame *f, HdCover *hc)
{
    const uint32_t sheets = 1u + rn(5), old = f->hd != NULL ? (uint32_t)f->hd_words : 64u;
    const uint32_t cap = old + sheets * 64000u;
    const uint32_t bgw = f->engine_b ? 0x8000u : 0x20000u, objw = f->engine_b ? 0x8000u : 0x10000u;
    uint32_t at = old, *hd = calloc(cap, 4), *or = calloc(cap, 4);
    if (f->hd != NULL) {
        memcpy(hd, f->hd, (size_t)old * 4u);
        memcpy(or, f->hd_oracle != NULL ? f->hd_oracle : f->hd, (size_t)old * 4u);
    }
    free(f->hd);
    free(f->hd_oracle);
    for (uint32_t s = 0; s < sheets; ++s) {
        const uint32_t id = 10u + s, scale = 1u + rn(4), columns = 1u + rn(4), rows = 1u + rn(3), index = rn(4) == 0u;
        const uint32_t mips = !index && rn(2) != 0u, packed = !index && rn(4) == 0u, smooth = rn(2);
        uint32_t w = columns * 8u * scale, h = rows * 8u * scale, side = 8u * scale, n = w * h;
        const uint32_t w0 = w, h0 = h;
        if (mips) {
            for (; (side & 1u) == 0u && side != 0u; side >>= 1) {
                w = w > 1u ? w >> 1 : 1u;
                h = h > 1u ? h >> 1 : 1u;
                n += w * h;
            }
        }
        for (uint32_t j = 0; j < n; ++j) {
            uint32_t t = rnd() & 0xffffffu;
            t |= (packed ? 255u : rn(3) == 0u ? rn(256) : (smooth ? (j / 7u) : rn(4)) % 3u != 0u ? 255u : 0u) << 24;
            if (index) {
                t = rn(3) == 0u ? 0u : rn(4) == 0u ? 16u * rn(16) : rn(256);
            }
            hd[at + j] = or[at + j] = t;
        }
        for (uint32_t c = 0; !packed && c < columns * rows; ++c) { /* some tiles empty (now and then not in their smaller copies), some but for a texel of their last row */
            const uint32_t how = rn(4), s8 = 8u * scale, x0 = c % columns * s8, y0 = c / columns * s8;
            if (how > 1u) {
                continue;
            }
            for (uint32_t k = 0; k < s8 * s8; ++k) {
                hd[at + (y0 + k / s8) * w0 + x0 + k % s8] = or[at + (y0 + k / s8) * w0 + x0 + k % s8] = index ? 0u : rnd() & 0xffffffu;
            }
            if (how == 1u) {
                const uint32_t k = at + (y0 + s8 - 1u) * w0 + x0 + rn(s8);
                hd[k] = or[k] = index ? 1u + rn(15) : ((128u + rn(127)) << 24) | (rnd() & 0xffffffu);
            } else if (mips && rn(2) != 0u) { /* clear all the way down */
                uint32_t a = at, ww = w0, hh = h0;
                for (uint32_t sd = s8; (sd & 1u) == 0u;) {
                    a += ww * hh;
                    ww = ww > 1u ? ww >> 1 : 1u;
                    hh = hh > 1u ? hh >> 1 : 1u;
                    sd >>= 1;
                    for (uint32_t k = 0; k < sd * sd; ++k) {
                        const uint32_t q = a + (c / columns * sd + k / sd) * ww + c % columns * sd + k % sd;
                        hd[q] = or[q] = rnd() & 0xffffffu;
                    }
                }
            }
            hc->empty += how == 0u;
        }
        hd[id * 4u] = or[id * 4u] = at;
        hd[id * 4u + 1u] = or[id * 4u + 1u] = w0;
        hd[id * 4u + 2u] = or[id * 4u + 2u] = h0;
        hd[id * 4u + 3u] = or[id * 4u + 3u] = ((rn(12) == 0u ? 0u : columns) << 16) | (scale << 8) | (mips ? 8u : 0u) |
                                              (rn(12) == 0u ? 4u : 0u) | index;
        if (packed) {
            for (uint32_t j = 0; j < n; ++j) {
                const uint32_t c = or[at + j], r5 = (c >> 3) & 31u, g6 = (c >> 10) & 63u, b5 = (c >> 19) & 31u;
                const uint32_t v = (r5 << 11) | (g6 << 5) | b5;
                or[at + j] = ((r5 << 3) | (r5 >> 2)) | (((g6 << 2) | (g6 >> 4)) << 8) | (((b5 << 3) | (b5 >> 2)) << 16) | 0xff000000u;
                hd[at + j / 2u] = (j & 1u) != 0u ? hd[at + j / 2u] | (v << 16) : v;
            }
            hd[id * 4u] = (at << 1) | (1u << 28);
        }
        at += n;
        hc->colour += !index;
        hc->index += index;
        hc->mips += mips;
        hc->packed += packed;
        hc->one += scale == 1u;
    }
    for (int m = 0; m < 2; ++m) {
        uint32_t *map = (uint32_t *)(void *)(m == 0 ? f->bg : f->obj) + (m == 0 ? bgw : objw);
        for (uint32_t u = 0; u < (m == 0 ? bgw : objw) / 8u; ++u) {
            map[u] = rn(3) == 0u ? ((11u + rn(sheets)) << 20) | rn(14) : 0u;
        }
    }
    f->hd = hd;
    f->hd_oracle = or;
    f->hd_words = at;
}

/* gpu2d_empty's summaries for the elements' images (as hd_deko3d.c makes them), after clearing some boxes of the pictures: the table of
 * them and the bits go to the buffer's end. Some pictures get none. */
static uint32_t g_summed;
static void add_sums(Frame *f, int clear)
{
    const uint32_t count = f->desc[KD_ELEMENTS];
    uint32_t ids = 0u, at;
    size_t cap;
    if (f->hd == NULL || count == 0u || count > KHR2D_MAX_ELEMENTS) {
        return;
    }
    for (uint32_t e = 0; e < count; ++e) {
        const uint32_t *r = f->desc + KHDAYS_DESC_WORDS + 256u + e * KE_WORDS;
        ids = r[KE_IMAGE] + 1u > ids ? r[KE_IMAGE] + 1u : ids;
    }
    if ((size_t)ids * 4u > f->hd_words) {
        return;
    }
    cap = f->hd_words + ids + (size_t)count * 5000u;
    f->hd = realloc(f->hd, cap * 4u);
    memset(f->hd + f->hd_words, 0, (cap - f->hd_words) * 4u);
    if (f->hd_oracle != NULL) {
        f->hd_oracle = realloc(f->hd_oracle, cap * 4u);
        memset(f->hd_oracle + f->hd_words, 0, (cap - f->hd_words) * 4u);
    }
    f->sums = (uint32_t)f->hd_words;
    at = f->sums + ids;
    for (uint32_t e = 0; e < count; ++e) {
        const uint32_t *r = f->desc + KHDAYS_DESC_WORDS + 256u + e * KE_WORDS, id = r[KE_IMAGE], iw = r[KE_IW], ih = r[KE_IH];
        const uint32_t first = f->hd[id * 4u], words = khdays_empty_words(iw, ih, 0u);
        if (iw == 0u || ih == 0u || (first >> 28) != 0u || f->hd[id * 4u + 1u] != iw || f->hd[id * 4u + 2u] != ih || f->hd[f->sums + id] != 0u ||
            khdays_empty_is_sheet(f->hd[id * 4u + 3u]) || (size_t)first + (size_t)iw * ih > f->sums || (clear && rn(8) == 0u) || at + words > cap) {
            continue;
        }
        for (uint32_t b = 0; clear && b < 6u; ++b) {
            float ew;
            memcpy(&ew, &r[KE_W], 4);
            const uint32_t k = ew >= 1.0f && iw >= (uint32_t)ew && iw % (uint32_t)ew == 0u ? iw / (uint32_t)ew : 1u; /* a BLOCKY picture's blocks stay whole */
            const uint32_t x0 = rn(iw) / k * k, y0 = rn(ih) / k * k, x1 = x0 + k * (1u + rn(iw)), y1 = y0 + k * (1u + rn(ih));
            for (uint32_t y = y0; y < y1 && y < ih; ++y) {
                for (uint32_t x = x0; x < x1 && x < iw; ++x) {
                    f->hd[first + y * iw + x] = 0u;
                    if (f->hd_oracle != NULL) {
                        f->hd_oracle[f->hd_oracle[id * 4u] + y * iw + x] = 0u;
                    }
                }
            }
        }
        khdays_empty_build(f->hd + at, f->hd + first, NULL, iw, ih, 0u);
        f->hd[f->sums + id] = at;
        at += words;
        ++g_summed;
    }
    f->hd_words = cap;
}

typedef struct {
    uint32_t frames, drawn, compared_px, fell[KHR2D_FB_KINDS];
} Tally;

/* The picture the draw list makes, the way the GPU draws it: cleared to 0, each quad over the last */
static int model_picture(const Frame *f, const KhR2dInstance *inst, int n, const uint32_t params[KHR2D_PARAM_WORDS],
                         uint32_t scale, uint8_t *out)
{
    const uint32_t W = 256u * scale, H = 192u * scale;
    memset(out, 0, (size_t)W * H * 4u);
    for (int q = 0; q < n; ++q) {
        const int ox = (int)inst[q].sx - (int)KHR2D_BIAS, oy = (int)inst[q].sy - (int)KHR2D_BIAS;
        for (int ty = 0; ty < 8; ++ty) {
            for (int tx = 0; tx < 8; ++tx) {
                const int dx = ox + tx, dy = oy + ty;
                uint32_t c;
                if (dx < 0 || dx >= 256 || dy < 0 || dy >= 192) {
                    continue;
                }
                c = khdays_r2d_shade(&inst[q], tx, ty, dx, dy, params, f->desc, f->bg, f->obj, f->bgext, f->objext, f->hd);
                if (c == 0u) {
                    continue;
                }
                for (uint32_t fy = 0; fy < scale; ++fy) {
                    for (uint32_t fx = 0; fx < scale; ++fx) {
                        uint8_t *px = out + (((size_t)dy * scale + fy) * W + (size_t)dx * scale + fx) * 4u;
                        px[0] = (uint8_t)c;
                        px[1] = (uint8_t)(c >> 8);
                        px[2] = (uint8_t)(c >> 16);
                        px[3] = (uint8_t)(c >> 24);
                    }
                }
            }
        }
    }
    return 0;
}

/* The compute pass's picture: per DS dot, its cell's list from the last record to the first, the first that shows wins
 * (khdays_r2d_dot: the shader's thread, a direct image in a layer's slot folded) */
static uint32_t g_marked, g_marked_of; /* cells of the gather's frames: its shader's, all */
static uint32_t g_dep_dots, g_differ_dots; /* dots a record read by its output place reached; those where the places then differ */
static void model_binned(const Frame *f, const KhR2dInstance *inst, int n, const uint32_t params[KHR2D_PARAM_WORDS],
                         uint32_t scale, uint8_t *out)
{
    static uint32_t bins[KHR2D_BIN_WORDS];
    const uint32_t W = 256u * scale;
    khdays_r2d_bin(inst, n, bins);
    g_marked += khdays_r2d_mark_cells(inst, n, f->desc, params, bins);
    g_marked_of += (params[20] & KHR2D_PARAM_GATHER) != 0u ? KHR2D_CELLS : 0u;
    uint32_t own[2][KHR2D_PARAM_WORDS]; /* the first shader's page (it does not look at the gather's bit), the gather's */
    memcpy(own[0], params, sizeof(own[0]));
    memcpy(own[1], params, sizeof(own[1]));
    if ((params[20] & KHR2D_PARAM_GATHER) != 0u) { /* the first shader sees the page with the gather's bits in it: a stray one must not matter */
        own[0][20] = (params[20] & ~KHR2D_PARAM_GATHER) | KHR2D_PARAM_ALL;
    }
    for (int dy = 0; dy < 192; ++dy) {
        for (int dx = 0; dx < 256; ++dx) {
            const uint32_t cell = (uint32_t)(dy >> 3) * KHR2D_CELLS_X + (uint32_t)(dx >> 3);
            const uint32_t first = bins[2u * cell], count = bins[2u * cell + 1u] & KHR2D_CELL_COUNT;
            const uint32_t *const page = own[bins[2u * cell + 1u] >> 31];
            uint32_t c = 0u, words[16];
            int dep = 0;
#ifdef R2D_SABOTAGE_BINORDER /* the sabotage: the walk starts at the first record, so the back-most shows */
            uint32_t rev[KHR2D_BIN_WORDS > 4096u ? 4096u : KHR2D_BIN_WORDS];
            for (uint32_t k = 0; k < count && k < 4096u; ++k) {
                rev[k] = bins[first + count - 1u - k];
            }
#define R2D_LIST rev
#else
#define R2D_LIST (bins + first)
#endif
            /* the shader's main: walk the dot at place (0, 0); only when a record read by its place was reached, walk every place */
            khdays_r2d_set_place(scale, 0u, 0u);
            words[0] = khdays_r2d_dot(inst, R2D_LIST, count, dx, dy, page, f->desc, f->bg, f->obj, f->bgext, f->objext, f->hd, f->l3d);
            dep = khdays_r2d_place_dep();
            g_dep_dots += dep != 0;
            if (dep) {
                for (uint32_t py = 0; py < scale; ++py) {
                    for (uint32_t px = 0; px < scale; ++px) {
                        khdays_r2d_set_place(scale, px, py);
                        words[py * scale + px] = khdays_r2d_dot(inst, R2D_LIST, count, dx, dy, page, f->desc, f->bg, f->obj,
                                                                f->bgext, f->objext, f->hd, f->l3d);
                        g_differ_dots += words[py * scale + px] != words[0];
                    }
                }
            }
#undef R2D_LIST
            for (uint32_t fy = 0; fy < scale; ++fy) {
                for (uint32_t fx = 0; fx < scale; ++fx) {
                    uint8_t *px = out + (((size_t)dy * scale + fy) * W + (size_t)dx * scale + fx) * 4u;
                    c = dep ? words[fy * scale + fx] : words[0];
                    px[0] = (uint8_t)c;
                    px[1] = (uint8_t)(c >> 8);
                    px[2] = (uint8_t)(c >> 16);
                    px[3] = (uint8_t)(c >> 24);
                }
            }
        }
    }
}

/* whether the frame has a direct image in a layer's slot: the back-to-front painter cannot make those (a fold needs the layer under) */
static int has_fold(const uint32_t *desc)
{
    for (uint32_t e = 0; e < desc[KD_ELEMENTS] && e < KHR2D_MAX_ELEMENTS; ++e) {
        const uint32_t slot = desc[KHDAYS_DESC_WORDS + 256u + e * KE_WORDS + KE_SLOT];
        if ((slot & KES_DIRECT) != 0u && (slot & KES_SPRITES) == 0u) {
            return 1;
        }
    }
    return 0;
}

/* the two pictures of one built list must be the same bytes */
static int same_pictures(const Frame *f, const KhR2dInstance *inst, int n, const uint32_t params[KHR2D_PARAM_WORDS],
                         uint32_t scale, const char *what)
{
    const size_t bytes = (size_t)256u * scale * 192u * scale * 4u;
    uint8_t *a = malloc(bytes), *b = malloc(bytes);
    int bad = 0;
    model_picture(f, inst, n, params, scale, a);
    model_binned(f, inst, n, params, scale, b);
    int painter = !has_fold(f->desc) && (params[20] & (1u << 25 | KHR2D_PARAM_GATHER)) == 0u; /* nor a blend (it needs the second thing that shows) */ /* neither a fold nor the 3D's marker (a K + F x X pixel from the 3D's words) is painted quad by quad */
    for (int q = 0; q < n && painter; ++q) {
        painter = !(((inst[q].flags >> KHR2D_PM_SHIFT) & 3u) == KHR2D_PM_ELEMENT &&
                    (((inst[q].flags >> KHR2D_EL_INDEX_SHIFT) & 0xfffu) == KHR2D_EL_MARKER ||
                     (inst[q].flags >> KHR2D_EL_K_SHIFT) == 0u)); /* nor an element read by its output place (k 0) */
    }
    for (size_t i = 0; i < bytes && !bad && painter; ++i) {
        if (a[i] != b[i]) {
            printf("raster2d_test: BINNED MISMATCH (%s) scale %u: pixel %zu channel %zu: back to front %u, binned %u (%d records)\n",
                   what, scale, i / 4u, i % 4u, a[i], b[i], n);
            bad = 1;
        }
    }
    free(a);
    free(b);
    return bad;
}

static uint32_t g_gathered; /* frames the gather (STEP 9) drew */
static int g_gather_flag; /* KHR2D_GATHER to let the gate use it */
static int g_l3d_flags = KHR2D_3D_WORDS | KHR2D_3D_BLEND; /* what the gate is told of a frame that has the 3D's words */
static int run_frame(Frame *f, uint32_t scale, Tally *t, int must_draw)
{
    static KhR2dInstance inst[KHR2D_MAX_INSTANCES];
    uint32_t params[KHR2D_PARAM_WORDS], cparams[32];
    const uint32_t W = 256u * scale, H = 192u * scale;
    uint8_t *want = malloc((size_t)W * H * 4u), *got = malloc((size_t)W * H * 4u);
    khdays_compose_host_memory mem = {f->bg, f->obj, f->bgext, f->objext, NULL, f->hd_oracle != NULL ? f->hd_oracle : f->hd,
                                      f->l3d};
    int n, bad = 0;
    memset(cparams, 0, sizeof(cparams));
    cparams[0] = scale;
    cparams[1] = W;
    cparams[2] = H;
    cparams[3] = f->l3d != NULL ? 1u : 0u;
    khdays_r2d_set_empty(f->sums);
    n = khdays_r2d_build3d(f->desc, f->bg, f->bg_bytes, f->obj, f->obj_bytes, f->hd, f->hd_words, (f->l3d != NULL ? g_l3d_flags : 0) | g_gather_flag, inst,
                           KHR2D_MAX_INSTANCES, params);
    ++t->frames;
    if (n < 0) {
        ++t->fell[-n - 1];
        free(want);
        free(got);
        return must_draw ? 1 : 0;
    }
    ++t->drawn;
    g_gathered += (params[20] & KHR2D_PARAM_GATHER) != 0u;
    if (khdays_gfx_compose_host(f->desc, &mem, want, cparams) != 0) {
        printf("raster2d_test: the oracle refused a frame\n");
        bad = 1;
    } else {
        model_binned(f, inst, n, params, scale, got);
        bad |= same_pictures(f, inst, n, params, scale, "scene");
        for (size_t i = 0; i < (size_t)W * H * 4u && !bad; ++i) {
            if (want[i] != got[i]) {
                printf("raster2d_test: MISMATCH scale %u engine %c: pixel %zu channel %zu: oracle %u, raster %u "
                       "(flags 0x%x, %d quads)\n",
                       scale, f->engine_b ? 'B' : 'A', i / 4u, i % 4u, want[i], got[i], f->desc[KD_FLAGS], n);
                bad = 1;
                if (getenv("R2D_DEBUG")) {
                    const size_t px = i / 4u;
                    const int ddx = (int)(px % W) / (int)scale, ddy = (int)(px / W) / (int)scale;
                    for (uint32_t e = 0; e < f->desc[KD_ELEMENTS]; ++e) {
                        const uint32_t *r = f->desc + KHDAYS_DESC_WORDS + 256u + e * KE_WORDS;
                        float v[4];
                        memcpy(v, r + KE_X, 16);
                        printf("  el %u slot %x at %g,%g size %gx%g img %ux%u first %u (dot %d,%d)\n", e, r[KE_SLOT], v[0], v[1], v[2], v[3],
                               r[KE_IW], r[KE_IH], f->hd[r[KE_IMAGE] * 4], ddx, ddy);
                    }
                    printf("  left-out %u blend %x coef %x flags %x\n", f->desc[KD_LEFT_OUT], f->desc[KD_BLEND], f->desc[KD_COEF], f->desc[KD_FLAGS]);
                }
            }
        }
        for (size_t i = 3; i < (size_t)W * H * 4u; i += 4u) {
            g_partial_px += got[i] > 1u;
        }
        t->compared_px += W * H;
    }
    free(want);
    free(got);
    return bad;
}

/* a frame with one named unsupported feature: it must fall back under that reason, not draw */
static int refusal(const char *name, void (*mutate)(Frame *), enum KhR2dReason reason)
{
    Frame f;
    static KhR2dInstance inst[KHR2D_MAX_INSTANCES];
    uint32_t params[KHR2D_PARAM_WORDS];
    int n;
    make_frame(&f, 1);
    f.desc[KD_FLAGS] |= KDF_OBJ_ON | (0xfu << KDF_BG_ON_SHIFT);
    mutate(&f);
    n = khdays_r2d_build(f.desc, f.bg, f.bg_bytes, f.obj, f.obj_bytes, f.hd, f.hd_words, inst, KHR2D_MAX_INSTANCES, params);
    frame_free(&f);
    if (n != -((int)reason + 1)) {
        printf("raster2d_test: %s: expected the fall back '%s', got %d\n", name, khdays_r2d_reason_name[reason], n);
        return 1;
    }
    return 0;
}
/* step 5's census: the engine refusal's cause is the one the mutation made (and only it) */
static int engine_cause(const char *name, void (*mutate)(Frame *), enum KhR2dEngineCause cause)
{
    Frame f;
    uint32_t c;
    make_frame(&f, 1);
    if (khdays_r2d_engine_causes(f.desc) != 0u) {
        printf("raster2d_test: %s: the plain frame already has engine causes 0x%x\n", name, khdays_r2d_engine_causes(f.desc));
        frame_free(&f);
        return 1;
    }
    mutate(&f);
    c = khdays_r2d_engine_causes(f.desc);
    frame_free(&f);
    if (c != 1u << cause) {
        printf("raster2d_test: %s: expected the engine cause '%s', got 0x%x\n", name, khdays_r2d_engine_cause_name[cause], c);
        return 1;
    }
    return 0;
}
static int engine_cause3d(const char *name, void (*mutate)(Frame *), int l3d_ok, enum KhR2dEngineCause cause, int want)
{
    Frame f;
    uint32_t c;
    make_frame(&f, 0);
    f.desc[KD_FLAGS] |= KDF_OBJ_ON | (0xfu << KDF_BG_ON_SHIFT);
    mutate(&f);
    c = khdays_r2d_engine_causes3d(f.desc, l3d_ok);
    frame_free(&f);
    if (((c >> cause) & 1u) != (uint32_t)want) {
        printf("raster2d_test: %s (3D words %d): cause '%s' is %u, wanted %d\n", name, l3d_ok, khdays_r2d_engine_cause_name[cause],
               (c >> cause) & 1u, want);
        return 1;
    }
    return 0;
}
static void m_affine(Frame *f) { f->desc[KD_LAYERS + KDL_KIND] = KDK_AFFINE | (f->desc[KD_LAYERS + KDL_KIND] & ~0xffu); }
static void m_bitmap(Frame *f) { f->desc[KD_LAYERS + KDL_KIND] = KDK_BITMAP256; }
static void m_mosaic(Frame *f) { f->desc[KD_LAYERS + KDL_KIND] |= KDL_MOSAIC; }
static void m_odd_size(Frame *f) { f->desc[KD_LAYERS + KDL_WIDTH] = 300u; }

/* one element record by hand, for the refusals: a 4x4 indexed image in the sprites' slot of priority 0 */
static uint32_t *one_element(Frame *f, uint32_t slot, float x, float y, float w, float h, uint32_t iw, uint32_t ih)
{
    uint32_t *r = f->desc + KHDAYS_DESC_WORDS + 256u;
    f->desc[KD_ELEMENTS] = 1u;
    r[KE_SLOT] = slot;
    memcpy(&r[KE_X], &x, 4);
    memcpy(&r[KE_Y], &y, 4);
    memcpy(&r[KE_W], &w, 4);
    memcpy(&r[KE_H], &h, 4);
    r[KE_IMAGE] = 0u;
    r[KE_IW] = iw;
    r[KE_IH] = ih;
    return r;
}
static void m_el_fraction(Frame *f) { one_element(f, KES_SPRITES, 3.5f, 4.0f, 4.0f, 4.0f, 4u, 4u); }
static void m_el_direct_layer(Frame *f) { one_element(f, KES_DIRECT, 3.0f, 4.0f, 4.0f, 4.0f, 4u, 4u); f->desc[KD_FLAGS] &= ~(uint32_t)KDF_FINE; } /* cut to 5 bits */
static void m_el_direct_sprite_nofine(Frame *f) { one_element(f, KES_DIRECT | KES_SPRITES, 3.0f, 4.0f, 4.0f, 4.0f, 4u, 4u); f->desc[KD_FLAGS] &= ~(uint32_t)KDF_FINE; }
static void m_el_direct_two(Frame *f)
{
    uint32_t *r = one_element(f, KES_DIRECT | 1u, 3.0f, 4.0f, 4.0f, 4.0f, 4u, 4u);
    f->desc[KD_ELEMENTS] = 2u;
    memcpy(r + KE_WORDS, r, KE_WORDS * 4u);
    r[KE_WORDS + KE_SLOT] = KES_DIRECT | 2u; /* a second layer's slot */
}
static void m_blend_direct(Frame *f) /* a blend with a direct image in a layer's slot (its fold is not combined with the blend) */
{
    one_element(f, KES_DIRECT | 1u, 3.0f, 4.0f, 4.0f, 4.0f, 4u, 4u);
    f->desc[KD_FLAGS] |= KDF_FINE;
    f->desc[KD_BLEND] |= 1u << 16;
}
static void m_el_order(Frame *f)
{
    uint32_t *r = one_element(f, KES_SPRITES | 2u, 3.0f, 4.0f, 4.0f, 4.0f, 4u, 4u);
    f->desc[KD_ELEMENTS] = 2u;
    memcpy(r + KE_WORDS, r, KE_WORDS * 4u);
    r[KE_WORDS + KE_SLOT] = KES_SPRITES | 1u; /* a lower priority number after a higher: the compose's first-record pick differs */
}
/* an element whose image the HD table holds BC-packed (hd_bc: format 2 in the first word's top bits) or past the
 * buffer's end, plain or hd_rgb16-packed (format 1, slots): the fragment would read far outside the buffer */
static void hd_one(Frame *f, uint32_t first)
{
    one_element(f, KES_SPRITES, 3.0f, 4.0f, 4.0f, 4.0f, 4u, 4u);
    f->hd_words = 64u + 16u;
    f->hd = calloc(f->hd_words, 4);
    f->hd[0] = first;
    f->hd[1] = 4u;
    f->hd[2] = 4u;
}
static void m_el_packed(Frame *f) { hd_one(f, (2u << 28) | 64u); }
static void m_el_past_end(Frame *f) { hd_one(f, 65u); }
static void m_el_rgb16_past_end(Frame *f) { hd_one(f, (1u << 28) | (2u * 80u - 15u)); }
static void m_el_many(Frame *f) { f->desc[KD_ELEMENTS] = KHR2D_MAX_ELEMENTS + 1u; }
static void m_leftout_range(Frame *f)
{
    /* a 1024-tall layer 3: its lower rows name cells past the 4 x 4096 bits the port writes */
    const uint32_t base = KD_LAYERS + 3u * KD_LAYER_WORDS;
    f->desc[KD_LEFT_OUT] = 1u;
    f->desc[base + KDL_KIND] = KDK_TEXT;
    f->desc[base + KDL_WIDTH] = 1024u;
    f->desc[base + KDL_HEIGHT] = 1024u;
    f->desc[base + KDL_HOFS] = 0u;
    f->desc[base + KDL_VOFS] = 1000u;
}
static void m_3d(Frame *f) { f->desc[KD_FLAGS] |= KDF_BG0_IS_3D | (1u << KDF_BG_ON_SHIFT); } /* BG0 a text layer: not the 3D's kind */

/* STEP 5: a 3D engine the raster takes (engine A only: the DS's 3D is engine A's). BG0 = the 3D at priority `p0'; every other
 * layer strictly in front of it (a lower priority number) or off, the sprites at its priority or in front (the same priority is
 * IN FRONT for a sprite, behind for a layer); no blend (the effect, if any, is brighter / darker), the backdrop not a second
 * target. The 3D's own words (alpha, colour, the moved bit) are random in `l3d', which the oracle reads and the raster never does. */
static void set_3d(Frame *f, uint32_t p0)
{
    uint32_t *d = f->desc;
    d[KD_FLAGS] |= KDF_BG0_IS_3D | (1u << KDF_BG_ON_SHIFT);
    d[KD_LAYERS + KDL_KIND] = KDK_3D | (p0 << 8);
    for (uint32_t b = 1u; b < 4u; ++b) {
        uint32_t *kind = &d[KD_LAYERS + b * KD_LAYER_WORDS + KDL_KIND];
        if (p0 == 0u) {
            d[KD_FLAGS] &= ~(1u << (KDF_BG_ON_SHIFT + b));
        } else {
            *kind = (*kind & ~0x300u) | (rn(p0) << 8);
        }
    }
    for (uint32_t s = 0; s < 128u; ++s) {
        uint32_t *size = &d[KD_SPRITES + s * KD_SPRITE_WORDS + KDS_SIZE];
        *size = (*size & KDS_SHOWN) != 0u ? (*size & ~(3u << KDS_PRIO_SHIFT)) | (rn(p0 + 1u) << KDS_PRIO_SHIFT) : *size;
    }
    d[KD_BLEND] &= ~(1u << 13);
    d[KD_HOFS3D] = rn(512);
}
static void make_3d_frame(Frame *f)
{
    make_frame(f, 0);
    set_3d(f, rn(4));
    f->l3d = malloc(256u * 192u * 4u);
    for (uint32_t i = 0; i < 256u * 192u; ++i) {
        const uint32_t a = rn(4) == 0u ? 0u : rn(3) == 0u ? 31u : rn(32);
        f->l3d[i] = (rnd() & 0xffffffu) | (a << 24) | (rn(8) == 0u ? 1u << 29 : 0u);
    }
}
/* STEP 6: BG0 = the 3D at a random priority with the other layers and sprites wherever they are (behind it too), the backdrop a
 * random second target; the 3D's words random as make_3d_frame's */
static void make_3d_behind_frame(Frame *f, int with_elements, ElCover *cv)
{
    uint32_t *d;
    if (with_elements) {
        make_element_frame(f, 0, cv);
    } else {
        make_frame(f, 0);
    }
    d = f->desc;
    d[KD_FLAGS] |= KDF_BG0_IS_3D | (1u << KDF_BG_ON_SHIFT) | KDF_FINE;
    d[KD_LAYERS + KDL_KIND] = KDK_3D | (rn(4) << 8);
    d[KD_HOFS3D] = rn(512);
    if (rn(3) == 0u) { /* brighter / darker on the 3D and the rest */
        d[KD_BLEND] = (d[KD_BLEND] & 0x3f3fu) | ((2u + rn(2)) << 16);
        d[KD_COEF] = rn(17) << 16;
    }
    d[KD_BLEND] |= rn(2) != 0u ? 1u : 0u; /* the 3D a first target now and then */
    f->l3d = malloc(256u * 192u * 4u);
    for (uint32_t i = 0; i < 256u * 192u; ++i) {
        const uint32_t a = rn(5) == 0u ? 0u : rn(4) == 0u ? 31u : rn(32);
        f->l3d[i] = (rnd() & 0xffffffu) | (a << 24) | (rn(8) == 0u ? 1u << 29 : 0u);
    }
}
/* each way the raster must NOT take a 3D engine (on a plain frame made one: the other things all in front) */
static void m_3d_behind_layer(Frame *f) { set_3d(f, 0); f->desc[KD_LAYERS + KD_LAYER_WORDS + KDL_KIND] = KDK_TEXT; f->desc[KD_FLAGS] |= 2u << KDF_BG_ON_SHIFT; } /* BG1, the same priority */
static void m_3d_behind_sprite(Frame *f)
{
    set_3d(f, 1);
    f->desc[KD_FLAGS] |= KDF_OBJ_ON;
    f->desc[KD_SPRITES + KDS_SIZE] = 8u | (8u << 8) | KDS_SHOWN | (2u << KDS_PRIO_SHIFT);
    f->desc[KD_SPRITES + KDS_BOX] = 8u << 8 | 8u << 16;
}
static void m_3d_backdrop(Frame *f) { set_3d(f, 1); f->desc[KD_BLEND] |= 1u << 13; }
static void m_3d_el_slot0(Frame *f) { set_3d(f, 1); one_element(f, 0u, 3.0f, 4.0f, 4.0f, 4.0f, 4u, 4u); }
static void m_3d_el_behind(Frame *f) { set_3d(f, 1); f->desc[KD_FLAGS] |= KDF_OBJ_ON; one_element(f, KES_SPRITES | 3u, 3.0f, 4.0f, 4.0f, 4.0f, 4u, 4u); }
static void m_el_direct_3d(Frame *f) { set_3d(f, 1); one_element(f, KES_DIRECT | 1u, 3.0f, 4.0f, 4.0f, 4.0f, 4u, 4u); } /* over the 3D: its alpha would mix */
static void m_3d_behind_nofine(Frame *f) { m_3d_behind_layer(f); f->desc[KD_FLAGS] &= ~(uint32_t)KDF_FINE; }
static void m_3d_off(Frame *f) { set_3d(f, 0); f->desc[KD_FLAGS] &= ~(1u << KDF_BG_ON_SHIFT); } /* the flag, BG0 off: a plain engine */
static void m_nosplit(Frame *f) { f->desc[KD_FLAGS] &= ~KDF_SPLIT; }
static void m_blank(Frame *f) { f->desc[KD_FLAGS] |= KDF_FORCED_BLANK; }
static void m_vram(Frame *f) { f->desc[KD_FLAGS] = (f->desc[KD_FLAGS] & ~KDF_DISPLAY_MASK) | 2u; }
static void m_wide(Frame *f) { f->desc[KD_WIDE] = 16u; }
static void m_semi(Frame *f) { f->desc[KD_SPRITES + KDS_SIZE] = 8u | (8u << 8) | KDS_SHOWN | (1u << KDS_MODE_SHIFT); f->desc[KD_SPRITES + KDS_BOX] = 8u << 8 | 8u << 16; }
static void m_objwin(Frame *f) { f->desc[KD_SPRITES + KDS_SIZE] = 8u | (8u << 8) | KDS_SHOWN | (2u << KDS_MODE_SHIFT); f->desc[KD_SPRITES + KDS_BOX] = 8u << 8 | 8u << 16; }
static void m_rotscale(Frame *f) { f->desc[KD_SPRITES + KDS_SIZE] = 16u | (16u << 8) | KDS_SHOWN | KDS_AFFINE; f->desc[KD_SPRITES + KDS_BOX] = 16u << 8 | 16u << 16; }
static void m_bigbox(Frame *f) { f->desc[KD_SPRITES + KDS_SIZE] = 16u | (16u << 8) | KDS_SHOWN; f->desc[KD_SPRITES + KDS_BOX] = 32u << 8 | 32u << 16; }
static void m_hd_bg(Frame *f)
{
    /* every drawn tile of layer 0's HD word set: the first one the list reads must refuse */
    const size_t base = 0x8000u * 4u; /* engine B's hd map */
    for (size_t i = 0; i < 0x1000u; ++i) {
        uint32_t one = 7u;
        memcpy(f->bg + base + i * 4u, &one, 4);
    }
    f->desc[KD_FLAGS] &= ~KDF_OBJ_ON;
}
static void m_hd_obj(Frame *f)
{
    const size_t base = 0x8000u * 4u;
    for (size_t i = 0; i < 0x1000u; ++i) {
        uint32_t one = 7u;
        memcpy(f->obj + base + i * 4u, &one, 4);
    }
    f->desc[KD_FLAGS] &= ~(0xfu << KDF_BG_ON_SHIFT);
    f->desc[KD_SPRITES + KDS_SIZE] = 8u | (8u << 8) | KDS_SHOWN;
    f->desc[KD_SPRITES + KDS_BOX] = 8u << 8 | 8u << 16;
    f->desc[KD_SPRITES + KDS_X] = 10u;
}

/* hostile descriptions against exact-size memories: nothing may read or write outside them (ASAN/UBSAN) */
/* raster2d_keep: exactly the cells whose signature moved, and the refresh row, are left to draw, each to its own shader */
static int keep_test(void)
{
    static uint32_t bins[KHR2D_BIN_WORDS], old[KHR2D_BIN_WORDS];
    static uint64_t was[KHR2D_CELLS], now[KHR2D_CELLS];
    uint32_t left[2], want[2] = {0u, 0u}, kept;
    int bad = 0;
    for (uint32_t c = 0; c < KHR2D_CELLS; ++c) {
        was[c] = c * 77u;
        now[c] = c % 5u == 0u ? was[c] + 1u : was[c];
        old[2u * c] = c;
        old[2u * c + 1u] = (c % 3u == 0u ? KHR2D_CELL_GATHER : 0u) | c % 9u;
    }
    memcpy(bins, old, sizeof(bins));
    kept = khdays_r2d_keep_cells(bins, was, now, 7u, left);
    for (uint32_t c = 0; c < KHR2D_CELLS; ++c) {
#ifndef R2D_SABOTAGE_KEEPALL
        const int draw = c % 5u == 0u || c / 32u == 7u;
#else
        const int draw = c % 5u == 0u; /* the sabotage: the refresh row not wanted */
#endif
        want[c % 3u == 0u] += (uint32_t)draw;
        bad |= bins[2u * c] != c || bins[2u * c + 1u] != (draw ? old[2u * c + 1u] : KHR2D_CELL_KEPT);
    }
    bad |= left[0] != want[0] || left[1] != want[1] || kept != KHR2D_CELLS - want[0] - want[1];
    memcpy(bins, old, sizeof(bins));
    bad |= khdays_r2d_keep_cells(bins, NULL, now, 7u, left) != 0u || memcmp(bins, old, sizeof(bins)) != 0 || left[0] + left[1] != KHR2D_CELLS;
    if (bad) {
        printf("raster2d_test: FAIL: khdays_r2d_keep_cells keeps the wrong cells\n");
    }
    return bad;
}

/* PICDIRTY: one input of a frame changed at a time: a cell whose picture (the compose's own) then differs must have another signature
 * (khdays_r2d_cell_sigs); and a frame made twice from the same inputs has the same signatures. */
static uint32_t g_fill_of[8192];
static uint32_t test_fills(uint32_t id) { return g_fill_of[id & 8191u]; }

static int sig_frame(const Frame *f, uint32_t scale, uint64_t sig[KHR2D_CELLS], uint8_t *picture, const KhR2dInstance **inst_out, int *n_out)
{
    static KhR2dInstance inst[KHR2D_MAX_INSTANCES];
    static uint32_t bins[KHR2D_BIN_WORDS];
    uint32_t params[KHR2D_PARAM_WORDS], cparams[32] = {scale, 256u * scale, 192u * scale, f->l3d != NULL ? 1u : 0u};
    khdays_compose_host_memory mem = {f->bg, f->obj, f->bgext, f->objext, NULL, f->hd_oracle != NULL ? f->hd_oracle : f->hd, f->l3d};
    KhR2dCellInput in;
    int n;
    khdays_r2d_set_empty(0u);
    n = khdays_r2d_build3d(f->desc, f->bg, f->bg_bytes, f->obj, f->obj_bytes, f->hd, f->hd_words,
                           (f->l3d != NULL ? g_l3d_flags : 0) | KHR2D_GATHER, inst, KHR2D_MAX_INSTANCES, params);
    if (n < 0) {
        return 0;
    }
    khdays_r2d_bin(inst, n, bins);
    khdays_r2d_mark_cells(inst, n, f->desc, params, bins);
    memset(&in, 0, sizeof(in));
    in.inst = inst;
    in.n = n;
    in.bins = bins;
    in.desc = f->desc;
    in.params = params;
    in.scale = scale;
    in.bg = f->bg;
    in.obj = f->obj;
    in.bg_map = (const uint32_t *)(const void *)(f->bg + params[0] + 1u);
    in.obj_map = (const uint32_t *)(const void *)(f->obj + params[1] + 1u);
    in.bgext = f->bgext;
    in.objext = f->objext;
    in.hd = f->hd;
    in.hd_words = f->hd_words;
    in.l3d = f->l3d;
    in.fills = test_fills;
    khdays_r2d_cell_sigs(&in, sig);
    *inst_out = inst;
    *n_out = n;
    return khdays_gfx_compose_host(f->desc, &mem, picture, cparams) == 0;
}

enum { CH_NOTHING, CH_TEXEL, CH_COLOUR, CH_EXT, CH_ELEMENT, CH_FILL, CH_WINDOW, CH_COEF, CH_ALPHA, CH_COUNT, CH_SCROLL, CH_BACKDROP,
       CH_SPRITE, CH_MAP, CH_BLEND, CH_KINDS };
static const char *const ch_name[CH_KINDS] = {"nothing", "a tile's texel", "a palette colour", "an extended palette's", "an element's record",
                                              "a picture refilled", "a window", "the coefficients", "the 3D's alpha", "elements gone",
                                              "a layer's scroll", "the backdrop", "a sprite's place", "a tile's sheet", "the blend"};

static void change_one(Frame *f, int kind, const KhR2dInstance *inst, int n)
{
    uint32_t *d = f->desc;
    const KhR2dInstance *i = n > 0 ? &inst[rn((uint32_t)n)] : NULL;
    const uint32_t els = d[KD_ELEMENTS];
    uint32_t *rec = els != 0u ? d + KHDAYS_DESC_WORDS + 256u + rn(els) * KE_WORDS : NULL;
    const int obj = i != NULL && (i->flags & KHR2D_F_OBJ) != 0u;
    const uint32_t mask = obj ? (f->engine_b ? 0x1ffffu : 0x3ffffu) : (f->engine_b ? 0x1ffffu : 0x7ffffu);
    uint8_t *mem = obj ? f->obj : f->bg;
    const int element = i != NULL && ((i->flags >> KHR2D_PM_SHIFT) & 3u) == KHR2D_PM_ELEMENT;
    uint32_t id = 0u;
    switch (kind) {
    case CH_TEXEL:
        if (i != NULL && !element) {
            mem[((i->at & mask) + rn((i->flags & 1u) != 0u ? 64u : 32u)) & mask] ^= (uint8_t)(1u + rn(255));
        }
        break;
    case CH_COLOUR:
        d[KHDAYS_DESC_WORDS + rn(256)] ^= 0x04210421u << rn(4);
        break;
    case CH_EXT:
        for (int k = 0; k < 16; ++k) {
            f->bgext[rn(0x8000)] ^= 0x15u;
            f->objext[rn(0x2000)] ^= 0x15u;
        }
        break;
    case CH_ELEMENT:
        if (rec != NULL) {
            float x;
            memcpy(&x, &rec[KE_X], 4);
            x += 1.0f;
            memcpy(&rec[KE_X], &x, 4);
        }
        break;
    case CH_FILL: /* texels rewritten in place: the fills say so */
        if (f->hd == NULL || i == NULL) {
            break;
        }
        if (!element && (i->at & KHR2D_AT_HD) != 0u) {
            uint32_t entry;
            memcpy(&entry, mem + mask + 1u + ((i->at & mask) >> 5) * 4u, 4);
            id = (entry >> 20) - 1u;
        } else if (rec != NULL) {
            id = rec[KE_IMAGE];
        } else {
            break;
        }
        {
            const uint32_t *h = f->hd + (size_t)id * 4u;
            const size_t first = h[0] & 0xfffffffu, many = (size_t)h[1] * h[2];
            if ((h[0] >> 28) == 0u && many != 0u && first + many <= f->hd_words) {
                for (size_t k = 0; k < many; ++k) {
                    f->hd[first + k] ^= 0x00000101u;
                    if (f->hd_oracle != NULL) {
                        f->hd_oracle[(f->hd_oracle[(size_t)id * 4u] & 0xfffffffu) + k] ^= 0x00000101u;
                    }
                }
                ++g_fill_of[id & 8191u];
            }
        }
        break;
    case CH_WINDOW:
        d[KD_FLAGS] |= rn(2) != 0u ? 0u : 1u << KDF_WIN_ON_SHIFT;
        d[KD_WIN0X + rn(2)] = rn(256) | rn(256) << 16;
        d[KD_WINY + rn(12)] ^= rnd();
        break;
    case CH_COEF:
        d[KD_COEF] = rn(17) | rn(17) << 8 | rn(17) << 16;
        break;
    case CH_ALPHA:
        if (f->l3d != NULL) {
            const uint32_t x = rn(240), y = rn(176);
            for (uint32_t k = 0; k < 256u; ++k) {
                f->l3d[(y + k / 16u) * 256u + x + k % 16u] ^= (1u + rn(31)) << 24;
            }
        }
        break;
    case CH_COUNT:
        if (d[KD_LEFT_OUT] != 0u) {
            d[KD_LEFT_OUT] = 0u; /* the cells the elements stood for are drawn again */
        } else {
            d[KD_ELEMENTS] = els / 2u; /* the front ones stay */
        }
        break;
    case CH_SCROLL:
        d[KD_LAYERS + rn(4) * KD_LAYER_WORDS + KDL_HOFS] += 1u + rn(8);
        break;
    case CH_BACKDROP:
        d[KD_BACKDROP] ^= 0x1ceu;
        break;
    case CH_SPRITE:
        d[KD_SPRITES + rn(128) * KD_SPRITE_WORDS + KDS_X] ^= 1u + rn(16);
        break;
    case CH_MAP:
        if (i != NULL && !element && (i->at & KHR2D_AT_HD) != 0u) {
            uint32_t entry;
            memcpy(&entry, mem + mask + 1u + ((i->at & mask) >> 5) * 4u, 4);
            entry ^= (entry & 0xfffffu) != 0u ? 1u : 0u;
            memcpy(mem + mask + 1u + ((i->at & mask) >> 5) * 4u, &entry, 4);
        }
        break;
    case CH_BLEND:
        d[KD_BLEND] ^= 1u << rn(6) | 1u << (8u + rn(6));
        break;
    default:
        break;
    }
}

static int cells_changed(void)
{
    static uint64_t was[KHR2D_CELLS], now[KHR2D_CELLS];
    uint32_t frames[CH_KINDS] = {0}, moved[CH_KINDS] = {0}, told[CH_KINDS] = {0}, l3d = 0u, hd = 0u;
    HdCover hc;
    ElCover cv;
    int bad = 0;
    memset(&hc, 0, sizeof(hc));
    memset(&cv, 0, sizeof(cv));
    for (int i = 0; i < 80 * CH_KINDS && !bad; ++i) {
        const int kind = i % CH_KINDS, j = i / CH_KINDS;
        const uint32_t scale = 1u + (uint32_t)(j % 2), W = 256u * scale;
        const KhR2dInstance *inst;
        uint8_t *a = malloc((size_t)W * 192u * scale * 4u), *b = malloc((size_t)W * 192u * scale * 4u);
        Frame f;
        int n = 0;
        g_semi_mode = j % 5 == 1;
        g_fold_mode = j % 5 == 2;
        if (j % 4 == 0) {
            make_frame(&f, j / 4 & 1);
        } else if (j % 4 == 1) {
            make_element_frame(&f, j / 4 & 1, &cv);
        } else {
            make_3d_behind_frame(&f, j % 4 == 3, &cv);
        }
        f.desc[KD_FLAGS] |= KDF_FINE;
        if (j % 3 != 0) {
            add_hd_tiles(&f, &hc);
        }
        g_semi_mode = g_fold_mode = 0;
        if (j % 3 != 1) {
            f.desc[KD_BLEND] = (rnd() & 0x3f3fu) | (1u + rn(3)) << 16;
            f.desc[KD_COEF] = rn(17) | rn(17) << 8 | rn(17) << 16;
        }
        if (sig_frame(&f, scale, was, a, &inst, &n)) {
            change_one(&f, kind, inst, n);
            if (sig_frame(&f, scale, now, b, &inst, &n)) {
                ++frames[kind];
                l3d += f.l3d != NULL;
                hd += f.hd != NULL;
                for (uint32_t c = 0; c < KHR2D_CELLS && !bad; ++c) {
                    const size_t x = (size_t)(c % KHR2D_CELLS_X) * 8u * scale, y = (size_t)(c / KHR2D_CELLS_X) * 8u * scale;
                    int differs = 0;
                    for (size_t row = 0; row < 8u * scale; ++row) {
                        differs |= memcmp(a + ((y + row) * W + x) * 4u, b + ((y + row) * W + x) * 4u, 8u * scale * 4u) != 0;
                    }
                    moved[kind] += (uint32_t)differs;
                    told[kind] += was[c] != now[c];
                    if (differs && was[c] == now[c]) {
                        printf("raster2d_test: PICDIRTY: %s changed cell %u's picture, its signature did not (frame %d, blend %x)\n",
                               ch_name[kind], c, j, f.desc[KD_BLEND]);
                        bad = 1;
                    }
                }
            }
        }
        frame_free(&f);
        free(a);
        free(b);
    }
    for (int k = 0; k < CH_KINDS && !bad; ++k) {
        printf("raster2d_test: PICDIRTY: %-22s %3u frames, %6u cells differ, %6u told\n", ch_name[k], frames[k], moved[k], told[k]);
        if (frames[k] < 40u || (k != CH_NOTHING && moved[k] < 20u) || (k == CH_NOTHING && told[k] != 0u)) {
            printf("raster2d_test: PICDIRTY: too little covered, or nothing changed and cells were told\n");
            bad = 1;
        }
    }
    if (!bad && (l3d < 200u || hd < 200u)) {
        printf("raster2d_test: PICDIRTY: too few frames with a 3D (%u) or replaced tiles (%u)\n", l3d, hd);
        bad = 1;
    }
    /* the quads over it: every cell a box touches, and none two cells away */
    for (int i = 0; i < 20000 && !bad; ++i) {
        const uint64_t key = 9u;
        uint32_t q[9] = {0};
        float v[4];
        v[0] = (float)rn(3200) / 8.0f - 60.0f;
        v[1] = (float)rn(2400) / 8.0f - 50.0f;
        v[2] = v[0] + (float)rn(800) / 8.0f;
        v[3] = v[1] + (float)rn(800) / 8.0f;
        memcpy(q, v, sizeof(v));
        memset(now, 0, sizeof(now));
        khdays_r2d_quad_sigs(q, 1u, 9u, &key, 1u, now);
        for (uint32_t c = 0; c < KHR2D_CELLS && !bad; ++c) {
            const float x = (float)(c % KHR2D_CELLS_X * 8u), y = (float)(c / KHR2D_CELLS_X * 8u);
            const int in = v[2] > x && v[0] < x + 8.0f && v[3] > y && v[1] < y + 8.0f;
            const int near = v[2] > x - 9.0f && v[0] < x + 17.0f && v[3] > y - 9.0f && v[1] < y + 17.0f;
            if ((in && now[c] == 0u) || (!near && now[c] != 0u)) {
                printf("raster2d_test: PICDIRTY: a quad at %g,%g-%g,%g: cell %u wrong\n", v[0], v[1], v[2], v[3], c);
                bad = 1;
            }
        }
    }
    return bad;
}

static int fuzz(uint32_t rounds)
{
    static KhR2dInstance room[KHR2D_MAX_INSTANCES + 16u];
    uint32_t built = 0, refused = 0;
    for (uint32_t r = 0; r < rounds; ++r) {
        Frame f;
        uint32_t params[KHR2D_PARAM_WORDS], cap;
        const int engine_b = (int)rn(2);
        const size_t bgp = engine_b ? 8u * 0x4000u : 32u * 0x4000u, objp = engine_b ? 8u * 0x4000u : 16u * 0x4000u;
        uint32_t *d;
        int n;
        memset(room, 0xA5, sizeof(room));
        make_frame(&f, engine_b);
        d = f.desc;
        /* exact-size copies so an overrun is the sanitizer's */
        {
            uint8_t *bg = malloc(bgp + bgp / 8u), *obj = malloc(objp + objp / 8u);
            memcpy(bg, f.bg, bgp + bgp / 8u);
            memcpy(obj, f.obj, objp + objp / 8u);
            free(f.bg);
            free(f.obj);
            f.bg = bg;
            f.obj = obj;
        }
        for (int k = 0; k < 40; ++k) { /* hostile words over the layer and sprite words */
            const uint32_t at = rn(2) ? KD_LAYERS + rn(4 * KD_LAYER_WORDS) : KD_SPRITES + rn(128u * KD_SPRITE_WORDS);
            d[at] = rn(3) == 0u ? 0xffffffffu : rnd() ^ (rnd() << 16);
        }
        for (uint32_t b = 0; b < 4u; ++b) { /* keep the kinds plain so the walk reaches the memories */
            d[KD_LAYERS + b * KD_LAYER_WORDS + KDL_KIND] = KDK_TEXT | (rn(4) << 8) | (rn(2) ? KDL_256COLOURS : 0u) |
                                                          (rn(3) == 0u ? (rnd() & 7u) << KDL_EXT_SLOT_SHIFT : 0u);
            d[KD_LAYERS + b * KD_LAYER_WORDS + KDL_WIDTH] = 8u << rn(8);
            d[KD_LAYERS + b * KD_LAYER_WORDS + KDL_HEIGHT] = 8u << rn(8);
            d[KD_LAYERS + b * KD_LAYER_WORDS + KDL_CHARS] = rnd();
            d[KD_LAYERS + b * KD_LAYER_WORDS + KDL_MAP] = rnd();
        }
        for (uint32_t s = 0; s < 128u; ++s) { /* plain sprites at hostile places and tiles */
            const uint32_t sb = KD_SPRITES + s * KD_SPRITE_WORDS, sizes[4] = {8u, 16u, 32u, 64u};
            const uint32_t w = sizes[rn(4)], h = sizes[rn(4)];
            d[sb + KDS_SIZE] = w | (h << 8) | KDS_SHOWN | (rn(2) ? KDS_256COLOURS : 0u) | (rn(4) << KDS_PRIO_SHIFT) |
                               (rn(2) ? KDS_HFLIP : 0u);
            d[sb + KDS_BOX] = rn(256) | (w << 8) | (h << 16);
            d[sb + KDS_X] = rnd();
            d[sb + KDS_TILE] = rnd();
        }
        if (rn(2) != 0u) { /* hostile element records and left-out words (no image memory: they may only refuse or skip) */
            d[KD_ELEMENTS] = rn(3) == 0u ? rnd() : rn(40);
            d[KD_LEFT_OUT] = rn(2);
            for (uint32_t k = 0; k < 64u; ++k) {
                d[KHDAYS_DESC_WORDS + 256u + rn(40u * KE_WORDS)] = rn(3) == 0u ? rnd() : rn(8);
            }
        }
        d[KD_OBJ] = rnd();
        d[KD_FLAGS] |= KDF_OBJ_ON | (0xfu << KDF_BG_ON_SHIFT);
        d[KD_BLEND] &= ~0x30000u;
        cap = rn(4) == 0u ? rn(2000) : KHR2D_MAX_INSTANCES;
        n = khdays_r2d_build(d, f.bg, bgp + bgp / 8u, f.obj, objp + objp / 8u, NULL, 0u, room, cap, params);
        if (n >= 0 && (uint32_t)n > cap) {
            printf("raster2d_test: fuzz: %d quads past the cap %u\n", n, cap);
            return 1;
        }
        for (uint32_t i = cap; i < KHR2D_MAX_INSTANCES + 16u; ++i) { /* the room past the cap stays untouched */
            if (room[i].sx != 0xA5A5A5A5u || room[i].flags != 0xA5A5A5A5u) {
                printf("raster2d_test: fuzz: a write past the cap %u (slot %u)\n", cap, i);
                return 1;
            }
        }
        n >= 0 ? ++built : ++refused;
        /* a too-small memory must refuse, not read */
        n = khdays_r2d_build(d, f.bg, 0x1000u, f.obj, 0x1000u, NULL, 0u, room, KHR2D_MAX_INSTANCES, params);
        if (n != -(int)(KHR2D_FB_BOUNDS + 1) && n != -(int)(KHR2D_FB_ENGINE + 1) && n != -(int)(KHR2D_FB_ELEMENTS + 1) &&
            n != -(int)(KHR2D_FB_HD + 1) &&
            n != -(int)(KHR2D_FB_EFFECT + 1) && n != -(int)(KHR2D_FB_LAYER + 1) && n != -(int)(KHR2D_FB_SPRITE + 1)) {
            printf("raster2d_test: fuzz: a tiny memory was not refused (%d)\n", n);
            return 1;
        }
        frame_free(&f);
    }
    printf("raster2d_test: fuzz %u hostile frames: %u built, %u refused, no read or write out of bounds\n", rounds, built,
           refused);
    return 0;
}

/* An empty engine frame (T6 hardware, 20 Dec: the shop's engine 1): no layers, no sprites, no elements, the backdrop only,
 * with the layers on or forced blank. The twin matches the oracle, the lists are valid (every cell empty, in range), and the
 * sizes the emitter hands deko3d are non-zero and inside the room. */
/* Text replaced by shorter text, and elements that have all gone invalid: the frame keeps its old left-out cells (the map
 * cells the old elements stood for) with fewer records or none that can show. mode 0: half the records, the left-out words
 * moved to where the shorter list puts them; 1: every record's image emptied (iw 0), cells still left out; 2: every record
 * on a layer that is off (an empty frame once the tiles are left out). Twin against the oracle every time. */
static int stale_text(int engine_b, int mode, uint32_t scale, uint32_t *drawn)
{
    ElCover cv;
    Frame f;
    Tally t;
    uint32_t *d, count, lo_words[KE_LEFT_CELL_WORDS + KE_LEFT_OBJ_WORDS];
    int bad;
    memset(&cv, 0, sizeof(cv));
    memset(&t, 0, sizeof(t));
    make_element_frame(&f, engine_b, &cv);
    d = f.desc;
    count = d[KD_ELEMENTS];
    memcpy(lo_words, d + KHDAYS_DESC_WORDS + 256u + count * KE_WORDS, sizeof(lo_words));
    if (d[KD_LEFT_OUT] == 0u) {
        for (uint32_t i = 0; i < KE_LEFT_CELL_WORDS + KE_LEFT_OBJ_WORDS; ++i) {
            lo_words[i] = rnd() & rnd();
        }
        d[KD_LEFT_OUT] = 1u;
    }
    if (mode == 0) {
        count = count > 1u ? count / 2u : 0u;
        d[KD_ELEMENTS] = count;
    } else {
        for (uint32_t k = 0; k < count; ++k) {
            uint32_t *r = d + KHDAYS_DESC_WORDS + 256u + k * KE_WORDS;
            if (mode == 1) {
                r[KE_IW] = 0u;
            } else {
                r[KE_SLOT] &= ~KES_SPRITES;
            }
        }
        if (mode == 2) {
            d[KD_FLAGS] &= ~(KDF_OBJ_ON | (0xfu << KDF_BG_ON_SHIFT));
        }
    }
    memcpy(d + KHDAYS_DESC_WORDS + 256u + count * KE_WORDS, lo_words, sizeof(lo_words));
    bad = run_frame(&f, scale, &t, 0);
    *drawn += t.drawn;
    frame_free(&f);
    return bad;
}

static int empty_frame(int engine_b, int bg_on, int obj_on, uint32_t scale)
{
    static KhR2dInstance inst[KHR2D_MAX_INSTANCES];
    static uint32_t bins[KHR2D_BIN_WORDS];
    Tally t;
    Frame f;
    uint32_t params[KHR2D_PARAM_WORDS], rec_b = 0u, bind_b = 0u, copy_b = 0u, words;
    int n, bad = 0;
    memset(&t, 0, sizeof(t));
    make_frame(&f, engine_b);
    f.desc[KD_FLAGS] &= ~(KDF_OBJ_ON | (0xfu << KDF_BG_ON_SHIFT));
    f.desc[KD_FLAGS] |= (obj_on ? KDF_OBJ_ON : 0u) | (bg_on ? 0xfu << KDF_BG_ON_SHIFT : 0u);
    f.desc[KD_ELEMENTS] = 0u;
    for (int l = 0; l < 4; ++l) {
        f.desc[KD_LAYERS + (uint32_t)l * KD_LAYER_WORDS + KDL_KIND] = KDK_NONE; /* no layer shows */
    }
    memset(f.obj, 0, f.obj_bytes); /* no sprite shows */
    n = khdays_r2d_build3d(f.desc, f.bg, f.bg_bytes, f.obj, f.obj_bytes, f.hd, f.hd_words, 0, inst, KHR2D_MAX_INSTANCES, params);
    if (n < 0) {
        printf("raster2d_test: the empty frame fell back (%d): the gate must take it or refuse it with a count\n", n);
        frame_free(&f);
        return 0; /* refusing is always safe */
    }
    words = khdays_r2d_bin(inst, n, bins);
    if (!khdays_r2d_extents(n, words, ((KHR2D_MAX_INSTANCES * 16u) + 255u) & ~255u, &rec_b, &bind_b, &copy_b) || rec_b == 0u ||
        copy_b == 0u || bind_b == 0u || words < KHR2D_BIN_HEAD || words > KHR2D_BIN_WORDS) {
        printf("raster2d_test: empty frame (n %d): bad sizes: words %u records %u bind %u copy %u\n", n, words, rec_b, bind_b, copy_b);
        bad = 1;
    }
    for (uint32_t c = 0; c < KHR2D_CELLS && !bad; ++c) {
        if (bins[2u * c + 1u] != 0u && n == 0) {
            printf("raster2d_test: an empty frame's cell %u has entries\n", c);
            bad = 1;
        } else if (bins[2u * c] < KHR2D_BIN_HEAD || bins[2u * c] + bins[2u * c + 1u] > words) {
            printf("raster2d_test: cell %u's list is out of range\n", c);
            bad = 1;
        }
    }
    if (!bad) {
        bad |= run_frame(&f, scale, &t, 0);
    }
    frame_free(&f);
    return bad;
}

static int shop_loaded;
static int lists_overlay(int id)
{
    return id == 25 || id == 8 || (id == 26 && shop_loaded);
}
static int camp_overlay(int id) { return id == 25; }
static int shop_overlay(int id) { return id == 26; }
static int camp_and_shop(int id) { return id == 25 || id == 26; }
static int mission_mode(int id) { return id == 8; }
/* raster2d_lists: the castle's scene alone, only when asked, never with the Moogle shop loaded */
static int lists_ok(void)
{
    int ok = khdays_r2d_lists(1, 19, lists_overlay) && !khdays_r2d_lists(0, 19, lists_overlay) && !khdays_r2d_lists(1, 6, lists_overlay);
    shop_loaded = 1;
    ok = ok && !khdays_r2d_lists(1, 19, lists_overlay);
    ok = ok && khdays_r2d_screen_refused(1, 0, lists_overlay);
    /* raster2d_camp: the camp's overlay alone is let through, never beside the shop's or with Mission Mode's camp */
    ok = ok && !khdays_r2d_screen_refused(1, 1, camp_overlay) && khdays_r2d_screen_refused(1, 0, camp_overlay);
    ok = ok && khdays_r2d_screen_refused(1, 1, camp_and_shop) && khdays_r2d_screen_refused(1, 1, shop_overlay);
    return ok && khdays_r2d_screen_refused(1, 1, mission_mode) && !khdays_r2d_screen_refused(0, 0, camp_and_shop);
}

int main(void)
{
    if (!lists_ok()) {
        printf("raster2d_test: raster2d_lists lets the wrong screens through\n");
        return 1;
    }
    Tally t;
    int bad = keep_test();
    uint32_t with_win = 0, with_obj = 0, alpha_zero = 0;
    memset(&t, 0, sizeof(t));
    /* 1: the plain frames, both engines, 1x 2x 3x */
    for (int i = 0; i < 90 && !bad; ++i) {
        Frame f;
        const uint32_t scale = 1u + (uint32_t)(i % 3);
        make_frame(&f, i & 1);
        with_win += ((f.desc[KD_FLAGS] >> KDF_WIN_ON_SHIFT) & 7u) != 0u;
        with_obj += (f.desc[KD_FLAGS] & KDF_OBJ_ON) != 0u;
        bad |= run_frame(&f, scale, &t, 1);
        frame_free(&f);
    }
    if (!bad && (t.drawn != t.frames || with_win < 20u || with_obj < 40u)) {
        printf("raster2d_test: the plain frames did not all draw (%u of %u), windows %u, sprites %u\n", t.drawn, t.frames,
               with_win, with_obj);
        bad = 1;
    }
    /* 1b: frames with elements and left-out parts: drawn when the gate can match them, else it must fall back */
    {
        ElCover cv;
        uint32_t el_drawn = 0u, el_frames = 0u;
        memset(&cv, 0, sizeof(cv));
        for (int i = 0; i < 240 && !bad; ++i) {
            Frame f;
            const uint32_t before = t.drawn;
            make_element_frame(&f, i & 1, &cv);
            bad |= run_frame(&f, 1u + (uint32_t)(i % 3), &t, 0);
            el_drawn += t.drawn - before;
            ++el_frames;
            frame_free(&f);
        }
        if (!bad && (el_drawn < el_frames / 4u || cv.layer_el < 100u || cv.sprite_el < 100u || cv.blocky < 40u ||
                     cv.direct < 40u || cv.leftout < 100u || cv.picture < 5u || cv.packed < 40u || cv.fine < 150u ||
                     g_differ_dots < 3000u)) {
            printf("raster2d_test: too few element frames drew (%u of %u) or too little covered: layer %u sprite %u blocky %u "
                   "direct %u left-out %u picture %u packed %u fine %u (dots where the places differ %u)\n",
                   el_drawn, el_frames, cv.layer_el, cv.sprite_el, cv.blocky, cv.direct, cv.leftout, cv.picture, cv.packed,
                   cv.fine, g_differ_dots);
            bad = 1;
        }
    }
    /* 1f: a direct image in a layer's slot (alpha: 0..255 texels, 1/3 of them partial), folded as kd_element_layer_walk and
     * kd_pixel's see-through mix do: elements of one layer's slot overlapping each other (direct over direct, over indexed ones) and
     * the layer's tiles, brighter / darker, windows, the 5-bit master; the dots that mix the 2D with the 3D (alpha byte past 1) counted */
    {
        ElCover cv;
        uint32_t fold_drawn = 0u;
        memset(&cv, 0, sizeof(cv));
        g_fold_mode = 1;
        for (int i = 0; i < 160 && !bad; ++i) {
            Frame f;
            const uint32_t before = t.drawn;
            make_element_frame(&f, i & 1, &cv);
            f.desc[KD_FLAGS] |= KDF_FINE;
            if (i % 3 == 1) {
                f.desc[KD_BLEND] = (f.desc[KD_BLEND] & 0x3f3fu) | ((2u + (uint32_t)(i & 1)) << 16);
                f.desc[KD_COEF] = rn(17) << 16;
            }
            bad |= run_frame(&f, 1u + (uint32_t)(i % 3), &t, 0);
            fold_drawn += (t.drawn != before) && has_fold(f.desc);
            frame_free(&f);
        }
        g_fold_mode = 2; /* two layers: refused when both have direct images, else drawn and exact */
        for (int i = 0; i < 80 && !bad; ++i) {
            Frame f;
            make_element_frame(&f, i & 1, &cv);
            f.desc[KD_FLAGS] |= KDF_FINE;
            bad |= run_frame(&f, 1, &t, 0);
            frame_free(&f);
        }
        /* over the 3D (engine A): a direct image in a layer in front of it mixes with the 3D's alpha, which the raster does not read */
        g_fold_mode = 1;
        for (int i = 0; i < 60 && !bad; ++i) {
            Frame f;
            make_element_frame(&f, 0, &cv);
            set_3d(&f, 1u + rn(3));
            f.l3d = malloc(256u * 192u * 4u);
            for (uint32_t j = 0; j < 256u * 192u; ++j) {
                const uint32_t a = rn(4) == 0u ? 0u : rn(3) == 0u ? 31u : rn(32);
                f.l3d[j] = (rnd() & 0xffffffu) | (a << 24);
            }
            f.desc[KD_FLAGS] |= KDF_FINE;
            bad |= run_frame(&f, 1, &t, 0);
            frame_free(&f);
        }
        g_fold_mode = 0;
        if (!bad && (fold_drawn < 40u || cv.layer_direct < 100u || g_partial_px < 1000u)) {
            printf("raster2d_test: too few folds: %u frames with a layer's direct image drawn, %u such elements, %u see-through pixels\n",
                   fold_drawn, cv.layer_direct, g_partial_px);
            bad = 1;
        }
    }
    /* 1c: a layer's direct image blends by its alpha: the gate must fall back, whatever a sabotaged one draws wrong */
    for (int i = 0; i < 12 && !bad; ++i) {
        Frame f;
        ElCover cv;
        memset(&cv, 0, sizeof(cv));
        make_element_frame(&f, i & 1, &cv);
        free(f.hd); /* the decoded images: this case writes texels by their plain index */
        f.hd = f.hd_oracle;
        f.hd_oracle = NULL;
        f.desc[KD_FLAGS] |= 0xfu << KDF_BG_ON_SHIFT;
        f.desc[KD_ELEMENTS] = 1u;
        f.desc[KD_LEFT_OUT] = 0u;
        f.desc[KHDAYS_DESC_WORDS + 256u + KE_SLOT] = KES_DIRECT | rn(4);
        {
            const uint32_t iw = f.desc[KHDAYS_DESC_WORDS + 256u + KE_IW], ih = f.desc[KHDAYS_DESC_WORDS + 256u + KE_IH];
            const uint32_t first = f.hd[f.desc[KHDAYS_DESC_WORDS + 256u + KE_IMAGE] * 4u];
            for (uint32_t j = 0; j < iw * ih; ++j) {
                f.hd[first + j] = 0x00ff00ffu | ((uint32_t)(j & 3u) * 60u << 24); /* partial alphas */
            }
        }
        bad |= run_frame(&f, 1, &t, 0); /* the gate falls back; a drawn one must match */
        frame_free(&f);
    }
    /* 1d: the bins' walk on frames padded with overlapping records anywhere the screen is touched: partly off the left and top
     * (origin -7..-1), the right and bottom (to 255 / 191), straddling cells, many on one cell -- same picture as back to front */
    for (int i = 0; i < 40 && !bad; ++i) {
        Frame f;
        static KhR2dInstance inst[KHR2D_MAX_INSTANCES];
        uint32_t params[KHR2D_PARAM_WORDS];
        int n = 0;
        make_frame(&f, i & 1);
        f.desc[KD_FLAGS] |= KDF_OBJ_ON | (0xfu << KDF_BG_ON_SHIFT);
        n = khdays_r2d_build(f.desc, f.bg, f.bg_bytes, f.obj, f.obj_bytes, f.hd, f.hd_words, inst, KHR2D_MAX_INSTANCES, params);
        if (n >= 0) {
            const int extra = 200 + (int)rn(400);
            for (int e = 0; e < extra; ++e, ++n) {
                KhR2dInstance *in = &inst[n];
                in->sx = KHR2D_BIAS - 7u + rn(256u + 7u); /* origin -7 .. 255 */
                in->sy = KHR2D_BIAS - 7u + rn(192u + 7u);
                if (e % 3 == 0) { /* a cluster on one cell, overlapping */
                    in->sx = KHR2D_BIAS + 64u + rn(5u) - 2u;
                    in->sy = KHR2D_BIAS + 40u + rn(5u) - 2u;
                }
                in->at = rn(0x4000u) & ~0x1fu;
                in->flags = (rn(2) ? KHR2D_F_256 : 0u) | (rn(2) ? KHR2D_F_HFLIP : 0u) | (rn(2) ? KHR2D_F_VFLIP : 0u) |
                            (rn(2) ? KHR2D_F_OBJ : 0u) | (rn(5) << KHR2D_LAYER_SHIFT) | (rn(512u) << KHR2D_PARAM_SHIFT);
            }
            bad |= same_pictures(&f, inst, n, params, 1u + (uint32_t)(i % 3), "padded");
        } else {
            printf("raster2d_test: a padded scene's frame fell back\n");
            bad = 1;
        }
        frame_free(&f);
    }
    /* 1e: STEP 5, a 3D engine (BG0 = the 3D, a random alpha / colour per dot): the 2D in front of it drawn, the dots of the 3D
     * alone 0 whatever its alpha, byte for byte against kd_split; a frame with the effect off or brighter / darker */
    {
        uint32_t d3 = 0u, over = 0u, bare = 0u;
        for (int i = 0; i < 90 && !bad; ++i) {
            Frame f;
            const uint32_t before = t.drawn;
            make_3d_frame(&f);
            if (i % 3 == 1) {
                f.desc[KD_BLEND] = (f.desc[KD_BLEND] & 0x3f3fu & ~(1u << 13)) | ((2u + (uint32_t)(i & 1)) << 16);
                f.desc[KD_COEF] = rn(17) << 16;
            }
            if (i % 5 == 2) {
                f.desc[KD_FLAGS] &= ~(uint32_t)KDF_FINE;
            }
            bad |= run_frame(&f, 1u + (uint32_t)(i % 3), &t, 1);
            d3 += t.drawn != before;
            {
                static KhR2dInstance inst[KHR2D_MAX_INSTANCES];
                uint32_t params[KHR2D_PARAM_WORDS];
                const int n = khdays_r2d_build(f.desc, f.bg, f.bg_bytes, f.obj, f.obj_bytes, f.hd, f.hd_words, inst,
                                               KHR2D_MAX_INSTANCES, params);
                over += n > 0;
                bare += n == 0;
            }
            frame_free(&f);
        }
        /* BG0 flagged 3D but off: a plain engine, taken */
        for (int i = 0; i < 6 && !bad; ++i) {
            Frame f;
            make_frame(&f, 0);
            m_3d_off(&f);
            bad |= run_frame(&f, 1, &t, 1);
            frame_free(&f);
        }
        if (!bad && (d3 < 80u || over < 60u)) {
            printf("raster2d_test: too few 3D frames drew (%u of 90, with quads %u, empty %u)\n", d3, over, bare);
            bad = 1;
        }
    }
    /* 1h: STEP 6, a 3D engine with 2D BEHIND its 3D (layers, sprites, elements) and the backdrop a second target, from the 3D's own
     * words (alpha, the moved bit, the scroll): byte for byte against kd_split -- the 3D's alpha blended with the thing behind it,
     * brighter / darker on the 3D, windows -- a frame without KDF_FINE falls back */
    {
        uint32_t b_drawn = 0u, b_only = 0u, b_nofine = 0u, b_backdrop = 0u, b_translucent = 0u, mixed0 = g_partial_px;
        ElCover cv;
        memset(&cv, 0, sizeof(cv));
        for (int i = 0; i < 260 && !bad; ++i) {
            Frame f;
            const uint32_t before = t.drawn;
            make_3d_behind_frame(&f, i % 4 == 3, &cv);
            if (i % 7 == 5) {
                f.desc[KD_FLAGS] &= ~(uint32_t)KDF_FINE;
            }
            bad |= run_frame(&f, 1u + (uint32_t)(i % 3), &t, 0);
            if (t.drawn != before) {
                ++b_drawn;
                b_only += khdays_r2d_engine_causes(f.desc) != 0u; /* the gate without the 3D's words would refuse it */
                b_backdrop += ((f.desc[KD_BLEND] >> 8) & (1u << 5)) != 0u;
            }
            b_nofine += (f.desc[KD_FLAGS] & KDF_FINE) == 0u && t.drawn == before;
            b_translucent += g_partial_px > 0u;
            frame_free(&f);
        }
        for (int i = 0; i < 12 && !bad; ++i) { /* behind the 3D, without the 3D's words: refused, "engine" */
            Frame f;
            static KhR2dInstance inst[KHR2D_MAX_INSTANCES];
            uint32_t params[KHR2D_PARAM_WORDS];
            make_3d_behind_frame(&f, 0, &cv);
            f.desc[KD_LAYERS + KDL_KIND] = KDK_3D; /* priority 0 */
            f.desc[KD_FLAGS] |= 0xfu << KDF_BG_ON_SHIFT;
            if (khdays_r2d_build(f.desc, f.bg, f.bg_bytes, f.obj, f.obj_bytes, f.hd, f.hd_words, inst, KHR2D_MAX_INSTANCES,
                                 params) != -(int)KHR2D_FB_ENGINE - 1) {
                printf("raster2d_test: a 3D engine with 2D behind it drew without the 3D's words\n");
                bad = 1;
            }
            frame_free(&f);
        }
        if (!bad && (b_drawn < 100u || b_only < 60u || b_backdrop < 15u || b_nofine < 5u || g_partial_px - mixed0 < 1000u)) {
            printf("raster2d_test: too few 3D-behind frames drew: %u of 260, with 2D behind %u, backdrop second %u, refused without "
                   "KDF_FINE %u, mixed pixels %u\n", b_drawn, b_only, b_backdrop, b_nofine, g_partial_px - mixed0);
            bad = 1;
        }
        (void)b_translucent;
    }
    /* 2: backdrop shows through: an empty frame is all zero, alpha 0 (the 3D shows through) */
    {
        Frame f;
        uint32_t tmp = t.drawn;
        make_frame(&f, 1);
        f.desc[KD_FLAGS] &= ~(0xfu << KDF_BG_ON_SHIFT) & ~KDF_OBJ_ON;
        bad |= run_frame(&f, 2, &t, 1);
        alpha_zero = t.drawn - tmp;
        frame_free(&f);
    }
    /* 3: the gate's refusals, each under its own reason */
    bad |= refusal("affine", m_affine, KHR2D_FB_LAYER);
    bad |= refusal("bitmap", m_bitmap, KHR2D_FB_LAYER);
    bad |= refusal("mosaic", m_mosaic, KHR2D_FB_LAYER);
    bad |= refusal("odd size", m_odd_size, KHR2D_FB_LAYER);
    bad |= refusal("fractional element", m_el_fraction, KHR2D_FB_ELEMENTS);
    bad |= refusal("direct element in a layer without KDF_FINE", m_el_direct_layer, KHR2D_FB_ELEMENTS);
    bad |= refusal("direct element in a sprites' slot without KDF_FINE", m_el_direct_sprite_nofine, KHR2D_FB_ELEMENTS);
    bad |= refusal("direct elements in two layers", m_el_direct_two, KHR2D_FB_ELEMENTS);
    bad |= refusal("direct element over the 3D", m_el_direct_3d, KHR2D_FB_ELEMENTS);
    bad |= refusal("sprite elements out of priority order", m_el_order, KHR2D_FB_ELEMENTS);
    bad |= refusal("too many elements", m_el_many, KHR2D_FB_BOUNDS);
    bad |= refusal("BC element image", m_el_packed, KHR2D_FB_HD);
    bad |= refusal("element image past the HD buffer", m_el_past_end, KHR2D_FB_HD);
    bad |= refusal("hd_rgb16 element image past the HD buffer", m_el_rgb16_past_end, KHR2D_FB_HD);
    for (int i = 0; i < 2; ++i) { /* plain and hd_rgb16 images ending exactly at the buffer's end still draw (no off by one) */
        Frame f;
        static KhR2dInstance inst[KHR2D_MAX_INSTANCES];
        uint32_t params[KHR2D_PARAM_WORDS];
        int n;
        make_frame(&f, 1);
        f.desc[KD_FLAGS] |= KDF_OBJ_ON | (0xfu << KDF_BG_ON_SHIFT);
        hd_one(&f, i == 0 ? 64u : (1u << 28) | (2u * 80u - 16u));
        memset(f.hd + 64, 0xff, 16u * 4u); /* opaque texels, no windows: the element shows */
        f.desc[KD_FLAGS] &= ~(7u << KDF_WIN_ON_SHIFT);
        n = khdays_r2d_build(f.desc, f.bg, f.bg_bytes, f.obj, f.obj_bytes, f.hd, f.hd_words, inst, KHR2D_MAX_INSTANCES,
                             params);
        if (n >= 0) { /* the fragment's bounds (params 21 / 22): past them a read is 0, never the memory (a GPU fault) */
            uint32_t shown = 0u, leaked = 0u;
            for (int q = 0; q < n; ++q) {
                const int ox = (int)inst[q].sx - (int)KHR2D_BIAS, oy = (int)inst[q].sy - (int)KHR2D_BIAS;
                for (int ty = 0; ty < 8; ++ty) {
                    for (int tx = 0; tx < 8; ++tx) {
                        uint32_t cut[KHR2D_PARAM_WORDS];
                        if (ox + tx < 0 || ox + tx >= 256 || oy + ty < 0 || oy + ty >= 192 ||
                            ((inst[q].flags >> KHR2D_PM_SHIFT) & 3u) != KHR2D_PM_ELEMENT) {
                            continue;
                        }
                        shown += khdays_r2d_shade(&inst[q], tx, ty, ox + tx, oy + ty, params, f.desc, f.bg, f.obj, f.bgext,
                                                  f.objext, f.hd) != 0u;
                        for (int b = 21; b <= 22; ++b) {
                            memcpy(cut, params, sizeof(cut));
                            cut[b] = 0u;
                            leaked += khdays_r2d_shade(&inst[q], tx, ty, ox + tx, oy + ty, cut, f.desc, f.bg, f.obj,
                                                       f.bgext, f.objext, f.hd) != 0u;
                        }
                    }
                }
            }
            if (shown == 0u || leaked != 0u || params[21] != KHDAYS_DESC_WORDS + KHR2D_EL_AT + f.desc[KD_ELEMENTS] * KE_WORDS ||
                params[22] != f.hd_words) {
                printf("raster2d_test: the fragment's read bounds: %u texels shown, %u read past a bound, bounds %u / %u\n",
                       shown, leaked, params[21], params[22]);
                n = -1000;
            }
        }
        frame_free(&f);
        if (n == -1000) {
            bad = 1;
        } else if (n < 0) {
            printf("raster2d_test: a %s element image inside the HD buffer fell back (%d)\n", i == 0 ? "plain" : "rgb16", n);
            bad = 1;
        }
    }
    bad |= refusal("left-out cell past the bits", m_leftout_range, KHR2D_FB_BOUNDS);
    bad |= refusal("3D engine", m_3d, KHR2D_FB_ENGINE);
    bad |= refusal("not split", m_nosplit, KHR2D_FB_ENGINE);
    bad |= refusal("forced blank", m_blank, KHR2D_FB_ENGINE);
    bad |= refusal("vram display", m_vram, KHR2D_FB_ENGINE);
    bad |= refusal("wide", m_wide, KHR2D_FB_ENGINE);
    bad |= engine_cause("3D engine", m_3d, KHR2D_EC_3D);
    bad |= engine_cause("3D with a layer behind it", m_3d_behind_layer, KHR2D_EC_3D);
    bad |= engine_cause("3D with a sprite behind it", m_3d_behind_sprite, KHR2D_EC_3D);
    bad |= engine_cause("3D, the backdrop a second target", m_3d_backdrop, KHR2D_EC_3D);
    bad |= engine_cause("3D with an element in its slot", m_3d_el_slot0, KHR2D_EC_3D);
    bad |= engine_cause("3D with an element behind it", m_3d_el_behind, KHR2D_EC_3D);
    bad |= engine_cause3d("3D with a layer behind it, the 3D's words given", m_3d_behind_layer, 1, KHR2D_EC_3D, 0);
    bad |= engine_cause3d("3D with a sprite behind it, the 3D's words given", m_3d_behind_sprite, 1, KHR2D_EC_3D, 0);
    bad |= engine_cause3d("3D, the backdrop a second target, the 3D's words given", m_3d_backdrop, 1, KHR2D_EC_3D, 0);
    bad |= engine_cause3d("3D with an element in its slot, the 3D's words given", m_3d_el_slot0, 1, KHR2D_EC_3D, 1);
    bad |= engine_cause3d("3D with an element behind it, the 3D's words given", m_3d_el_behind, 1, KHR2D_EC_3D, 0);
    bad |= engine_cause3d("3D behind without KDF_FINE, the 3D's words given", m_3d_behind_nofine, 1, KHR2D_EC_3D, 1);
    bad |= engine_cause("not split", m_nosplit, KHR2D_EC_NOSPLIT);
    bad |= engine_cause("forced blank", m_blank, KHR2D_EC_BLANK);
    bad |= engine_cause("vram display", m_vram, KHR2D_EC_DISPLAY);
    bad |= engine_cause("wide", m_wide, KHR2D_EC_WIDE);
    bad |= refusal("mode-1 sprite", m_semi, KHR2D_FB_SPRITE);
    bad |= refusal("sprite window", m_objwin, KHR2D_FB_SPRITE);
    bad |= refusal("rotscale sprite", m_rotscale, KHR2D_FB_SPRITE);
    bad |= refusal("box != size", m_bigbox, KHR2D_FB_SPRITE);
    bad |= refusal("HD layer tile", m_hd_bg, KHR2D_FB_HD);
    bad |= refusal("HD sprite tile", m_hd_obj, KHR2D_FB_HD);
    /* 4 (STEP 7B): blend frames (effect 1) and semi-transparent sprites' elements, drawn: random first / second targets (the
     * backdrop included), EVA / EVB 0..16 and now and then up to 31 (the compose does not cut them), windows' effect bit, 5-bit
     * (saturating at 31) and KDF_FINE arithmetic, elements in the layers' and the sprites' slots, 1x..3x; refused (reason "effect")
     * on a 3D engine and with a direct image in a layer's slot */
    {
        uint32_t b_drawn = 0u, b_semi = 0u, b_fine5 = 0u, b_back = 0u, b_semi_frames = 0u, b_big = 0u;
        for (int i = 0; i < 300 && !bad; ++i) {
            Frame f;
            ElCover cv;
            const uint32_t before = t.drawn;
            memset(&cv, 0, sizeof(cv));
            g_semi_mode = i % 3 != 1;
            if (i % 2 == 0) {
                make_element_frame(&f, (i >> 1) & 1, &cv);
            } else {
                make_frame(&f, (i >> 1) & 1);
            }
            g_semi_mode = 0;
            /* the effect: a blend, mostly; none or brighter now and then, where the semi elements alone blend (the DS's mode-1 sprite) */
            f.desc[KD_BLEND] = (f.desc[KD_BLEND] & 0x3f3fu) | ((i % 7 == 2 ? 0u : i % 7 == 5 ? 2u : 1u) << 16);
            if (i % 4 != 3) { /* mostly with targets that meet: layers first, the others (and the backdrop) second */
                f.desc[KD_BLEND] |= (rnd() & 0x3fu) | (rnd() & 0x3f00u) | (rn(2) != 0u ? 1u << 13 : 0u);
            }
            f.desc[KD_COEF] = rn(6) == 0u ? rnd() : rn(17) | (rn(17) << 8) | (rn(17) << 16);
            if (i % 5 == 0) {
                f.desc[KD_FLAGS] &= ~(uint32_t)KDF_FINE;
            } else {
                f.desc[KD_FLAGS] |= KDF_FINE;
            }
            bad |= run_frame(&f, 1u + (uint32_t)(i % 3), &t, 0);
            b_drawn += t.drawn - before;
            b_semi += cv.semi != 0u && t.drawn != before;
            b_fine5 += (f.desc[KD_FLAGS] & KDF_FINE) == 0u && t.drawn != before;
            b_back += ((f.desc[KD_BLEND] >> 8) & (1u << 5)) != 0u && t.drawn != before;
            b_big += ((f.desc[KD_COEF] & 31u) > 16u || ((f.desc[KD_COEF] >> 8) & 31u) > 16u) && t.drawn != before;
            b_semi_frames += cv.semi != 0u;
            frame_free(&f);
        }
        if (!bad && (b_drawn < 120u || b_semi < 20u || b_fine5 < 15u || b_back < 30u || b_big < 8u)) {
            printf("raster2d_test: too few blend frames drew: %u of 300, with semi elements %u, 5-bit %u, backdrop second %u, EVA/EVB past 16 %u\n",
                   b_drawn, b_semi, b_fine5, b_back, b_big);
            bad = 1;
        }
        (void)b_semi_frames;
        bad |= refusal("blend with a direct image in a layer's slot", m_blend_direct, KHR2D_FB_EFFECT);
        /* STEP 8: the same blends on a 3D engine, the 3D under them or over them: random priorities, targets (the 3D a second target
         * mostly), windows, clear / moved / opaque / translucent 3D dots, EVA 0 with EVB 16 and more (the 3D alone), both arithmetics,
         * elements (semi-transparent ones too), byte for byte against kd_split */
        {
            uint32_t d3 = 0u, d3_semi = 0u, d3_5bit = 0u, d3_clear = 0u, d3_front = 0u, d3_none = 0u, d3_win = 0u;
            for (int i = 0; i < 420 && !bad; ++i) {
                Frame f;
                ElCover cv;
                const uint32_t before = t.drawn;
                memset(&cv, 0, sizeof(cv));
                g_semi_mode = i % 3 != 1;
                if (i % 4 == 0) { /* everything in front of the 3D: no marker but for the blend, and the 5-bit arithmetic is taken */
                    make_3d_frame(&f);
                } else {
                    make_3d_behind_frame(&f, i % 2 == 1, &cv);
                }
                g_semi_mode = 0;
                f.desc[KD_BLEND] = (f.desc[KD_BLEND] & 0x3f3fu) | ((i % 7 == 2 ? 0u : i % 7 == 5 ? 2u + rn(2) : 1u) << 16);
                f.desc[KD_BLEND] |= (rnd() & 0x3eu) | (rnd() & 0x1e00u) | 1u << 8;
                if (i % 6 == 5) {
                    f.desc[KD_BLEND] &= ~(1u << 8); /* the 3D no second target */
                }
                if (i % 4 == 0 && i % 8 != 0) {
                    f.desc[KD_BLEND] &= ~(1u << 13); /* the backdrop no second target: nothing "behind" */
                }
                f.desc[KD_COEF] = i % 9 == 4 ? (16u + rn(16)) << 8 : rn(6) == 0u ? rnd() : rn(17) | (rn(17) << 8) | (rn(17) << 16);
                if (i % 8 == 4) {
                    f.desc[KD_FLAGS] &= ~(uint32_t)KDF_FINE;
                } else {
                    f.desc[KD_FLAGS] |= KDF_FINE;
                }
                bad |= run_frame(&f, 1u + (uint32_t)(i % 3), &t, 0);
                if (t.drawn != before) {
                    ++d3;
                    d3_semi += cv.semi != 0u;
                    d3_5bit += (f.desc[KD_FLAGS] & KDF_FINE) == 0u;
                    d3_clear += (f.desc[KD_COEF] & 31u) == 0u && ((f.desc[KD_COEF] >> 8) & 31u) >= 16u;
                    d3_front += khdays_r2d_engine_causes(f.desc) == 0u;
                    d3_none += (f.desc[KD_BLEND] & 0x100u) == 0u;
                    d3_win += ((f.desc[KD_FLAGS] >> KDF_WIN_ON_SHIFT) & 3u) != 0u;
                }
                frame_free(&f);
            }
            printf("raster2d_test: blends on a 3D engine drawn %u of 420 (semi %u, 5-bit %u, the 3D alone %u, nothing behind %u, "
                   "3D no target %u, windows %u)\n", d3, d3_semi, d3_5bit, d3_clear, d3_front, d3_none, d3_win);
            if (!bad && (d3 < 200u || d3_semi < 30u || d3_5bit < 15u || d3_clear < 15u || d3_front < 40u || d3_none < 15u ||
                         d3_win < 50u)) {
                printf("raster2d_test: too few of them\n");
                bad = 1;
            }
            /* div255 is the division for every value the share can take */
            for (uint32_t v = 0u; v <= 255u * 254u + 127u; ++v) {
                if (khdays_r2d_div255(v) != v / 255u) {
                    printf("raster2d_test: div255(%u) is wrong\n", v);
                    bad = 1;
                    break;
                }
            }
        }
        /* STEP 9: the gather -- replaced tiles, direct images over the 3D / in two layers' slots / under a blend, and all of it at once, byte
         * for byte against kd_pixel; the other frames of the same builders must keep the first walk */
        {
            HdCover hc;
            uint32_t made = 0u, by_kind[6] = {0};
            memset(&hc, 0, sizeof(hc));
            g_gather_flag = KHR2D_GATHER;
            for (int i = 0; i < 480 && !bad; ++i) {
                Frame f;
                ElCover cv;
                const int kind = i % 6, j = i / 6;
                const uint32_t before = g_gathered;
                memset(&cv, 0, sizeof(cv));
                g_semi_mode = j % 3 == 1;
                g_fold_mode = kind == 1 || kind == 3 ? 1 : kind == 5 ? 2 : 0;
                if (kind == 0) { /* tiles alone, both engines */
                    make_frame(&f, j & 1);
                } else if (kind == 5) { /* direct images in two layers' slots, no 3D */
                    make_element_frame(&f, j & 1, &cv);
                } else {
                    make_3d_behind_frame(&f, kind != 4, &cv);
                }
                g_semi_mode = g_fold_mode = 0;
                if (kind != 1) {
                    add_hd_tiles(&f, &hc);
                }
                f.desc[KD_FLAGS] |= KDF_FINE;
                if (kind == 0 && j % 5 == 4) {
                    f.desc[KD_FLAGS] &= ~(uint32_t)KDF_FINE;
                }
                if (kind >= 2 || j % 2 == 1) { /* a blend, brighter, darker, or the sprites' own */
                    f.desc[KD_BLEND] = (f.desc[KD_BLEND] & 0x3f3fu) | (rn(4) << 16) | (rnd() & 0x3f3fu);
                    f.desc[KD_COEF] = j % 9 == 4 ? (16u + rn(16)) << 8 : rn(6) == 0u ? rnd() : rn(17) | (rn(17) << 8) | (rn(17) << 16);
                }
                if (j % 4 != 3) {
                    add_sums(&f, 1);
                }
                bad |= run_frame(&f, 1u + (uint32_t)(j % 4), &t, 0);
                made += g_gathered != before;
                by_kind[kind] += g_gathered != before;
                frame_free(&f);
            }
            g_gather_flag = 0;
            printf("raster2d_test: the gather drew %u of 480 (tiles %u, direct over 3D %u, blends %u, folds + tiles %u, 3D + tiles %u, two "
                   "layers %u), %u of their %u cells; sheets: colour %u, index %u, smaller copies %u, packed %u, 1x %u, empty tiles %u, summed images %u\n", made, by_kind[0], by_kind[1],
                   by_kind[2], by_kind[3], by_kind[4], by_kind[5], g_marked, g_marked_of, hc.colour, hc.index, hc.mips, hc.packed, hc.one, hc.empty, g_summed);
            for (int k = 0; k < 6 && !bad; ++k) {
                if (by_kind[k] < 20u) {
                    printf("raster2d_test: too few of kind %d\n", k);
                    bad = 1;
                }
            }
        }
        for (int i = 0; i < 12 && !bad; ++i) { /* without KHR2D_3D_BLEND (the setting off) a blend on a 3D engine falls back: "effect" */
            Frame f;
            static KhR2dInstance inst[KHR2D_MAX_INSTANCES];
            uint32_t params[KHR2D_PARAM_WORDS];
            make_3d_frame(&f);
            f.desc[KD_FLAGS] |= KDF_FINE;
            f.desc[KD_BLEND] = (f.desc[KD_BLEND] & 0x3f3fu & ~(1u << 13)) | (1u << 16);
            if (khdays_r2d_build3d(f.desc, f.bg, f.bg_bytes, f.obj, f.obj_bytes, f.hd, f.hd_words, 1, inst, KHR2D_MAX_INSTANCES,
                                   params) != -(int)KHR2D_FB_EFFECT - 1) {
                printf("raster2d_test: a blend on a 3D engine was not refused as 'effect'\n");
                bad = 1;
            }
            frame_free(&f);
        }
    }
    /* 5: brighter / darker, drawn: random first targets and windows, both arithmetics, EVY 0..16 (and past it, which
     * the gate refuses; the sabotage draws it), a KD_MASTER that must not show in the picture, elements too */
    {
        uint32_t fx_drawn = 0u, fx_master = 0u, fx_fine5 = 0u, fx_el = 0u;
        for (int i = 0; i < 150 && !bad; ++i) {
            Frame f;
            ElCover cv;
            const uint32_t before = t.drawn, effect = 2u + (uint32_t)(i & 1);
            memset(&cv, 0, sizeof(cv));
            if (i % 3 == 2) {
                make_element_frame(&f, (i >> 1) & 1, &cv);
            } else {
                make_frame(&f, (i >> 1) & 1);
            }
            f.desc[KD_BLEND] = (f.desc[KD_BLEND] & 0x3f3fu) | (effect << 16);
            f.desc[KD_COEF] = rn(5) == 0u ? rn(32) << 16 : rn(17) << 16;
            if (i % 4 != 0) {
                f.desc[KD_FLAGS] |= KDF_FINE;
            } else {
                f.desc[KD_FLAGS] &= ~(uint32_t)KDF_FINE;
            }
            if (i % 5 == 0) {
                f.desc[KD_MASTER] = ((1u + (uint32_t)(i / 5 & 1)) << 14) | (1u + rn(16));
            }
            bad |= run_frame(&f, 1u + (uint32_t)(i % 3), &t, 0);
            fx_drawn += t.drawn - before;
            fx_master += i % 5 == 0 && t.drawn != before;
            fx_fine5 += (f.desc[KD_FLAGS] & KDF_FINE) == 0u && t.drawn != before;
            fx_el += i % 3 == 2 && t.drawn != before;
            frame_free(&f);
        }
        if (!bad && (fx_drawn < 90u || fx_master < 10u || fx_fine5 < 15u || fx_el < 10u)) {
            printf("raster2d_test: too few effect frames drew: %u of 150, master %u, 5-bit %u, elements %u\n", fx_drawn,
                   fx_master, fx_fine5, fx_el);
            bad = 1;
        }
    }
    /* 6: the areas' words the CPU writes into the page are the areas' word offsets and sizes (the shader reads
     * fixed[off + min(i, size - 1)] with them; a wrong one is a read outside its area, a GPU fault) */
    for (int i = 0; i < 400 && !bad; ++i) {
        KhR2dAreas ar;
        uint32_t page[KHR2D_PAGE_WORDS], block = 0x100000u + (rn(1000u) << 12);
        memset(page, 0xa5, sizeof(page));
        for (uint32_t k = 0; k < KHR2D_AREAS; ++k) {
            ar.at[k] = (rn(block / 8u)) * 4u;
            ar.bytes[k] = rn((block - ar.at[k]) / 4u / 2u + 1u) * 4u;
        }
        if (!khdays_r2d_areas(&ar, block, page)) {
            printf("raster2d_test: areas inside the block were refused\n");
            bad = 1;
            break;
        }
        for (uint32_t k = 0; k < KHR2D_AREAS && !bad; ++k) {
            if (page[KHR2D_AREA_AT + k] != ar.at[k] / 4u || page[KHR2D_AREA_AT + KHR2D_AREAS + k] != ar.bytes[k] / 4u ||
                (page[KHR2D_AREA_AT + k] + page[KHR2D_AREA_AT + KHR2D_AREAS + k]) * 4u > block) {
                printf("raster2d_test: area %u: page offset %u size %u, wanted %u / %u words\n", k, page[KHR2D_AREA_AT + k],
                       page[KHR2D_AREA_AT + KHR2D_AREAS + k], ar.at[k] / 4u, ar.bytes[k] / 4u);
                bad = 1;
            }
        }
        /* an area past the block, or not word aligned, is refused */
        if (!bad) {
            KhR2dAreas bd = ar;
            bd.bytes[i % KHR2D_AREAS] = block - bd.at[i % KHR2D_AREAS] + 4u;
            if (khdays_r2d_areas(&bd, block, page)) {
                printf("raster2d_test: an area past the block was accepted\n");
                bad = 1;
            }
            bd = ar;
            bd.at[i % KHR2D_AREAS] |= 2u;
            if (khdays_r2d_areas(&bd, block, page)) {
                printf("raster2d_test: an unaligned area was accepted\n");
                bad = 1;
            }
        }
    }
    for (int i = 0; i < 24 && !bad; ++i) {
        bad |= empty_frame(i & 1, (i >> 1) & 1, (i >> 2) & 1, 1u + (uint32_t)(i % 3));
    }
    {
        uint32_t stale_drawn = 0u;
        for (int i = 0; i < 90 && !bad; ++i) {
            bad |= stale_text(i & 1, (i / 2) % 3, 1u + (uint32_t)(i % 3), &stale_drawn);
        }
        if (!bad && stale_drawn < 30u) {
            printf("raster2d_test: the stale-text frames mostly fell back (%u of 90 drawn)\n", stale_drawn);
            bad = 1;
        }
    }
    bad |= !bad && cells_changed();
    bad |= fuzz(150);
    printf("raster2d_test: %u frames (%u drawn, %u compared pixels, empty-frame draws %u), fell back: effect %u\n", t.frames,
           t.drawn, t.compared_px, alpha_zero, t.fell[KHR2D_FB_EFFECT]);
    printf(bad ? "raster2d_test: FAIL\n" : "raster2d_test: PASS\n");
    return bad ? 1 : 0;
}
