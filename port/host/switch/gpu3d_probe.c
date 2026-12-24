/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gpu3d_probe's pure part (gpu3d_probe.h). */
#include "gpu3d_probe.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "native3d_sort.h"

#define TICKS_PER_MS 614400.0

int khdays_probe3d_group(int key, int skinned, int mod)
{
    int stencil;
    if (key < 0) {
        return PROBE3D_OTHER; /* CLEAR_MASKS, CLEAR_TRANSLUCENT, REAR */
    }
    stencil = (key >> 3) & 7;
#ifdef KHDAYS_PROBE3D_SABOTAGE
    stencil = STENCIL_OPAQUE; /* the sabotage: every draw by its mesh alone, no translucent, shadow or effect */
#endif
    if (stencil == STENCIL_EFFECT) {
        return PROBE3D_EFFECT;
    }
    if (stencil == STENCIL_MASK || stencil == STENCIL_SHADOW_PRE || stencil == STENCIL_SHADOW) {
        return PROBE3D_SHADOW;
    }
    if (skinned) {
        return PROBE3D_SKIN;
    }
    if (stencil == STENCIL_SAME_ID || stencil == STENCIL_ANY_ID || stencil == STENCIL_SECOND || (key & KEY_SECOND)) {
        return PROBE3D_TRANS;
    }
    return mod ? PROBE3D_ROOM : PROBE3D_DS;
}

void khdays_probe3d_segments_begin(Probe3dSegments *s)
{
    s->count = 0;
    s->merged = 0;
}

int khdays_probe3d_segment_draw(Probe3dSegments *s, int group)
{
    if (s->count == 0) {
        s->group[0] = (uint8_t)group;
        s->count = 1;
        return 0;
    }
    if (s->group[s->count - 1] == (uint8_t)group) {
        return 0;
    }
    if (s->count == PROBE3D_MAX_SEGMENTS) {
        ++s->merged;
        s->group[s->count - 1] = PROBE3D_OTHER; /* the rest's time, of mixed groups */
        return 0;
    }
    s->group[s->count++] = (uint8_t)group;
    return 1;
}

void khdays_probe3d_tex_frame(Probe3dTexSeen *t)
{
    if (++t->serial == 0u) { /* wrapped: the marks of 2^32 frames ago would read as this one's */
        if (t->seen != NULL) {
            memset(t->seen, 0, (size_t)t->room * sizeof(uint32_t));
        }
        t->serial = 1u;
    }
}

int khdays_probe3d_tex_first(Probe3dTexSeen *t, uint32_t id)
{
    if (id >= t->room) {
        const uint32_t room = id + 1u > t->room * 2u ? id + 1u : t->room * 2u;
        uint32_t *grown = (uint32_t *)realloc(t->seen, (size_t)room * sizeof(uint32_t));
        if (grown == NULL) {
            return 0;
        }
        memset(grown + t->room, 0, (size_t)(room - t->room) * sizeof(uint32_t));
        t->seen = grown;
        t->room = room;
    }
    if (t->seen[id] == t->serial) {
        return 0;
    }
    t->seen[id] = t->serial;
    return 1;
}

void khdays_probe3d_tex_free(Probe3dTexSeen *t)
{
    free(t->seen);
    t->seen = NULL;
    t->room = 0u;
}

int khdays_probe3d_tex_class(int hd_format)
{
    return hd_format == 2 ? 1 : hd_format == 8 ? 2 : hd_format == 9 ? 3 : hd_format >= 1 && hd_format <= 7 ? 0 : -1;
}

void khdays_probe3d_tex_add(Probe3dCounts *c, int tex_class, uint32_t bytes, uint32_t width, uint32_t height)
{
    if (tex_class < 0 || tex_class > 3) {
        return;
    }
    ++c->tex_count[tex_class];
    c->tex_bytes[tex_class] += bytes;
    c->tex_texels += (uint64_t)width * height;
    c->tex_largest = width > c->tex_largest ? width : c->tex_largest;
    c->tex_largest = height > c->tex_largest ? height : c->tex_largest;
}

int khdays_probe3d_frame(const Probe3dSegments *s, const uint64_t *ticks, Probe3dSpans *out)
{
    const int last = PROBE3D_AT_PACK(s->count);
    memset(out, 0, sizeof(*out));
    for (int i = 0; i <= last; ++i) {
        if (ticks[i] == 0u || (i > 0 && ticks[i] < ticks[i - 1])) {
            return 0;
        }
    }
    out->decode = ticks[PROBE3D_AT_DECODE] - ticks[PROBE3D_AT_START];
    out->clears = ticks[PROBE3D_AT_CLEARS] - ticks[PROBE3D_AT_DECODE];
    for (int k = 0; k < s->count; ++k) {
        const uint64_t from = k == 0 ? ticks[PROBE3D_AT_CLEARS] : ticks[PROBE3D_AT_SEGMENT(k - 1)];
        out->group[s->group[k]] += ticks[PROBE3D_AT_SEGMENT(k)] - from;
    }
    out->barrier = ticks[PROBE3D_AT_DRAWS(s->count)] -
                   (s->count > 0 ? ticks[PROBE3D_AT_SEGMENT(s->count - 1)] : ticks[PROBE3D_AT_CLEARS]);
    out->pack = ticks[last] - ticks[PROBE3D_AT_DRAWS(s->count)];
    out->total = ticks[last] - ticks[PROBE3D_AT_START];
    return 1;
}

void khdays_probe3d_add_counts(Probe3dWindow *w, const Probe3dCounts *c)
{
    ++w->counted;
    for (int g = 0; g < PROBE3D_GROUPS; ++g) {
        w->draws[g] += c->draws[g];
        w->corners[g] += c->corners[g];
        w->polys[g] += c->polys[g];
        w->verts[g] += c->verts[g];
    }
    for (int k = 0; k < 4; ++k) {
        w->tex_count[k] += c->tex_count[k];
        w->tex_bytes[k] += c->tex_bytes[k];
    }
    w->tex_texels += c->tex_texels;
    w->tex_largest = c->tex_largest > w->tex_largest ? c->tex_largest : w->tex_largest;
}

void khdays_probe3d_add_spans(Probe3dWindow *w, const Probe3dSpans *sp, int merged)
{
    ++w->frames;
    w->merged += (uint32_t)merged;
    w->decode += sp->decode;
    w->clears += sp->clears;
    for (int g = 0; g < PROBE3D_GROUPS; ++g) {
        w->group[g] += sp->group[g];
    }
    w->barrier += sp->barrier;
    w->pack += sp->pack;
    w->total += sp->total;
    w->total_max = sp->total > w->total_max ? sp->total : w->total_max;
}

void khdays_probe3d_add_others(Probe3dWindow *w, double skin_ms, double raster_ms, double finish_ms)
{
    ++w->others;
    w->skin_ms += skin_ms;
    w->raster_ms += raster_ms;
    w->finish_ms += finish_ms;
}

int khdays_probe3d_format(const Probe3dWindow *w, const char *toggles, char *first, size_t first_size, char *second,
                          size_t second_size)
{
    static const char *const names[PROBE3D_GROUPS] = {"room", "skin", "ds", "trans", "shadow", "effect", "other"};
    const double f = w->frames ? TICKS_PER_MS * (double)w->frames : 1.0;
    const double n = w->counted ? (double)w->counted : 1.0, o = w->others ? (double)w->others : 1.0;
    uint64_t corners = 0, verts = 0, bytes = 0, count = 0;
    int at, len;
    len = snprintf(first, first_size,
                   "gpu3d_probe: %u frames timed (%u untimed, %u draws merged), toggles %s; GPU ms each: decode %.2f "
                   "clears %.2f room %.2f skin %.2f ds %.2f trans %.2f shadow %.2f effect %.2f other %.2f barrier %.2f "
                   "pack %.2f = %.2f (worst %.2f); skin kernel %.2f raster3d %.2f finish %.2f",
                   w->frames, w->untimed, w->merged, toggles != NULL && toggles[0] ? toggles : "none",
                   (double)w->decode / f, (double)w->clears / f, (double)w->group[PROBE3D_ROOM] / f,
                   (double)w->group[PROBE3D_SKIN] / f, (double)w->group[PROBE3D_DS] / f,
                   (double)w->group[PROBE3D_TRANS] / f, (double)w->group[PROBE3D_SHADOW] / f,
                   (double)w->group[PROBE3D_EFFECT] / f, (double)w->group[PROBE3D_OTHER] / f, (double)w->barrier / f,
                   (double)w->pack / f, (double)w->total / f, (double)w->total_max / TICKS_PER_MS, w->skin_ms / o,
                   w->raster_ms / o, w->finish_ms / o);
    at = snprintf(second, second_size, "gpu3d_probe: per frame (%u):", w->counted);
    for (int g = 0; g < PROBE3D_GROUPS && at >= 0 && (size_t)at < second_size; ++g) {
        corners += w->corners[g];
        verts += w->verts[g];
        at += snprintf(second + at, second_size - (size_t)at, " %s %.0f draws %.0f tris %.0f verts%s", names[g],
                       (double)w->draws[g] / n, (double)w->corners[g] / 3.0 / n, (double)w->verts[g] / n,
                       g + 1 < PROBE3D_GROUPS ? "," : ";");
    }
    for (int k = 0; k < 4; ++k) {
        bytes += w->tex_bytes[k];
        count += w->tex_count[k];
    }
    if (at >= 0 && (size_t)at < second_size) {
        snprintf(second + at, second_size - (size_t)at,
                 " all %.0f tris, %.0f vertex runs, %.0f list verts; HD textures read %.0f (%.1f MB: rgba8 %.0f %.1f MB, "
                 "rgb565 %.0f %.1f MB, bc1 %.0f %.1f MB, bc3 %.0f %.1f MB), %.2f M top texels, largest side %u",
                 (double)corners / 3.0 / n, (double)corners / n, (double)verts / n, (double)count / n,
                 (double)bytes / n / 1048576.0, (double)w->tex_count[0] / n, (double)w->tex_bytes[0] / n / 1048576.0,
                 (double)w->tex_count[1] / n, (double)w->tex_bytes[1] / n / 1048576.0, (double)w->tex_count[2] / n,
                 (double)w->tex_bytes[2] / n / 1048576.0, (double)w->tex_count[3] / n,
                 (double)w->tex_bytes[3] / n / 1048576.0, (double)w->tex_texels / n / 1e6, w->tex_largest);
    }
    return len;
}
