/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* Stage 0a (docs/ai-tasks/L2-quads-campaign.md): the band form's exactness harness.
 *
 * compose.h is shared CPU/GPU; this compiles the KD_ELEMENT_BAND band form (the one
 * compose2d.hlsl defines, B2) beside kd_element_layer_walk, feeds it by a CPU emulation of
 * the band draws (the same nine-word QUAD_AT records + slot ranges quads2d.vert/frag read,
 * the same palette and cover algebra, the same blend state and per-draw unorm8 rounding),
 * and diffs the two on synthetic descs. kd_element_band_at below is a line-for-line C port
 * of compose2d.hlsl's own (the thing 0a exists to try) -- every deviation the diff reports
 * is classified by a parallel unquantized atlas (the same draws, no rgba8 store): a walk
 * that matches the band through the float one is the store's own step (bounded by
 * 255/2a a channel at cover a, counted, not failed); anything else is a semantic fault
 * (failed, printed with the place).
 *
 * The PASS_DOTS whole-block "same" test is exercised too (the branch no platform has ever
 * executed): its verdict must fire exactly when the walk's result varies across the dot's
 * places, and the composed-once colour must be the walk's at the dot's first place.
 *
 * Build and run (the host's clang; no game data, no GPU):
 *   cc -std=c11 -O2 -Wall -Wextra -Wno-unused-function -Wno-unused-parameter \
 *      -I port -o /tmp/band_exactness tools/tests/band_exactness.c && /tmp/band_exactness
 */

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t uint;

#include "gfx/frame.h" /* the description's and elements' words, plain #defines */

/* The tree's own constants, kept in sync with compose2d_deko3d.c / compose2d.hlsl. */
#define W 256
#define H 192
#define BN 4u              /* the atlas' N (nx.largest); the harness's screens compose at it */
#define BLOCKS 4u          /* an engine's four BG slots' blocks (engine 0: block == slot) */
#define ATLAS_W (256u * BN)
#define ATLAS_H (192u * BN)
#define QUAD_AT 63488u     /* the quads' list in the description (the shaders' own) */
#define QUAD_HEAD 2u
#define QUAD_WORDS 9u
#define MAX_ELEMENTS 64u
#define MAX_QUADS 256u

static uint32_t h_desc[QUAD_AT + QUAD_HEAD + QUAD_WORDS * MAX_QUADS];
static uint8_t h_bgext[0x8000];                 /* the extended palettes, as the GPU binds them */
static uint32_t h_texels[8][4096];              /* the images' texels (the record's word 7 names one) */
static uint8_t h_atlas[BLOCKS * ATLAS_H][ATLAS_W][4]; /* rgba8, as the draws leave it */
static float h_atlas_f[BLOCKS * ATLAS_H][ATLAS_W][4]; /* the same draws unquantized: the algebra's own */
static int h_ideal; /* bands_load reads the float atlas: the draws' algebra without the 8-bit steps */
static uint32_t part;                           /* the compose's `part` word (bits 24-25, 28) */
static uint h_fx, h_fy, h_scale;                /* the output pixel's place inside its DS pixel */
static int h_place_used;                        /* KD_PLACE_USed said the place can decide */
static uint32_t kd_hd_none;
static uint32_t *kd_desc;

/* --- The memories compose.h reads (the synthetic case's; the layers and sprites are off,
 * so their accessors only have to exist and be honest) ------------------------------- */

static uint kd_pal16(uint index)
{
    /* the layers' 256 colours then the sprites', 16 bits each, after the description */
    return (h_desc[KHDAYS_DESC_WORDS + (index >> 1)] >> ((index & 1u) * 16u)) & 0xffffu;
}

static uint kd_bgext16(uint address)
{
    return (uint)(h_bgext[address] | h_bgext[address + 1u] << 8);
}

static uint kd_el_texel(uint image, uint i)
{
    return h_texels[image & 7u][i];
}

static float kd_asfloat(uint u)
{
    float f;
    memcpy(&f, &u, sizeof(f));
    return f;
}

static uint kd_zero(uint a)
{
    (void)a;
    return 0u;
}

/* --- The includer: compose_cpu.c's pattern with the GPU's parametrized place, plus
 * compose2d.hlsl's band macros verbatim (KD_ELEMENT_BAND on) ----------------------- */

#define KD_FN static inline
#define KD_VOID void
#define KD_DESC(i) (kd_desc[(i)])
#define KD_BG8(a) kd_zero((uint)(a))
#define KD_BG16(a) kd_zero((uint)(a))
#define KD_OBJ8(a) kd_zero((uint)(a))
#define KD_OBJ16(a) kd_zero((uint)(a))
#define KD_BGEXT16(a) kd_bgext16((a))
#define KD_OBJEXT16(a) kd_zero((uint)(a))
#define KD_PAL16(i) kd_pal16((i))
#define KD_VRAM16(a) kd_zero((uint)(a))
#define KD_3D(x, row) (kd_zero((uint)(x)) + 0u * (uint)(row))
#define KD_3D_KNOWN 0
/* no tiles drawn instead: the DS's picture (kd_hd_none is 0, not a constant the compiler sees) */
#define KD_HD_BG(u) (kd_hd_none + 0u * (u))
#define KD_HD_OBJ(u) (kd_hd_none + 0u * (u))
#define KD_HD_FIRST(id) (0u * (id))
#define KD_HD_WIDTH(id) (0u * (id))
#define KD_HD_HEIGHT(id) (0u * (id))
#define KD_HD_INFO(id) (0u * (id))
#define KD_HD_TEXEL(i) (0u * (i))
#define KD_SUB_X (((float)h_fx + 0.5f) / (float)h_scale) /* compose2d.hlsl's own, g_fx/g_fy 0 at PASS_DOTS */
#define KD_SUB_Y (((float)h_fy + 0.5f) / (float)h_scale)
#define KD_PIXEL (1.0f / (float)h_scale)
#define KD_HD_BILINEAR 0
#define KD_HD_FAST 0
#define KD_ELEMENT(i) (h_desc[KHDAYS_DESC_WORDS + 256u + (i)])
#define KD_EL_TEXEL(image, i) kd_el_texel((image), (i))
#define KD_ASFLOAT(u) kd_asfloat((u))
#define KD_LEFT_OUT_CELL(c) (0u * (uint)(c))
#define KD_LEFT_OUT_OBJ(i) (0u * (uint)(i))
#define KD_PLACE_USED() (h_place_used = 1)

/* compose2d.hlsl:64-66, 169-174, verbatim */
#define PASS_EACH 0u
#define PASS_DOTS 1u
#define KD_BAND_AT 32768u
#define KD_NO_BAND 0xfu
#define KD_BANDS_ON (((part >> 28) & 1u) != 0u)
#define KD_ELEMENT_BAND(b) ((KD_DESC(KD_BAND_AT + 1u) >> (4u * (uint)(b))) & 0xfu)
#define KD_ELEMENT_BAND_AT(slot, block, x, row, color) kd_element_band_at(slot, block, x, row, color)
/* (KD_ELEMENT_BAND(b) above is both the band-nibble read and the #ifdef compose.h guards) */

static uint kd_element_band_at(uint slot, uint block, int x, int row, uint color);

#include "gfx/compose.h"

/* --- kd_element_band_at: a line-for-line C port of compose2d.hlsl's own (the harness's
 * subject; every line below mirrors the HLSL 202-271) -------------------------------- */

typedef struct {
    float r, g, b, a;
} float4;

static float4 bands_load(uint px, uint py)
{
    /* bands.Load: the unorm8 texel as floats, exactly as the image read hands them over */
    float4 t;
    if (h_ideal) {
        const float *const p = h_atlas_f[py][px];
        t.r = p[0];
        t.g = p[1];
        t.b = p[2];
        t.a = p[3];
        return t;
    }
    {
        const uint8_t *const p = h_atlas[py][px];
        t.r = (float)p[0] / 255.0f;
        t.g = (float)p[1] / 255.0f;
        t.b = (float)p[2] / 255.0f;
        t.a = (float)p[3] / 255.0f;
    }
    return t;
}

static uint kd_element_band_at(uint slot, uint block, int x, int row, uint color)
{
    const uint n = KD_DESC(KD_BAND_AT);
    const uint head = KD_BAND_AT + 2u + 4u * slot;
    const uint rx0 = KD_DESC(head), ry0 = KD_DESC(head + 1u), rx1 = KD_DESC(head + 2u),
               ry1 = KD_DESC(head + 3u);
    const uint px = (uint)(((float)x + KD_SUB_X) * (float)n);
    const uint py = block * 192u * n + (uint)(((float)row + KD_SUB_Y) * (float)n);
    const int outside = px < rx0 || px >= rx1 || py < ry0 || py >= ry1;
    float4 t;
    /* the dot's one value, before the guard: the first place's texel, or emptiness when that
     * place lies outside the rectangle (the places there compose the layer's own colour) -- the
     * same-test must run even for the dot whose first texel is outside while its later ones are
     * inside (0a's conviction: the guard returned first and left it PRE_SAME) */
    t.r = 0.0f;
    t.g = 0.0f;
    t.b = 0.0f;
    t.a = 0.0f;
    if (!outside) {
        t = bands_load(px, py);
    }
    if (((part >> 24) & 3u) == PASS_DOTS) {
        const uint bx = (uint)x * n;
        const uint by = block * 192u * n + (uint)row * n;
        if (bx + n > rx0 && bx < rx1 && by + n > ry0 && by < ry1) {
            int same = 1;
            for (uint dy = 0u; dy < n && same; ++dy) {
                for (uint dx = 0u; dx < n; ++dx) {
                    const uint qx = bx + dx, qy = by + dy;
                    if (qx < rx0 || qx >= rx1 || qy < ry0 || qy >= ry1) {
                        if (t.r != 0.0f || t.g != 0.0f || t.b != 0.0f || t.a != 0.0f) {
                            same = 0;
                            break;
                        }
                        continue; /* outside the rectangle: nothing draws there */
                    }
                    {
                        const float4 q = bands_load(qx, qy);
                        if (q.r != t.r || q.g != t.g || q.b != t.b || q.a != t.a) {
                            same = 0;
                            break;
                        }
                    }
                }
            }
            if (!same) {
                KD_PLACE_USED();
            }
        }
    }
    if (outside) {
        return color; /* outside the slot's drawn rectangle: none of its elements shows here */
    }
    {
        const uint a = (uint)(t.a * 255.0f + 0.5f);
        if (a == 0u) {
            return color;
        }
        {
            const uint rgb = (uint)(t.r * 255.0f + 0.5f) | ((uint)(t.g * 255.0f + 0.5f) << 8) |
                             ((uint)(t.b * 255.0f + 0.5f) << 16);
            if (a >= 255u) {
                return KD_HD | rgb;
            }
            if (kd_shown(color) != 0u) {
                /* the elements partly cover the layer's own colour: over it, as the walk over `under` */
                const uint u = kd_rgb8(color);
                const float rest = 1.0f - (float)a / 255.0f;
                return KD_HD | (uint)(t.r * 255.0f + 0.5f + rest * (float)(u & 255u)) |
                       ((uint)(t.g * 255.0f + 0.5f + rest * (float)((u >> 8) & 255u)) << 8) |
                       ((uint)(t.b * 255.0f + 0.5f + rest * (float)((u >> 16) & 255u)) << 16);
            }
            /* nothing of the layer under them: their own colour, and how much shows through */
            {
                const uint seen = (uint)((1.0f - t.a) * 127.0f + 0.5f);
                return KD_HD | (seen > 127u ? 127u : seen) << 24 |
                       (uint)(t.r / t.a * 255.0f + 0.5f) | ((uint)(t.g / t.a * 255.0f + 0.5f) << 8) |
                       ((uint)(t.b / t.a * 255.0f + 0.5f) << 16);
            }
        }
    }
}

/* --- The band draws emulated on the CPU: what compose2d_deko3d.c builds and quads2d.vert/
 * frag draw, with the blend state the submit binds (SrcAlpha/InvSrcAlpha colour, One/
 * InvSrcAlpha alpha) and the rgba8 target's per-draw rounding ------------------------ */

static float five(uint c) /* the frag's five(), kd_fine's channel */
{
    return (float)((c << 3) | (c >> 2)) / 255.0f;
}

static uint8_t q8(float v) /* the unorm8 target's rounding of a blended channel */
{
    float m = v * 255.0f + 0.5f;
    if (m < 0.0f) {
        m = 0.0f;
    }
    if (m > 255.0f) {
        m = 255.0f;
    }
    return (uint8_t)m;
}

/* The clear pass (quads2d_band_clear.comp): the head's rect words, and nothing else */
static void band_clear(uint block, const uint32_t rw[4])
{
    uint x, y;
    for (y = rw[1]; y < rw[3]; ++y) {
        if (y < block * ATLAS_H || y >= (block + 1u) * ATLAS_H) {
            continue; /* the rect words carry the block's offset; the dispatch is the rect's */
        }
        for (x = rw[0]; x < rw[2]; ++x) {
            if (x >= ATLAS_W) {
                break;
            }
            memset(h_atlas[y][x], 0, 4);
            memset(h_atlas_f[y][x], 0, sizeof(float) * 4);
        }
    }
}

/* One band record drawn into its slot's block, as quads2d.vert/frag do: the record's place
 * in DS pixels rasterized at the atlas' N (a texel covered when its centre is inside the
 * rect, the top-left rule: an edge exactly at a centre covers from the left and above),
 * the fragment's texel by the frag's own u/v algebra, its colour the frag's own, blended
 * src-over with the alpha as the source factor. */
static void band_draw_record(uint rec, uint block)
{
    const uint32_t *const w = &h_desc[rec]; /* the record's nine words in the list */
    float ex, ey, right, bottom, fw, fh;
    uint iw, ih, image, kind;
    int px, py, px0, px1, py0, py1;
    memcpy(&ex, &w[0], 4);
    memcpy(&ey, &w[1], 4);
    memcpy(&right, &w[2], 4);
    memcpy(&bottom, &w[3], 4);
    memcpy(&fw, &w[4], 4);
    memcpy(&fh, &w[5], 4);
    iw = w[6] & 0xffffu;
    ih = w[6] >> 16;
    image = w[7];
    kind = w[8];
    px0 = (int)floorf(ex * (float)BN - 0.5f);
    px1 = (int)ceilf(right * (float)BN - 0.5f) + 1;
    py0 = (int)floorf(ey * (float)BN - 0.5f);
    py1 = (int)ceilf(bottom * (float)BN - 0.5f) + 1;
    if (px0 < 0) {
        px0 = 0;
    }
    if (py0 < 0) {
        py0 = 0;
    }
    if (px1 > (int)ATLAS_W) {
        px1 = (int)ATLAS_W;
    }
    if (py1 > (int)ATLAS_H) {
        py1 = (int)ATLAS_H;
    }
    for (py = py0; py < py1; ++py) {
        for (px = px0; px < px1; ++px) {
            const float fx = ((float)px + 0.5f) / (float)BN; /* the fragment's place, DS pixels */
            const float fy = ((float)py + 0.5f) / (float)BN;
            int u, v;
            uint t;
            float rgb[3], a;
            if (!(fx >= ex && fx < right && fy >= ey && fy < bottom)) {
                continue; /* the texel's centre outside the quad: the rasterizer rejects it */
            }
            u = (int)((fx - ex) * fw);
            v = (int)((fy - ey) * fh);
            u = u < (int)iw ? (u > 0 ? u : 0) : (int)iw - 1;
            v = v < (int)ih ? (v > 0 ? v : 0) : (int)ih - 1;
            t = h_texels[image & 7u][(uint)v * iw + (uint)u];
            if ((kind & 0x80u) != 0u) {
                continue; /* B2's canary (hd_2d_dump): the harness draws the real path */
            }
            if ((kind & 1u) != 0u) {
                if ((t >> 24) == 0u) {
                    continue;
                }
                a = (float)(t >> 24) / 255.0f;
                rgb[0] = (float)(t & 255u) / 255.0f;
                rgb[1] = (float)((t >> 8) & 255u) / 255.0f;
                rgb[2] = (float)((t >> 16) & 255u) / 255.0f;
            } else {
                uint c;
                const uint slot = (kind >> 1) & 7u;
                if ((t & KET_OPAQUE) == 0u) {
                    continue;
                }
                if (slot != 0u && (t & KET_EXTENDED) != 0u) {
                    const uint at = ((slot - 1u) * 0x2000u + ((t >> KET_EXT_PAL_SHIFT) & 15u) * 512u +
                                     (t & 0xffu) * 2u) & 0x7ffeu;
                    c = kd_bgext16(at);
                } else {
                    c = kd_pal16(t & 0xffu);
                }
                rgb[0] = five(c & 31u);
                rgb[1] = five((c >> 5) & 31u);
                rgb[2] = five((c >> 10) & 31u);
                a = 1.0f;
            }
            a *= 1.0f; /* the Cover uniform's word, both draws */
            {
                uint8_t *const d = &h_atlas[block * ATLAS_H + (uint)py][(uint)px][0];
                float *const df = &h_atlas_f[block * ATLAS_H + (uint)py][(uint)px][0];
                const float ia = 1.0f - a;
                d[0] = q8(rgb[0] * a + (float)d[0] / 255.0f * ia);
                d[1] = q8(rgb[1] * a + (float)d[1] / 255.0f * ia);
                d[2] = q8(rgb[2] * a + (float)d[2] / 255.0f * ia);
                d[3] = q8(a + (float)d[3] / 255.0f * ia);
                /* the same blend without the target's 8-bit step: the algebra on its own */
                df[0] = rgb[0] * a + df[0] * ia;
                df[1] = rgb[1] * a + df[1] * ia;
                df[2] = rgb[2] * a + df[2] * ia;
                df[3] = a + df[3] * ia;
            }
        }
    }
}

/* write_desc's own: the union of what a slot's records draw */
typedef struct {
    float x0, y0, x1, y1;
} QuadRect;

static void quad_rect_add(QuadRect *u, float x0, float y0, float x1, float y1)
{
    if (u->x1 < u->x0) {
        u->x0 = x0;
        u->y0 = y0;
        u->x1 = x1;
        u->y1 = y1;
    } else {
        if (x0 < u->x0) {
            u->x0 = x0;
        }
        if (y0 < u->y0) {
            u->y0 = y0;
        }
        if (x1 > u->x1) {
            u->x1 = x1;
        }
        if (y1 > u->y1) {
            u->y1 = y1;
        }
    }
}

/* --- A case: elements in the DS's order (the topmost of a slot first, as elements.h has
 * it), the slots the case bands, the `color` the layer's own colour takes ------------ */

static void init_palette(void);

typedef struct {
    const char *name;
    uint32_t elements[MAX_ELEMENTS][KE_WORDS];
    uint32_t count;
    uint32_t banded_mask; /* bit s: slot s's records all go to its band */
    uint32_t n_colours;
    uint32_t colours[4];  /* the `color` arguments tried */
    uint32_t layer_kind[4]; /* each layer's KDL_KIND word (an extended palette slot, for one) */
    int x0, y0, x1, y1;   /* the probe window, DS pixels */
    int dots;             /* 1: also run the PASS_DOTS same-test checks */
} Case;

static void build_case(const Case *c)
{
    uint32_t *const q = &h_desc[QUAD_AT];
    uint32_t *const bh = &h_desc[KD_BAND_AT];
    uint32_t at = 0u, k;
    int s;
    memset(h_desc, 0, sizeof(h_desc));
    kd_desc = h_desc;
    h_desc[KD_ELEMENTS] = c->count;
    for (s = 0; s < 4; ++s) {
        h_desc[KD_LAYERS + (uint32_t)s * KD_LAYER_WORDS + KDL_KIND] = c->layer_kind[s];
    }
    memcpy(&h_desc[KHDAYS_DESC_WORDS + 256u], c->elements, c->count * KE_WORDS * 4u);
    init_palette(); /* after the memset: the palette shares the description's words */
    /* the list's head: no over-picture quads, so the band ranges start at the front */
    q[0] = 0u;
    q[1] = 0u;
    /* the bands' head: the atlas' N, the slots' blocks as nibbles (0xf: the walk keeps it) */
    bh[0] = BN;
    bh[1] = 0xffffffffu;
    memset(h_atlas, 0, sizeof(h_atlas));
    memset(h_atlas_f, 0, sizeof(h_atlas_f));
    for (s = 0; s < 4; ++s) {
        QuadRect rect;
        uint32_t n = 0u, list_at[64];
        uint32_t rw[4];
        rect.x0 = rect.y0 = 0.0f;
        rect.x1 = rect.y1 = -1.0f;
        if ((c->banded_mask & (1u << s)) == 0u) {
            continue;
        }
        /* the slot's records in the DS's order, then the list's own lowest first
         * (write_desc: band_rec[s][count-1-k]), the words as the record build writes them */
        for (k = 0u; k < c->count; ++k) {
            const uint32_t *const r = c->elements[k];
            float ex, ey, ew, eh;
            uint32_t *bw;
            if ((r[KE_SLOT] & KES_SPRITES) != 0u || (r[KE_SLOT] & KES_NUMBER_MASK) != (uint32_t)s) {
                continue;
            }
            memcpy(&ex, &r[KE_X], 4);
            memcpy(&ey, &r[KE_Y], 4);
            memcpy(&ew, &r[KE_W], 4);
            memcpy(&eh, &r[KE_H], 4);
            bw = &q[QUAD_HEAD + at * QUAD_WORDS];
            memcpy(bw + 0, &ex, 4);
            memcpy(bw + 1, &ey, 4);
            memcpy(bw + 2, &(float){ex + ew}, 4);
            memcpy(bw + 3, &(float){ey + eh}, 4);
            memcpy(bw + 4, &(float){(float)r[KE_IW] / ew}, 4);
            memcpy(bw + 5, &(float){(float)r[KE_IH] / eh}, 4);
            bw[6] = r[KE_IW] | r[KE_IH] << 16;
            bw[7] = r[KE_IMAGE]; /* the harness's own `first texel' word: the image's index */
            bw[8] = ((r[KE_SLOT] & KES_DIRECT) != 0u ? 1u : 0u) |
                    (((h_desc[KD_LAYERS + (uint32_t)s * KD_LAYER_WORDS + KDL_KIND] >> KDL_EXT_SLOT_SHIFT) & 7u)
                     << 1);
            list_at[n++] = QUAD_AT + QUAD_HEAD + at * QUAD_WORDS;
            ++at;
            quad_rect_add(&rect, ex, ey, ex + ew, ey + eh);
        }
        if (n == 0u) {
            continue; /* the nibble stays unset: the slot keeps the walk */
        }
        bh[1] = (bh[1] & ~(0xfu << (4u * (uint32_t)s))) | ((uint32_t)s << (4u * (uint32_t)s));
        /* the head's rectangle words, write_desc's own: x1/y1 one past the last (a texel the
         * centre rule left out can still be read; it is the clear's zero, = the walk's own
         * `nothing shows'), the y words carrying the block's offset */
        bh[2u + 4u * (uint32_t)s] = rect.x0 <= 0.0f ? 0u : (uint32_t)(rect.x0 * (float)BN);
        bh[3u + 4u * (uint32_t)s] = (uint32_t)s * H * BN +
                                    (rect.y0 <= 0.0f ? 0u : (uint32_t)(rect.y0 * (float)BN));
        bh[4u + 4u * (uint32_t)s] = rect.x1 <= 0.0f
                                       ? 0u
                                       : rect.x1 >= 256.0f ? W * BN : (uint32_t)(rect.x1 * (float)BN + 1.0f);
        bh[5u + 4u * (uint32_t)s] = (uint32_t)s * H * BN +
                                    (rect.y1 <= 0.0f ? 0u
                                     : rect.y1 >= 192.0f ? H * BN : (uint32_t)(rect.y1 * (float)BN + 1.0f));
        rw[0] = bh[2u + 4u * (uint32_t)s];
        rw[1] = bh[3u + 4u * (uint32_t)s];
        rw[2] = bh[4u + 4u * (uint32_t)s];
        rw[3] = bh[5u + 4u * (uint32_t)s];
        band_clear((uint32_t)s, rw);
        for (k = 0u; k < n; ++k) {
            band_draw_record(list_at[n - 1u - k], (uint32_t)s); /* the list is lowest first */
        }
    }
}

/* --- The diff ------------------------------------------------------------------------ */

/* The walk's through>=1 indexed answer is KD_OPAQUE | BGR555, the band's KD_HD | RGB888:
 * the same colour, two encodings. Everything else must agree bit for bit. */
static int same_colour(uint w, uint b)
{
    if (w == b) {
        return 1;
    }
    if ((w & KD_HD) != 0u && (b & KD_HD) == 0u && (b & KD_OPAQUE) != 0u) {
        return kd_fine(b & 0x7fffu) == (w & 0xffffffu);
    }
    if ((b & KD_HD) != 0u && (w & KD_HD) == 0u && (w & KD_OPAQUE) != 0u) {
        return kd_fine(w & 0x7fffu) == (b & 0xffffffu);
    }
    return 0;
}

static int channel_delta(uint a, uint b) /* the largest per-channel difference, 0-255 */
{
    int worst = 0, sh;
    for (sh = 0; sh < 24; sh += 8) {
        const int d = (int)((a >> sh) & 255u) - (int)((b >> sh) & 255u);
        if (d < 0 ? -d > worst : d > worst) {
            worst = d < 0 ? -d : d;
        }
    }
    return worst;
}

/* The diff's tally: the exact, the store's own 8-bit step (worst delta below), the faults,
 * and the dots check's own finding (a dot mispredicted by the branch under test). */
static uint32_t n_checked, n_exact, n_storage, n_faults, n_dots_edge;
static int n_worst_storage = 0; /* the largest channel difference the 8-bit step made */

static void diff_case(const Case *c)
{
    uint32_t ci;
    int s;
    build_case(c);
    for (ci = 0u; ci < c->n_colours; ++ci) {
        const uint32_t colour = c->colours[ci];
        int x, row, gy, gx;
        part = 1u << 28; /* the bands on, PASS_EACH */
        h_scale = BN;
        for (row = c->y0; row < c->y1; ++row) {
            for (x = c->x0; x < c->x1; ++x) {
                for (gy = 0; gy < (int)BN; ++gy) {
                    for (gx = 0; gx < (int)BN; ++gx) {
                        for (s = 0; s < 4; ++s) {
                            uint w, b, bi;
                            if ((c->banded_mask & (1u << s)) == 0u) {
                                continue;
                            }
                            h_fx = (uint)gx;
                            h_fy = (uint)gy;
                            w = kd_element_layer_walk(s, x, row, colour);
                            b = kd_element_layer(s, x, row, colour);
                            h_ideal = 1;
                            bi = kd_element_layer(s, x, row, colour);
                            h_ideal = 0;
                            ++n_checked;
                            if (same_colour(w, b)) {
                                ++n_exact;
                                continue;
                            }
                            if (!same_colour(w, bi)) {
                                /* the algebra itself: the band read cannot reproduce the walk even
                                 * without the target's 8-bit step -- a semantic fault */
                                ++n_faults;
                                if (n_faults <= 8u) {
                                    printf("  FAULT %s: slot %d at (%d,%d) place (%d,%d): walk %08x band %08x "
                                           "(unquantized %08x)\n",
                                           c->name, s, x, row, gx, gy, w, b, bi);
                                }
                                continue;
                            }
                            /* the walk's exact answer, reproduced by the algebra, deviating only by
                             * the rgba8 store: each partial draw's +-0.5, unpremultiplied by the
                             * place's cover when the layer shows nothing (255 / 2a a channel) */
                            {
                                const int delta = channel_delta(b, bi);
                                const int ds = (int)((b >> 24) & 0x7fu) - (int)((bi >> 24) & 0x7fu);
                                const int worst = delta > (ds < 0 ? -ds : ds) ? delta : (ds < 0 ? -ds : ds);
                                ++n_storage;
                                if (worst > n_worst_storage) {
                                    n_worst_storage = worst;
                                }
                                if (worst > 16) { /* far past any 8-bit arithmetic: a fault */
                                    ++n_faults;
                                    if (n_faults <= 8u) {
                                        printf("  FAULT %s: slot %d at (%d,%d) place (%d,%d): the 8-bit step %d\n",
                                               c->name, s, x, row, gx, gy, worst);
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

/* The PASS_DOTS whole-block "same" test (the PRE_EACH verdict's own branch): the dot's
 * block read all over; one texel varying and the place can matter. Ground truth here is
 * the walk's own: the dot's places composed each at its own must all agree. A dot the
 * test leaves "same" while the walk's varies is a fault; so is the reverse (the dot
 * recomposed for nothing -- a cost, not a wrong pixel, still reported).
 *
 * The guard-order regression (0a's conviction, since fixed: the same-test runs before the
 * rectangle's guard, emptiness the reference for a first place outside it): a dot whose
 * FIRST texel lies outside the rect while its later ones are inside -- a rect edge at a
 * fractional texel -- must get PRE_EACH. Any dots-edge count is that seam back; the
 * stage 1 acceptance is a 0. */
static void dots_case(const Case *c)
{
    uint32_t ci;
    int s;
    build_case(c);
    for (ci = 0u; ci < c->n_colours; ++ci) {
        const uint32_t colour = c->colours[ci];
        int x, row;
        part = (1u << 28) | (PASS_DOTS << 24);
        h_scale = BN;
        h_fx = 0u;
        h_fy = 0u;
        for (row = c->y0; row < c->y1; ++row) {
            for (x = c->x0; x < c->x1; ++x) {
                for (s = 0; s < 4; ++s) {
                    const uint head = KD_BAND_AT + 2u + 4u * (uint32_t)s;
                    uint wfirst, bval;
                    int used, vary = 0, gx, gy;
                    if ((c->banded_mask & (1u << s)) == 0u) {
                        continue;
                    }
                    h_place_used = 0;
                    bval = kd_element_layer(s, x, row, colour);
                    used = h_place_used;
                    h_fx = 0u;
                    h_fy = 0u;
                    wfirst = kd_element_layer_walk(s, x, row, colour);
                    for (gy = 0; gy < (int)BN && !vary; ++gy) {
                        for (gx = 0; gx < (int)BN; ++gx) {
                            uint w;
                            h_fx = (uint)gx;
                            h_fy = (uint)gy;
                            w = kd_element_layer_walk(s, x, row, colour);
                            if (!same_colour(w, wfirst)) {
                                vary = 1;
                                break;
                            }
                        }
                    }
                    h_fx = 0u;
                    h_fy = 0u;
                    ++n_checked;
                    if (!same_colour(bval, wfirst)) {
                        /* the composed-once colour itself is wrong: always a fault */
                        ++n_faults;
                        if (n_faults <= 8u) {
                            printf("  FAULT %s (dots value): slot %d at (%d,%d): walk %08x band %08x\n",
                                   c->name, s, x, row, wfirst, bval);
                        }
                        continue;
                    }
                    if (used == vary) {
                        continue;
                    }
                    if (!used && vary) {
                        /* the branch the tree's own guard skips: the dot's first texel outside
                         * the rect, its later ones inside */
                        const uint rx0 = kd_desc[head], ry0 = kd_desc[head + 1u];
                        const uint px = (uint)x * BN, py = (uint32_t)s * H * BN + (uint)row * BN;
                        if (px < rx0 || py < ry0) {
                            ++n_dots_edge;
                            continue;
                        }
                    }
                    ++n_faults;
                    if (n_faults <= 8u) {
                        printf("  FAULT %s (dots verdict): slot %d at (%d,%d): %s but the walk %s\n",
                               c->name, s, x, row, used ? "PRE_EACH" : "PRE_SAME",
                               vary ? "varies" : "is constant");
                    }
                }
            }
        }
    }
}

/* --- The synthetic images and cases --------------------------------------------------- */

static void init_palette(void)
{
    uint i;
    for (i = 0; i < 256u; ++i) {
        /* the layers' palette: every colour distinct */
        h_desc[KHDAYS_DESC_WORDS + (i >> 1)] |= (uint32_t)((i * 37u + 1u) & 0x7fffu) << ((i & 1u) * 16u);
    }
}

static void init_memories(void)
{
    uint i, x, y;
    for (y = 0; y < 16u; ++y) {
        for (x = 0; x < 16u; ++x) {
            /* the extended palette slot 1 (KDL_EXT_SLOT_SHIFT's field = 2): distinct colours */
            const uint at = 0x2000u + 2u * (y * 16u + x);
            h_bgext[at] = (uint8_t)(x * 15u);
            h_bgext[at + 1u] = (uint8_t)(y * 15u + 1u);
        }
    }
    /* image 0: direct, half its rows opaque and half at 128, a transparent column */
    for (i = 0; i < 64u; ++i) {
        uint32_t a = (i >> 3) < 4u ? 255u : 128u;
        if ((i & 7u) == 5u) {
            a = 0u;
        }
        h_texels[0][i] = (a << 24) | ((i * 7u + 0x11u) & 0xffffffu);
    }
    /* image 1: direct, an alpha gradient across (the stacked partials) */
    for (i = 0; i < 64u; ++i) {
        const uint32_t a = 32u * (1u + (i & 7u)); /* 32..256? capped: 224 the last */
        h_texels[1][i] = (a > 224u ? 224u : a) << 24 | ((i * 13u + 0x40u) & 0xffffffu);
    }
    /* image 2: indexed, some texels clear, some in the extended palette */
    for (i = 0; i < 64u; ++i) {
        uint32_t t = KET_OPAQUE | (1u + (i % 5u));
        if (i % 9u == 3u) {
            t = 0u;
        }
        if (i % 7u == 2u) {
            t = KET_OPAQUE | KET_EXTENDED | (2u << KET_EXT_PAL_SHIFT) | (5u + (i % 3u));
        }
        h_texels[2][i] = t;
    }
    /* image 3: indexed, uniform (a block all one colour) */
    for (i = 0; i < 256u; ++i) {
        h_texels[3][i] = KET_OPAQUE | 3u;
    }
    /* image 4: indexed, a gradient (a block that varies) */
    for (y = 0; y < 16u; ++y) {
        for (x = 0; x < 16u; ++x) {
            h_texels[4][y * 16u + x] = KET_OPAQUE | (1u + ((x + y) % 6u));
        }
    }
    /* image 5: direct 4x4, every alpha under half (the see-through) */
    for (i = 0; i < 16u; ++i) {
        const uint32_t a = 64u + 32u * (i % 3u); /* 64, 96, 128 */
        h_texels[5][i] = (a << 24) | ((i * 37u + 0x101u) & 0xffffffu);
    }
    /* image 6: indexed 3x3, every texel distinct (the u = (fx-ex)*iw/ew boundaries) */
    for (i = 0; i < 9u; ++i) {
        h_texels[6][i] = KET_OPAQUE | (1u + i);
    }
}

static void set_el(uint32_t *w, uint slot, float x, float y, float ew, float eh, uint image, uint iw, uint ih)
{
    memset(w, 0, KE_WORDS * 4u);
    w[KE_SLOT] = slot;
    memcpy(&w[KE_X], &(float){x}, 4);
    memcpy(&w[KE_Y], &(float){y}, 4);
    memcpy(&w[KE_W], &(float){ew}, 4);
    memcpy(&w[KE_H], &(float){eh}, 4);
    w[KE_IMAGE] = image;
    w[KE_IW] = iw;
    w[KE_IH] = ih;
}

#define OPAQUE_LAYER (KD_OPAQUE | 0x421fu) /* the layer's own colour, shown */

int main(void)
{
    static Case cases[] = {
        {"opaque over opaque (the stack order)",
         .count = 2, .banded_mask = 0x4u, .n_colours = 2,
         .colours = {0u, OPAQUE_LAYER}, .x0 = 8, .y0 = 8, .x1 = 22, .y1 = 22},
        {"direct 0<a<1 over an opaque index, over the layer",
         .count = 2, .banded_mask = 0x2u, .n_colours = 2,
         .colours = {0u, OPAQUE_LAYER}, .x0 = 8, .y0 = 8, .x1 = 22, .y1 = 22},
        {"see-through when the layer shows nothing",
         .count = 1, .banded_mask = 0x8u, .n_colours = 2,
         .colours = {0u, OPAQUE_LAYER}, .x0 = 28, .y0 = 38, .x1 = 40, .y1 = 50},
        {"four deep in one slot, an opaque index part way down",
         .count = 4, .banded_mask = 0x2u, .n_colours = 2,
         .colours = {0u, OPAQUE_LAYER}, .x0 = 8, .y0 = 8, .x1 = 24, .y1 = 24},
        {"elements overlapping across slots",
         .count = 3, .banded_mask = 0xeu, .n_colours = 2,
         .colours = {0u, OPAQUE_LAYER}, .x0 = 8, .y0 = 8, .x1 = 24, .y1 = 24},
        {"the extended palette's slot",
         .count = 1, .banded_mask = 0x2u, .n_colours = 2,
         .layer_kind = {0u, 2u << KDL_EXT_SLOT_SHIFT, 0u, 0u},
         .colours = {0u, OPAQUE_LAYER}, .x0 = 8, .y0 = 8, .x1 = 20, .y1 = 20},
        {"fractional edges (the rect against the rasterizer)",
         .count = 2, .banded_mask = 0x4u, .n_colours = 2,
         .colours = {0u, OPAQUE_LAYER}, .x0 = 8, .y0 = 18, .x1 = 24, .y1 = 30},
        {"iw/ew the frag's fw rounds (the u boundaries)",
         .count = 2, .banded_mask = 0x2u, .n_colours = 2,
         .colours = {0u, OPAQUE_LAYER}, .x0 = 18, .y0 = 18, .x1 = 30, .y1 = 28},
        {"dots: a solid block at a fractional left edge", /* the seam the guard skips */
         .count = 1, .banded_mask = 0x2u, .n_colours = 2, .dots = 1,
         .colours = {0u, OPAQUE_LAYER}, .x0 = 14, .y0 = 14, .x1 = 50, .y1 = 50},
        {"dots: a gradient block (each dot its own verdict)",
         .count = 1, .banded_mask = 0x4u, .n_colours = 1, .dots = 1,
         .colours = {0u}, .x0 = 14, .y0 = 14, .x1 = 34, .y1 = 34},
    };
    uint ci;
    init_memories();
    /* the cases' own elements */
    set_el(cases[0].elements[0], 2, 10.0f, 10.0f, 8.0f, 8.0f, 2u, 8u, 8u);
    set_el(cases[0].elements[1], 2, 12.0f, 12.0f, 8.0f, 8.0f, 4u, 16u, 16u);
    set_el(cases[1].elements[0], 1u | KES_DIRECT, 10.0f, 10.0f, 8.0f, 8.0f, 0u, 8u, 8u);
    set_el(cases[1].elements[1], 1u, 12.0f, 12.0f, 8.0f, 8.0f, 2u, 8u, 8u);
    set_el(cases[2].elements[0], 3u | KES_DIRECT, 30.0f, 40.0f, 8.0f, 8.0f, 5u, 4u, 4u);
    set_el(cases[3].elements[0], 1u | KES_DIRECT, 10.0f, 10.0f, 8.0f, 8.0f, 1u, 8u, 8u);
    set_el(cases[3].elements[1], 1u | KES_DIRECT, 11.0f, 11.0f, 8.0f, 8.0f, 0u, 8u, 8u);
    set_el(cases[3].elements[2], 1u, 12.0f, 12.0f, 8.0f, 8.0f, 2u, 8u, 8u);
    set_el(cases[3].elements[3], 1u, 13.0f, 13.0f, 8.0f, 8.0f, 3u, 16u, 16u);
    set_el(cases[4].elements[0], 1u, 10.0f, 10.0f, 8.0f, 8.0f, 2u, 8u, 8u);
    set_el(cases[4].elements[1], 2u, 12.0f, 12.0f, 8.0f, 8.0f, 4u, 16u, 16u);
    set_el(cases[4].elements[2], 3u | KES_DIRECT, 14.0f, 14.0f, 8.0f, 8.0f, 0u, 8u, 8u);
    set_el(cases[5].elements[0], 1u, 10.0f, 10.0f, 8.0f, 8.0f, 2u, 8u, 8u);
    set_el(cases[6].elements[0], 2u, 10.3f, 20.7f, 8.6f, 7.9f, 4u, 16u, 16u);
    set_el(cases[6].elements[1], 2u | KES_DIRECT, 12.1f, 22.3f, 6.5f, 5.5f, 0u, 8u, 8u);
    set_el(cases[7].elements[0], 1u, 20.0f, 20.0f, 7.0f, 5.0f, 6u, 3u, 3u);
    set_el(cases[7].elements[1], 1u | KES_DIRECT, 22.0f, 21.0f, 6.0f, 6.0f, 5u, 4u, 4u);
    set_el(cases[8].elements[0], 1u, 16.5f, 16.0f, 32.0f, 32.0f, 3u, 16u, 16u);
    set_el(cases[9].elements[0], 2u, 16.5f, 16.25f, 16.0f, 16.0f, 4u, 16u, 16u);
    for (ci = 0u; ci < sizeof(cases) / sizeof(cases[0]); ++ci) {
        const uint32_t before_faults = n_faults, before_storage = n_storage;
        diff_case(&cases[ci]);
        if (cases[ci].dots) {
            dots_case(&cases[ci]);
        }
        printf("%s: %s (%u in the 8-bit step's range)\n", cases[ci].name,
               n_faults == before_faults ? "OK" : "FAIL", n_storage - before_storage);
    }
    printf("%u places checked: %u exact, %u in the rgba8 store's range (worst channel delta %d), "
           "%u faults, %u dots-edge\n",
           n_checked, n_exact, n_storage, n_worst_storage, n_faults, n_dots_edge);
    if (n_dots_edge != 0u) {
        printf("FINDING (PASS_DOTS): %u dot(s) straddling a band rect's left/top edge composed once "
               "with no element: kd_element_band_at's rect guard returning before the same-test (0a's "
               "conviction, since fixed) is back -- a regression. A <= 1-DS-pixel seam at every "
               "fractional element edge, dots pass only.\n",
               n_dots_edge);
    }
    /* 0a's latent condition, measured: the atlas' N is the largest N ever composed
     * (khdays_compose2d_nx_largest); a composition at a smaller N asks for places on a
     * 1/scale grid but reads the atlas' 1/bn one -- a different texel. The card composes
     * both screens at one N (largest == scale, exact); this sleeps until a per-screen N. */
    {
        const Case *const fc = &cases[6];
        uint32_t skewed = 0u, checked = 0u;
        int x, row, gy, gx, s;
        build_case(fc);
        part = 1u << 28;
        h_scale = 2u;
        for (row = fc->y0; row < fc->y1; ++row) {
            for (x = fc->x0; x < fc->x1; ++x) {
                for (gy = 0; gy < 2; ++gy) {
                    for (gx = 0; gx < 2; ++gx) {
                        for (s = 0; s < 4; ++s) {
                            uint w, b;
                            if ((fc->banded_mask & (1u << s)) == 0u) {
                                continue;
                            }
                            h_fx = (uint)gx;
                            h_fy = (uint)gy;
                            w = kd_element_layer_walk(s, x, row, 0u);
                            b = kd_element_layer(s, x, row, 0u);
                            ++checked;
                            if (!same_colour(w, b)) {
                                ++skewed;
                            }
                        }
                    }
                }
            }
        }
        printf("scale 2 against the atlas' 4 (latent, both screens at one N today): "
               "%u of %u places read a different texel\n",
               skewed, checked);
    }
    return n_faults != 0u ? 1 : 0;
}
