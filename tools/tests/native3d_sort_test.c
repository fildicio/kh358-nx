/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gpu_front_to_back's sort proved on the host, against the port's own algebra (native3d_deko3d.c's keys,
 * native3d.hlsl's targets and native3d_pack.hlsl's sum -- no deko3d, no game data, no GPU):
 *
 * 1. the classification: only an opaque polygon's draw (depth test LESS, depth written, the plain stencil
 *    rule, no effect) may move; a decal's, a shadow's, a mask's, an effect's, a translucent's, a
 *    two-pass second's, a clear's and a skinned draw's must not (khdays_native3d_draw_sortable);
 * 2. the order: the draws that are not of the kind keep their places exactly -- each stays where the list
 *    put it against every other unlike draw, so a run's second draw stays after its first -- and each
 *    stretch of the kind between two of them comes out nearest-first, equal depths keeping the list's
 *    order (khdays_native3d_sort_front_to_back);
 * 3. the picture: random scenes of overlapping boxes (runs drawn twice, translucent singles, decals,
 *    markers) rasterized by a depth-buffer simulator that plays the port's own rules per pixel -- the
 *    depth test LESS with the write, the stencil's polygon IDs (a translucent pixel of an ID is not drawn
 *    over one of the same ID, a two-pass second draw's reference 0x40 | id), the targets' blending
 *    (colour src-over premultiplied, the first colour over an empty pixel and how much of it still shows,
 *    the unorm store truncating), the pack's sum and its rear plane -- the final colour, depth and
 *    stencil of every pixel identical with and without the sort.
 *
 * The deliberate sabotage: build this file's sort with -DKHDAYS_SORT_SABOTAGE (never defined in the
 * Switch's build) and a plain translucent draw is sorted too -- check 3 must FAIL with it, proving the
 * picture test catches exactly the mistake the sort must never make.
 *
 * Build (the header's own build line, host cc):
 *   cc -std=c11 -O2 -Wall -Wextra -Wno-unused-function -I port -o /tmp/native3d_sort_test \
 *      tools/tests/native3d_sort_test.c port/host/switch/native3d_sort.c
 * The sabotage (the test must FAIL):
 *   cc -std=c11 -O2 -DKHDAYS_SORT_SABOTAGE -I port -o /tmp/native3d_sort_sabotage \
 *      tools/tests/native3d_sort_test.c port/host/switch/native3d_sort.c
 * Run: /tmp/native3d_sort_test   -- exit 0: every check held; anything else: the first failure, said. */

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "host/switch/native3d_sort.h"

static int failures;

static void check(int ok, const char *what)
{
    if (!ok) {
        ++failures;
        printf("FAIL: %s\n", what);
    }
}

/* ---- 1. the classification ---- */

static Draw draw_of(int key, uint8_t reference, int skinned, float zmin)
{
    Draw d;
    memset(&d, 0, sizeof(d));
    d.first = 0;
    d.count = 3;
    d.key = key;
    d.reference = reference;
    d.skinned = (uint8_t)skinned;
    d.zmin = zmin;
    return d;
}

/* the tag a handcrafted draw carries, to know who is who after any sort */
static Draw tagged(Draw d, int tag)
{
    d.first = (uint32_t)tag;
    return d;
}

static void test_classification(void)
{
    const Draw opaque = draw_of(KEY(DEPTH_LESS, 1, STENCIL_OPAQUE, 0, OUT_FIRST, 1), 5, 0, 0.5f);
    const Draw opaque_hd = draw_of(KEY(DEPTH_LESS, 1, STENCIL_OPAQUE, 0, OUT_FIRST, 1) | KEY_HD | KEY_DS |
                                       KEY_WRAP_REPEAT | KEY_WRAP_CLAMP,
                                   5, 0, 0.5f);
    const Draw opaque_no_write = draw_of(KEY(DEPTH_LESS, 0, STENCIL_OPAQUE, 0, OUT_FIRST, 1), 5, 0, 0.5f);
    const Draw decal = draw_of(KEY(DEPTH_EQUAL, 1, STENCIL_OPAQUE, 0, OUT_FIRST, 1), 5, 0, 0.5f);
    const Draw marker = draw_of(KEY(DEPTH_ALWAYS, 0, STENCIL_OPAQUE, 0, OUT_FIRST, 1), 5, 0, 0.5f);
    const Draw translucent = draw_of(KEY(DEPTH_LESS, 0, STENCIL_SAME_ID, 0, OUT_FIRST, 1), 0x45, 0, 0.5f);
    const Draw translucent_written = draw_of(KEY(DEPTH_LESS, 1, STENCIL_SAME_ID, 0, OUT_FIRST, 1), 0x45, 0, 0.5f);
    const Draw mod_second = draw_of(KEY(DEPTH_LESS, 0, STENCIL_ANY_ID, 0, OUT_FIRST, 1) | KEY_SECOND, 0x45, 0, 0.5f);
    const Draw two_pass_second = draw_of(KEY(DEPTH_LESS, 0, STENCIL_SECOND, 0, OUT_FIRST, 1), 0x45, 0, 0.5f);
    const Draw shadow_mask = draw_of(KEY(DEPTH_LESS, 0, STENCIL_MASK, 0, OUT_FIRST, 1), 0x80, 0, 0.5f);
    const Draw shadow_pre = draw_of(KEY(DEPTH_ALWAYS, 0, STENCIL_SHADOW_PRE, 0, OUT_FIRST, 1), 0x85, 0, 0.5f);
    const Draw shadow = draw_of(KEY(DEPTH_LESS, 1, STENCIL_SHADOW, 0, OUT_FIRST, 1), 0xc5, 0, 0.5f);
    const Draw effect = draw_of(EFFECT_KEY(KEY(DEPTH_LESS, 1, STENCIL_EFFECT, 0, OUT_FIRST, 1), EFFECT_ADD), 0, 0,
                                0.5f);
    const Draw clear_masks = draw_of(CLEAR_MASKS, 0, 0, 0.5f);
    const Draw clear_translucent = draw_of(CLEAR_TRANSLUCENT, 0, 0, 0.5f);
    const Draw rear = draw_of(REAR, 0, 0, 0.5f);
    const Draw skinned = draw_of(KEY(DEPTH_LESS, 1, STENCIL_OPAQUE, 0, OUT_FIRST, 1), 5, 1, 0.5f);

    check(khdays_native3d_draw_sortable(&opaque), "an opaque polygon's draw is sortable");
    check(khdays_native3d_draw_sortable(&opaque_hd), "a slim or wrapped opaque draw is sortable (its key's high bits are not the kind)");
    check(!khdays_native3d_draw_sortable(&opaque_no_write), "a draw that writes no depth is not sortable");
    check(!khdays_native3d_draw_sortable(&decal), "a decal (the depth test equal) is not sortable");
    check(!khdays_native3d_draw_sortable(&marker), "a marker (drawn whatever lies nearer) is not sortable");
    check(!khdays_native3d_draw_sortable(&translucent), "a translucent draw is not sortable");
    check(!khdays_native3d_draw_sortable(&translucent_written), "a depth-writing translucent draw is not sortable");
    check(!khdays_native3d_draw_sortable(&mod_second), "a mod's second (translucent) draw is not sortable");
    check(!khdays_native3d_draw_sortable(&two_pass_second), "a two-pass polygon's second draw is not sortable");
    check(!khdays_native3d_draw_sortable(&shadow_mask), "a shadow mask is not sortable");
    check(!khdays_native3d_draw_sortable(&shadow_pre), "a shadow's first pass is not sortable");
    check(!khdays_native3d_draw_sortable(&shadow), "a shadow is not sortable");
    check(!khdays_native3d_draw_sortable(&effect), "a KH2 effect is not sortable");
    check(!khdays_native3d_draw_sortable(&clear_masks), "the masks' clear is not sortable");
    check(!khdays_native3d_draw_sortable(&clear_translucent), "the translucent clear is not sortable");
    check(!khdays_native3d_draw_sortable(&rear), "the rear plane is not sortable");
    check(!khdays_native3d_draw_sortable(&skinned), "a skinned draw (its rows not read here) is not sortable");
}

/* ---- 2. the order ---- */

/* the kinds of the handcrafted list (the tags the draws carry in `first`, to know who is who) */
enum { TAG_A, TAG_L1, TAG_C, TAG_B, TAG_M, TAG_D, TAG_E, TAG_DECAL, TAG_X, TAG_RUN_O, TAG_RUN_T, TAG_TIE1,
       TAG_TIE2, TAG_COUNT };

static void test_order(void)
{
    Draw list[13];
    int fixed_before[13], fixed_count = 0, i;
    int moved;

    memset(list, 0, sizeof(list));
    /* the list's own order, far to near (the room's pieces as the game sends them), with the kinds
     * that must not move between them: a translucent draw, a marker, a decal, a run's second */
#define OPAQUE(tag, z) tagged(draw_of(KEY(DEPTH_LESS, 1, STENCIL_OPAQUE, 0, OUT_FIRST, 1), 5, 0, (z)), (tag))
    list[0] = OPAQUE(TAG_A, 0.8f);
    list[1] = draw_of(KEY(DEPTH_LESS, 0, STENCIL_SAME_ID, 0, OUT_FIRST, 1), 0x45, 0, 0.5f); /* TAG_L1 */
    list[2] = OPAQUE(TAG_C, 0.6f);
    list[3] = OPAQUE(TAG_B, 0.2f);
    list[4] = draw_of(KEY(DEPTH_ALWAYS, 0, STENCIL_OPAQUE, 0, OUT_FIRST, 1), 5, 0, 0.0f); /* TAG_M, a marker */
    list[5] = OPAQUE(TAG_D, 0.4f);
    list[6] = OPAQUE(TAG_E, 0.1f);
    list[7] = draw_of(KEY(DEPTH_EQUAL, 1, STENCIL_OPAQUE, 0, OUT_FIRST, 1), 5, 0, 0.5f); /* TAG_DECAL */
    list[8] = OPAQUE(TAG_X, 0.9f);
    list[9] = OPAQUE(TAG_RUN_O, 0.5f); /* a run's opaque draw, its second right after */
    list[10] = draw_of(KEY(DEPTH_LESS, 0, STENCIL_SECOND, 0, OUT_FIRST, 1), 0x45, 0, 0.5f); /* TAG_RUN_T */
    list[11] = OPAQUE(TAG_TIE1, 0.7f); /* equal depths: the list's order kept */
    list[12] = OPAQUE(TAG_TIE2, 0.7f);
#undef OPAQUE
    list[1].first = TAG_L1;
    list[4].first = TAG_M;
    list[7].first = TAG_DECAL;
    list[10].first = TAG_RUN_T;

    for (i = 0; i < 13; ++i) {
        if (!khdays_native3d_draw_sortable(&list[i])) {
            fixed_before[fixed_count++] = (int)list[i].first;
        }
    }
    moved = khdays_native3d_sort_front_to_back(list, 13);

    /* the draws unlike the kind keep their places exactly (so every one of them keeps its place against
     * every other too) */
    check(list[1].first == TAG_L1 && list[4].first == TAG_M && list[7].first == TAG_DECAL &&
              list[10].first == TAG_RUN_T,
          "the translucent, the marker, the decal and the run's second keep their places");
    /* each stretch of the kind comes out nearest-first */
    check(list[2].first == TAG_B && list[3].first == TAG_C, "the first stretch sorted nearest-first");
    check(list[5].first == TAG_E && list[6].first == TAG_D, "the second stretch sorted nearest-first");
    check(list[8].first == TAG_RUN_O && list[9].first == TAG_X,
          "the run's opaque draw sorted before the farther one, both before the run's second");
    check(list[11].first == TAG_TIE1 && list[12].first == TAG_TIE2, "equal depths keep the list's order");
    check(list[0].first == TAG_A, "a stretch of one draw is left alone");
    check(moved == 8, "eight draws sorted (the four stretches of two), the stretches of one left alone");
    {
        int after = 0;
        for (i = 0; i < 13; ++i) {
            if (!khdays_native3d_draw_sortable(&list[i])) {
                check((int)list[i].first == fixed_before[after++], "the fixed draws' order is the list's");
            }
        }
    }
}

/* ---- 3. the picture: a depth-buffer simulator of the port's own rules ---- */

#define W 96
#define H 64

enum { KIND_O_RUN, KIND_T_RUN, KIND_SINGLE_OPAQUE, KIND_SINGLE_TRANSLUCENT, KIND_DECAL, KIND_MARK,
       KIND_COUNT };

typedef struct SimPoly {
    int x0, y0, x1, y1;   /* its box on the screen, x1/y1 exclusive */
    float z0, zx, zy;     /* its depth plane: z(x, y) = z0 + zx * (x - x0) + zy * (y - y0) */
    int id;               /* its polygon ID (0..7) */
    float rgb[3];         /* 0..1 */
    int translucent_seed; /* its texels: 0 clear, 1 opaque, 2 translucent, hashed per pixel */
    float alpha;          /* a translucent texel's DS alpha 1..30 (its weight (a + 1) / 32) */
} SimPoly;

typedef struct SimDraw {
    int kind;
    int npolys, polys[2]; /* the polygons it draws (a run's opaque draw can hold two) */
    Draw draw;            /* what the sort sees: the key, the reference, the nearest corner's z */
    int write_t;          /* a translucent draw's depth write (the DS's bit) */
} SimDraw;

typedef struct SimScene {
    SimPoly polys[64];
    int npolys;
    SimDraw draws[80];
    int ndraws;
} SimScene;

/* the deterministic generator: every scene is reproducible from its number */
static uint64_t rng_state;

static uint32_t rng(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 7;
    rng_state ^= rng_state << 17;
    return (uint32_t)(rng_state >> 32);
}

static float rng_float(float low, float high)
{
    return low + (high - low) * ((float)(rng() & 0xffff) / 65535.0f);
}

/* a texel's class inside its polygon: 0 clear, 1 opaque, 2 translucent */
static int texel_of(int poly, const SimPoly *p, int x, int y)
{
    uint32_t h = (uint32_t)poly * 2654435761u ^ (uint32_t)x * 40503u ^ (uint32_t)y * 20983u ^
                  (uint32_t)p->translucent_seed * 2246822519u;
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    return (int)(h % 3u);
}

/* a draw's zmin: the nearest of its polygons' corners (what add_polygon tracks for the sort) */
static float draw_zmin(const SimScene *s, const SimDraw *d)
{
    float zmin = 1e30f;
    for (int k = 0; k < d->npolys; ++k) {
        const SimPoly *p = &s->polys[d->polys[k]];
        for (int c = 0; c < 4; ++c) {
            const int x = (c & 1) ? p->x1 - 1 : p->x0, y = (c & 2) ? p->y1 - 1 : p->y0;
            const float z = p->z0 + p->zx * (float)(x - p->x0) + p->zy * (float)(y - p->y0);
            if (z < zmin) {
                zmin = z;
            }
        }
    }
    return zmin;
}

/* One random scene: overlapping boxes, runs drawn in two passes, translucent singles, decals and markers
 * between them, all in a random order (the stronger case: the list's order is whatever it is). */
static void make_scene(SimScene *s, int translucent_heavy)
{
    memset(s, 0, sizeof(*s));
    s->npolys = 24 + (int)(rng() % 10);
    for (int i = 0; i < s->npolys; ++i) {
        SimPoly *p = &s->polys[i];
        const int w = 8 + (int)(rng() % 40), h = 8 + (int)(rng() % 24);
        p->x0 = (int)(rng() % (unsigned)(W - w));
        p->y0 = (int)(rng() % (unsigned)(H - h));
        p->x1 = p->x0 + w;
        p->y1 = p->y0 + h;
        p->z0 = rng_float(0.05f, 0.95f);
        p->zx = rng_float(-0.004f, 0.004f);
        p->zy = rng_float(-0.003f, 0.003f);
        p->id = (int)(rng() % 8u);
        p->rgb[0] = rng_float(0.0f, 1.0f);
        p->rgb[1] = rng_float(0.0f, 1.0f);
        p->rgb[2] = rng_float(0.0f, 1.0f);
        p->translucent_seed = (int)(rng() % 64u);
        p->alpha = 1.0f + (float)(rng() % 30u);
    }
    for (int i = 0; i < s->npolys;) {
        SimDraw *d = &s->draws[s->ndraws];
        const uint32_t roll = rng() % 100u;
        memset(d, 0, sizeof(*d));
        d->draw.first = (uint32_t)s->ndraws; /* the tag: who this draw is after any sort */
        if (roll < (translucent_heavy ? 20u : 45u) && i + 1 < s->npolys) {
            /* a run of two polygons drawn alike: one opaque draw, then one second draw of their ID */
            d->kind = KIND_O_RUN;
            d->npolys = 2;
            d->polys[0] = i;
            d->polys[1] = i + 1;
            s->polys[i].id = s->polys[i + 1].id; /* one reference a run's draws share */
            d->draw.key = KEY(DEPTH_LESS, 1, STENCIL_OPAQUE, 0, OUT_FIRST, 1);
            d->draw.reference = (uint8_t)s->polys[i].id;
            d->draw.zmin = draw_zmin(s, d);
            ++s->ndraws;
            d = &s->draws[s->ndraws];
            memset(d, 0, sizeof(*d));
            d->kind = KIND_T_RUN;
            d->npolys = 2;
            d->polys[0] = i;
            d->polys[1] = i + 1;
            d->draw.first = (uint32_t)s->ndraws;
            d->write_t = (int)(rng() % 4u) == 0;
            d->draw.key = KEY(DEPTH_LESS, d->write_t, STENCIL_SECOND, 0, OUT_FIRST, 1);
            d->draw.reference = (uint8_t)(0x40u | s->polys[i].id);
            d->draw.zmin = draw_zmin(s, d);
            ++s->ndraws;
            i += 2;
        } else if (roll < (translucent_heavy ? 40u : 60u)) {
            d->kind = KIND_SINGLE_OPAQUE;
            d->npolys = 1;
            d->polys[0] = i;
            d->draw.key = KEY(DEPTH_LESS, 1, STENCIL_OPAQUE, 0, OUT_FIRST, 1);
            d->draw.reference = (uint8_t)s->polys[i].id;
            d->draw.zmin = draw_zmin(s, d);
            ++s->ndraws;
            ++i;
        } else if (roll < (translucent_heavy ? 92u : 82u)) {
            d->kind = KIND_SINGLE_TRANSLUCENT;
            d->npolys = 1;
            d->polys[0] = i;
            d->write_t = (int)(rng() % 4u) == 0;
            d->draw.key = KEY(DEPTH_LESS, d->write_t, STENCIL_SAME_ID, 0, OUT_FIRST, 1);
            d->draw.reference = (uint8_t)(0x40u | s->polys[i].id);
            d->draw.zmin = draw_zmin(s, d);
            ++s->ndraws;
            ++i;
        } else if (roll < 96u) {
            d->kind = KIND_DECAL; /* the depth test "equal", no depth written: never sorted */
            d->npolys = 1;
            d->polys[0] = i;
            d->draw.key = KEY(DEPTH_EQUAL, 1, STENCIL_OPAQUE, 0, OUT_FIRST, 1);
            d->draw.reference = (uint8_t)s->polys[i].id;
            d->draw.zmin = draw_zmin(s, d);
            ++s->ndraws;
            ++i;
        } else {
            d->kind = KIND_MARK; /* drawn whatever lies nearer: never sorted */
            d->npolys = 1;
            d->polys[0] = i;
            d->draw.key = KEY(DEPTH_ALWAYS, 0, STENCIL_OPAQUE, 0, OUT_FIRST, 1);
            d->draw.reference = (uint8_t)s->polys[i].id;
            d->draw.zmin = draw_zmin(s, d);
            ++s->ndraws;
            ++i;
        }
    }
    /* the list's own order: whatever the draw builder made, shuffled (the game's is opaque first; the
     * sort must hold for any order, so the test's is random) */
    for (int i = s->ndraws - 1; i > 0; --i) {
        const int j = (int)(rng() % (unsigned)(i + 1));
        SimDraw keep = s->draws[i];
        s->draws[i] = s->draws[j];
        s->draws[j] = keep;
    }
}

/* deko3d's unorm8 store truncates: every write to a target rounds the same way, both orders alike */
static float q8(float v)
{
    if (v < 0.0f) {
        v = 0.0f;
    }
    if (v > 1.0f) {
        v = 1.0f;
    }
    return floorf(v * 255.0f) / 255.0f;
}

typedef struct Picture {
    float depth[H][W];
    int stencil[H][W];
    int rgb[H][W][3]; /* the pack's out_colour channels */
} Picture;

/* the scene drawn in the draw order `order` (its entries index SimScene.draws), by the port's own rules */
static void rasterize(const SimScene *s, const int *order, Picture *out)
{
    static float colour[H][W][3], first[H][W][3], c_a[H][W], a1[H][W], fl_a[H][W];
    memset(colour, 0, sizeof(colour));
    memset(first, 0, sizeof(first));
    memset(c_a, 0, sizeof(c_a));
    memset(a1, 0, sizeof(a1));
    memset(fl_a, 0, sizeof(fl_a));
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            out->depth[y][x] = 1.0f;  /* the rear plane's depth: the far one */
            out->stencil[y][x] = 0;   /* the clear's polygon ID */
            c_a[y][x] = 1.0f;         /* the empty clear: the first colour (nothing) fully shows */
        }
    }
    for (int d = 0; d < s->ndraws; ++d) {
        const SimDraw *draw = &s->draws[order[d]];
        for (int k = 0; k < draw->npolys; ++k) {
            const SimPoly *p = &s->polys[draw->polys[k]];
            const int opaque_pass = draw->kind == KIND_O_RUN || draw->kind == KIND_SINGLE_OPAQUE ||
                                    draw->kind == KIND_DECAL || draw->kind == KIND_MARK;
            for (int y = p->y0; y < p->y1; ++y) {
                for (int x = p->x0; x < p->x1; ++x) {
                    const int texel = texel_of(draw->polys[k], p, x, y);
                    const float z = p->z0 + p->zx * (float)(x - p->x0) + p->zy * (float)(y - p->y0);
                    float s_frag;
                    int st_pass, depth_pass;
                    if (texel == 0) {
                        continue; /* a clear texel: neither of the draw's passes draws it */
                    }
                    if (opaque_pass) {
                        if (texel != 1) {
                            continue; /* the opaque pass draws the opaque texels only */
                        }
                        s_frag = 1.0f;
                        st_pass = 1; /* the plain stencil rule: Always, Replace on the depth pass */
                    } else {
                        if (texel != 2) {
                            continue; /* the translucent pass draws the translucent texels only */
                        }
                        s_frag = (p->alpha + 1.0f) / 32.0f; /* the DS's blend weight */
                        st_pass = (out->stencil[y][x] & 0x7f) != (draw->draw.reference & 0x7f);
                        if (!st_pass) {
                            continue; /* a translucent pixel of this ID is not drawn over one of the same */
                        }
                    }
                    /* the depth test: LESS, the decal's "equal" within 0x200 of 24 bits, the marker's none */
                    depth_pass = draw->kind == KIND_MARK
                                     ? 1
                                     : draw->kind == KIND_DECAL ? z - (512.0f / 16777216.0f) <= out->depth[y][x]
                                                                : z < out->depth[y][x];
                    if (!depth_pass) {
                        continue; /* the depth-fail keeps the stencil (Keep), writes nothing */
                    }
                    if (draw->kind == KIND_MARK || draw->kind == KIND_DECAL || draw->kind == KIND_O_RUN ||
                        draw->kind == KIND_SINGLE_OPAQUE) {
                        out->depth[y][x] = draw->kind == KIND_DECAL || draw->kind == KIND_MARK
                                               ? out->depth[y][x]
                                               : z; /* the decal and the marker write no depth */
                        out->stencil[y][x] =
                            (out->stencil[y][x] & 0x80) | (draw->draw.reference & 0x7f); /* Replace, bit 7 kept */
                    } else if (draw->write_t) {
                        out->depth[y][x] = z; /* the DS's translucent depth write bit */
                        out->stencil[y][x] = (out->stencil[y][x] & 0x80) | (draw->draw.reference & 0x7f);
                    } else {
                        out->stencil[y][x] = (out->stencil[y][x] & 0x80) | (draw->draw.reference & 0x7f);
                    }
                    /* target 0: the colour src-over premultiplied, its alpha multiplied down by each blend */
                    colour[y][x][0] = q8(p->rgb[0] * s_frag + colour[y][x][0] * (1.0f - s_frag));
                    colour[y][x][1] = q8(p->rgb[1] * s_frag + colour[y][x][1] * (1.0f - s_frag));
                    colour[y][x][2] = q8(p->rgb[2] * s_frag + colour[y][x][2] * (1.0f - s_frag));
                    c_a[y][x] = q8(c_a[y][x] * (1.0f - s_frag));
                    /* target 1: the first colour drawn over an empty pixel, whoever it was */
                    first[y][x][0] = q8(p->rgb[0] * (1.0f - a1[y][x]) + first[y][x][0]);
                    first[y][x][1] = q8(p->rgb[1] * (1.0f - a1[y][x]) + first[y][x][1]);
                    first[y][x][2] = q8(p->rgb[2] * (1.0f - a1[y][x]) + first[y][x][2]);
                    a1[y][x] = q8(s_frag * (1.0f - a1[y][x]) + a1[y][x]);
                    /* target 4's alpha: the last drawn texel's, for the pack's empty test */
                    fl_a[y][x] = q8(opaque_pass ? 1.0f : p->alpha / 31.0f);
                }
            }
        }
    }
    /* native3d_pack.hlsl's sum: the first colour added back scaled by how much of it still shows, the
     * rear plane where nothing was drawn */
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            if ((int)(fl_a[y][x] * 31.0f + 0.5f) == 0) {
                out->rgb[y][x][0] = 12;
                out->rgb[y][x][1] = 19;
                out->rgb[y][x][2] = 26; /* the rear plane's colour */
            } else {
                for (int c = 0; c < 3; ++c) {
                    const float v = colour[y][x][c] + first[y][x][c] * c_a[y][x];
                    out->rgb[y][x][c] = (int)floorf(v * 63.0f + 0.13f);
                    if (out->rgb[y][x][c] < 0) {
                        out->rgb[y][x][c] = 0;
                    }
                    if (out->rgb[y][x][c] > 63) {
                        out->rgb[y][x][c] = 63;
                    }
                }
            }
        }
    }
}

static void test_picture(int scenes, int translucent_heavy, const char *what)
{
    static SimScene scene;
    static Draw list[80];
    static int order[80], sorted[80], pos_of_tag[80];
    int mismatched_scenes = 0;

    for (int n = 0; n < scenes; ++n) {
        static Picture a, b;
        int ndraws, sorted_count;
        make_scene(&scene, translucent_heavy);
        ndraws = scene.ndraws;
        for (int i = 0; i < ndraws; ++i) {
            list[i] = scene.draws[i].draw;
            order[i] = i;
            /* the draw at place i carries its own tag in .first (the scene's draws are shuffled):
             * where each tag lies, to say who the sorted list's places hold */
            pos_of_tag[scene.draws[i].draw.first] = i;
        }
        sorted_count = khdays_native3d_sort_front_to_back(list, ndraws);
        /* the sorted order: who (which scene draw) is at each place now */
        for (int i = 0; i < ndraws; ++i) {
            sorted[i] = pos_of_tag[list[i].first];
        }
        /* the fixed draws keep their relative order: the sorted order restricted to them is the list's */
        {
            int fa = 0, fb = 0;
            while (fa < ndraws && fb < ndraws) {
                while (fa < ndraws && khdays_native3d_draw_sortable(&scene.draws[order[fa]].draw)) {
                    ++fa;
                }
                while (fb < ndraws && khdays_native3d_draw_sortable(&scene.draws[sorted[fb]].draw)) {
                    ++fb;
                }
                if (fa < ndraws && fb < ndraws) {
                    if (order[fa] != sorted[fb]) {
                        printf("FAIL: %s, scene %d: the fixed draws' order changed (%d became %d)\n", what, n,
                               order[fa], sorted[fb]);
                        ++failures;
                        ++mismatched_scenes;
                        break;
                    }
                    ++fa;
                    ++fb;
                }
            }
        }
        /* each stretch of the kind nearest-first in the sorted list */
        for (int i = 0; i < ndraws;) {
            if (!khdays_native3d_draw_sortable(&list[i])) {
                ++i;
                continue;
            }
            int j = i + 1;
            while (j < ndraws && khdays_native3d_draw_sortable(&list[j])) {
                if (list[j].zmin < list[j - 1].zmin) {
                    printf("FAIL: %s, scene %d: a draw farther than the one before it at place %d\n", what, n, j);
                    ++failures;
                }
                ++j;
            }
            i = j;
        }
        rasterize(&scene, order, &a);
        rasterize(&scene, sorted, &b);
        for (int y = 0; y < H; ++y) {
            for (int x = 0; x < W; ++x) {
                if (a.rgb[y][x][0] != b.rgb[y][x][0] || a.rgb[y][x][1] != b.rgb[y][x][1] ||
                    a.rgb[y][x][2] != b.rgb[y][x][2]) {
                    printf("FAIL: %s, scene %d (%d draws, %d sorted): pixel (%d,%d) colour %d,%d,%d became "
                           "%d,%d,%d\n",
                           what, n, ndraws, sorted_count, x, y, a.rgb[y][x][0], a.rgb[y][x][1], a.rgb[y][x][2],
                           b.rgb[y][x][0], b.rgb[y][x][1], b.rgb[y][x][2]);
                    ++failures;
                    ++mismatched_scenes;
                    y = H;
                    break;
                }
                if (a.depth[y][x] != b.depth[y][x] || a.stencil[y][x] != b.stencil[y][x]) {
                    printf("FAIL: %s, scene %d: pixel (%d,%d) depth %g / stencil %d became %g / %d\n", what, n, x, y,
                           a.depth[y][x], a.stencil[y][x], b.depth[y][x], b.stencil[y][x]);
                    ++failures;
                    ++mismatched_scenes;
                    y = H;
                    break;
                }
            }
        }
        if (sorted_count == 0 && !translucent_heavy) {
            /* the scenes are random and overlapping; a run of none moved would mean the sort did nothing:
             * not a failure, but said so it is seen */
            static int said;
            if (!said) {
                said = 1;
                printf("note: scene %d had nothing to sort (no draw moved)\n", n);
            }
        }
        if (mismatched_scenes > 8) {
            printf("       (stopping after %d mismatching scenes)\n", mismatched_scenes);
            return;
        }
    }
}

int main(void)
{
    printf("native3d_sort_test: gpu_front_to_back's sort against the port's own rules\n");
    test_classification();
    printf("  the classification: %s\n", failures ? "FAILED" : "held");
    test_order();
    printf("  the order (the fixed keep their places, the opaque nearest-first): %s\n",
           failures ? "FAILED" : "held");
    {
        int before = failures;
        rng_state = 0x9e3779b97f4a7c15ull;
        test_picture(400, 0, "the picture");
        printf("  the picture (400 random scenes, sorted and not, the same pixels): %s\n",
               failures == before ? "held" : "FAILED");
    }
    {
        int before = failures;
        rng_state = 0x517cc1b727220a95ull;
        test_picture(200, 1, "the translucent-heavy picture");
        printf("  the translucent-heavy picture (200 random scenes): %s\n", failures == before ? "held" : "FAILED");
    }
    if (failures == 0) {
        printf("PASS: every check held%s\n",
#ifdef KHDAYS_SORT_SABOTAGE
               " -- but the sabotage is ON: this build is the broken one, not the proof"
#else
               ""
#endif
        );
        return 0;
    }
    printf("FAIL: %d checks failed%s\n", failures,
#ifdef KHDAYS_SORT_SABOTAGE
           " (the sabotage is ON: a translucent draw was sorted -- this is the failure it must show)"
#else
           ""
#endif
    );
    return 1;
}
