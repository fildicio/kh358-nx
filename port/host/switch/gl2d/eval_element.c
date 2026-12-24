/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* eval_element.c — see eval_element.h. kd_element_texel's own algebra over the record
 * (the float box test, the u/v mapping, the picture early-out, the direct and indexed
 * forms), then kd_element_layer's fold (the through-weighted accumulation of the direct
 * form, the indexed form's opaque cover, the under/see-through tails) and
 * kd_element_sprites' fold (the slot rule, the half-alpha rejection, the semi mode). */

#include "eval_element.h"

#include "gfx/elements.h"
#include "gfx/frame.h"

#include <math.h>
#include <string.h>

typedef uint32_t uint;

static const uint8_t *ee_hd, *ee_palette, *ee_bgext;
static const uint32_t *ee_hd_words;

#define KD_FN static
#define KD_VOID void
#define KD_PLACE_USED()
#define KD_STACK_SEEN(color, spr)
#define KD_DESC(i) (0u) /* never asked: the stream's own records are the elements here */
#define KD_BG8(a) (0u)
#define KD_BG16(a) (0u)
#define KD_OBJ8(a) (0u)
#define KD_OBJ16(a) (0u)
#define KD_BGEXT16(a) ((uint)(ee_bgext[(a)] | ee_bgext[(a) + 1u] << 8))
#define KD_OBJEXT16(a) (0u)
#define KD_PAL16(i) ((uint)(ee_palette[2u * (i)] | ee_palette[2u * (i) + 1u] << 8))
#define KD_VRAM16(a) (0u)
#define KD_3D(x, row) (0u)
#define KD_3D_KNOWN (0)
#define KD_HD_BG(u) (0u)
#define KD_HD_OBJ(u) (0u)
#define KD_HD_FIRST(id) (ee_hd_words[(id) * 4u])
#define KD_HD_WIDTH(id) (ee_hd_words[(id) * 4u + 1u])
#define KD_HD_HEIGHT(id) (ee_hd_words[(id) * 4u + 2u])
#define KD_HD_INFO(id) (ee_hd_words[(id) * 4u + 3u])
#define KD_HD_TEXEL(i) (ee_hd_words[(i)])
#define KD_SUB_X 0.5f /* never asked: the folds pass their own sub-pixel place */
#define KD_SUB_Y 0.5f
#define KD_PIXEL 1.0f
#define KD_HD_BILINEAR 0
#define KD_HD_FAST 0
#define KD_ELEMENT(i) (0u) /* the record walks its own stream, not the desc */
#define KD_EL_TEXEL(image, i) (ee_hd_words[ee_hd_words[(image) * 4u] + (i)])
#define KD_ASFLOAT(u) ee_asfloat((u))
#define KD_LEFT_AT (0)
#define KD_LEFT_OUT_CELL(c) (0u)
#define KD_LEFT_OUT_OBJ(i) (0u)
#define KD_LOWEST_BIT(b) ((uint)__builtin_ctz(b))

static float ee_asfloat(uint u)
{
    float f;
    memcpy(&f, &u, sizeof(f));
    return f;
}

#include "gfx/compose.h"

/* ---- the bindings ------------------------------------------------------------------ */

static const gl2d_texture *ee_texture(const gl2d_state *s, uint32_t unit)
{
    const uint32_t name =
        unit < sizeof(s->texture_units) / sizeof(s->texture_units[0]) ? s->texture_units[unit] : 0u;
    return name >= 1u && name <= GL2D_MAX_TEXTURES ? &s->textures[name - 1] : NULL;
}

int gl2d_eval_element_bindings(gl2d_ctx *ctx, gl2d_element_bindings *out)
{
    const gl2d_state *s = gl2d_shadow(ctx);
    const gl2d_texture *hd = ee_texture(s, GL2D_EO_HD), *pal = ee_texture(s, GL2D_EO_PALETTE),
                       *bgext = ee_texture(s, GL2D_EO_BGEXT);
    const gl2d_vao *vao;
    const gl2d_buffer *vbo;

    if (s->program != 4u || hd == NULL || pal == NULL || bgext == NULL || s->vao == 0u) {
        return 0;
    }
    vao = &s->vaos[s->vao - 1];
    if (vao->vertex_buffer == 0u || vao->vertex_buffer > GL2D_MAX_BUFFERS) {
        return 0;
    }
    vbo = &s->buffers[vao->vertex_buffer - 1];
    if (vbo->data == NULL || vbo->bytes % (4u * GL2D_EV_WORDS * 4u) != 0u) {
        return 0;
    }
    memcpy(out->u, s->programs[3].uniforms, sizeof(out->u));
    out->hd = (const uint8_t *)hd->pixels;
    out->palette = (const uint8_t *)pal->pixels;
    out->bgext = (const uint8_t *)bgext->pixels;
    out->verts = (const uint32_t *)vbo->data;
    out->elements = vbo->bytes / (4u * GL2D_EV_WORDS * 4u);
    return 1;
}

/* ---- the element's own texel, from the record ---------------------------------------
 * kd_element_texel's algebra, the record's own words in place of the desc's. */

static uint ee_texel(const gl2d_element_bindings *t, const uint32_t *v, int x, int row,
                      float sub_x, float sub_y)
{
    const uint slot = v[GL2D_EV_SLOT];
    float ex, ey, ew, eh;
    const uint iw = v[GL2D_EV_IW], ih = v[GL2D_EV_IH];
    float fx, fy;
    uint u, vv;

    memcpy(&ex, &v[GL2D_EV_X], 4u);
    memcpy(&ey, &v[GL2D_EV_Y], 4u);
    memcpy(&ew, &v[GL2D_EV_W], 4u);
    memcpy(&eh, &v[GL2D_EV_H], 4u);
    if ((t->u[GL2D_EU_FLAGS] & KDF_SPLIT) != 0u && (slot & KES_PICTURE) != 0u) {
        return 0u; /* a one-screen picture: placed by the picture pass, never the fold's */
    }
    if ((float)x + 1.0f <= ex || (float)row + 1.0f <= ey || (float)x >= ex + ew ||
        (float)row >= ey + eh || iw == 0u || ih == 0u) {
        return 0u; /* the whole DS pixel outside the element */
    }
    fx = (float)x + sub_x;
    fy = (float)row + sub_y;
    if (fx < ex || fy < ey || fx >= ex + ew || fy >= ey + eh) {
        return 0u; /* this place inside its DS pixel falls outside */
    }
    u = (uint)((fx - ex) * (float)iw / ew);
    vv = (uint)((fy - ey) * (float)ih / eh);
    u = u < iw ? u : iw - 1u;
    vv = vv < ih ? vv : ih - 1u;
    {
        const uint texel = ee_hd_words[ee_hd_words[v[GL2D_EV_IMAGE] * 4u] + vv * iw + u];
        if ((slot & KES_DIRECT) != 0u) {
            return (texel >> 24) != 0u ? texel : 0u;
        }
        return (texel & KET_OPAQUE) != 0u ? texel : 0u;
    }
}

/* ---- the layer fold -----------------------------------------------------------------
 * kd_element_layer_walk's own algebra over the stream, the records in the desc's own
 * order (the topmost of a slot first). */

uint32_t gl2d_eval_element_layer(const gl2d_element_bindings *t, int b, int x, int row,
                                 uint32_t fx, uint32_t fy, uint32_t base)
{
    const uint32_t scale = t->u[GL2D_EU_SCALE];
    const float sub_x = ((float)fx + 0.5f) / (float)scale;
    const float sub_y = ((float)fy + 0.5f) / (float)scale;
    float r = 0.0f, g = 0.0f, bl = 0.0f, through = 1.0f;
    uint32_t e, under = 0u;

    ee_hd = t->hd;
    ee_palette = t->palette;
    ee_bgext = t->bgext;
    ee_hd_words = (const uint32_t *)t->hd;

    for (e = 0u; e < t->elements && through > 0.0f; ++e) {
        const uint32_t *v = t->verts + (size_t)e * 4u * GL2D_EV_WORDS;
        const uint slot = v[GL2D_EV_SLOT];
        uint texel;
        if ((slot & KES_SPRITES) != 0u || (slot & KES_NUMBER_MASK) != (uint)b) {
            continue;
        }
        texel = ee_texel(t, v, x, row, sub_x, sub_y);
        if (texel == 0u) {
            continue;
        }
        if ((slot & KES_DIRECT) != 0u) {
            const float a = (float)(texel >> 24) / 255.0f;
            if (a >= 1.0f && through >= 1.0f) {
                return KD_HD | (texel & 0xffffffu);
            }
            r += through * a * (float)(texel & 255u);
            g += through * a * (float)((texel >> 8) & 255u);
            bl += through * a * (float)((texel >> 16) & 255u);
            through *= 1.0f - a;
            continue;
        }
        {
            uint c = KD_OPAQUE | (KD_PAL16(texel & 0xffu) & 0x7fffu);
            if ((texel & KET_EXTENDED) != 0u) {
                const uint ext = (t->u[GL2D_EU_KIND + b] >> KDL_EXT_SLOT_SHIFT) & 7u;
                if (ext != 0u) {
                    c = KD_OPAQUE |
                        kd_ext_color(ext - 1u, (texel >> KET_EXT_PAL_SHIFT) & 15u, texel & 0xffu);
                }
            }
            if (through >= 1.0f) {
                return c;
            }
            under = c; /* an indexed texel under the direct ones: it covers the rest */
            break;
        }
    }
    if (through >= 1.0f) {
        return base;
    }
    if (under == 0u && kd_shown(base) != 0u) {
        under = base;
    }
    if (under != 0u || through <= 0.0f) {
        const uint u = under != 0u ? kd_rgb8(under) : 0u;
        r += through * (float)(u & 255u);
        g += through * (float)((u >> 8) & 255u);
        bl += through * (float)((u >> 16) & 255u);
        return KD_HD | (uint)(r + 0.5f) | ((uint)(g + 0.5f) << 8) | ((uint)(bl + 0.5f) << 16);
    }
    {
        /* nothing of the layer under them: their own colour, and how much shows through */
        const float k = 1.0f / (1.0f - through);
        const uint seen = (uint)(through * 127.0f + 0.5f);
        return KD_HD |
               (seen < 1u ? 0u : seen > 127u ? 127u : seen) << 24 |
               (uint)(r * k + 0.5f) | ((uint)(g * k + 0.5f) << 8) | ((uint)(bl * k + 0.5f) << 16);
    }
}

/* ---- the sprites fold ---------------------------------------------------------------
 * kd_element_sprites' own algebra over the stream. */

void gl2d_eval_element_sprites(const gl2d_element_bindings *t, int x, int row, uint32_t fx,
                               uint32_t fy, const uint32_t base[4], uint32_t out[4])
{
    const uint32_t scale = t->u[GL2D_EU_SCALE];
    const float sub_x = ((float)fx + 0.5f) / (float)scale;
    const float sub_y = ((float)fy + 0.5f) / (float)scale;
    uint32_t e;

    out[0] = base[0];
    out[1] = base[1];
    out[2] = base[2];
    out[3] = base[3];
    ee_hd = t->hd;
    ee_palette = t->palette;
    ee_bgext = t->bgext;
    ee_hd_words = (const uint32_t *)t->hd;

    for (e = 0u; e < t->elements; ++e) {
        const uint32_t *v = t->verts + (size_t)e * 4u * GL2D_EV_WORDS;
        const uint slot = v[GL2D_EV_SLOT];
        const uint prio = slot & KES_NUMBER_MASK;
        uint texel;
        if ((slot & KES_SPRITES) == 0u ||
            (kd_shown(base[0]) != 0u && base[1] < prio)) {
            continue; /* the sprite under it already outranks it */
        }
        texel = ee_texel(t, v, x, row, sub_x, sub_y);
        if ((slot & KES_DIRECT) != 0u && (texel >> 24) < 128u) {
            texel = 0u; /* a sprite's slot takes no part of what is under it: from half its alpha */
        }
        if (texel != 0u) {
            out[0] = (slot & KES_DIRECT) != 0u ? (KD_HD | (texel & 0xffffffu))
                                               : (KD_OPAQUE | (KD_PAL16(256u + (texel & 0xffu)) &
                                                               0x7fffu));
            out[1] = prio;
            out[2] = (slot >> KES_SEMI_SHIFT) & 1u;
            return;
        }
    }
}
