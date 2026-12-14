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

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "pic_fast.h"

#define KHDAYS_OV_KO_WORDS 20u /* port/gfx/onescreen.h's KO_WORDS */
#define KHDAYS_OV_KO_KEYS 14u
#define KHDAYS_OV_KO_KEY_COUNT 15u
#define KHDAYS_OV_KOF_LOWER 0x1u

/* the flags a shape of an overlay tile may carry: the slim's and li's (pic_fast.h) -- the walk the record pass
 * implements is exactly theirs (no 3D shape, no image, no unnamed bit) */
#define KHDAYS_OV_FLAGS KHDAYS_PIC_LI_FLAGS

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
    KHDAYS_OVD_2D,     /* the 2D the tile reads was composed again */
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
    const uint32_t first = shape[KHDAYS_OV_KO_KEYS], n = shape[KHDAYS_OV_KO_KEY_COUNT];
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
 * `serial`: the 2D serials now (upper, lower). */
static inline int khdays_ov_tile_verdict(const KhdaysOv *ov, uint32_t t, uint64_t sig, uint32_t reads,
                                         const uint32_t serial[2])
{
    const KhdaysOvTile *r = &ov->tile[t];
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
    /* the 2D a recorded tile reads: a compose of its engine since (compose2d's serial) makes it dirty */
    if (((reads & 1u) != 0u && r->serial[0] != serial[0]) || ((reads & 2u) != 0u && r->serial[1] != serial[1])) {
        return KHDAYS_OVD_2D;
    }
#else
    (void)serial; /* sabotage: the 2D under a tile ignored -- a changed 2D replays its stale overlay */
#endif
    return KHDAYS_OVD_CLEAN;
}

/* The tile was recorded this frame from `sig`/`reads`/`serial`. */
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

#endif /* KHDAYS_PIC_OVERLAY_H */
