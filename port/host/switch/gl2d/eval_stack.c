/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* eval_stack.c — see eval_stack.h. The assembly is compose.h's own code, instantiated
 * against the emitted stack state (KD_DESC the bound desc words, KD_3D the bound 3D image
 * through the compose's read-once, KD_VRAM16 the bound bank); the per-thing samples come
 * from the frame's snapshots of the proven models, never from the emulator's own walks. */

#include "eval_stack.h"

#include "gfx/elements.h"
#include "gfx/frame.h"

#include <math.h>
#include <string.h>

typedef uint32_t uint;

static const uint32_t *ex_desc;
static const uint32_t *ex_layer3d;
static const uint8_t *ex_vram;
static uint32_t ex_source3d, ex_scale;
static uint ex_fx, ex_fy;
static uint ex_3d_x, ex_3d_value; /* the one 3D read the pixel makes (read3d_once) */
static int ex_3d_row;

/* The frame's snapshots, for the per-thing sample calls. */
static const gl2d_stack_frame *ex_frame;

#define KD_FN static
#define KD_VOID void
#define KD_PLACE_USED()
#define KD_STACK_SEEN(color, spr)
#define KD_DESC(i) (ex_desc[(i)])
#define KD_BG8(a) (0u) /* the assembly never walks the memories: the samples already are */
#define KD_BG16(a) (0u)
#define KD_OBJ8(a) (0u)
#define KD_OBJ16(a) (0u)
#define KD_BGEXT16(a) (0u)
#define KD_OBJEXT16(a) (0u)
#define KD_PAL16(i) (0u)
#define KD_VRAM16(a) ((uint)(ex_vram != NULL ? (ex_vram[(a)] | ex_vram[(a) + 1u] << 8) : 0u))
#define KD_3D(x, row) ((uint)(x) == ex_3d_x && (row) == ex_3d_row ? ex_3d_value : 0u)
#define KD_3D_KNOWN (ex_source3d != 0u)
#define KD_HD_BG(u) (0u)
#define KD_HD_OBJ(u) (0u)
#define KD_HD_FIRST(id) (0u)
#define KD_HD_WIDTH(id) (0u)
#define KD_HD_HEIGHT(id) (0u)
#define KD_HD_INFO(id) (0u)
#define KD_HD_TEXEL(i) (0u)
#define KD_SUB_X (((float)ex_fx + 0.5f) / (float)ex_scale)
#define KD_SUB_Y (((float)ex_fy + 0.5f) / (float)ex_scale)
#define KD_PIXEL (1.0f / (float)ex_scale)
#define KD_HD_BILINEAR 0
#define KD_HD_FAST 0
#define KD_ELEMENT(i) (0u)
#define KD_EL_TEXEL(image, i) (0u)
#define KD_ASFLOAT(u) ex_asfloat((u))
#define KD_LEFT_AT (0)
#define KD_LEFT_OUT_CELL(c) (0u)
#define KD_LEFT_OUT_OBJ(i) (0u)
#define KD_LOWEST_BIT(b) ((uint)__builtin_ctz(b))

static float ex_asfloat(uint u)
{
    float f;
    memcpy(&f, &u, sizeof(f));
    return f;
}

#include "gfx/compose.h"

/* compose2d.hlsl's read3d_once: the one 3D read the pixel makes, its column and value
 * kept for every KD_3D the assembly asks for. */
static void ex_read3d_once(int x, int row)
{
    uint column;
    int inside;
    if (ex_desc[KD_WIDE] != 0u) {
        const uint hofs = ex_desc[KD_HOFS3D];
        const int target = x + (hofs < 256u ? (int)hofs : (int)hofs - 512);
        column = (uint)target;
        inside = target >= 0 && target < 256 + 2 * (int)ex_desc[KD_WIDE];
    } else {
        column = ((uint)x + ex_desc[KD_HOFS3D]) & 511u;
        inside = column < 256u;
    }
    ex_3d_x = column;
    ex_3d_row = row;
    ex_3d_value = inside && ex_source3d != 0u && ex_layer3d != NULL
                      ? ex_layer3d[row * 256 + (int)column]
                      : 0u;
}

/* The layer's own colour, from the frame's snapshots (never the emulator's walk): the 3D
 * layer's path is the compose's own (it reads only the one cached 3D value). */
static uint ex_layer_color(int b, int x, int row)
{
    const uint base = KD_LAYERS + (uint)b * KD_LAYER_WORDS;
    const uint kind = ex_desc[base + KDL_KIND];
    const uint k = kind & 0xffu;
    if (k == KDK_NONE) {
        return 0u;
    }
    if (k == KDK_3D) {
        const uint sx = ((uint)x + ex_desc[KD_HOFS3D]) & 511u;
        uint p;
        if (sx >= 256u) {
            return 0u;
        }
        p = KD_3D(sx, row);
        if (((p >> 24) & 31u) == 0u) {
            return 0u;
        }
        return KD_OPAQUE | ((p >> 1) & 31u) | (((p >> 9) & 31u) << 5) | (((p >> 17) & 31u) << 10);
    }
    if (k == KDK_TEXT) {
        return ex_frame->kind_texts[b] ? gl2d_eval_text_sample(&ex_frame->text[b], x, row,
                                                               ex_fx, ex_fy)
                                       : 0u; /* no snapshot: the draw never made */
    }
    return ex_frame->kind_affines[b] ? gl2d_eval_affine_sample(&ex_frame->affine[b], x, row,
                                                              ex_fx, ex_fy)
                                     : 0u;
}

uint32_t gl2d_eval_stack_pixel(const gl2d_stack_frame *f, int x, int row, uint32_t fx,
                               uint32_t fy)
{
    const uint32_t flags = f->desc[KD_FLAGS];
    const uint32_t display = flags & KDF_DISPLAY_MASK;
    const uint32_t fine = flags & KDF_FINE;
    uint32_t result;

    ex_desc = f->desc;
    ex_layer3d = f->layer3d;
    ex_vram = f->vram;
    ex_source3d = f->source3d;
    ex_scale = f->scale;
    ex_fx = fx;
    ex_fy = fy;
    ex_frame = f;

    if (display == 0u || (display == 1u && (flags & KDF_FORCED_BLANK))) {
        if ((flags & KDF_SPLIT) != 0u) {
            return 0x01ffffffu; /* white, shown, with nothing of the 3D */
        }
        return fine != 0u ? 0xffffffu : 0x3f3f3fu; /* white */
    }
    if (display == 2u) {
        result = KD_VRAM16((uint)(row * 256 + x) * 2u) & 0x7fffu;
        if ((flags & KDF_SPLIT) != 0u) {
            return kd_fine(result) | 0x01000000u;
        }
        if (fine != 0u) {
            result = kd_fine(result);
        }
        /* the bank's display carries the master brightness like the composed one */
        return fine != 0u ? kd_bright8(result, ex_desc[KD_MASTER])
                         : kd_bright(result, ex_desc[KD_MASTER]);
    }
    if (display == 3u) {
        if ((flags & KDF_SPLIT) != 0u) {
            return 0x01000000u;
        }
        return fine != 0u ? kd_bright8(0u, ex_desc[KD_MASTER])
                         : kd_bright(0u, ex_desc[KD_MASTER]); /* the main memory display mode:
                                                                not modelled, black -- and
                                                                still the brightness */
    }
    {
        /* the frame's own things, from the snapshots: the layers, the sprites, the folds */
        uint32_t color[4];
        uint32_t spr4[4];
        KdSprite spr;
        uint32_t alpha3d, fine3d, under[4];
        KdSprite spr_under;
        float t = 1.0f;
        uint32_t mask;
        int through, b;

        ex_read3d_once(x, row);
        for (b = 0; b < 4; ++b) {
            color[b] = (flags & (1u << (KDF_BG_ON_SHIFT + (uint)b))) ? ex_layer_color(b, x, row)
                                                                     : 0u;
        }
        if ((flags & KDF_OBJ_ON) != 0u) {
            if (!f->has_sprites) {
                spr4[0] = spr4[1] = spr4[2] = spr4[3] = 0u;
            } else {
                gl2d_eval_sprite_sample(&f->sprites, x, row, fx, fy, spr4);
            }
        } else {
            spr4[0] = spr4[1] = spr4[2] = spr4[3] = 0u;
        }
        if (f->has_elements && f->desc[KD_ELEMENTS] != 0u) {
            for (b = 0; b < 4; ++b) {
                if ((flags & (1u << (KDF_BG_ON_SHIFT + (uint)b))) != 0u) {
                    color[b] = gl2d_eval_element_layer(&f->elements, b, x, row, fx, fy, color[b]);
                }
            }
            if ((flags & KDF_OBJ_ON) != 0u) {
                uint32_t folded[4];
                gl2d_eval_element_sprites(&f->elements, x, row, fx, fy, spr4, folded);
                memcpy(spr4, folded, sizeof(folded));
            }
        }
        spr.color = spr4[0];
        spr.prio = spr4[1];
        spr.mode = spr4[2];
        spr.window = spr4[3];

        mask = kd_mask(x, row, spr.window);
        through = kd_through(color, spr, mask);
        alpha3d = (flags & KDF_BG0_IS_3D) != 0u ? kd_alpha3d(x, row) : 31u;
        fine3d = fine != 0u && (flags & KDF_BG0_IS_3D) != 0u ? kd_fine3d(x, row) : 0u;
        for (b = 0; b < 4; ++b) {
            under[b] = color[b];
        }
        spr_under = spr;
        if (through >= 0) {
            if (through == (int)KD_LAYER_SPRITE) {
                t = kd_through_alpha(spr.color);
                spr_under.color = 0u;
            } else {
                t = kd_through_alpha(color[through]);
                under[through] = 0u;
            }
        }
        if ((flags & KDF_SPLIT) != 0u) {
            uint32_t with[4];
            for (b = 0; b < 4; ++b) {
                with[b] = color[b];
            }
            result = kd_split(with, spr, mask, x, row);
            return through >= 0 ? kd_mix_split(result, kd_split(under, spr_under, mask, x, row), t)
                                : result;
        }
        result = kd_compose(color, spr, mask, alpha3d, fine3d);
        if (through >= 0) {
            const uint32_t below = kd_compose(under, spr_under, mask, alpha3d, fine3d);
            result = fine != 0u ? kd_mix8(result, below, t) : kd_mix5(result, below, t);
        }
    }
    return fine != 0u ? kd_bright8(result, ex_desc[KD_MASTER]) : kd_bright(result, ex_desc[KD_MASTER]);
}
