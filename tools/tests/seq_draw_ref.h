/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The HUD pictures' drawing as it was before seq_draw.h (30 Dec 2026), kept as seq_draw_test.c's reference: each texel
 * through every quad, one channel at a time. Not built into the game. */
typedef struct {
    float r, g, b, a;
} C4;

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
    C4 c0, c1, c2, c3;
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

static C4 unpack(uint32_t t)
{
    C4 c = {(float)(t & 255u), (float)((t >> 8) & 255u), (float)((t >> 16) & 255u), (float)(t >> 24)};
    return c;
}

static uint32_t channel(float v)
{
    v = v < 0.0f ? 0.0f : v > 255.0f ? 255.0f : v;
    return (uint32_t)(v + 0.5f);
}

static uint32_t pack(C4 c)
{
    return channel(c.r) | (channel(c.g) << 8) | (channel(c.b) << 16) | (channel(c.a) << 24);
}

static C4 texel(Pic p, int x, int y)
{
    x = x < 0 ? 0 : x >= p.w ? p.w - 1 : x;
    y = y < 0 ? 0 : y >= p.h ? p.h - 1 : y;
    return unpack(p.rgba[(size_t)y * (size_t)p.w + (size_t)x]);
}

static C4 lerp4(C4 a, C4 b, float f)
{
    C4 c = {a.r + (b.r - a.r) * f, a.g + (b.g - a.g) * f, a.b + (b.b - a.b) * f, a.a + (b.a - a.a) * f};
    return c;
}

static C4 texture(Pic p, float u, float v, int filtered)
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
    return lerp4(lerp4(texel(p, x, y), texel(p, x + 1, y), fx), lerp4(texel(p, x, y + 1), texel(p, x + 1, y + 1), fx),
                 fy);
}

static C4 over(C4 dst, C4 src)
{
    const float a = src.a / 255.0f, b = dst.a / 255.0f * (1.0f - a), total = a + b;
    C4 c = {0, 0, 0, 0};
    if (total != 0.0f) {
        c.r = (src.r * a + dst.r * b) / total;
        c.g = (src.g * a + dst.g * b) / total;
        c.b = (src.b * a + dst.b * b) / total;
        c.a = total * 255.0f;
    }
    return c;
}

static C4 blend_with(C4 dst, C4 src, uint32_t blend)
{
    C4 result = over(dst, src);
    const float k = src.a / 255.0f;
    if (blend == 1u) {
        result.r = dst.r + src.r * k;
        result.g = dst.g + src.g * k;
        result.b = dst.b + src.b * k;
    } else if (blend == 2u) {
        result.r = dst.r - src.r * k;
        result.g = dst.g - src.g * k;
        result.b = dst.b - src.b * k;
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
        d->c0 = unpack(word(base + 4u));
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

/* seq_sample: quad q's colour at `at` (0: not drawn there) */
static int sample(uint32_t q, int x, int y, float atx, float aty, uint32_t *depth, C4 *src, uint32_t *blend)
{
    const Quad *d = &quads[q];
    if (x < d->x0 || x > d->x1 || y < d->y0 || y > d->y1) {
        return 0;
    }
    const float dx = atx - d->p0x, dy = aty - d->p0y, det = d->det;
    const float sn = dx * d->by - dy * d->bx, tn = d->ax * dy - d->ay * dx;
    if (det > 0.0f ? (sn < 0.0f || sn >= det || tn < 0.0f || tn >= det)
                   : (sn > 0.0f || sn <= det || tn > 0.0f || tn <= det)) {
        return 0;
    }
    const float s = sn / det, t = tn / det;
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
    const C4 c0 = d->c0, c1 = d->c1, c2 = d->c2, c3 = d->c3;
    C4 tint;
    if (s + t <= 1.0f) {
        tint.r = c0.r + (c1.r - c0.r) * s + (c2.r - c0.r) * t;
        tint.g = c0.g + (c1.g - c0.g) * s + (c2.g - c0.g) * t;
        tint.b = c0.b + (c1.b - c0.b) * s + (c2.b - c0.b) * t;
        tint.a = c0.a + (c1.a - c0.a) * s + (c2.a - c0.a) * t;
    } else {
        tint.r = c3.r + (c2.r - c3.r) * (1.0f - s) + (c1.r - c3.r) * (1.0f - t);
        tint.g = c3.g + (c2.g - c3.g) * (1.0f - s) + (c1.g - c3.g) * (1.0f - t);
        tint.b = c3.b + (c2.b - c3.b) * (1.0f - s) + (c1.b - c3.b) * (1.0f - t);
        tint.a = c3.a + (c2.a - c3.a) * (1.0f - s) + (c1.a - c3.a) * (1.0f - t);
    }
    C4 c = {255.0f, 255.0f, 255.0f, 255.0f};
    if (flags & 8u) {
        c = texture(d->atlas, (d->u0 + (d->u1 - d->u0) * s + (d->u2 - d->u0) * t) * d->uscale,
                    (d->v0 + (d->v1 - d->v0) * s + (d->v2 - d->v0) * t) * d->vscale, (flags & 16u) != 0);
    }
    c.r = c.r * tint.r / 128.0f;
    c.g = c.g * tint.g / 128.0f;
    c.b = c.b * tint.b / 128.0f;
    c.a = c.a * tint.a / 128.0f;
    c.r = c.r < 0.0f ? 0.0f : c.r > 255.0f ? 255.0f : c.r;
    c.g = c.g < 0.0f ? 0.0f : c.g > 255.0f ? 255.0f : c.g;
    c.b = c.b < 0.0f ? 0.0f : c.b > 255.0f ? 255.0f : c.b;
    c.a = c.a < 0.0f ? 0.0f : c.a > 255.0f ? 255.0f : c.a;
    *src = c;
    *blend = d->blend;
    return 1;
}

static C4 text_over(C4 colour, float atx, float aty, Pic face, Pic hd_face)
{
    if (word(KSI_FACE) == 0xffffffffu) {
        return colour;
    }
    const float fx = atx - number(KSI_FACE_X), fy = aty - number(KSI_FACE_Y);
    const int text = word(KSI_TEXT_INSERT) != 0;
    const float scale = text ? number(KSI_TEXT_SCALE) : 1.0f;
    if (text) {
        const float cx = atx - number(KSI_TEXT_CLIP_X), cy = aty - number(KSI_TEXT_CLIP_Y);
        if (cx < 0.0f || cy < 0.0f || cx >= number(KSI_TEXT_CLIP_W) || cy >= number(KSI_TEXT_CLIP_H)) {
            return colour;
        }
    }
    if (fx >= 0.0f && fy >= 0.0f && fx < number(KSI_FACE_W) && fy < number(KSI_FACE_H)) {
        const int x = (int)floorf(fx / scale), y = (int)floorf(fy / scale);
        C4 src = texel(face, x, y);
        if (text) {
            src.a *= number(KSI_TEXT_ALPHA);
        }
        colour = over(colour, src);
        if (word(KSI_HD_FACE) != 0xffffffffu) {
            colour = over(colour, texel(hd_face, x, y));
        }
    }
    return colour;
}

/* RadarRect's 80x80 alpha centre and mirrored 8-texel strips and corners in radar.tm2 */
static float radar_alpha(float px, float py, Pic mask)
{
    const int left = px < 8.0f, right = px >= 88.0f, top = py < 8.0f, bottom = py >= 88.0f;
    float u, v;
    if (!left && !right && !top && !bottom) {
        return number(KSI_RADAR_ALPHA);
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
    return texture(mask, u * (float)mask.w / 64.0f, v * (float)mask.h / 16.0f, 1).a / 255.0f *
           number(KSI_RADAR_ALPHA);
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

/* Rows `first`, first + step, ... of the picture: each texel the program's quads in order, only those
 * whose box holds the row looked at (the same texels as testing them all). */
static void draw_rows(int first, int step)
{
    uint32_t active[KSI_MAX_QUADS];
    const uint32_t count = rows.count, insert = rows.insert;
    const int h = rows.half ? 2 : 1;
    const int x_from = rows.part ? rows.x0 & ~(h - 1) : 0, x_to = rows.part ? rows.x1 : rows.width;
    for (int y = first * h; y < rows.height; y += step * h) {
        if (rows.part && (y + h <= rows.y0 || y >= rows.y1)) {
            continue;
        }
        const float aty = (float)y + 0.5f;
        uint32_t n = 0;
        for (uint32_t q = 0; q < count; ++q) {
            if (y >= quads[q].y0 && y <= quads[q].y1) {
                active[n++] = q;
            }
        }
        if (rows.yield) {
            svcSleepThread(YieldType_WithoutCoreMigration); /* a row (~0.5 ms) at most before a waiting equal */
        }
        for (int x = x_from; x < x_to; x += h) {
            const float atx = (float)x + 0.5f;
            uint32_t depth = 0;
            int inserted = 0;
            C4 colour = {0.0f, 0.0f, 0.0f, rows.radar != 0 ? 255.0f : 0.0f};
            for (uint32_t i = 0; i < n; ++i) {
                const uint32_t q = active[i];
                C4 src;
                uint32_t blend;
                if (!inserted && insert != 0 && q >= insert - 1u) {
                    colour = text_over(colour, atx, aty, rows.face, rows.hd_face);
                    inserted = 1;
                }
                if (sample(q, x, y, atx, aty, &depth, &src, &blend)) {
                    colour = blend_with(colour, src, blend);
                }
            }
            if (insert == 0 || (!inserted && insert - 1u <= count)) {
                colour = text_over(colour, atx, aty, rows.face, rows.hd_face);
            }
            if (rows.radar != 0) {
                colour.a *= radar_alpha(atx / rows.scale, aty / rows.scale, rows.mask);
            }
            const uint32_t texel = pack(colour);
            if (rows.shrink) {
                rows.out[(size_t)(y >> 1) * (size_t)rows.stride + (size_t)(x >> 1)] = texel;
                continue;
            }
            uint32_t *const at = rows.out + (size_t)y * (size_t)rows.stride + (size_t)x;
            at[0] = texel;
            if (h == 2) {
                const int right = x + 1 < rows.width, below = y + 1 < rows.height;
                if (right) {
                    at[1] = texel;
                }
                if (below) {
                    at[rows.stride] = texel;
                    if (right) {
                        at[rows.stride + 1] = texel;
                    }
                }
            }
        }
    }
}
