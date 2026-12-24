/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* eval_sprite.c — see eval_sprite.h. kd_sprites' algebra over the drawn quads' own
 * records: the box test with its byte-wrapped row, the double-size affine's rotation (its
 * rejected outside pixels), the plain flips' dot-grid mirror, kd_sprite_texel's tile
 * mapping, and the selection rule (the lowest priority value wins, ties to the first in
 * OAM order, the mode-2 window sprites marking and nothing else). */

#include "eval_sprite.h"

#include "gfx/frame.h"

#include <math.h>
#include <string.h>

/* ---- the shared HD sampling kernel ------------------------------------------------- */

typedef uint32_t uint;

static const uint8_t *es_obj, *es_objext, *es_palette;
static const uint32_t *es_hd;

#define KD_FN static
#define KD_VOID void
#define KD_PLACE_USED()
#define KD_STACK_SEEN(color, spr)
#define KD_DESC(i) (0u) /* never asked: the stream's own records are the sprites here */
#define KD_BG8(a) (0u)
#define KD_BG16(a) (0u)
#define KD_OBJ8(a) ((uint)es_obj[(a) & 0x3ffffu])
#define KD_OBJ16(a) ((uint)(es_obj[(a) & 0x3fffeu] | es_obj[((a) & 0x3fffeu) + 1u] << 8))
#define KD_BGEXT16(a) (0u)
#define KD_OBJEXT16(a) ((uint)(es_objext[(a)] | es_objext[(a) + 1u] << 8))
#define KD_PAL16(i) ((uint)(es_palette[2u * (i)] | es_palette[2u * (i) + 1u] << 8))
#define KD_VRAM16(a) (0u)
#define KD_3D(x, row) (0u)
#define KD_3D_KNOWN (0)
#define KD_HD_BG(u) (0u)
#define KD_HD_OBJ(u) (((const uint32_t *)es_obj)[(u)])
#define KD_HD_FIRST(id) (es_hd[(id) * 4u])
#define KD_HD_WIDTH(id) (es_hd[(id) * 4u + 1u])
#define KD_HD_HEIGHT(id) (es_hd[(id) * 4u + 2u])
#define KD_HD_INFO(id) (es_hd[(id) * 4u + 3u])
#define KD_HD_TEXEL(i) (es_hd[(i)])
#define KD_SUB_X 0.5f /* never asked: the sample passes its own sub-pixel place */
#define KD_SUB_Y 0.5f
#define KD_PIXEL 1.0f
#define KD_HD_BILINEAR 0
#define KD_HD_FAST 0
#define KD_ELEMENT(i) (0u)
#define KD_EL_TEXEL(image, i) (0u)
#define KD_ASFLOAT(u) es_asfloat((u))
#define KD_LEFT_AT (0)
#define KD_LEFT_OUT_CELL(c) (0u)
#define KD_LEFT_OUT_OBJ(i) (0u)
#define KD_LOWEST_BIT(b) ((uint)__builtin_ctz(b))

static float es_asfloat(uint u)
{
    float f;
    memcpy(&f, &u, sizeof(f));
    return f;
}

#include "gfx/compose.h"

/* ---- the bindings ------------------------------------------------------------------ */

static const gl2d_texture *es_texture(const gl2d_state *s, uint32_t unit)
{
    const uint32_t name =
        unit < sizeof(s->texture_units) / sizeof(s->texture_units[0]) ? s->texture_units[unit] : 0u;
    return name >= 1u && name <= GL2D_MAX_TEXTURES ? &s->textures[name - 1] : NULL;
}

int gl2d_eval_sprite_bindings(gl2d_ctx *ctx, gl2d_sprite_bindings *out)
{
    const gl2d_state *s = gl2d_shadow(ctx);
    const gl2d_texture *obj = es_texture(s, GL2D_SO_OBJ), *objext = es_texture(s, GL2D_SO_OBJEXT),
                       *pal = es_texture(s, GL2D_SO_PALETTE), *hd = es_texture(s, GL2D_SO_HD);
    const gl2d_vao *vao;
    const gl2d_buffer *vbo;

    if (s->program != 3u || obj == NULL || objext == NULL || pal == NULL || s->vao == 0u) {
        return 0; /* the sprite program is not bound with its stream */
    }
    vao = &s->vaos[s->vao - 1];
    if (vao->vertex_buffer == 0u || vao->vertex_buffer > GL2D_MAX_BUFFERS) {
        return 0;
    }
    vbo = &s->buffers[vao->vertex_buffer - 1];
    if (vbo->data == NULL || vbo->bytes % (4u * GL2D_SV_WORDS * 4u) != 0u) {
        return 0;
    }
    memcpy(out->u, s->programs[2].uniforms, sizeof(out->u));
    out->obj = (const uint8_t *)obj->pixels;
    out->objext = (const uint8_t *)objext->pixels;
    out->palette = (const uint8_t *)pal->pixels;
    out->hd = hd != NULL && hd->pixels != NULL ? (const uint8_t *)hd->pixels : NULL;
    out->verts = (const uint32_t *)vbo->data;
    out->sprites = vbo->bytes / (4u * GL2D_SV_WORDS * 4u);
    return 1;
}

/* ---- the fragment -------------------------------------------------------------------
 * The record's own words (the vertex stream's), not the desc: what the draw bound is what
 * this reads. The constants ride every one of the sprite's four vertices; vertex 0's do. */

static int es_s16(uint v)
{
    return (int)((v & 0xffffu) ^ 0x8000u) - 0x8000;
}

static float es_affine_sub(int at, int along_x, int along_y, float sub_x, float sub_y)
{
    const float f = ((float)at + (float)along_x * sub_x + (float)along_y * sub_y) / 256.0f;
    return f - (float)floor(f);
}

static float es_affine_reach(int along_x, int along_y, float pixel)
{
    return (float)((along_x < 0 ? -along_x : along_x) +
                   (along_y < 0 ? -along_y : along_y)) / 256.0f * pixel;
}

/* kd_sprite_texel's own algebra, from the bindings: the tile mapping (1D steps, 2D blocks),
 * the bitmap mode's addresses, the 4/8-bit texels, the palette banks and the extended one,
 * the HD read through the shared kernel. */
static uint es_sprite_texel(const gl2d_sprite_bindings *t, uint flags, uint tile_word, uint w,
                            uint tx, uint ty, float fu, float fv, float ru, float rv)
{
    const uint obj = t->u[GL2D_SU_OBJ];
    const uint mask = t->u[GL2D_SU_OBJ_MASK];
    const uint mode = (flags >> KDS_MODE_SHIFT) & 3u;
    const uint tile = tile_word & 0x3ffu;
    const uint pal = (tile_word >> 12) & 15u;
    uint address, hd;

    if (mode == 3u) {
        uint color;
        if (obj & KDO_BITMAP_1D) {
            address = tile * ((obj & KDO_BITMAP_STEP256) ? 256u : 128u) + (ty * w + tx) * 2u;
        } else {
            const uint bmask = (obj & KDO_BITMAP_WIDE) ? 0x1fu : 0x0fu;
            const uint width = (obj & KDO_BITMAP_WIDE) ? 256u : 128u;
            address = (tile & bmask) * 0x10u + (tile & ~bmask) * 0x80u + (ty * width + tx) * 2u;
        }
        hd = t->hd != NULL
                 ? ((const uint32_t *)t->obj)[t->u[GL2D_SU_HD_MAP_OFF] + ((address & mask) >> 5)]
                 : 0u;
        if (hd != 0u) {
            /* a movie's frame: the port's own picture of it */
            const uint r = kd_hd_bitmap(hd, address & mask, fu, fv);
            if (r != 0u) {
                return r;
            }
        }
        color = (uint32_t)(t->obj[address & mask] | t->obj[(address & mask) + 1u] << 8);
        return (color & 0x8000u) != 0u ? color : 0u;
    }
    if (flags & KDS_256COLOURS) {
        uint index;
        if (obj & KDO_TILE_1D) {
            address = tile * (32u << ((obj >> KDO_TILE_STEP_SHIFT) & 3u)) +
                      ((ty >> 3) * (w >> 3) + (tx >> 3)) * 64u;
        } else {
            address = (tile & ~1u) * 32u + (ty >> 3) * 1024u + (tx >> 3) * 64u;
        }
        hd = t->hd != NULL
                 ? ((const uint32_t *)t->obj)[t->u[GL2D_SU_HD_MAP_OFF] + ((address & mask) >> 5)]
                 : 0u;
        if (hd != 0u) {
            const uint r = kd_hd(hd, (float)(tx & 7u) + fu, (float)(ty & 7u) + fv, ru, rv);
            if ((r & KD_HD) != 0u) {
                return r;
            }
            index = r & 0xffu;
        } else {
            index = t->obj[(address & mask) + (ty & 7u) * 8u + (tx & 7u)];
        }
        if (index == 0u) {
            return 0u;
        }
        if (obj & KDO_OBJ_EXT_PAL) {
            return KD_OPAQUE |
                   (((uint32_t)(t->objext[(pal * 512u + index * 2u) & 0x1ffeu] |
                                 t->objext[((pal * 512u + index * 2u) & 0x1ffeu) + 1u] << 8)) &
                    0x7fffu);
        }
        return KD_OPAQUE | ((uint32_t)(t->palette[2u * (256u + index)] |
                                       t->palette[2u * (256u + index) + 1u] << 8) &
                             0x7fffu);
    } else {
        uint pair, index;
        if (obj & KDO_TILE_1D) {
            address = tile * (32u << ((obj >> KDO_TILE_STEP_SHIFT) & 3u)) +
                      ((ty >> 3) * (w >> 3) + (tx >> 3)) * 32u;
        } else {
            address = tile * 32u + (ty >> 3) * 1024u + (tx >> 3) * 32u;
        }
        hd = t->hd != NULL
                 ? ((const uint32_t *)t->obj)[t->u[GL2D_SU_HD_MAP_OFF] + ((address & mask) >> 5)]
                 : 0u;
        if (hd != 0u) {
            const uint r = kd_hd(hd, (float)(tx & 7u) + fu, (float)(ty & 7u) + fv, ru, rv);
            if ((r & KD_HD) != 0u) {
                return r;
            }
            index = r & 15u;
        } else {
            pair = t->obj[(address & mask) + (ty & 7u) * 4u + (tx & 7u) / 2u];
            index = (tx & 1u) != 0u ? pair >> 4 : pair & 15u;
        }
        if (index == 0u) {
            return 0u;
        }
        return KD_OPAQUE |
               ((uint32_t)(t->palette[2u * (256u + pal * 16u + index)] |
                           t->palette[2u * (256u + pal * 16u + index) + 1u] << 8) &
                0x7fffu);
    }
}

/* The sprite program's fragment for quad `s` at the DS dot (x, row), its output place's (sub_x, sub_y): the texel
 * colour, 0 where the raster would not cover the dot or the texel is clear (the fragment discards). */
static uint32_t es_quad(const gl2d_sprite_bindings *t, uint32_t s, int x, int row, float sub_x, float sub_y,
                        float pixel, uint32_t *flags_out)
{
    const uint32_t *v = t->verts + (size_t)s * 4u * GL2D_SV_WORDS;
    const int x_s = (int32_t)v[GL2D_SV_X];
    const uint32_t y = v[GL2D_SV_Y], bw = v[GL2D_SV_BW], bh = v[GL2D_SV_BH];
    const uint32_t w = v[GL2D_SV_W], h = v[GL2D_SV_H], flags = v[GL2D_SV_FLAGS];
    const uint32_t dy = ((uint32_t)row - y) & 0xffu;
    const int dx = x - x_s;
    uint32_t tx, ty;
    float fu, fv, ru = pixel, rv = pixel;

    *flags_out = flags;
    if (dy >= bh || dx < 0 || dx >= (int)bw) {
        return 0u; /* not this quad's: the raster would have clipped it away */
    }
    if ((flags & KDS_AFFINE) != 0u) {
        const uint32_t papb = v[GL2D_SV_PAPB], pcpd = v[GL2D_SV_PCPD];
        const int pa = es_s16(papb), pb = es_s16(papb >> 16), pc = es_s16(pcpd), pd = es_s16(pcpd >> 16);
        const int rx = dx - (int)(bw / 2u), ry = (int)dy - (int)(bh / 2u);
        const int ax = ((pa * rx + pb * ry) >> 8) + (int)(w / 2u);
        const int ay = ((pc * rx + pd * ry) >> 8) + (int)(h / 2u);
        if (ax < 0 || ax >= (int)w || ay < 0 || ay >= (int)h) {
            return 0u;
        }
        tx = (uint32_t)ax;
        ty = (uint32_t)ay;
        fu = es_affine_sub(pa * rx + pb * ry, pa, pb, sub_x, sub_y);
        fv = es_affine_sub(pc * rx + pd * ry, pc, pd, sub_x, sub_y);
        ru = es_affine_reach(pa, pb, pixel);
        rv = es_affine_reach(pc, pd, pixel);
    } else {
        tx = (flags & KDS_HFLIP) != 0u ? w - 1u - (uint32_t)dx : (uint32_t)dx;
        ty = (flags & KDS_VFLIP) != 0u ? h - 1u - dy : dy;
        fu = (flags & KDS_HFLIP) != 0u ? 1.0f - sub_x : sub_x;
        fv = (flags & KDS_VFLIP) != 0u ? 1.0f - sub_y : sub_y;
    }
    return es_sprite_texel(t, flags, v[GL2D_SV_TILE], w, tx, ty, fu, fv, ru, rv);
}

static void es_bind(const gl2d_sprite_bindings *t)
{
    es_obj = t->obj;
    es_objext = t->objext;
    es_palette = t->palette;
    es_hd = (const uint32_t *)t->hd;
}

void gl2d_eval_sprite_sample(const gl2d_sprite_bindings *t, int x, int row, uint32_t fx,
                             uint32_t fy, uint32_t out[4])
{
    const uint32_t scale = t->u[GL2D_SU_SCALE];
    const float sub_x = ((float)fx + 0.5f) / (float)scale;
    const float sub_y = ((float)fy + 0.5f) / (float)scale;
    const float pixel = 1.0f / (float)scale;
    uint32_t s;

    out[0] = 0u;
    out[1] = 0u;
    out[2] = 0u;
    out[3] = 0u;
    es_bind(t);

    for (s = 0; s < t->sprites; ++s) {
        uint32_t flags, mode, prio;
        const uint32_t color = es_quad(t, s, x, row, sub_x, sub_y, pixel, &flags);
        if (color == 0u) {
            continue;
        }
        mode = (flags >> KDS_MODE_SHIFT) & 3u;
        if (mode == 2u) {
            out[3] = 1u; /* the sprite window's own sprite: it marks, it never shows */
            continue;
        }
        prio = (flags >> KDS_PRIO_SHIFT) & 3u;
        /* the lowest priority value wins; on a tie, the first sprite in OAM order -- the
         * stream is in OAM order, so a later equal-priority sprite does not replace */
        if (kd_shown(out[0]) == 0u || prio < out[1]) {
            out[0] = color;
            out[1] = prio;
            out[2] = mode;
        }
    }
}

/* D24 unorm, as the depth target stores it: round(d x (2^24 - 1)) */
static uint32_t es_d24(float d)
{
    return (uint32_t)(d * 16777215.0f + 0.5f);
}

void gl2d_eval_sprite_raster(const gl2d_sprite_bindings *t, int x, int row, uint32_t fx, uint32_t fy,
                             uint32_t out[4], uint32_t *unshown)
{
    const uint32_t scale = t->u[GL2D_SU_SCALE];
    const float sub_x = ((float)fx + 0.5f) / (float)scale;
    const float sub_y = ((float)fy + 0.5f) / (float)scale;
    const float pixel = 1.0f / (float)scale;
    uint32_t depth = es_d24(1.0f); /* the clear */
    uint32_t s;

    out[0] = 0u; /* the colour target's clear */
    out[1] = 0u; /* its prio and mode channels */
    out[2] = 0u;
    out[3] = 0u; /* the window target's clear */
    es_bind(t);

    /* the draw: one quad a sprite, in the stream's (OAM) order */
    for (s = 0; s < t->sprites && s < GL2D_SPRITE_DEPTH_SLOTS; ++s) {
        uint32_t flags, mode, prio, d;
        const uint32_t color = es_quad(t, s, x, row, sub_x, sub_y, pixel, &flags);
        if (color == 0u) {
            continue; /* discard */
        }
        mode = (flags >> KDS_MODE_SHIFT) & 3u;
        if (mode == 2u) {
            out[3] = 1u; /* the window draw: its own target, no depth */
            continue;
        }
        if (kd_shown(color) == 0u && unshown != NULL) {
            ++*unshown; /* the walk lets ANY later sprite replace such a colour; LESS cannot */
        }
        prio = (flags >> KDS_PRIO_SHIFT) & 3u;
        d = es_d24(gl2d_sprite_depth(prio, s));
        if (d < depth) { /* DkCompareOp_Less, depth writes on */
            depth = d;
            out[0] = color;
            out[1] = prio;
            out[2] = mode;
        }
    }
}
