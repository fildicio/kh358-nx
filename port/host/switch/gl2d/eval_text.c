/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* eval_text.c — see eval_text.h. The fragment's algebra written against the draw's own
 * contract (render2d.h): everything the sample needs comes in through `t', nothing is read
 * from the frame description -- a gate diff can only be this code or the renderer's. */

#include "eval_text.h"

#include "gfx/frame.h"

#include <math.h>
#include <string.h>

/* ---- the shared HD sampling kernel -------------------------------------------------
 * compose.h instantiated over the DRAW's bound textures: kd_hd, kd_hd_colour, kd_ext_color
 * -- the same code the GPU's compose shader runs and the text .dksh ports verbatim. The
 * evaluator never calls the layer/pixel functions (its own algebra below stands in for
 * them); they compile against these accessors all the same. */

typedef uint32_t uint;

static const uint8_t *et_bg, *et_bgext, *et_palette, *et_left;
static const uint32_t *et_hd;

#define KD_FN static
#define KD_VOID void
#define KD_PLACE_USED()
#define KD_STACK_SEEN(color, spr)
#define KD_DESC(i) (0u) /* never asked: the evaluator's own algebra below is the layer */
#define KD_BG8(a) ((uint)et_bg[(a) & 0x7ffffu])
#define KD_BG16(a) ((uint)(et_bg[(a) & 0x7fffeu] | et_bg[((a) & 0x7fffeu) + 1u] << 8))
#define KD_OBJ8(a) (0u)
#define KD_OBJ16(a) (0u)
#define KD_BGEXT16(a) ((uint)(et_bgext[(a)] | et_bgext[(a) + 1u] << 8))
#define KD_OBJEXT16(a) (0u)
#define KD_PAL16(i) ((uint)(et_palette[2u * (i)] | et_palette[2u * (i) + 1u] << 8))
#define KD_VRAM16(a) (0u)
#define KD_3D(x, row) (0u)
#define KD_3D_KNOWN (0)
#define KD_HD_BG(u) (((const uint32_t *)et_bg)[(u)])
#define KD_HD_OBJ(u) (0u)
#define KD_HD_FIRST(id) (et_hd[(id) * 4u])
#define KD_HD_WIDTH(id) (et_hd[(id) * 4u + 1u])
#define KD_HD_HEIGHT(id) (et_hd[(id) * 4u + 2u])
#define KD_HD_INFO(id) (et_hd[(id) * 4u + 3u])
#define KD_HD_TEXEL(i) (et_hd[(i)])
#define KD_SUB_X 0.5f /* never asked: the evaluator passes its own sub-pixel place to kd_hd */
#define KD_SUB_Y 0.5f
#define KD_PIXEL 1.0f
#define KD_HD_BILINEAR 0
#define KD_HD_FAST 0
#define KD_ELEMENT(i) (0u)
#define KD_EL_TEXEL(image, i) (0u)
#define KD_ASFLOAT(u) et_asfloat((u))
#define KD_LEFT_AT (0)
#define KD_LEFT_OUT_CELL(c) (0u)
#define KD_LEFT_OUT_OBJ(i) (0u)
#define KD_LOWEST_BIT(b) ((uint)__builtin_ctz(b))

static float et_asfloat(uint u)
{
    float f;
    memcpy(&f, &u, sizeof(f));
    return f;
}

#include "gfx/compose.h"

/* ---- the bindings ------------------------------------------------------------------ */

static const gl2d_texture *et_texture(const gl2d_state *s, uint32_t unit)
{
    const uint32_t name =
        unit < sizeof(s->texture_units) / sizeof(s->texture_units[0]) ? s->texture_units[unit] : 0u;
    return name >= 1u && name <= GL2D_MAX_TEXTURES ? &s->textures[name - 1] : NULL;
}

int gl2d_eval_text_bindings(gl2d_ctx *ctx, gl2d_text_bindings *out)
{
    const gl2d_state *s = gl2d_shadow(ctx);
    const gl2d_texture *bg = et_texture(s, GL2D_TT_BG), *bgext = et_texture(s, GL2D_TT_BGEXT),
                       *pal = et_texture(s, GL2D_TT_PALETTE), *hd = et_texture(s, GL2D_TT_HD),
                       *left = et_texture(s, GL2D_TT_LEFT);

    if (s->program != 1u || bg == NULL || bgext == NULL || pal == NULL || left == NULL) {
        return 0; /* the text program is not bound with its textures */
    }
    memcpy(out->u, s->programs[0].uniforms, sizeof(out->u));
    out->bg = (const uint8_t *)bg->pixels;
    out->bgext = (const uint8_t *)bgext->pixels;
    out->palette = (const uint8_t *)pal->pixels;
    out->hd = hd != NULL && hd->pixels != NULL ? (const uint8_t *)hd->pixels : NULL;
    out->left = (const uint8_t *)left->pixels;
    return 1;
}

/* ---- the fragment -------------------------------------------------------------------
 * The DS dot (x, row) with the output pixel's place (fx, fy) inside it, as the quad's
 * interpolated uv gives it: the compose's own (x + (fx + 0.5) / N, row + (fy + 0.5) / N). */

uint32_t gl2d_eval_text_sample(const gl2d_text_bindings *t, int x, int row, uint32_t fx,
                               uint32_t fy)
{
    const uint32_t *u = t->u;
    const uint32_t scale = u[GL2D_TU_SCALE];
    const uint32_t mask = u[GL2D_TU_BG_MASK];
    const float sub_x = ((float)fx + 0.5f) / (float)scale;
    const float sub_y = ((float)fy + 0.5f) / (float)scale;
    uint32_t y, sx, entry, at, index, hd;

    /* the shared kernel reads the bound textures through its own accessors */
    et_bg = t->bg;
    et_bgext = t->bgext;
    et_palette = t->palette;
    et_left = t->left;
    et_hd = (const uint32_t *)t->hd;

    /* the mosaic: the DS dot snapped to its block, before the map is read */
    if ((u[GL2D_TU_FLAGS] & 0x80000000u) != 0u) {
        const uint32_t mw = (u[GL2D_TU_FLAGS] >> 16) & 31u, mh = (u[GL2D_TU_FLAGS] >> 24) & 31u;
        if (mw != 0u) {
            x -= x % (int)mw;
        }
        if (mh != 0u) {
            row -= row % (int)mh;
        }
    }
    /* the scroll, wrapped to the map's own size */
    y = ((uint32_t)row + u[GL2D_TU_VOFS]) & (u[GL2D_TU_HEIGHT] - 1u);
    sx = ((uint32_t)x + u[GL2D_TU_HOFS]) & (u[GL2D_TU_WIDTH] - 1u);
    /* the cells an element stands for: the layer shows nothing there, and kd_text says so
     * BEFORE it uses the HD word or the tile (a replaced tile under an element is still
     * left out -- the dump000 b3 sweep caught this evaluator returning the HD colour at
     * the sub-places its sample was non-zero, 1 Dec). A bit of the bound left-out words:
     * word cell >> 5, its bit cell & 31 -- the words' own bytes here */
    {
        const uint32_t cell = u[GL2D_TU_CELLS_BASE] + (y >> 3) * 64u + (sx >> 3);
        if ((t->left[(cell >> 5) * 4u + ((cell & 31u) >> 3)] >> (cell & 7u)) & 1u) {
            return 0u;
        }
    }
    /* the map's 256x256 blocks: across first, then down; the entry, the tile, the flips */
    {
        const uint32_t screen = u[GL2D_TU_MAP] +
                                (y >> 8) * (u[GL2D_TU_WIDTH] > 256u ? 2u : 1u) * 0x800u +
                                ((y >> 3) & 31u) * 64u;
        const uint32_t ea = (screen + (sx >> 8) * 0x800u + ((sx >> 3) & 31u) * 2u) & mask & ~1u;
        entry = (uint32_t)(t->bg[ea] | t->bg[ea + 1u] << 8);
    }
    {
        const uint32_t tile = entry & 0x3ffu;
        const uint32_t px = (entry & 0x400u) ? 7u - (sx & 7u) : (sx & 7u);
        const uint32_t py = (entry & 0x800u) ? 7u - (y & 7u) : (y & 7u);
        const uint32_t stride = (u[GL2D_TU_FLAGS] & 1u) != 0u ? 64u : 32u;

        at = u[GL2D_TU_CHARS] + tile * stride;
        hd = t->hd != NULL
                 ? ((const uint32_t *)t->bg)[u[GL2D_TU_HD_MAP_OFF] + ((at & mask) >> 5)]
                 : 0u;
        /* the tile's own texel, at the flipped place (px, py), HD read at the sub-pixel */
        if (hd != 0u) {
            const float fu = (entry & 0x400u) != 0u ? 1.0f - sub_x : sub_x;
            const float fv = (entry & 0x800u) != 0u ? 1.0f - sub_y : sub_y;
            const uint32_t r = kd_hd(hd, (float)px + fu, (float)py + fv, 1.0f / (float)scale,
                                    1.0f / (float)scale);
            if ((r & KD_HD) != 0u) {
                return r;
            }
            index = r & 0xffu;
        } else if ((u[GL2D_TU_FLAGS] & 1u) != 0u) {
            index = t->bg[(at + py * 8u + px) & mask];
        } else {
            const uint32_t pair = t->bg[(at + py * 4u + px / 2u) & mask];
            index = (px & 1u) != 0u ? pair >> 4 : pair & 15u;
        }
    }
    if (index == 0u) {
        return 0u;
    }
    /* the palette: 256 colours read straight, 16 by the entry's own bank; the extended
     * slot by the entry's bank into the engine's own extension area */
    if ((u[GL2D_TU_FLAGS] & 1u) != 0u) {
        const uint32_t slot = (u[GL2D_TU_FLAGS] >> 8) & 7u;
        return KD_OPAQUE | (slot != 0u ? kd_ext_color(slot - 1u, entry >> 12, index)
                                       : (KD_PAL16(index) & 0x7fffu));
    }
    return KD_OPAQUE | (KD_PAL16((entry >> 12) * 16u + (index & 15u)) & 0x7fffu);
}
