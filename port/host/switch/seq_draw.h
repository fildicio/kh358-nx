/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The texels of the KH2 HUD's sequence images on the CPU (sequence_switch.c's): port/shaders/kh2_sequence.hlsl and
 * kh2_sequence_sample.hlsli, four channels at a time, and only where a quad or the text can draw. Against the plain way,
 * one channel at a time through every quad (tools/tests/seq_draw_ref.h): tools/tests/seq_draw_test.sh.
 * One drawing at a time: its state is static. The includer has pic() (a texture's texels by its id) and
 * KHDAYS_SEQ_YIELD(). */
#ifndef KHDAYS_SEQ_DRAW_H
#define KHDAYS_SEQ_DRAW_H
#include <math.h>
#include <stdint.h>
#include <string.h>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif
#include "../../gfx/sequence_image.h"

typedef float V4 __attribute__((vector_size(16))); /* r, g, b, a: 0..255 */

typedef struct {
    const uint32_t *rgba;
    int w, h;
} Pic;

/* A quad made ready: its corner and edges in output texels, their determinant, and its box. */
typedef struct {
    float p0x, p0y, ax, ay, bx, by, det;
    int x0, y0, x1, y1;
    /* the words sample() reads, looked up once per picture instead of once per texel */
    uint32_t flags, z, blend;
    int flat;     /* its corners' colours are one (c0) */
    int no_tint;  /* and that one is 128,128,128,128: the texture as it is */
    V4 c0, c1, c2, c3;
    Pic atlas;
    float u0, v0, u1, v1, u2, v2, uscale, vscale;
} Quad;

static const uint32_t white = 0xffffffffu; /* hd_deko3d.c's WHITE: an absent picture's one texel */
static const unsigned *program;
static Quad quads[KSI_MAX_QUADS];

static Pic pic(uint32_t id);

static uint32_t word(uint32_t at)
{
    return program[at];
}

static float number(uint32_t at)
{
    float f;
    memcpy(&f, &program[at], 4);
    return f;
}

static inline V4 unpack(uint32_t t)
{
#ifdef __ARM_NEON
    const uint8x8_t bytes = vreinterpret_u8_u32(vdup_n_u32(t));
    return (V4)vcvtq_f32_u32(vmovl_u16(vget_low_u16(vmovl_u8(bytes))));
#else
    const V4 c = {(float)(t & 255u), (float)((t >> 8) & 255u), (float)((t >> 16) & 255u), (float)(t >> 24)};
    return c;
#endif
}

static inline V4 clamped(V4 c)
{
#ifdef __ARM_NEON
    return (V4)vminq_f32(vmaxq_f32((float32x4_t)c, vdupq_n_f32(0.0f)), vdupq_n_f32(255.0f));
#else
    for (int i = 0; i < 4; ++i) {
        c[i] = c[i] < 0.0f ? 0.0f : c[i] > 255.0f ? 255.0f : c[i];
    }
    return c;
#endif
}

static inline uint32_t pack(V4 c)
{
    c = clamped(c) + 0.5f;
#ifdef __ARM_NEON
    const uint16x4_t half = vmovn_u32(vcvtq_u32_f32((float32x4_t)c));
    return vget_lane_u32(vreinterpret_u32_u8(vmovn_u16(vcombine_u16(half, half))), 0);
#else
    return (uint32_t)c[0] | ((uint32_t)c[1] << 8) | ((uint32_t)c[2] << 16) | ((uint32_t)c[3] << 24);
#endif
}

static inline V4 texel(Pic p, int x, int y)
{
    x = x < 0 ? 0 : x >= p.w ? p.w - 1 : x;
    y = y < 0 ? 0 : y >= p.h ? p.h - 1 : y;
    return unpack(p.rgba[(size_t)y * (size_t)p.w + (size_t)x]);
}

static inline V4 texture(Pic p, float u, float v, int filtered)
{
    u = u < 0.0f ? 0.0f : u > (float)p.w ? (float)p.w : u;
    v = v < 0.0f ? 0.0f : v > (float)p.h ? (float)p.h : v;
    if (!filtered) {
        return texel(p, (int)floorf(u), (int)floorf(v));
    }
    u -= 0.5f;
    v -= 0.5f;
    const int x = (int)floorf(u), y = (int)floorf(v);
    const float fx = u - (float)x, fy = v - (float)y;
    uint32_t t00, t10, t01, t11;
    if (x >= 0 && y >= 0 && x + 1 < p.w && y + 1 < p.h) { /* inside: no clamping */
        const uint32_t *at = p.rgba + (size_t)y * (size_t)p.w + (size_t)x;
        t00 = at[0], t10 = at[1], t01 = at[p.w], t11 = at[p.w + 1];
    } else {
        const int xa = x < 0 ? 0 : x >= p.w ? p.w - 1 : x, xb = x + 1 < 0 ? 0 : x + 1 >= p.w ? p.w - 1 : x + 1;
        const int ya = y < 0 ? 0 : y >= p.h ? p.h - 1 : y, yb = y + 1 < 0 ? 0 : y + 1 >= p.h ? p.h - 1 : y + 1;
        const uint32_t *upper = p.rgba + (size_t)ya * (size_t)p.w, *lower = p.rgba + (size_t)yb * (size_t)p.w;
        t00 = upper[xa], t10 = upper[xb], t01 = lower[xa], t11 = lower[xb];
    }
    if (t00 == t10 && t00 == t01 && t00 == t11) {
        return unpack(t00); /* one colour (a clear margin, a flat bar): nothing to mix */
    }
    const V4 a = unpack(t00), b = unpack(t10), c = unpack(t01), d = unpack(t11);
    const V4 upper = a + (b - a) * fx, lower = c + (d - c) * fx;
    return upper + (lower - upper) * fy;
}

static inline V4 over(V4 dst, V4 src)
{
    const float a = src[3] / 255.0f, b = dst[3] / 255.0f * (1.0f - a), total = a + b;
    V4 c = {0, 0, 0, 0};
    if (total != 0.0f) {
        c = (src * a + dst * b) / total;
        c[3] = total * 255.0f;
    }
    return c;
}

static inline V4 blend_with(V4 dst, V4 src, uint32_t blend)
{
    if (src[3] == 255.0f && blend != 1u && blend != 2u) {
        return unpack(pack(src)); /* solid: what is under it does not show */
    }
    V4 result = over(dst, src);
    if (blend == 1u || blend == 2u) {
        const float k = src[3] / 255.0f, alpha = result[3];
        result = blend == 1u ? dst + src * k : dst - src * k;
        result[3] = alpha;
    }
    return unpack(pack(result));
}

static void prepare(uint32_t count)
{
    const float scale = number(KSI_SCALE), vx = number(KSI_VIEW_X), vy = number(KSI_VIEW_Y);
    for (uint32_t q = 0; q < count; ++q) {
        const uint32_t base = KSI_HEADER + q * KSI_QUAD_WORDS;
        Quad *d = &quads[q];
        float xs[4], ys[4];
        for (int c = 0; c < 4; ++c) {
            xs[c] = number(base + (uint32_t)c * 5u) * scale + vx;
            ys[c] = number(base + (uint32_t)c * 5u + 1u) * scale + vy;
        }
        d->p0x = xs[0];
        d->p0y = ys[0];
        d->ax = xs[1] - xs[0];
        d->ay = ys[1] - ys[0];
        d->bx = xs[2] - xs[0];
        d->by = ys[2] - ys[0];
        d->det = d->ax * d->by - d->ay * d->bx;
        /* the parallelogram p0 + s*a + t*b's box, a texel wider each side (texel centres are tested) */
        float lx = xs[0], hx = xs[0], ly = ys[0], hy = ys[0];
        const float ex[3] = {xs[1], xs[2], xs[0] + d->ax + d->bx}, ey[3] = {ys[1], ys[2], ys[0] + d->ay + d->by};
        for (int c = 0; c < 3; ++c) {
            lx = ex[c] < lx ? ex[c] : lx;
            hx = ex[c] > hx ? ex[c] : hx;
            ly = ey[c] < ly ? ey[c] : ly;
            hy = ey[c] > hy ? ey[c] : hy;
        }
        d->x0 = (int)floorf(lx) - 1;
        d->y0 = (int)floorf(ly) - 1;
        d->x1 = (int)ceilf(hx) + 1;
        d->y1 = (int)ceilf(hy) + 1;
        if (fabsf(d->det) < 1e-8f) {
            d->x0 = 1; /* an empty box: sample() never draws it */
            d->x1 = 0;
        }
        d->flags = word(base + KSI_FLAGS);
        d->z = word(base + KSI_DEPTH);
        d->blend = word(base + KSI_BLEND);
        const uint32_t colour = word(base + 4u);
        d->flat = word(base + 9u) == colour && word(base + 14u) == colour && word(base + 19u) == colour;
        d->no_tint = d->flat && colour == 0x80808080u;
        d->c0 = unpack(colour);
        d->c1 = unpack(word(base + 9u));
        d->c2 = unpack(word(base + 14u));
        d->c3 = unpack(word(base + 19u));
        d->atlas = pic(0xffffffffu);
        d->uscale = d->vscale = 1.0f;
        if (d->flags & 8u) {
            const int radar_icon = word(KSI_RADAR_MASK) != 0 && q > 0;
            d->atlas = pic(radar_icon ? word(KSI_RADAR_ICONS) : word(KSI_ATLAS));
            const float lw = (float)(radar_icon ? word(KSI_RADAR_ICON_W) : word(KSI_LOGICAL_W));
            const float lh = (float)(radar_icon ? word(KSI_RADAR_ICON_H) : word(KSI_LOGICAL_H));
            d->uscale = (float)d->atlas.w / lw;
            d->vscale = (float)d->atlas.h / lh;
        }
        d->u0 = number(base + 2u);
        d->v0 = number(base + 3u);
        d->u1 = number(base + 7u);
        d->v1 = number(base + 8u);
        d->u2 = number(base + 12u);
        d->v2 = number(base + 13u);
    }
}

/* seq_sample: quad d's colour at `at` (0: not drawn there) */
static inline int sample(const Quad *d, int x, float atx, float aty, uint32_t *depth, V4 *src)
{
    if (x < d->x0 || x > d->x1) {
        return 0; /* (its rows are the caller's: draw_rows keeps the quads of the row) */
    }
    const float dx = atx - d->p0x, dy = aty - d->p0y, det = d->det;
    const float sn = dx * d->by - dy * d->bx, tn = d->ax * dy - d->ay * dx;
    if (det > 0.0f ? (sn < 0.0f || sn >= det || tn < 0.0f || tn >= det)
                   : (sn > 0.0f || sn <= det || tn > 0.0f || tn <= det)) {
        return 0;
    }
    const uint32_t flags = d->flags, z = d->z;
    if ((flags & 1u) && z < *depth) {
        return 0;
    }
    if (flags & 2u) {
        *depth = z;
    }
    if ((flags & 4u) == 0) {
        return 0;
    }
    const float s = sn / det, t = tn / det;
    V4 c = {255.0f, 255.0f, 255.0f, 255.0f};
    if (flags & 8u) {
        c = texture(d->atlas, (d->u0 + (d->u1 - d->u0) * s + (d->u2 - d->u0) * t) * d->uscale,
                    (d->v0 + (d->v1 - d->v0) * s + (d->v2 - d->v0) * t) * d->vscale, (flags & 16u) != 0);
    }
    if (!d->no_tint) {
        V4 tint = d->c0;
        if (!d->flat) {
            tint = s + t <= 1.0f ? d->c0 + (d->c1 - d->c0) * s + (d->c2 - d->c0) * t
                                 : d->c3 + (d->c2 - d->c3) * (1.0f - s) + (d->c1 - d->c3) * (1.0f - t);
        }
        c = c * tint / 128.0f;
    }
    *src = clamped(c);
    return 1;
}

/* The picture being drawn, as draw_rows reads it (the window thread and the helper alike). */
static struct {
    Pic face, hd_face, mask;
    float scale;
    uint32_t *out;
    int width, height, stride;
    uint32_t count, insert, radar;
    int yield; /* the async worker's: core 2's other threads go between its rows */
    int part, x0, y0, x1, y1; /* part: only the texels x0 <= x < x1, y0 <= y < y1 (draw_job's changed box) */
    int half; /* seq_half: one texel worked out per 2x2 block, copied to the other three */
    int shrink; /* with half: that texel written once into a half-size picture (seq_3d) */
} rows;

/* The program's text face (KSI_FACE...), read once a call of draw_rows. */
typedef struct {
    int on, text, hd;
    float x, y, w, h, scale, alpha, cx, cy, cw, ch;
} Text;

static Text text_of(void)
{
    Text t;
    memset(&t, 0, sizeof(t));
    t.on = word(KSI_FACE) != 0xffffffffu;
    if (t.on) {
        t.text = word(KSI_TEXT_INSERT) != 0;
        t.hd = word(KSI_HD_FACE) != 0xffffffffu;
        t.x = number(KSI_FACE_X), t.y = number(KSI_FACE_Y), t.w = number(KSI_FACE_W), t.h = number(KSI_FACE_H);
        t.scale = t.text ? number(KSI_TEXT_SCALE) : 1.0f;
        t.alpha = t.text ? number(KSI_TEXT_ALPHA) : 1.0f;
        t.cx = number(KSI_TEXT_CLIP_X), t.cy = number(KSI_TEXT_CLIP_Y);
        t.cw = number(KSI_TEXT_CLIP_W), t.ch = number(KSI_TEXT_CLIP_H);
    }
    return t;
}

static inline V4 text_over(const Text *t, V4 colour, float atx, float aty)
{
    if (!t->on) {
        return colour;
    }
    const float fx = atx - t->x, fy = aty - t->y;
    if (t->text) {
        const float cx = atx - t->cx, cy = aty - t->cy;
        if (cx < 0.0f || cy < 0.0f || cx >= t->cw || cy >= t->ch) {
            return colour;
        }
    }
    if (fx >= 0.0f && fy >= 0.0f && fx < t->w && fy < t->h) {
        const int x = (int)floorf(fx / t->scale), y = (int)floorf(fy / t->scale);
        V4 src = texel(rows.face, x, y);
        if (t->text) {
            src[3] *= t->alpha;
        }
        colour = over(colour, src);
        if (t->hd) {
            colour = over(colour, texel(rows.hd_face, x, y));
        }
    }
    return colour;
}

/* RadarRect's 80x80 alpha centre and mirrored 8-texel strips and corners in radar.tm2 */
static float radar_alpha(float px, float py, Pic mask, float alpha)
{
    const int left = px < 8.0f, right = px >= 88.0f, top = py < 8.0f, bottom = py >= 88.0f;
    float u, v;
    if (!left && !right && !top && !bottom) {
        return alpha;
    }
    if ((left || right) && (top || bottom)) {
        u = left ? 7.5f - px * 0.875f : 0.5f + (px - 88.0f) * 0.875f;
        v = top ? 15.5f - py * 0.875f : 8.5f + (py - 88.0f) * 0.875f;
    } else if (top || bottom) {
        u = 24.5f + (px - 8.0f) * 7.0f / 80.0f;
        v = top ? 0.5f + py * 0.875f : 7.5f - (py - 88.0f) * 0.875f;
    } else {
        u = left ? 7.5f - px * 0.875f : 0.5f + (px - 88.0f) * 0.875f;
        v = 0.5f + (py - 8.0f) * 7.0f / 80.0f;
    }
    return texture(mask, u * (float)mask.w / 64.0f, v * (float)mask.h / 16.0f, 1)[3] / 255.0f * alpha;
}

enum { SEQ_COVER = 4096 }; /* a row this wide at most has its empty texels passed over */

static void cover(uint8_t *covered, int from, int to)
{
    from = from < 0 ? 0 : from;
    to = to >= rows.width ? rows.width - 1 : to;
    if (from <= to) {
        memset(covered + from, 1, (size_t)(to - from + 1));
    }
}

/* Rows `first`, first + step, ... of the picture: each texel the program's quads in order, only those
 * whose box holds it (the same texels as testing them all). */
static void draw_rows(int first, int step)
{
    uint32_t active[KSI_MAX_QUADS];
    uint8_t covered[SEQ_COVER];
    const Text text = text_of();
    const float alpha = rows.radar != 0 ? number(KSI_RADAR_ALPHA) : 1.0f;
    const uint32_t count = rows.count, insert = rows.insert;
    const int h = rows.half ? 2 : 1;
    const int x_from = rows.part ? rows.x0 & ~(h - 1) : 0, x_to = rows.part ? rows.x1 : rows.width;
    /* a texel no quad's box and no text holds is clear (never the radar's: its ground is black) */
    const int passes = rows.radar == 0 && rows.width <= SEQ_COVER;
    for (int y = first * h; y < rows.height; y += step * h) {
        if (rows.part && (y + h <= rows.y0 || y >= rows.y1)) {
            continue;
        }
        const float aty = (float)y + 0.5f;
        uint32_t n = 0;
        if (passes) {
            memset(covered, 0, (size_t)rows.width);
            if (text.on && aty - text.y > -2.0f && aty - text.y < text.h + 2.0f) {
                const float from = text.x - 2.0f, to = text.x + text.w + 2.0f;
                cover(covered, from > 0.0f ? (int)from : 0, to < (float)rows.width ? (int)to : rows.width - 1);
            }
        }
        for (uint32_t q = 0; q < count; ++q) {
            if (y >= quads[q].y0 && y <= quads[q].y1) {
                active[n++] = q;
                if (passes) {
                    cover(covered, quads[q].x0, quads[q].x1);
                }
            }
        }
        if (rows.yield) {
            KHDAYS_SEQ_YIELD(); /* a row (~0.5 ms) at most before a waiting equal */
        }
        for (int x = x_from; x < x_to; x += h) {
            uint32_t made = 0;
            if (!passes || covered[x]) {
                const float atx = (float)x + 0.5f;
                uint32_t depth = 0;
                int inserted = 0;
                V4 colour = {0.0f, 0.0f, 0.0f, rows.radar != 0 ? 255.0f : 0.0f};
                for (uint32_t i = 0; i < n; ++i) {
                    const uint32_t q = active[i];
                    V4 src;
                    if (!inserted && insert != 0 && q >= insert - 1u) {
                        colour = text_over(&text, colour, atx, aty);
                        inserted = 1;
                    }
                    if (sample(&quads[q], x, atx, aty, &depth, &src)) {
                        colour = blend_with(colour, src, quads[q].blend);
                    }
                }
                if (insert == 0 || (!inserted && insert - 1u <= count)) {
                    colour = text_over(&text, colour, atx, aty);
                }
                if (rows.radar != 0) {
                    colour[3] *= radar_alpha(atx / rows.scale, aty / rows.scale, rows.mask, alpha);
                }
                made = pack(colour);
            }
            if (rows.shrink) {
                rows.out[(size_t)(y >> 1) * (size_t)rows.stride + (size_t)(x >> 1)] = made;
                continue;
            }
            uint32_t *const at = rows.out + (size_t)y * (size_t)rows.stride + (size_t)x;
            at[0] = made;
            if (h == 2) {
                const int right = x + 1 < rows.width, below = y + 1 < rows.height;
                if (right) {
                    at[1] = made;
                }
                if (below) {
                    at[rows.stride] = made;
                    if (right) {
                        at[rows.stride + 1] = made;
                    }
                }
            }
        }
    }
}
#endif
