/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* seq_marks: what marks3d.comp.glsl draws a HUD sequence polygon of the 3D from (the Talk/Examine mark, the reticles,
 * the hearts, the prizes).
 *
 * raster3d.comp drew them too, but as it draws anything: each pixel walked its tile's list, read the polygon, its
 * corners and all of the program's quads from memory and worked their planes out again -- 5-9 ms of GPU a frame with
 * the mark beside Roxas, 21 at worst. (seq_3d's picture, one texel for all the quads, was lost from that shader when
 * 886b1feb regenerated it; at 188x168 it would also be softer than the quads, which are drawn at the target's own
 * size, and would blend its additive quads wrongly.) Here the CPU works them out once a frame, in the shader's own
 * order of operations, and the shader draws one polygon and only the quads that can reach it: the same pixels.
 * Pure C, host-tested against raster3d.comp itself by tools/tests/marks3d_metal_test.sh. */
#ifndef KHDAYS_MARKS3D_H
#define KHDAYS_MARKS3D_H

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "gfx/g3d.h"
#include "gfx/sequence_image.h"

#define KHDAYS_MARKS_VERTS 10 /* a clipped quad's most, with room */
#define KHDAYS_MARKS_MAX 48   /* polygons a frame; more are raster3d.comp's */

typedef struct KhdaysMarkQuad { /* std140, vec4 by vec4 */
    float p0x, p0y, det, unused;
    float ax, ay, bx, by;
    uint32_t flags, z, blend, unused2;
    float c0[4], c1[4], c2[4], c3[4];
    float u0, v0, du1, dv1;
    float du2, dv2, unused3, unused4;
} KhdaysMarkQuad;

typedef struct KhdaysMark { /* marks3d.comp.glsl's Mark, register for register */
    uint32_t width, height, quads, verts;
    uint32_t atlas, wbuffer, marker, fine;
    uint32_t depth_write, fog, over2d, unused;
    float opacity, ymin, ymax, unused2;
    float canvas_w, canvas_h, logical_w, logical_h;
    float at[KHDAYS_MARKS_VERTS][4];   /* x, y (target pixels), 1/w, z */
    float with[KHDAYS_MARKS_VERTS][4]; /* s/w, t/w, a/w */
    KhdaysMarkQuad quad[KSI_MAX_QUADS];
} KhdaysMark;

static inline uint32_t khdays_mark_bytes(const KhdaysMark *m)
{
    return (uint32_t)(offsetof(KhdaysMark, quad) + (m->quads ? m->quads : 1u) * sizeof(KhdaysMarkQuad));
}

static inline float khdays_mark_number(const KhdaysSequenceImage *im, uint32_t at)
{
    float f;
    memcpy(&f, &im->words[at], 4);
    return f;
}

static inline void khdays_mark_colour(float out[4], uint32_t t)
{
    out[0] = (float)(t & 255u);
    out[1] = (float)((t >> 8) & 255u);
    out[2] = (float)((t >> 16) & 255u);
    out[3] = (float)(t >> 24);
}

/* Whether marks3d.comp can draw polygon `p` as raster3d.comp would (else the frame's are raster3d.comp's) */
static inline int khdays_mark_can(const KhdaysG3dPolygon *p, const KhdaysSequenceImage *programs)
{
    const uint32_t program = p->pltt / 4u;
    return p->count <= KHDAYS_MARKS_VERTS && program < KSI_3D_PROGRAMS &&
           programs[program].words[KSI_RADAR_MASK] == 0u;
}

/* Polygon `p`'s parameters into *m and, in `count` (tiles_x * tiles_y), 1 on each tile one of its quads can show on.
 * `origin`: the DS column of the target's first, negated (khdays_raster3d_nx_submit's). 0: nothing of it to draw. */
static inline int khdays_mark_pack(KhdaysMark *m, uint32_t *count, const KhdaysG3dList *list, const KhdaysG3dPolygon *p,
                                   const KhdaysSequenceImage *programs, int origin, int scale, int width, int height,
                                   int fine, int tile, int tiles_x, int tiles_y)
{
    const KhdaysSequenceImage *im = &programs[p->pltt / 4u];
    const uint32_t total = im->words[KSI_COUNT];
    const float n = (float)scale, view_x = khdays_mark_number(im, KSI_VIEW_X), view_y = khdays_mark_number(im, KSI_VIEW_Y),
                size = khdays_mark_number(im, KSI_SCALE);
    float box[KSI_MAX_QUADS][4];
    float lo_x = 1e30f, hi_x = -1e30f, lo_y = 1e30f, hi_y = -1e30f, x0 = 1e30f, x1 = -1e30f;
    double map[3][3];
    int mapped = 0, tiles = 0;
    memset(count, 0, (size_t)(tiles_x * tiles_y) * sizeof(*count));
    memset(m, 0, offsetof(KhdaysMark, quad));
    if (im->words[KSI_OUTPUT] != p->pltt || total > KSI_MAX_QUADS || p->count < 1 || p->first < 0 ||
        p->first > list->nverts - p->count) {
        return 0;
    }
    m->width = (uint32_t)width;
    m->height = (uint32_t)height;
    m->verts = (uint32_t)p->count;
    m->atlas = im->words[KSI_ATLAS];
    m->wbuffer = (list->swap_params >> 1) & 1u;
    m->marker = ((uint32_t)p->flags >> 6) & 1u;
    m->fine = (uint32_t)(fine != 0);
    m->depth_write = (p->attr & 0x800u) != 0u && !m->marker;
    m->fog = (p->attr >> 15) & 1u;
    m->over2d = ((uint32_t)p->flags >> 3) & 1u;
    m->opacity = (float)((p->attr >> 16) & 31u) / 31.0f;
    m->ymin = p->ymin * n;
    m->ymax = p->ymax * n;
    m->canvas_w = (float)im->words[KSI_WIDTH];
    m->canvas_h = (float)im->words[KSI_HEIGHT];
    m->logical_w = (float)im->words[KSI_LOGICAL_W];
    m->logical_h = (float)im->words[KSI_LOGICAL_H];
    for (int k = 0; k < p->count; ++k) {
        const KhdaysG3dVertex *v = &list->verts[p->first + k];
        const float iw = 1.0f / v->w;
        const float cx = v->s / 128.0f * m->canvas_w, cy = v->t / 128.0f * m->canvas_h;
        m->at[k][0] = ((v->x - (float)origin) + (float)origin) * n; /* raster3d.comp's: the origin off, and on again */
        m->at[k][1] = v->y * n;
        m->at[k][2] = iw;
        m->at[k][3] = v->z;
        m->with[k][0] = v->s * iw;
        m->with[k][1] = v->t * iw;
        m->with[k][2] = v->a * iw;
        lo_x = cx < lo_x ? cx : lo_x;
        hi_x = cx > hi_x ? cx : hi_x;
        lo_y = cy < lo_y ? cy : lo_y;
        hi_y = cy > hi_y ? cy : hi_y;
        x0 = v->x < x0 ? v->x : x0;
        x1 = v->x > x1 ? v->x : x1;
    }
    for (uint32_t q = 0; q < total; ++q) {
        const uint32_t base = KSI_HEADER + q * KSI_QUAD_WORDS;
        KhdaysMarkQuad *d = &m->quad[m->quads];
        float *b = box[m->quads];
        const float px = khdays_mark_number(im, base) * size + view_x, py = khdays_mark_number(im, base + 1u) * size + view_y;
        const float ax = (khdays_mark_number(im, base + 5u) * size + view_x) - px;
        const float ay = (khdays_mark_number(im, base + 6u) * size + view_y) - py;
        const float bx = (khdays_mark_number(im, base + 10u) * size + view_x) - px;
        const float by = (khdays_mark_number(im, base + 11u) * size + view_y) - py;
        const float det = ax * by - ay * bx;
        /* its box in the canvas, a texel wider each side */
        b[0] = px + (ax < 0 ? ax : 0) + (bx < 0 ? bx : 0) - 1.0f;
        b[1] = px + (ax > 0 ? ax : 0) + (bx > 0 ? bx : 0) + 1.0f;
        b[2] = py + (ay < 0 ? ay : 0) + (by < 0 ? by : 0) - 1.0f;
        b[3] = py + (ay > 0 ? ay : 0) + (by > 0 ? by : 0) + 1.0f;
        if (fabsf(det) < 1e-8f || b[0] > hi_x || b[1] < lo_x || b[2] > hi_y || b[3] < lo_y) {
            continue; /* flat, or past what the polygon shows (a prize shows one column of its sheet) */
        }
        memset(d, 0, sizeof(*d));
        d->p0x = px;
        d->p0y = py;
        d->det = det;
        d->ax = ax;
        d->ay = ay;
        d->bx = bx;
        d->by = by;
        d->flags = im->words[base + KSI_FLAGS];
        d->z = im->words[base + KSI_DEPTH];
        d->blend = im->words[base + KSI_BLEND];
        khdays_mark_colour(d->c0, im->words[base + 4u]);
        khdays_mark_colour(d->c1, im->words[base + 9u]);
        khdays_mark_colour(d->c2, im->words[base + 14u]);
        khdays_mark_colour(d->c3, im->words[base + 19u]);
        d->u0 = khdays_mark_number(im, base + 2u);
        d->v0 = khdays_mark_number(im, base + 3u);
        d->du1 = khdays_mark_number(im, base + 7u) - d->u0;
        d->dv1 = khdays_mark_number(im, base + 8u) - d->v0;
        d->du2 = khdays_mark_number(im, base + 12u) - d->u0;
        d->dv2 = khdays_mark_number(im, base + 13u) - d->v0;
        ++m->quads;
    }
    if (m->quads == 0u) {
        return 0;
    }
    /* s/w, t/w and 1/w over the screen (DS dots from the target's first column): planes, from three corners in no line */
    for (int j = 1; j + 1 < p->count && !mapped; ++j) {
        const KhdaysG3dVertex *v = &list->verts[p->first], *c[3] = {v, v + j, v + j + 1};
        const double dx1 = c[1]->x - v->x, dy1 = c[1]->y - v->y, dx2 = c[2]->x - v->x, dy2 = c[2]->y - v->y;
        const double d = dx1 * dy2 - dx2 * dy1;
        mapped = fabs(d) >= 1e-3;
        for (int k = 0; k < 3 && mapped; ++k) {
            double f[3];
            for (int i = 0; i < 3; ++i) {
                const double iw = 1.0 / c[i]->w;
                f[i] = k == 0 ? c[i]->s * iw : k == 1 ? c[i]->t * iw : iw;
            }
            map[k][0] = ((f[1] - f[0]) * dy2 - (f[2] - f[0]) * dy1) / d;
            map[k][1] = ((f[2] - f[0]) * dx1 - (f[1] - f[0]) * dx2) / d;
            map[k][2] = f[0] - map[k][0] * v->x - map[k][1] * v->y;
        }
    }
    {
        int tx0 = (int)floorf((x0 - 1.0f) / (float)tile), tx1 = (int)floorf((x1 + 1.0f) / (float)tile);
        int ty0 = (int)floorf((p->ymin - 1.0f) / (float)tile), ty1 = (int)floorf((p->ymax + 1.0f) / (float)tile);
        tx0 = tx0 < 0 ? 0 : tx0;
        ty0 = ty0 < 0 ? 0 : ty0;
        tx1 = tx1 > tiles_x - 1 ? tiles_x - 1 : tx1;
        ty1 = ty1 > tiles_y - 1 ? tiles_y - 1 : ty1;
        for (int ty = ty0; ty <= ty1; ++ty) {
            for (int tx = tx0; tx <= tx1; ++tx) {
                float l = 1e30f, r = -1e30f, t = 1e30f, b = -1e30f;
                int whole = !mapped, show = 0;
                for (int c = 0; c < 4 && !whole; ++c) {
                    const double x = (double)(tx + (c & 1)) * tile + ((c & 1) ? 1.0 : -1.0);
                    const double y = (double)(ty + (c >> 1)) * tile + ((c >> 1) ? 1.0 : -1.0);
                    const double iw = map[2][0] * x + map[2][1] * y + map[2][2];
                    if (!(iw > 0.0)) {
                        whole = 1; /* the plane's horizon crosses the tile */
                    } else {
                        const float u = (float)((map[0][0] * x + map[0][1] * y + map[0][2]) / iw / 128.0) * m->canvas_w;
                        const float v = (float)((map[1][0] * x + map[1][1] * y + map[1][2]) / iw / 128.0) * m->canvas_h;
                        l = u < l ? u : l;
                        r = u > r ? u : r;
                        t = v < t ? v : t;
                        b = v > b ? v : b;
                    }
                }
                for (uint32_t q = 0; q < m->quads && !show; ++q) {
                    show = whole || (r >= box[q][0] && l <= box[q][1] && b >= box[q][2] && t <= box[q][3]);
                }
                count[ty * tiles_x + tx] = (uint32_t)show;
                tiles += show;
            }
        }
    }
    return tiles != 0;
}

#endif
