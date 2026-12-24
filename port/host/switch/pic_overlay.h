/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* pic_overlay (settings.ini): which tiles of the picture are RECORDED (walked, their overlay stored) and which are
 * only REPLAYED (the stored overlay over this frame's ground), as onescreen_deko3d.c decides them -- plain C (and
 * C++-clean), so tools/tests/pic_overlay_test.cpp checks them on the host.
 *
 * The idea (REPORT.md has the audit): every texel of a tile of the slim/li class is
 *     rule( top + kx * X + ku * U )          X the 3D's colour (0 where none), U what is under the 2D
 * with top, kx, ku, `from` fixed by the shapes and the 2D alone (onescreen_ovrec.comp.glsl's ko_sym_rest). While no
 * input but the 3D changed, the walk's answer is the same, so the tile is replayed by onescreen_ovrep.comp: read
 * the texel's 8 bytes, read the ground, one multiply-add. A tile is DIRTY (recorded again) when any input other
 * than the 3D may have changed since its overlay was recorded:
 *   - the tile's shapes: every word of each shape that can reach it, in order, and the colour keys they name;
 *   - the 2D it reads: compose2d's serial of the engine whose image each shape reads (the serial moves at every
 *     compose of that engine, whole or in part -- a reuse2d skip leaves it, and the overlay with it);
 *   - the picture's other inputs (global_sig): the size, the frame, the rule and masters, the backdrop and its
 *     place, a_upper, hide3d, the text overlays, the 2D's scale, the HD layout.
 * A tile with no overlay yet (the first frame, a size change, the setting flipped, the tile ineligible before) is
 * dirty. When unsure: dirty. */
#ifndef KHDAYS_PIC_OVERLAY_H
#define KHDAYS_PIC_OVERLAY_H

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "pic_fast.h"

#define KHDAYS_OV_KO_WORDS 20u /* port/gfx/onescreen.h's KO_WORDS */
#define KHDAYS_OV_KO_KEYS 14u
#define KHDAYS_OV_KO_KEY_COUNT 15u
#define KHDAYS_OV_KOF_LOWER 0x1u
#define KHDAYS_OV_KOF_IMAGES 0x30000u /* KOF_IMAGE | KOF_NATIVE_FADE: words 14 and 15 are not keys */

/* the flags a shape of an overlay tile may carry: the slim's and li's (pic_fast.h) -- the walk the record pass
 * implements is exactly theirs (no 3D shape, no image, no unnamed bit) */
#define KHDAYS_OV_FLAGS KHDAYS_PIC_LI_FLAGS

/* pic_overlay_images: an image shape (KOF_IMAGE, its group's fade with it) is colour over what is under it, so the
 * record pass folds it into the overlay. A shape's flags as khdays_ov_tile_class is to see them: the image's own two
 * taken off when `images`; KOF_NATIVE_FADE without KOF_IMAGE is no shape known (its words 14 and 15 are keys to the walk
 * but not to the signature, so a changed key would replay stale): a bit no class allows, the tile is walked. */
#define KHDAYS_OV_KOF_IMAGE 0x10000u
#define KHDAYS_OV_NO_CLASS 0x80000000u
static inline uint32_t khdays_ov_class_flags(uint32_t flags, int images)
{
    if ((flags & KHDAYS_OV_KOF_IMAGES) == (KHDAYS_OV_KOF_IMAGES & ~KHDAYS_OV_KOF_IMAGE)) {
        return flags | KHDAYS_OV_NO_CLASS;
    }
    return images && (flags & KHDAYS_OV_KOF_IMAGE) != 0u ? flags & ~(uint32_t)KHDAYS_OV_KOF_IMAGES : flags;
}

/* why a tile can never be an overlay tile (it is walked as before), the first that applies */
enum {
    KHDAYS_OVF_OK = 0,
    KHDAYS_OVF_NO_SPLIT,   /* the picture has no tile lists (hd_pic_split / hd_cull cpu / the shaders) */
    KHDAYS_OVF_ANIMATED,   /* an animated picture: its ground is the piece windows, not the 3D alone */
    KHDAYS_OVF_OVER2D,     /* a 3D drawn over all the 2D this frame: the blend by the 3D's alpha is not linear in it */
    KHDAYS_OVF_PIECES,     /* a piece can reach the tile */
    KHDAYS_OVF_FLAGS,      /* a shape with a 3D, image or unnamed flag */
    KHDAYS_OVF_UNREADABLE, /* the tile's list, its shapes or its keys are not readable */
    KHDAYS_OVF_NO_SHADER,  /* the record or replay shader would not load */
    KHDAYS_OVF_NO_MEMORY,  /* the overlay buffer is being made (grown) this frame */
    KHDAYS_OVF_UNKNOWN_2D, /* the 2D images are not compose2d's engines' (no serial to compare) */
    KHDAYS_OVF_COUNT
};

/* why a tile is recorded (dirty), the first that applies; CLEAN: replayed */
enum {
    KHDAYS_OVD_CLEAN = 0,
    KHDAYS_OVD_FIRST,  /* no overlay yet (first frame, size change, setting flip, ineligible last time) */
    KHDAYS_OVD_GLOBAL, /* a picture-wide input but the 3D changed */
    KHDAYS_OVD_SHAPES, /* the tile's shapes or keys changed */
    KHDAYS_OVD_2D_RECT,  /* a compose wrote a DS rectangle that meets the tile's source rect in that 2D */
    KHDAYS_OVD_2D_WHOLE, /* the 2D was composed whole / in an unknown place, or the ring no longer reaches back */
    KHDAYS_OVD_COUNT
};

static inline uint64_t khdays_ov_fnv(uint64_t h, uint32_t w)
{
    h ^= (uint64_t)w;
    h *= 1099511628211ull;
    h ^= h >> 29; /* the multiply alone leaves a word's high bits weak */
    return h;
}

#define KHDAYS_OV_FNV_BASIS 14695981039346656037ull

/* What the tile's eligibility asks of the picture (khdays_ov_tile_class's arguments, one frame's) */
typedef struct KhdaysOvFrame {
    int split;     /* the picture has tile lists */
    int animated;  /* an animated picture */
    int over2d;    /* a 3D over all the 2D */
} KhdaysOvFrame;

/* The fallback reason of one tile (KHDAYS_OVF_OK: it may be an overlay tile). `count`: its shapes, `placed`: the
 * pieces that can reach it, `tile_flags`: the OR of its shapes' flags, `readable`: its list, shapes and keys can
 * be read. */
static inline int khdays_ov_tile_class(const KhdaysOvFrame *f, uint32_t count, uint32_t placed, uint32_t tile_flags,
                                       int readable)
{
    if (!f->split) {
        return KHDAYS_OVF_NO_SPLIT;
    }
    if (f->animated) {
        return KHDAYS_OVF_ANIMATED;
    }
    if (f->over2d) {
        return KHDAYS_OVF_OVER2D;
    }
    if (placed != 0u) {
        return KHDAYS_OVF_PIECES;
    }
    if (count == 0u || !readable) {
        return KHDAYS_OVF_UNREADABLE;
    }
    if ((tile_flags & ~(uint32_t)KHDAYS_OV_FLAGS) != 0u) {
        return KHDAYS_OVF_FLAGS;
    }
    return KHDAYS_OVF_OK;
}

/* One shape's signature: its words and the colour keys it names. 0: the keys are out of the buffer (unreadable). */
static inline uint64_t khdays_ov_shape_sig(const uint32_t *shape, const uint32_t *keys, uint32_t key_total)
{
    uint64_t h = KHDAYS_OV_FNV_BASIS;
    const uint32_t first = shape[KHDAYS_OV_KO_KEYS];
    uint32_t n = shape[KHDAYS_OV_KO_KEY_COUNT];
#ifndef PIC_OVERLAY_SABOTAGE_IMAGE
    if ((shape[0] & KHDAYS_OV_KOF_IMAGES) != 0u) {
        n = 0u; /* an image shape's words 14/15 are its replacement id and group, not colour keys: counted as keys
                 * they read "unreadable" (the 15 Dec run's 120-150 tiles a picture), and hid the flag that blocks it */
    }
#endif
    for (uint32_t w = 0; w < KHDAYS_OV_KO_WORDS; ++w) {
        h = khdays_ov_fnv(h, shape[w]);
    }
    if (n != 0u) {
        if (keys == NULL || first > key_total || n > key_total - first) {
            return 0u;
        }
        for (uint32_t k = 0; k < n; ++k) {
            h = khdays_ov_fnv(h, keys[first + k]);
        }
    }
    return h != 0u ? h : 1u;
}

/* An image shape's signature with its picture's place in the buffer and how often it was filled (hd_deko3d.c): new
 * pixels under the same id are another signature. */
static inline uint64_t khdays_ov_image_sig(uint64_t sig, uint32_t first, uint32_t fills)
{
#ifndef PIC_OVERLAY_SABOTAGE_FILLS
    sig = khdays_ov_fnv(khdays_ov_fnv(sig, first), fills);
#else
    (void)first;
    (void)fills;
#endif
    return sig != 0u ? sig : 1u;
}

/* A tile's signature from its shapes' (khdays_ov_shape_sig's, by shape index) in the tile's list order: 0 when
 * any of them is unreadable (0). */
static inline uint64_t khdays_ov_tile_sig(const uint64_t *shape_sig, const uint32_t *list, uint32_t n)
{
    uint64_t h = KHDAYS_OV_FNV_BASIS;
    for (uint32_t k = 0; k < n; ++k) {
        const uint64_t one = shape_sig[list[k]];
        if (one == 0u) {
            return 0u;
        }
        h = khdays_ov_fnv(h, (uint32_t)one);
        h = khdays_ov_fnv(h, (uint32_t)(one >> 32));
    }
    return h != 0u ? h : 1u;
}

/* The picture-wide inputs but the 3D's, hashed: `words` are the caller's list of them. */
static inline uint64_t khdays_ov_global_sig(const uint32_t *words, uint32_t n)
{
    uint64_t h = KHDAYS_OV_FNV_BASIS;
    for (uint32_t i = 0; i < n; ++i) {
        h = khdays_ov_fnv(h, words[i]);
    }
    return h;
}

/* --- what each compose of an engine's 2D wrote (compose2d_deko3d.c keeps one ring per engine) -------------------
 * Serial n's entry names the DS rectangles (dots of the engine's 256 x 192 screen) that compose wrote, or the whole
 * screen when it is unknown (n < 0). A tile that read the 2D at serial s is dirty if an entry s+1..now is whole or
 * has a rectangle meeting the tile's source box; older than the ring: dirty. */
#define KHDAYS_OV_RING 16
#define KHDAYS_OV_RING_RECTS 8
#define KHDAYS_OV_RING_CELLS (-2)
typedef struct KhdaysOvRect {
    int x0, y0, x1, y1; /* x1/y1 one past */
} KhdaysOvRect;
typedef struct KhdaysOvRingEntry {
    uint32_t serial;
    int n; /* rectangles; -1: the whole screen; KHDAYS_OV_RING_CELLS: the 8 x 8 cells of `cells' */
    KhdaysOvRect r[KHDAYS_OV_RING_RECTS];
    uint32_t cells[24]; /* a word a row of 8 lines, bit x the 8 dots from 8x: written by that compose */
} KhdaysOvRingEntry;
typedef struct KhdaysOvRing {
    uint32_t serial; /* the latest compose's */
    KhdaysOvRingEntry e[KHDAYS_OV_RING];
} KhdaysOvRing;

/* a compose is dispatched: the whole screen until khdays_ov_ring_refine says better */
static inline void khdays_ov_ring_push_whole(KhdaysOvRing *ring)
{
    KhdaysOvRingEntry *e;
    ++ring->serial;
    e = &ring->e[ring->serial % KHDAYS_OV_RING];
    e->serial = ring->serial;
    e->n = -1;
}

/* the latest compose wrote exactly these `n` rectangles (n > KHDAYS_OV_RING_RECTS or < 0: keeps the whole screen) */
static inline void khdays_ov_ring_refine(KhdaysOvRing *ring, const KhdaysOvRect *r, int n)
{
    KhdaysOvRingEntry *e = &ring->e[ring->serial % KHDAYS_OV_RING];
    if (ring->serial == 0u || n < 0 || n > KHDAYS_OV_RING_RECTS || e->serial != ring->serial) {
        return;
    }
    for (int k = 0; k < n; ++k) {
        e->r[k] = r[k];
    }
    e->n = n;
}

/* PICDIRTY: the latest compose changed exactly these 8 x 8 cells (raster2d_draw.h's signatures) */
static inline void khdays_ov_ring_cells(KhdaysOvRing *ring, const uint32_t cells[24])
{
    KhdaysOvRingEntry *e = &ring->e[ring->serial % KHDAYS_OV_RING];
    if (ring->serial == 0u || e->serial != ring->serial) {
        return;
    }
    memcpy(e->cells, cells, sizeof(e->cells));
    e->n = KHDAYS_OV_RING_CELLS;
}

/* whether the box {x0, y0, x1, y1} (dots, x1/y1 one past) meets one of the cells */
static inline int khdays_ov_cells_meet(const uint32_t cells[24], const int box[4])
{
    const int x0 = box[0] < 0 ? 0 : box[0] >> 3, x1 = box[2] > 256 ? 31 : (box[2] - 1) >> 3;
    const int y0 = box[1] < 0 ? 0 : box[1] >> 3, y1 = box[3] > 192 ? 23 : (box[3] - 1) >> 3;
    uint32_t row;
    if (box[2] <= box[0] || box[3] <= box[1] || box[2] <= 0 || box[3] <= 0 || x0 > 31 || y0 > 23) {
        return 0;
    }
    row = (0xffffffffu >> (31 - (x1 - x0))) << x0;
    for (int y = y0; y <= y1; ++y) {
        if ((cells[y] & row) != 0u) {
            return 1;
        }
    }
    return 0;
}

/* 0: nothing written since `since` meets box {x0, y0, x1, y1}; 1: a rectangle does; 2: unknown (whole / ring) */
static inline int khdays_ov_ring_dirty(const KhdaysOvRing *ring, uint32_t since, const int box[4])
{
    int hit = 0;
    if (since == ring->serial) {
        return 0;
    }
    if (ring->serial - since > KHDAYS_OV_RING) {
        return 2;
    }
    for (uint32_t s = since + 1u; s != ring->serial + 1u; ++s) {
        const KhdaysOvRingEntry *e = &ring->e[s % KHDAYS_OV_RING];
        if (e->serial != s || e->n == -1) {
            return 2;
        }
        if (e->n == KHDAYS_OV_RING_CELLS) {
#ifndef PIC_OVERLAY_SABOTAGE_RECT
            hit |= khdays_ov_cells_meet(e->cells, box);
#endif
            continue;
        }
        for (int k = 0; k < e->n; ++k) {
#ifndef PIC_OVERLAY_SABOTAGE_RECT
            if (e->r[k].x0 < box[2] && e->r[k].x1 > box[0] && e->r[k].y0 < box[3] && e->r[k].y1 > box[1]) {
                hit = 1;
            }
#else
            (void)box; /* sabotage: the rectangle test dropped -- a compose that wrote under the tile goes unseen */
#endif
        }
    }
    return hit;
}

/* The 2D a tile can read, per screen (0 upper, 1 lower): the union of its listed shapes' source rectangles, in DS
 * dots {x0, y0, x1, y1}, x1/y1 one past, empty (all 0) when none. A shape's rectangle is the inverse of its
 * placement over the tile's box (one dot of margin: the tile's texels' centres), mirrored or repeated as the shape
 * is, plus a margin for the box filter's taps (1 / scale dots) and the texel flooring; the reads clamp to the
 * screen so the rectangle does too. Anything not a finite positive scale: the whole screen. */
static inline float khdays_ov_f(const uint32_t *shape, uint32_t w)
{
    float f;
    memcpy(&f, shape + w, sizeof(f));
    return f;
}

static inline void khdays_ov_box_union(int box[4], int x0, int y0, int x1, int y1)
{
    if (box[2] <= box[0] || box[3] <= box[1]) {
        box[0] = x0;
        box[1] = y0;
        box[2] = x1;
        box[3] = y1;
        return;
    }
    box[0] = x0 < box[0] ? x0 : box[0];
    box[1] = y0 < box[1] ? y0 : box[1];
    box[2] = x1 > box[2] ? x1 : box[2];
    box[3] = y1 > box[3] ? y1 : box[3];
}

/* One axis: the source offsets (from the shape's source origin, padded) a tile range lo..hi of picture dots can read.
 * 0: the shape does not reach it. */
static inline int khdays_ov_axis(float lo, float hi, float origin, float size, float scale, int mirror, int repeat,
                                 float span, float *a, float *b)
{
    float u0 = (lo - origin) / scale, u1 = (hi - origin) / scale;
    const float margin = 2.0f + (scale < 1.0f ? 1.0f / scale : 0.0f);
    if (repeat) {
        /* the wrap keeps fx in [0, span); a mirror then reflects it about the source's length */
        u0 = size - span < 0.0f ? size - span : 0.0f;
        u1 = size > span ? size : span;
    } else {
        if (mirror) {
            const float t = size - u1;
            u1 = size - u0;
            u0 = t;
        }
        u0 = u0 < 0.0f ? 0.0f : u0;
        u1 = u1 > size ? size : u1;
        if (u1 < u0) {
            return 0;
        }
    }
    *a = u0 - margin;
    *b = u1 + margin;
    return 1;
}

static inline void khdays_ov_tile_box(const uint32_t *shapes, const uint32_t *list, uint32_t n, uint32_t tx,
                                      uint32_t ty, int box[2][4])
{
    const float tx0 = (float)(tx * 8u) - 1.0f, tx1 = (float)(tx * 8u) + 9.0f;
    const float ty0 = (float)(ty * 8u) - 1.0f, ty1 = (float)(ty * 8u) + 9.0f;
    memset(box, 0, sizeof(int) * 8);
    for (uint32_t k = 0; k < n; ++k) {
        const uint32_t *s = shapes + (size_t)list[k] * KHDAYS_OV_KO_WORDS;
        const uint32_t flags = s[0];
        const float sx = khdays_ov_f(s, 16), sy = khdays_ov_f(s, 17);
        const float w = khdays_ov_f(s, 3), h = khdays_ov_f(s, 4), x1 = khdays_ov_f(s, 5), y1 = khdays_ov_f(s, 6);
        const float x2 = khdays_ov_f(s, 7), y2 = khdays_ov_f(s, 8), srcx = khdays_ov_f(s, 1), srcy = khdays_ov_f(s, 2);
        int *b = box[(flags & KHDAYS_OV_KOF_LOWER) != 0u ? 1 : 0];
        float ax, bx, ay, by;
        int x0, x1i, y0, y1i;
        if ((flags & KHDAYS_OV_KOF_IMAGE) != 0u) {
            continue; /* it reads its own picture, never the 2D */
        }
        if (!(sx > 0.0f && sx < 1e6f && sy > 0.0f && sy < 1e6f && fabsf(srcx) < 1e6f && fabsf(srcy) < 1e6f &&
              fabsf(w) < 1e6f && fabsf(h) < 1e6f && fabsf(x1) < 1e6f && fabsf(y1) < 1e6f && fabsf(x2) < 1e6f &&
              fabsf(y2) < 1e6f)) { /* a NaN fails every comparison: the whole screen */
            khdays_ov_box_union(b, 0, 0, 256, 192);
            continue;
        }
        if (!khdays_ov_axis(tx0, tx1, x1, w, sx, (flags & 0x4u) != 0u, (flags & 0x40u) != 0u, (x2 - x1) / sx, &ax,
                            &bx) ||
            !khdays_ov_axis(ty0, ty1, y1, h, sy, (flags & 0x8u) != 0u, (flags & 0x80u) != 0u, (y2 - y1) / sy, &ay,
                            &by)) {
            continue; /* the shape does not reach the tile (the list holds a margin) */
        }
        /* the reads clamp to the screen: so does the rectangle (an edge texel stays one when the range is past it) */
        x0 = (int)floorf(srcx + ax);
        x1i = (int)ceilf(srcx + bx) + 1;
        y0 = (int)floorf(srcy + ay);
        y1i = (int)ceilf(srcy + by) + 1;
        x0 = x0 < 0 ? 0 : x0 > 255 ? 255 : x0;
        y0 = y0 < 0 ? 0 : y0 > 191 ? 191 : y0;
        x1i = x1i < x0 + 1 ? x0 + 1 : x1i > 256 ? 256 : x1i;
        y1i = y1i < y0 + 1 ? y0 + 1 : y1i > 192 ? 192 : y1i;
        khdays_ov_box_union(b, x0, y0, x1i, y1i);
    }
}

/* What a tile's overlay was recorded from. `reads` bit 0: it reads the upper screen's 2D, bit 1 the lower's. */
typedef struct KhdaysOvTile {
    uint64_t sig;
    uint32_t serial[2]; /* the upper and the lower screen's 2D serial at the recording */
    uint8_t valid, reads;
} KhdaysOvTile;

typedef struct KhdaysOv {
    KhdaysOvTile *tile;
    uint32_t tiles, room;
    uint64_t global;
    int have_global;
    int why_all; /* the reason every tile is invalid this frame (khdays_ov_begin's), 0: none */
} KhdaysOv;

/* A frame's start: the tile count and the picture-wide signature. Everything is invalidated (and says why) when the
 * count or the signature is not the one the tiles were recorded at, or when the room had to grow. 0: no memory. */
static inline int khdays_ov_begin(KhdaysOv *ov, uint32_t tiles, uint64_t global_sig)
{
    ov->why_all = KHDAYS_OVD_CLEAN;
    if (tiles > ov->room) {
        KhdaysOvTile *grown = (KhdaysOvTile *)calloc(tiles, sizeof(KhdaysOvTile));
        if (grown == NULL) {
            return 0;
        }
        free(ov->tile);
        ov->tile = grown;
        ov->room = tiles;
        ov->tiles = 0u;
        ov->have_global = 0;
    }
    if (!ov->have_global || ov->tiles != tiles) {
        memset(ov->tile, 0, (size_t)ov->room * sizeof(KhdaysOvTile));
        ov->why_all = KHDAYS_OVD_FIRST;
    } else if (ov->global != global_sig) {
#ifndef PIC_OVERLAY_SABOTAGE_GLOBAL
        memset(ov->tile, 0, (size_t)ov->room * sizeof(KhdaysOvTile));
        ov->why_all = KHDAYS_OVD_GLOBAL;
#endif
    }
    ov->tiles = tiles;
    ov->global = global_sig;
    ov->have_global = 1;
    return 1;
}

/* Every overlay forgotten (an off window, the buffer remade): the next frame records every tile. */
static inline void khdays_ov_forget(KhdaysOv *ov)
{
    if (ov->tile != NULL) {
        memset(ov->tile, 0, (size_t)ov->room * sizeof(KhdaysOvTile));
    }
    ov->have_global = 0;
}

/* The tile's verdict this frame: KHDAYS_OVD_CLEAN (replay) or why it is recorded. `sig`/`reads`: its shapes' now,
 * `ring`: the two screens' 2D write rings now (upper, lower), `box`: the tile's source box in each (khdays_ov_tile_box).
 * A clean tile's serials move up to the rings' (nothing it reads was written in between). */
static inline int khdays_ov_tile_verdict(KhdaysOv *ov, uint32_t t, uint64_t sig, uint32_t reads,
                                         const KhdaysOvRing *ring[2], int box[2][4])
{
    KhdaysOvTile *r = &ov->tile[t];
    if (!r->valid) {
        return ov->why_all != KHDAYS_OVD_CLEAN ? ov->why_all : KHDAYS_OVD_FIRST;
    }
#ifndef PIC_OVERLAY_SABOTAGE_SHAPES
    if (r->sig != sig || r->reads != (uint8_t)reads) {
        return KHDAYS_OVD_SHAPES;
    }
#else
    (void)sig;
#endif
#ifndef PIC_OVERLAY_SABOTAGE
    for (int sc = 0; sc < 2; ++sc) {
        if ((reads & (1u << sc)) != 0u && r->serial[sc] != ring[sc]->serial) {
            const int d = khdays_ov_ring_dirty(ring[sc], r->serial[sc], box[sc]);
            if (d == 1) {
                return KHDAYS_OVD_2D_RECT;
            }
            if (d != 0) {
                return KHDAYS_OVD_2D_WHOLE;
            }
        }
    }
    for (int sc = 0; sc < 2; ++sc) {
        r->serial[sc] = ring[sc]->serial;
    }
#else
    (void)ring; /* sabotage: the 2D under a tile ignored -- a changed 2D replays its stale overlay */
    (void)box;
#endif
    return KHDAYS_OVD_CLEAN;
}

/* The tile was recorded this frame from `sig`/`reads` and the rings' serials. */
static inline void khdays_ov_tile_recorded(KhdaysOv *ov, uint32_t t, uint64_t sig, uint32_t reads,
                                           const uint32_t serial[2])
{
    KhdaysOvTile *r = &ov->tile[t];
    r->sig = sig;
    r->reads = (uint8_t)reads;
    r->serial[0] = serial[0];
    r->serial[1] = serial[1];
    r->valid = 1;
}

/* ab: the way this picture. `setting` 0 off, 1 on, 2 ab (`turn` this turn's: 1 on). */
static inline int khdays_ov_active(int setting, int turn)
{
    return setting == 1 || (setting == 2 && turn != 0);
}

/* the ab line's label of the window that JUST ran (`turn_on` the lever's answer after the flip): the inversion */
static inline const char *khdays_ov_ab_says(int turn_on)
{
    return turn_on ? "off" : "on";
}

/* --- pic_overlay_images' own check on the console ---------------------------------------------------------------
 * Twice (11 and 15 Dec) a small shader with the generated one's own image code drew the HD images as nothing on the
 * hardware, and no cause was found. So before any image tile is drawn from an overlay, a few are recorded UNDER the
 * proven drawing (which then writes the same texels) and what the GPU stored is held against the pictures' texels. */
enum { KHDAYS_OV_TRY_UNTESTED = 0, KHDAYS_OV_TRY_GOOD = 1, KHDAYS_OV_TRY_BAD = -1 };
#define KHDAYS_OV_TRY_MASK 0x07ffffffu
#define KHDAYS_OV_TRY_TILES 16u
#define KHDAYS_OV_TRY_TEXELS 256u
#define KHDAYS_OV_TRY_ENOUGH 512u

typedef int (*KhdaysOvImageRead)(uint32_t id, uint32_t x, uint32_t y, uint32_t *rgba);

/* The overlay the texel centred on (px, py) must have when an opaque image texel is the first thing at it: its two
 * words in out, the second under KHDAYS_OV_TRY_MASK (whose brightness it takes may be a shape's under it). 0: not such a texel (another shape first, a half-clear one, an effect, too near two texels' edge for
 * the GPU's inexact division). */
static inline int khdays_ov_expect(const uint32_t *shapes, const uint32_t *list, uint32_t n, float px, float py,
                                   KhdaysOvImageRead read, uint32_t out[2])
{
    for (uint32_t k = 0; k < n; ++k) {
        const uint32_t *s = shapes + (size_t)list[k] * KHDAYS_OV_KO_WORDS;
        const uint32_t flags = s[0];
        const int in_x = px >= khdays_ov_f(s, 5) && px <= khdays_ov_f(s, 7);
        const int in_y = py >= khdays_ov_f(s, 6) && py <= khdays_ov_f(s, 8);
        float fx, fy;
        uint32_t t;
        if (!((in_x || (flags & 0x40u) != 0u) && (in_y || (flags & 0x80u) != 0u))) {
            continue;
        }
        if ((flags & KHDAYS_OV_KOF_IMAGE) == 0u || (flags & (0x4000u | 0x800u | 0x8000u)) != 0u ||
            ((flags & 0x20000u) != 0u && khdays_ov_f(s, 19) != 1.0f)) {
            return 0; /* not an image, or one dimmed, weighed or fading */
        }
        fx = (px - khdays_ov_f(s, 5)) / khdays_ov_f(s, 16) + khdays_ov_f(s, 1);
        fy = (py - khdays_ov_f(s, 6)) / khdays_ov_f(s, 17) + khdays_ov_f(s, 2);
        if (!(fx >= 0.0f && fy >= 0.0f && fx < 16384.0f && fy < 16384.0f) || fx - floorf(fx) < 0.03f ||
            fx - floorf(fx) > 0.97f || fy - floorf(fy) < 0.03f || fy - floorf(fy) > 0.97f ||
            !read(s[KHDAYS_OV_KO_KEYS], (uint32_t)fx, (uint32_t)fy, &t)) {
            return 0;
        }
        if (t >> 24 == 0u) {
            continue; /* clear: what is under it */
        }
        if (t >> 24 != 255u) {
            return 0;
        }
        out[0] = (t & 255u) << 3 | (t >> 8 & 255u) << 14 | ((t >> 16 & 255u) << 3 & 1023u) << 22;
        out[1] = (t >> 16 & 255u) << 3 >> 10;
        return 1;
    }
    return 0;
}

/* The verdict from the texels checked so far and those that were not as expected */
static inline int khdays_ov_try_verdict(uint32_t checked, uint32_t wrong)
{
    if (checked < KHDAYS_OV_TRY_ENOUGH) {
        return KHDAYS_OV_TRY_UNTESTED;
    }
    return wrong * 100u <= checked ? KHDAYS_OV_TRY_GOOD : KHDAYS_OV_TRY_BAD;
}

#endif /* KHDAYS_PIC_OVERLAY_H */
