/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gpu3d_probe (settings.ini, default off): where the native 3D's GPU time goes. Plain C, no deko3d, so the
 * host test (tools/tests/gpu3d_probe_test.c) runs the very code the Switch build does.
 *
 * native3d_deko3d.c sorts each recorded draw into a group (khdays_probe3d_group), cuts the draw list into
 * segments of one group (khdays_probe3d_segment_draw: a timestamp, after a fragment barrier, at each
 * change), and reads the timestamps back when the frame is collected (khdays_probe3d_frame). The window
 * sums five seconds of frames and formats the log's `gpu3d_probe:` lines (khdays_probe3d_format). */
#ifndef KHDAYS_GPU3D_PROBE_H
#define KHDAYS_GPU3D_PROBE_H

#include <stddef.h>
#include <stdint.h>

enum {
    PROBE3D_ROOM,   /* a mod's static meshes (rooms, props: KHDAYS_G3D_MOD, not skinned), opaque */
    PROBE3D_SKIN,   /* a mod's GPU-skinned meshes (KHDAYS_G3D_SKINNED), every pass of them */
    PROBE3D_DS,     /* the game's own (DS) polygons, opaque */
    PROBE3D_TRANS,  /* translucent draws: alpha 1-30 and the two-pass polygons' second draws */
    PROBE3D_SHADOW, /* shadow volumes and their masks */
    PROBE3D_EFFECT, /* KHDAYS_G3D_EFFECT polygons */
    PROBE3D_OTHER,  /* clears, the rear plane, markers' clear; a segment past PROBE3D_MAX_SEGMENTS */
    PROBE3D_GROUPS
};

/* the timestamps a frame has at most: start, decode done, clears done, one a segment, draws done, pack done */
#define PROBE3D_MAX_SEGMENTS 96
#define PROBE3D_STAMPS (PROBE3D_MAX_SEGMENTS + 5)
#define PROBE3D_AT_START 0
#define PROBE3D_AT_DECODE 1
#define PROBE3D_AT_CLEARS 2
#define PROBE3D_AT_SEGMENT(k) (3 + (k))  /* segment k's end */
#define PROBE3D_AT_DRAWS(count) (3 + (count)) /* after the draws' barrier */
#define PROBE3D_AT_PACK(count) (4 + (count))

/* probe_skip_*: the groups' bits whose draws are not drawn */
#define PROBE3D_SKIP(group) (1u << (group))

/* A draw's group from its key (native3d_sort.h's KEY and STENCIL_*), whether it is skinned and a mod's. */
int khdays_probe3d_group(int key, int skinned, int mod);

typedef struct Probe3dSegments {
    uint8_t group[PROBE3D_MAX_SEGMENTS];
    int count;    /* segments started */
    int merged;   /* draws past the last segment of another group (that segment then PROBE3D_OTHER) */
} Probe3dSegments;

void khdays_probe3d_segments_begin(Probe3dSegments *s);
/* The next draw is of `group`: 1 when a timestamp must be written before it (the previous segment's end,
 * at PROBE3D_AT_SEGMENT(s->count - 2) after this call), 0 when it continues the segment or opens the first. */
int khdays_probe3d_segment_draw(Probe3dSegments *s, int group);

/* One frame's counts (filled while it is prepared). */
typedef struct Probe3dCounts {
    uint32_t draws[PROBE3D_GROUPS];
    uint32_t corners[PROBE3D_GROUPS]; /* the vertex shader's runs: three a triangle, no index reuse */
    uint32_t polys[PROBE3D_GROUPS];   /* the list's polygons added (a shadow's twice) */
    uint32_t verts[PROBE3D_GROUPS];   /* their own corners in the list */
    /* the HD replacements the frame's polygons read, each once: 0 RGBA8, 1 RGB565, 2 BC1, 3 BC3 */
    uint32_t tex_count[4];
    uint64_t tex_bytes[4];  /* every level's */
    uint64_t tex_texels;    /* the largest levels' texels */
    uint32_t tex_largest;   /* the widest or tallest side among them */
} Probe3dCounts;

/* Each replacement counted once a frame: `seen` grows to hold `id` (0: it could not, nothing counted). */
typedef struct Probe3dTexSeen {
    uint32_t *seen;
    uint32_t room;
    uint32_t serial;
} Probe3dTexSeen;
void khdays_probe3d_tex_frame(Probe3dTexSeen *t);
int khdays_probe3d_tex_first(Probe3dTexSeen *t, uint32_t id);
void khdays_probe3d_tex_free(Probe3dTexSeen *t);
/* hd_deko3d.c's format code (1 RGBA8, 2 RGB565, 8 BC1, 9 BC3, 3-7 RGBA8 kept) to the counts' class, -1 none */
int khdays_probe3d_tex_class(int hd_format);
void khdays_probe3d_tex_add(Probe3dCounts *c, int tex_class, uint32_t bytes, uint32_t width, uint32_t height);

/* One frame's spans, in GPU ticks (614.4 MHz). */
typedef struct Probe3dSpans {
    uint64_t decode, clears, group[PROBE3D_GROUPS], barrier, pack, total;
} Probe3dSpans;
/* From the frame's timestamps (`ticks[i]`, PROBE3D_AT_*): 0 when one is missing (0) or out of order. */
int khdays_probe3d_frame(const Probe3dSegments *s, const uint64_t *ticks, Probe3dSpans *out);

typedef struct Probe3dWindow {
    uint32_t frames;  /* timed */
    uint32_t counted; /* counts added */
    uint32_t untimed; /* frames whose stamps were missing or out of order */
    uint32_t merged;  /* draws past PROBE3D_MAX_SEGMENTS */
    uint64_t decode, clears, group[PROBE3D_GROUPS], barrier, pack, total, total_max;
    uint64_t draws[PROBE3D_GROUPS], corners[PROBE3D_GROUPS], polys[PROBE3D_GROUPS], verts[PROBE3D_GROUPS];
    uint64_t tex_count[4], tex_bytes[4], tex_texels;
    uint32_t tex_largest;
    double skin_ms, raster_ms, finish_ms; /* the pass's other parts (raster3d_deko3d.c's), summed */
    uint32_t others;
} Probe3dWindow;

void khdays_probe3d_add_counts(Probe3dWindow *w, const Probe3dCounts *c);
void khdays_probe3d_add_spans(Probe3dWindow *w, const Probe3dSpans *sp, int merged);
void khdays_probe3d_add_others(Probe3dWindow *w, double skin_ms, double raster_ms, double finish_ms);
/* The window's two lines (`toggles`: the probe_* settings on, for the line); returns the first line's
 * length, the second written to `second`. */
int khdays_probe3d_format(const Probe3dWindow *w, const char *toggles, char *first, size_t first_size, char *second,
                          size_t second_size);

#endif
