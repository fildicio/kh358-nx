/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* compose_host.c — see compose_host.h. Line-for-line with compose2d.hlsl's PASS_EACH: every
 * accessor below mirrors the shader's own macro (the line numbers in the comments), so a
 * Gate 0 diff is a diff of the two machines, not of two readings of the algebra. */

#include "compose_host.h"

#include "gfx/frame.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* The types compose.h asks its includer for (compose_cpu.c's own contract). */
typedef uint32_t uint;
#define KD_FN static
#define KD_VOID void

/* Each frame's own: the harness composes one engine at a time, single-threaded. */
static const uint32_t *ch_desc;
static const uint8_t *ch_bg, *ch_obj, *ch_bgext, *ch_objext, *ch_vram;
static const uint32_t *ch_hd, *ch_layer3d;
static uint32_t ch_scale, ch_source3d, ch_part;
static uint ch_fx, ch_fy; /* the output pixel's place inside its DS pixel */
static uint ch_3d_x; /* the 3D read once before the composition (read3d_once) */
static int ch_3d_row;
static uint ch_3d_value;

/* compose2d.hlsl's read3d_once (289-299): the column kd_layer/kd_alpha3d/kd_fine3d/kd_moved3d
 * ask for, read before the composition asks; 0 outside the 3D's columns. */
static void ch_read3d_once(int x, int row)
{
    uint column;
    int inside;
    if (ch_desc[KD_WIDE] != 0u) {
        const uint hofs = ch_desc[KD_HOFS3D];
        const int target = x + (hofs < 256u ? (int)hofs : (int)hofs - 512);
        column = (uint)target;
        inside = target >= 0 && target < 256 + 2 * (int)ch_desc[KD_WIDE];
    } else {
        column = ((uint)x + ch_desc[KD_HOFS3D]) & 511u;
        inside = column < 256u;
    }
    ch_3d_x = column;
    ch_3d_row = row;
    ch_3d_value = inside && ch_source3d != 0u && ch_layer3d != NULL
                      ? ch_layer3d[row * 256 + (int)column]
                      : 0u;
}

/* compose2d.hlsl's layer3d_at (120-124): the value read3d_once read, the only place the
 * composition asks for -- and its g_3d_used side effect, which cs_main's dot verdict reads
 * (KD_3D_USED_MARK: the proofs' window into it, empty everywhere else). */
#ifndef KD_3D_USED_MARK
#define KD_3D_USED_MARK() ((void)0)
#endif
#define KD_3D(x, row) (KD_3D_USED_MARK(), (uint)(x) == ch_3d_x && (row) == ch_3d_row ? ch_3d_value : 0u)
#define KD_3D_KNOWN (ch_source3d != 0u)

/* The memories, exactly as the shader's macros read them (121-159). */
#define KD_DESC(i) (ch_desc[(i)])
#define KD_BG8(a) ((uint)ch_bg[(a)])
#define KD_BG16(a) ((uint)(ch_bg[(a)] | ch_bg[(a) + 1] << 8))
#define KD_OBJ8(a) ((uint)ch_obj[(a)])
#define KD_OBJ16(a) ((uint)(ch_obj[(a)] | ch_obj[(a) + 1] << 8))
#define KD_BGEXT16(a) ((uint)(ch_bgext[(a)] | ch_bgext[(a) + 1] << 8))
#define KD_OBJEXT16(a) ((uint)(ch_objext[(a)] | ch_objext[(a) + 1] << 8))
#define KD_PAL16(i) ((ch_desc[KHDAYS_DESC_WORDS + ((i) >> 1)] >> (((i) & 1) * 16u)) & 0xffffu)
#define KD_VRAM16(a) ((uint)(ch_vram[(a)] | ch_vram[(a) + 1] << 8))
/* the HD tiles' maps after the memories: engine A's layers' 512 KB and sprites' 256 KB,
 * engine B's 128 KB each (the engine's own area is bound, the map past its pages) */
#define KD_HD_BG(u) (((const uint32_t *)ch_bg)[((ch_desc[KD_FLAGS] & KDF_ENGINE_B) != 0u ? 0x8000u : 0x20000u) + (u)])
#define KD_HD_OBJ(u) (((const uint32_t *)ch_obj)[((ch_desc[KD_FLAGS] & KDF_ENGINE_B) != 0u ? 0x8000u : 0x10000u) + (u)])
#define KD_HD_FIRST(id) (ch_hd[(id) * 4u])
#define KD_HD_WIDTH(id) (ch_hd[(id) * 4u + 1u])
#define KD_HD_HEIGHT(id) (ch_hd[(id) * 4u + 2u])
#define KD_HD_INFO(id) (ch_hd[(id) * 4u + 3u])
#define KD_HD_TEXEL(i) (ch_hd[(i)])
#define KD_SUB_X (((float)ch_fx + 0.5f) / (float)ch_scale)
#define KD_SUB_Y (((float)ch_fy + 0.5f) / (float)ch_scale)
#define KD_PIXEL (1.0f / (float)ch_scale) /* an output pixel's size, in DS pixels */
/* the port's elements: after the description and its palettes; their images are
 * replacements, their texels where the replacement's table puts them */
#define KD_ELEMENT(i) (ch_desc[KHDAYS_DESC_WORDS + 256u + (i)])
#define KD_EL_TEXEL(image, i) (ch_hd[ch_hd[(image) * 4u] + (i)])
#define KD_ASFLOAT(u) ch_asfloat((u))
#define KD_LEFT_AT (KHDAYS_DESC_WORDS + 256u + ch_desc[KD_ELEMENTS] * KE_WORDS)
#define KD_LEFT_OUT_CELL(c) \
    (ch_desc[KD_LEFT_OUT] != 0u ? (ch_desc[KD_LEFT_AT + ((c) >> 5)] >> ((c) & 31u)) & 1u : 0u)
#define KD_LEFT_OUT_OBJ(i) \
    (ch_desc[KD_LEFT_OUT] != 0u \
         ? (ch_desc[KD_LEFT_AT + KE_LEFT_CELL_WORDS + ((i) >> 5)] >> ((i) & 31u)) & 1u \
         : 0u)
/* hd_2d_rows (part bit 26): after the parts left out, each row's sprites, four words a row,
 * then each row's first 64 elements, two words a row */
#define KD_ROWS_AT \
    (KD_LEFT_AT + (ch_desc[KD_LEFT_OUT] != 0u ? KE_LEFT_CELL_WORDS + KE_LEFT_OBJ_WORDS : 0u))
#define KD_SPRITE_ROW(row, k) \
    (((ch_part >> 26) & 1u) != 0u && (uint)(row) < 192u \
         ? ch_desc[KD_ROWS_AT + (uint)(row) * 4u + (k)] \
         : 0xffffffffu)
#define KD_ELEMENT_ROW(row, k) \
    (((ch_part >> 26) & 1u) != 0u && (uint)(row) < 192u \
         ? ch_desc[KD_ROWS_AT + 192u * 4u + (uint)(row) * 2u + (k)] \
         : 0xffffffffu)
#ifdef KD_GPU2D_SCREEN_ROWS
/* gpu2d_screen_rows: KD_ELEMENT_ROW's screen-side twin (compose2d.hlsl's KD_SCREEN_ROW reads the
 * same words) -- each output row's first 64 elements, keyed by the place's own output row */
#define KD_SCREEN_ROW(row, k) \
    (ch_desc[KD_ROWS_AT + 192u * 6u + ((uint)(row) * ch_scale + ch_fy) * 2u + (k)])
#endif
#define KD_LOWEST_BIT(b) ((uint)__builtin_ctz(b))
#ifndef KD_HD_FAST
#define KD_HD_FAST (((ch_part >> 31) & 1u) != 0u) /* hd_2d_fast: compose2d.hlsl's own test */
#endif
#ifndef KD_HD_BILINEAR
#define KD_HD_BILINEAR (((ch_part >> 30) & 1u) != 0u) /* hd_2d_bilinear: compose2d.hlsl's own test */
#endif

static float ch_asfloat(uint u)
{
    float f;
    memcpy(&f, &u, sizeof(f));
    return f;
}

#include "gfx/compose.h"

/* compose2d.hlsl's channel8 (177-180): a 6-bit channel as the unorm store takes it. */
static float ch_channel8(uint c6)
{
    return (float)((c6 << 2) | (c6 >> 4)) / 255.0f;
}

/* The unorm8 store (out_screen's rgba8): deko3d's conversion rounds toward zero, the D3D
 * rule (measured on hardware, 1 Dec: the echo corner's 0.5 stores 127, not the 128 a
 * nearest rounding gives) -- and every value the compose makes of it is an integer over
 * 255, so the two agree everywhere but the corner. */
static uint ch_unorm8(float x)
{
    return (uint)(x * 255.0f);
}

/* compose2d.hlsl's band_echo, the part bit 29 corner the dump build draws: with the bands
 * off (bit 28 clear -- the only capture the harness models) every square reads grey. */
static void ch_echo_square(uint slot, uint8_t *out)
{
    (void)slot;
    out[0] = out[1] = out[2] = (uint8_t)ch_unorm8(0.5f);
    out[3] = 255u;
}


/* The bindings every composition and every layer question share: the engine's own areas,
 * the HD tiles, the params words (scale, source3d, the part word's rows bits). */
static int ch_bind(const uint32_t *desc, const khdays_compose_host_memory *memory,
                   const uint32_t *params)
{
    const uint32_t scale = params[0], width = params[1], height = params[2];
    if (scale == 0u || width != 256u * scale || height != 192u * scale) {
        return -1; /* not the compose's own params page (or a wide target: Step 4's problem) */
    }
    ch_desc = desc;
    ch_bg = memory->bg;
    ch_obj = memory->obj;
    ch_bgext = memory->bgext;
    ch_objext = memory->objext;
    ch_vram = memory->vram;
    ch_hd = memory->hd; /* NULL: the game names no HD id, so none is ever read */
    ch_layer3d = memory->layer3d;
    ch_source3d = params[3];
    ch_scale = scale;
    ch_part = params[31];
    return 0;
}

int khdays_gfx_compose_host(const uint32_t *desc, const khdays_compose_host_memory *memory,
                            uint8_t *out, const uint32_t *params)
{
    const uint32_t scale = params[0], width = params[1], height = params[2];
    const uint32_t part = params[31];
    uint32_t x, y;

    if (ch_bind(desc, memory, params) != 0) {
        return -1;
    }
    if (((part >> 24) & 3u) != 0u) {
        return 1; /* the dots passes (hd_2d_once on): its output is the frame history's */
    }
    if ((part >> 28) & 1u) {
        return 2; /* the band form: the capture protocol leaves the bands off */
    }
    for (y = 0; y < height; ++y) {
        for (x = 0; x < width; ++x) {
            uint8_t *px = out + ((size_t)y * width + x) * 4u;
            uint c6;
            int row, dx;

            ch_fx = x % scale;
            ch_fy = y % scale;
            dx = (int)(x / scale);
            row = (int)(y / scale);
            /* the echo corner (compose2d.hlsl cs_main, part bit 29): the dump build's own
             * read-back of the bands' words, over the corner whatever the verdicts say */
            if ((part >> 29) & 1u && x >= width - 64u && y >= height - 16u) {
                ch_echo_square((x - (width - 64u)) / 16u, px);
                continue;
            }
            /* PASS_EACH: every output pixel composed fresh (read3d_once before kd_pixel) */
            ch_read3d_once(dx, row);
            c6 = ch_desc[KD_WIDE] != 0u ? kd_pixel_wide(dx, row) : kd_pixel(dx, row);
            /* cs_main's three output forms, in its own order */
            if ((ch_desc[KD_FLAGS] & KDF_SPLIT) != 0u) {
                px[0] = (uint8_t)ch_unorm8((float)(c6 & 255u) / 255.0f);
                px[1] = (uint8_t)ch_unorm8((float)((c6 >> 8) & 255u) / 255.0f);
                px[2] = (uint8_t)ch_unorm8((float)((c6 >> 16) & 255u) / 255.0f);
                px[3] = (uint8_t)ch_unorm8((float)(c6 >> 24) / 255.0f);
                continue;
            }
            if ((ch_desc[KD_FLAGS] & KDF_FINE) != 0u) {
                px[0] = (uint8_t)ch_unorm8((float)(c6 & 255u) / 255.0f);
                px[1] = (uint8_t)ch_unorm8((float)((c6 >> 8) & 255u) / 255.0f);
                px[2] = (uint8_t)ch_unorm8((float)((c6 >> 16) & 255u) / 255.0f);
                px[3] = 255u;
                continue;
            }
            px[0] = (uint8_t)ch_unorm8(ch_channel8(c6 & 63u));


            px[1] = (uint8_t)ch_unorm8(ch_channel8((c6 >> 8) & 63u));
            px[2] = (uint8_t)ch_unorm8(ch_channel8((c6 >> 16) & 63u));
            px[3] = 255u;
        }
    }
    return 0;
}
/* The emulator's own sprites at the DS dot (x, row) with the output pixel's place inside it
 * (fx, fy of the N x N) -- the Step 2 gate's reference side: the GL sprite path is diffed
 * against this, kd_sprites' own topmost-sprite answer. out[0] the colour (KD_OPAQUE |
 * BGR555, or KD_HD | RGB888), out[1] the priority, out[2] the mode, out[3] the window bit.
 * Returns as khdays_gfx_compose_host_layer does. */
int khdays_gfx_compose_host_sprites(const uint32_t *desc,
                                    const khdays_compose_host_memory *memory,
                                    const uint32_t *params, int x, int row, uint32_t fx,
                                    uint32_t fy, uint32_t out[4])
{
    KdSprite spr;
    if (ch_bind(desc, memory, params) != 0) {
        return -1;
    }
    if (((params[31] >> 24) & 3u) != 0u || (params[31] >> 28) & 1u) {
        return 1; /* a capture the compose itself would refuse */
    }
    ch_fx = fx;
    ch_fy = fy;
    spr = kd_sprites(x, row);
    out[0] = spr.color;
    out[1] = spr.prio;
    out[2] = spr.mode;
    out[3] = spr.window;
    return 0;
}

/* The emulator's own whole pixel (the Step 4 gate's reference side): kd_pixel's own answer
 * at the dot (x, row) with the output pixel's place inside it -- everything the stack
 * assembly makes of the layers, sprites, elements, windows, blend, brightness, the split
 * form and the 3D. *out the raw kd_pixel value (the store forms are the frame gate's own
 * business); returns 0 judged, -1 the params page is not the compose's own, 1 a capture the
 * compose would refuse. */
int khdays_gfx_compose_host_pixel(const uint32_t *desc, const khdays_compose_host_memory *memory,
                                  const uint32_t *params, int x, int row, uint32_t fx, uint32_t fy,
                                  uint32_t *out)
{
    if (ch_bind(desc, memory, params) != 0) {
        return -1;
    }
    if (((params[31] >> 24) & 3u) != 0u || (params[31] >> 28) & 1u) {
        return 1; /* a capture the compose itself would refuse */
    }
    ch_fx = fx;
    ch_fy = fy;
    ch_read3d_once(x, row); /* the one 3D read the compose's PASS_EACH makes before kd_pixel */
    *out = kd_pixel(x, row);
    return 0;
}

/* The emulator's own element fold (the Step 3 gate's reference side): layer b's colour
 * with the elements that take its slot, kd_element_layer's own answer over the base the
 * caller feeds (the same base the GL fold gets, so the diff isolates the fold alone).
 * *out the folded colour (KD_OPAQUE | BGR555, or KD_HD | RGB888); returns 0 judged,
 * -1 the params page is not the compose's own, 1 a capture the compose would refuse --
 * the answer's own high bit (KD_HD) makes a bare int return ambiguous. */
int khdays_gfx_compose_host_element_fold(const uint32_t *desc,
                                         const khdays_compose_host_memory *memory,
                                         const uint32_t *params, int b, int x, int row,
                                         uint32_t fx, uint32_t fy, uint32_t base, uint32_t *out)
{
    if (ch_bind(desc, memory, params) != 0) {
        return -1;
    }
    if (((params[31] >> 24) & 3u) != 0u || (params[31] >> 28) & 1u) {
        return 1; /* a capture the compose itself would refuse */
    }
    ch_fx = fx;
    ch_fy = fy;
    *out = kd_element_layer(b, x, row, base);
    return 0;
}

/* The emulator's own sprites-slot fold: kd_element_sprites' answer over the sprite base
 * the caller feeds (the same base the GL fold gets). out[0..3] the colour/prio/mode/
 * window. Returns as the layer fold does. */
int khdays_gfx_compose_host_element_sprites_fold(const uint32_t *desc,
                                                 const khdays_compose_host_memory *memory,
                                                 const uint32_t *params, int x, int row,
                                                 uint32_t fx, uint32_t fy,
                                                 const uint32_t base[4], uint32_t out[4])
{
    KdSprite spr;
    if (ch_bind(desc, memory, params) != 0) {
        return -1;
    }
    if (((params[31] >> 24) & 3u) != 0u || (params[31] >> 28) & 1u) {
        return 1;
    }
    ch_fx = fx;
    ch_fy = fy;
    spr.color = base[0];
    spr.prio = base[1];
    spr.mode = base[2];
    spr.window = base[3];
    spr = kd_element_sprites(x, row, spr);
    out[0] = spr.color;
    out[1] = spr.prio;
    out[2] = spr.mode;
    out[3] = spr.window;
    return 0;
}

/* A debug mirror of kd_text's own first steps (the gate's LAYER_DIFF_TRACE): the entry, the
 * tile, the chars offset, the HD word -- printed beside the evaluator's own reads, so a
 * path-choice divergence is named in one run. Not part of the compose; never called by it. */
void khdays_gfx_compose_host_text_trace(const uint32_t *desc,
                                        const khdays_compose_host_memory *memory,
                                        const uint32_t *params, int b, int x, int row, uint32_t fx,
                                        uint32_t fy)
{
    const uint32_t base = KD_LAYERS + (uint32_t)b * KD_LAYER_WORDS;
    const uint32_t kind = desc[base + KDL_KIND];
    const uint32_t w = desc[base + KDL_WIDTH], h = desc[base + KDL_HEIGHT];
    const uint32_t y = ((uint32_t)row + desc[base + KDL_VOFS]) & (h - 1u);
    const uint32_t sx = ((uint32_t)x + desc[base + KDL_HOFS]) & (w - 1u);
    const uint32_t screen = desc[base + KDL_MAP] + (y >> 8) * (w > 256u ? 2u : 1u) * 0x800u +
                            ((y >> 3) & 31u) * 64u;
    const uint32_t ea = (screen + (sx >> 8) * 0x800u + ((sx >> 3) & 31u) * 2u) &
                        ((desc[KD_FLAGS] & KDF_ENGINE_B) ? 0x1ffffu : 0x7ffffu) & ~1u;
    const uint32_t entry = (uint32_t)(memory->bg[ea] | memory->bg[ea + 1u] << 8);
    const uint32_t tile = entry & 0x3ffu;
    const uint32_t at = desc[base + KDL_CHARS] + tile * ((kind & KDL_256COLOURS) ? 64u : 32u);
    const uint32_t hdw =
        ((const uint32_t *)memory->bg)[(desc[KD_FLAGS] & KDF_ENGINE_B ? 0x8000u : 0x20000u) +
                                       ((at & ((desc[KD_FLAGS] & KDF_ENGINE_B) ? 0x1ffffu : 0x7ffffu)) >> 5)];
    const uint32_t cell = (uint32_t)b * 4096u + (y >> 3) * 64u + (sx >> 3);
    (void)params;
    (void)fx;
    (void)fy;
    printf("trace kd_text: kind %08x w %u h %u y %u sx %u map %u chars %u\n", kind, w, h, y, sx,
           desc[base + KDL_MAP], desc[base + KDL_CHARS]);
    printf("trace kd_text: ea %08x entry %04x tile %u at %08x hdword %08x cell %u (left %u)\n", ea,
           entry, tile, at, hdw, cell,
           desc[KD_LEFT_OUT] != 0u
               ? (desc[KHDAYS_DESC_WORDS + 256u + desc[KD_ELEMENTS] * 8u + (cell >> 5)] >> (cell & 31u)) & 1u
               : 0u);
}

/* The emulator's own layer b at the DS dot (x, row) with the output pixel's place inside
 * it (fx, fy of the N x N) -- the Step 1+ gates' reference side (the GL path is diffed
 * against this, the layer's colour as the per-pixel emulator computes it). Returns
 * khdays_gfx_compose_host's refusals the same way (the caller sweeps a capture the compose
 * already accepted, so 0 in practice). */
int khdays_gfx_compose_host_layer(const uint32_t *desc, const khdays_compose_host_memory *memory,
                                 const uint32_t *params, int b, int x, int row, uint32_t fx,
                                 uint32_t fy)
{
    if (ch_bind(desc, memory, params) != 0) {
        return -1;
    }
    if (((params[31] >> 24) & 3u) != 0u || (params[31] >> 28) & 1u) {
        return 1; /* a capture the compose itself would refuse */
    }
    ch_fx = fx;
    ch_fy = fy;
    return (int)kd_layer(b, x, row);
}
