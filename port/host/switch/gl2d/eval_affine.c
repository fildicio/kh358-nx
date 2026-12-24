/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* eval_affine.c — see eval_affine.h. The affine fragment's algebra written against the
 * draw's own contract (render2d.h): everything the sample needs comes in through `t`.
 * kd_affine's own paths, mirrored: the transform at the DS dot (the reference point moved
 * down its row, the matrix step along it), the sub-pixel only inside the HD sample, the
 * wrap or the outside, the map's 8-bit or 16-bit entries, the flips of the extended form,
 * the 64-byte tiles, the bitmaps read straight. */

#include "eval_affine.h"

#include "gfx/frame.h"

#include <math.h>
#include <string.h>

/* ---- the shared HD sampling kernel ------------------------------------------------- */

typedef uint32_t uint;

static const uint8_t *ea_bg, *ea_bgext, *ea_palette;
static const uint32_t *ea_hd;

#define KD_FN static
#define KD_VOID void
#define KD_PLACE_USED()
#define KD_STACK_SEEN(color, spr)
#define KD_DESC(i) (0u) /* never asked: the evaluator's own algebra below is the layer */
#define KD_BG8(a) ((uint)ea_bg[(a) & 0x7ffffu])
#define KD_BG16(a) ((uint)(ea_bg[(a) & 0x7fffeu] | ea_bg[((a) & 0x7fffeu) + 1u] << 8))
#define KD_OBJ8(a) (0u)
#define KD_OBJ16(a) (0u)
#define KD_BGEXT16(a) ((uint)(ea_bgext[(a)] | ea_bgext[(a) + 1u] << 8))
#define KD_OBJEXT16(a) (0u)
#define KD_PAL16(i) ((uint)(ea_palette[2u * (i)] | ea_palette[2u * (i) + 1u] << 8))
#define KD_VRAM16(a) (0u)
#define KD_3D(x, row) (0u)
#define KD_3D_KNOWN (0)
#define KD_HD_BG(u) (((const uint32_t *)ea_bg)[(u)])
#define KD_HD_OBJ(u) (0u)
#define KD_HD_FIRST(id) (ea_hd[(id) * 4u])
#define KD_HD_WIDTH(id) (ea_hd[(id) * 4u + 1u])
#define KD_HD_HEIGHT(id) (ea_hd[(id) * 4u + 2u])
#define KD_HD_INFO(id) (ea_hd[(id) * 4u + 3u])
#define KD_HD_TEXEL(i) (ea_hd[(i)])
#define KD_SUB_X 0.5f /* never asked: the evaluator passes its own sub-pixel place */
#define KD_SUB_Y 0.5f
#define KD_PIXEL 1.0f
#define KD_HD_BILINEAR 0
#define KD_HD_FAST 0
#define KD_ELEMENT(i) (0u)
#define KD_EL_TEXEL(image, i) (0u)
#define KD_ASFLOAT(u) ea_asfloat((u))
#define KD_LEFT_AT (0)
#define KD_LEFT_OUT_CELL(c) (0u)
#define KD_LEFT_OUT_OBJ(i) (0u)
#define KD_LOWEST_BIT(b) ((uint)__builtin_ctz(b))

static float ea_asfloat(uint u)
{
    float f;
    memcpy(&f, &u, sizeof(f));
    return f;
}

#include "gfx/compose.h"

/* ---- the bindings ------------------------------------------------------------------ */

static const gl2d_texture *ea_texture(const gl2d_state *s, uint32_t unit)
{
    const uint32_t name =
        unit < sizeof(s->texture_units) / sizeof(s->texture_units[0]) ? s->texture_units[unit] : 0u;
    return name >= 1u && name <= GL2D_MAX_TEXTURES ? &s->textures[name - 1] : NULL;
}

int gl2d_eval_affine_bindings(gl2d_ctx *ctx, gl2d_affine_bindings *out)
{
    const gl2d_state *s = gl2d_shadow(ctx);
    const gl2d_texture *bg = ea_texture(s, GL2D_TT_BG), *bgext = ea_texture(s, GL2D_TT_BGEXT),
                       *pal = ea_texture(s, GL2D_TT_PALETTE), *hd = ea_texture(s, GL2D_TT_HD);

    if (s->program != 2u || bg == NULL || bgext == NULL || pal == NULL) {
        return 0; /* the affine program is not bound with its textures */
    }
    memcpy(out->u, s->programs[1].uniforms, sizeof(out->u));
    out->bg = (const uint8_t *)bg->pixels;
    out->bgext = (const uint8_t *)bgext->pixels;
    out->palette = (const uint8_t *)pal->pixels;
    out->hd = hd != NULL && hd->pixels != NULL ? (const uint8_t *)hd->pixels : NULL;
    return 1;
}

/* ---- the fragment -------------------------------------------------------------------
 * The DS dot (x, row) with the output pixel's place (fx, fy) inside it, as the quad's
 * interpolated uv gives it. kd_affine's own order, from the draw's own words. */

static int ea_s16(uint v)
{
    return (int)((v & 0xffffu) ^ 0x8000u) - 0x8000;
}

/* Where inside its DS texel the output pixel falls: kd_affine_sub's own algebra, the
 * fraction of an affine coordinate (8 fractional bits) moved to the output pixel's place. */
static float ea_affine_sub(int at, int along_x, int along_y, float sub_x, float sub_y)
{
    const float f = ((float)at + (float)along_x * sub_x + (float)along_y * sub_y) / 256.0f;
    return f - (float)floor(f);
}

/* How many DS pixels an output pixel spans along an affine picture's axis. */
static float ea_affine_reach(int along_x, int along_y, float pixel)
{
    return (float)((along_x < 0 ? -along_x : along_x) +
                   (along_y < 0 ? -along_y : along_y)) / 256.0f * pixel;
}

uint32_t gl2d_eval_affine_sample(const gl2d_affine_bindings *t, int x, int row, uint32_t fx,
                                 uint32_t fy)
{
    const uint32_t *u = t->u;
    const uint32_t scale = u[GL2D_AU_SCALE];
    const uint32_t mask = u[GL2D_AU_BG_MASK];
    const uint32_t k = u[GL2D_AU_FLAGS] & 0xffu;
    const int w = (int)u[GL2D_AU_WIDTH], h = (int)u[GL2D_AU_HEIGHT];
    const float sub_x = ((float)fx + 0.5f) / (float)scale;
    const float sub_y = ((float)fy + 0.5f) / (float)scale;
    const float pixel = 1.0f / (float)scale;
    const int pa = ea_s16(u[GL2D_AU_PAPB]), pb = ea_s16(u[GL2D_AU_PAPB] >> 16),
              pc = ea_s16(u[GL2D_AU_PCPD]), pd = ea_s16(u[GL2D_AU_PCPD] >> 16);
    /* the shared kernel reads the bound textures through its own accessors */
    int refx, refy, px, py;

    ea_bg = t->bg;
    ea_bgext = t->bgext;
    ea_palette = t->palette;
    ea_hd = (const uint32_t *)t->hd;

    /* the mosaic: the DS dot snapped to its block, before the transform */
    if ((u[GL2D_AU_FLAGS] & 0x80000000u) != 0u) {
        const uint32_t mw = (u[GL2D_AU_FLAGS] >> 16) & 31u, mh = (u[GL2D_AU_FLAGS] >> 24) & 31u;
        /* the desc's own mosaic words ride the flags (the renderer packs them there): the
         * affine page carries no mosaic of its own beyond what the text contract taught */
        if (mw != 0u) {
            x -= x % (int)mw;
        }
        if (mh != 0u) {
            row -= row % (int)mh;
        }
    }
    /* the reference point for this row, then the step along it */
    refx = (int)u[GL2D_AU_REFX] + pb * row;
    refy = (int)u[GL2D_AU_REFY] + pd * row;
    px = (refx + pa * x) >> 8;
    py = (refy + pc * x) >> 8;
    if ((u[GL2D_AU_FLAGS] & 0x100u) != 0u) { /* the wrap */
        px = px & (w - 1);
        py = py & (h - 1);
    } else if (px < 0 || px >= w || py < 0 || py >= h) {
        return 0u;
    }

    if (k == KDK_AFFINE || k == KDK_AFFINE_EXT) {
        const uint32_t ea = (uint32_t)((py >> 3) * (w >> 3) + (px >> 3));
        const uint32_t entry = k == KDK_AFFINE ? (uint32_t)t->bg[(u[GL2D_AU_MAP] + ea) & mask]
                                               : (uint32_t)(t->bg[(u[GL2D_AU_MAP] + ea * 2u) & mask] |
                                                            t->bg[((u[GL2D_AU_MAP] + ea * 2u) & mask) + 1u]
                                                                << 8);
        const uint32_t tx = (entry & 0x400u) != 0u && k == KDK_AFFINE_EXT ? 7u - (uint32_t)(px & 7)
                                                                          : (uint32_t)(px & 7);
        const uint32_t ty = (entry & 0x800u) != 0u && k == KDK_AFFINE_EXT ? 7u - (uint32_t)(py & 7)
                                                                          : (uint32_t)(py & 7);
        const uint32_t at =
            u[GL2D_AU_CHARS] + (k == KDK_AFFINE ? entry : entry & 0x3ffu) * 64u;
        const uint32_t hd =
            t->hd != NULL
                ? ((const uint32_t *)t->bg)[u[GL2D_AU_HD_MAP_OFF] + ((at & mask) >> 5)]
                : 0u;
        uint32_t index;
        if (hd != 0u) {
            const float su = ea_affine_sub(refx + pa * x, pa, pb, sub_x, sub_y);
            const float sv = ea_affine_sub(refy + pc * x, pc, pd, sub_x, sub_y);
            const uint32_t r = kd_hd(
                hd, (float)tx + ((entry & 0x400u) != 0u && k == KDK_AFFINE_EXT ? 1.0f - su : su),
                (float)ty + ((entry & 0x800u) != 0u && k == KDK_AFFINE_EXT ? 1.0f - sv : sv),
                ea_affine_reach(pa, pb, pixel), ea_affine_reach(pc, pd, pixel));
            if ((r & KD_HD) != 0u) {
                return r;
            }
            index = r & 0xffu;
        } else {
            index = t->bg[(at + ty * 8u + tx) & mask];
        }
        if (index == 0u) {
            return 0u;
        }
        if (k == KDK_AFFINE) {
            return KD_OPAQUE | (KD_PAL16(index) & 0x7fffu);
        }
        {
            const uint32_t slot = (u[GL2D_AU_FLAGS] >> 12) & 7u;
            return KD_OPAQUE |
                   (slot != 0u ? kd_ext_color(slot - 1u, entry >> 12, index)
                               : (KD_PAL16(index) & 0x7fffu));
        }
    }
    if (k == KDK_BITMAP256 || k == KDK_LARGE_BITMAP) {
        const uint32_t index = t->bg[(u[GL2D_AU_BITMAP] + (uint32_t)(py * w + px)) & mask];
        return index != 0u ? KD_OPAQUE | (KD_PAL16(index) & 0x7fffu) : 0u;
    }
    { /* KDK_BITMAP_DIRECT: 15-bit colour, bit 15 its alpha; a movie's frame its own HD read */
        const uint32_t at = u[GL2D_AU_BITMAP] + (uint32_t)(py * w + px) * 2u;
        const uint32_t hd =
            t->hd != NULL
                ? ((const uint32_t *)t->bg)[u[GL2D_AU_HD_MAP_OFF] + ((at & mask) >> 5)]
                : 0u;
        uint32_t color;
        if (hd != 0u) {
            const uint32_t r =
                kd_hd_bitmap(hd, at & mask, ea_affine_sub(refx + pa * x, pa, pb, sub_x, sub_y),
                             ea_affine_sub(refy + pc * x, pc, pd, sub_x, sub_y));
            if (r != 0u) {
                return r;
            }
        }
        color = (uint32_t)(t->bg[at & mask & ~1u] | t->bg[(at & mask & ~1u) + 1u] << 8);
        return (color & 0x8000u) != 0u ? color : 0u;
    }
}
