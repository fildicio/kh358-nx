/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* BGPART's proof (port/host/switch/dirty2d.c's khdays_dirty2d_bg_runs, gpu2d_bgpart): a compose whose
 * only change is the BG pages may rewrite only the runs of 8-dot groups the finder gives -- so every
 * dot whose composed colour changed between the two frames must lie inside one of the runs, checked
 * against the real compose (compose_host.c, the GPU's own source) both frames composed whole by.
 * The trigger (reuse_verdict.h's khdays_bgpart_verdict) is checked beside it: an element change or
 * any other page is NOT a candidate (the old path composes it), the tutorial and the movie scenes
 * never are (06ce62f7's lesson).
 * Out: -DBGPART2D_SABOTAGE (dirty2d.c: the map entries' changes ignored) must FAIL this test -- a
 * remapped cell's dots keep the compose before's picture and escape the runs.
 *     cc -O2 -std=c11 -o build/tests/bgpart2d tools/tests/bgpart2d_test.c \
 *        port/host/switch/dirty2d.c -Iport/host/switch -Iport/host/switch/gl2d -Iport -lm
 *     ./bgpart2d                   # PASS: no changed dot outside the runs
 * or tools/tests/bgpart2d_test.sh, which does both and says which it expects. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "compose_host.c"
#include "../../port/host/switch/dirty2d.h"
#include "../../port/host/switch/reuse_verdict.h"

#define PAGE 0x4000u
#define WORDS 0x8000u
#define HD_WORDS 0x40000u

static uint32_t rnd_state = 12345u;
static uint32_t rnd(void)
{
    rnd_state ^= rnd_state << 13;
    rnd_state ^= rnd_state >> 17;
    rnd_state ^= rnd_state << 5;
    return rnd_state;
}
static uint32_t rn(uint32_t n)
{
    return rnd() % n;
}

typedef struct Frame {
    uint32_t desc[WORDS];
    uint8_t *bg, *obj; /* pages, then the HD map's words (compose_host's layout) */
} Frame;

static uint32_t hd[HD_WORDS];
static uint32_t bg_bytes, obj_bytes;
static int engine_b;

static uint32_t hd_entry(void)
{
    return 5u << 20 | rn(64);
}

static void build(Frame *f, int force_affine, int mosaic)
{
    uint32_t *d = f->desc;
    memset(d, 0, sizeof(f->desc));
    d[KD_FLAGS] = 1u | KDF_OBJ_ON | 0xfu << KDF_BG_ON_SHIFT | KDF_SPLIT | KDF_FINE |
                  (engine_b ? KDF_ENGINE_B : 0u);
    d[KD_OBJ] = rn(2) ? KDO_TILE_1D | rn(4) << KDO_TILE_STEP_SHIFT : 0u;
    d[KD_OBJ] |= rn(2) ? KDO_BITMAP_1D : 0u;
    d[KD_BACKDROP] = rnd() & 0x7fffu;
    d[KD_WIN0X] = d[KD_WIN1X] = KDW_NONE;
    d[KD_MOSAIC] = mosaic ? 0x0f0fu : 0x0101u;
    for (uint32_t l = 0; l < 4; ++l) {
        const uint32_t base = KD_LAYERS + l * KD_LAYER_WORDS;
        static const uint32_t dims[4][2] = {{256, 256}, {512, 256}, {256, 512}, {512, 512}};
        const uint32_t *dim = dims[rn(4)];
        uint32_t kind = (l == 3 && rn(3) == 0 ? KDK_NONE : KDK_TEXT) | rn(4) << 8 |
                        (rn(3) == 0 ? KDL_256COLOURS : 0u) | (mosaic ? KDL_MOSAIC : 0u);
        if (force_affine && l == 1) {
            kind = KDK_AFFINE;
        }
        d[base + KDL_KIND] = kind;
        d[base + KDL_WIDTH] = dim[0];
        d[base + KDL_HEIGHT] = dim[1];
        d[base + KDL_CHARS] = rn(bg_bytes / 0x4000u) * 0x4000u;
        d[base + KDL_MAP] = rn(bg_bytes / 0x800u) * 0x800u;
        d[base + KDL_HOFS] = rn(512);
        d[base + KDL_VOFS] = rn(512);
    }
    for (uint32_t k = 0; k < 256u; ++k) {
        d[KHDAYS_DESC_WORDS + k] = rnd() & 0x7fff7fffu;
    }
    d[KD_ELEMENTS] = 0u;
    d[KD_LEFT_OUT] = 0u;
    for (uint32_t a = 0; a < bg_bytes; ++a) {
        f->bg[a] = (uint8_t)rnd();
    }
    for (uint32_t a = 0; a < obj_bytes; ++a) {
        f->obj[a] = (uint8_t)rnd();
    }
    for (uint32_t u = 0; u < bg_bytes / 32u; ++u) {
        ((uint32_t *)(f->bg + bg_bytes))[u] = rn(8) == 0 ? hd_entry() : 0u;
    }
    for (uint32_t u = 0; u < obj_bytes / 32u; ++u) {
        ((uint32_t *)(f->obj + obj_bytes))[u] = rn(8) == 0 ? hd_entry() : 0u;
    }
}

#define DESC_USED (KHDAYS_DESC_WORDS + 256u)

static void compose2(Frame *f, uint8_t *out)
{
    khdays_compose_host_memory m;
    uint32_t params[32];
    memset(&m, 0, sizeof(m));
    memset(params, 0, sizeof(params));
    m.bg = f->bg;
    m.obj = f->obj;
    m.hd = hd;
    params[0] = 1;
    params[1] = 256;
    params[2] = 192;
    khdays_gfx_compose_host(f->desc, &m, out, params);
}

enum {
    K_TILE_BYTES,   /* a tile's bytes under a text layer */
    K_MAP_ENTRY,    /* a map entry: the cell reads another tile */
    K_HD_WORD,      /* a 32-byte unit's HD tile word */
    K_SCATTERED,    /* a run of BG bytes anywhere (some invisible) */
    K_SEVERAL,      /* several of the above at once */
    K_MOSAIC,       /* mosaic layers on, tile bytes changed (the dilation) */
    K_AFFINE,       /* a layer that is not a text one: the finder refuses */
    K_ELEMENT,      /* an element's record moved: not a BG-pages-only change */
    K_SPRITE,       /* a sprite's words changed: alike */
    KINDS
};
static const char *const kind_names[KINDS] = {
    "tile bytes", "map entry", "HD word",     "scattered bytes", "several at once",
    "mosaic",     "affine layer", "element moved", "sprite changed"};

static Frame fa, fb;

static int run(int trials, int verbose)
{
    static uint8_t img_a[256 * 192 * 4], img_b[256 * 192 * 4];
    static KhdaysDirty2dRect runs[128];
    int escapes = 0, parts = 0, empties = 0, wholes = 0, changed_trials = 0;
    double area = 0.0;
    rnd_state = 12345u;
    for (int t = 0; t < trials; ++t) {
        const int kind = t % KINDS;
        engine_b = (t & 1) != 0;
        bg_bytes = engine_b ? 0x20000u : 0x80000u;
        obj_bytes = engine_b ? 0x20000u : 0x40000u;
        build(&fa, kind == K_AFFINE, kind == K_MOSAIC);
        memcpy(fb.desc, fa.desc, sizeof(fa.desc));
        memcpy(fb.bg, fa.bg, bg_bytes + bg_bytes / 8u);
        memcpy(fb.obj, fa.obj, obj_bytes + obj_bytes / 8u);
        uint32_t bg_pages = 0, obj_pages = 0;
        switch (kind) {
        case K_TILE_BYTES:
        case K_MOSAIC: {
            const uint32_t l = rn(4), base = KD_LAYERS + l * KD_LAYER_WORDS;
            const uint32_t at = (fa.desc[base + KDL_CHARS] + rn(1024) * 32u + rn(32)) & (bg_bytes - 1u);
            fb.bg[at] ^= (uint8_t)(1u + rn(255));
            bg_pages |= 1u << (at / PAGE);
            break;
        }
        case K_MAP_ENTRY: {
            const uint32_t l = rn(4), base = KD_LAYERS + l * KD_LAYER_WORDS;
            const uint32_t at = (fa.desc[base + KDL_MAP] + rn(0x2000u)) & (bg_bytes - 1u);
            fb.bg[at] ^= (uint8_t)(1u + rn(255));
            bg_pages |= 1u << (at / PAGE);
            break;
        }
        case K_HD_WORD: {
            const uint32_t units = bg_bytes / 32u, u = rn(units);
            uint32_t *map = (uint32_t *)(fb.bg + bg_bytes);
            map[u] = map[u] != 0u && rn(2) ? 0u : hd_entry();
            bg_pages |= 1u << (u * 32u / PAGE);
            break;
        }
        case K_SCATTERED: {
            const uint32_t at = rn(bg_bytes - 256u);
            for (uint32_t k = 0; k < 1u + rn(200); ++k) {
                fb.bg[at + k] = (uint8_t)rnd();
            }
            bg_pages |= 1u << (at / PAGE) | 1u << ((at + 255u) / PAGE);
            break;
        }
        case K_SEVERAL: {
            for (int s = 0; s < 3; ++s) {
                const uint32_t l = rn(4), base = KD_LAYERS + l * KD_LAYER_WORDS;
                const uint32_t at = (fa.desc[base + KDL_MAP] + rn(0x2000u)) & (bg_bytes - 1u);
                fb.bg[at] ^= (uint8_t)(1u + rn(255));
                bg_pages |= 1u << (at / PAGE);
            }
            const uint32_t u = rn(bg_bytes / 32u);
            ((uint32_t *)(fb.bg + bg_bytes))[u] = hd_entry();
            bg_pages |= 1u << (u * 32u / PAGE);
            break;
        }
        case K_AFFINE: {
            const uint32_t at = rn(bg_bytes - 256u);
            fb.bg[at] ^= 0x5au;
            bg_pages |= 1u << (at / PAGE);
            break;
        }
        case K_ELEMENT: { /* not a BG-pages-only change: the old path's */
            fb.desc[KD_ELEMENTS] = 1u; /* an element appeared: the shape's test fails */
            break;
        }
        case K_SPRITE: {
            fb.desc[KD_SPRITES + rn(128) * KD_SPRITE_WORDS + KDS_X] += 3u;
            break;
        }
        }
        compose2(&fa, img_a);
        compose2(&fb, img_b);
        KhdaysDirty2dInput in;
        KhdaysDirty2dRect box;
        uint32_t n = 0, groups = 0;
        memset(&in, 0, sizeof(in));
        in.was = fa.desc;
        in.now = fb.desc;
        in.words = DESC_USED;
        in.bg_was = fa.bg;
        in.bg_now = fb.bg;
        in.bg_hd_was = (const uint32_t *)(fa.bg + bg_bytes);
        in.bg_hd_now = (const uint32_t *)(fb.bg + bg_bytes);
        in.bg_pages_changed = bg_pages;
        in.obj_was = fa.obj;
        in.obj_now = fb.obj;
        in.obj_hd_was = (const uint32_t *)(fa.obj + obj_bytes);
        in.obj_hd_now = (const uint32_t *)(fb.obj + obj_bytes);
        in.obj_pages_changed = obj_pages;
        const int why = khdays_dirty2d_bg_runs(&in, runs, 128, &n, &groups, &box);
        /* the trigger's verdict must agree with the change's class */
        {
            const KhdaysBgpartVerdict v =
                khdays_bgpart_verdict(kind == K_ELEMENT || kind == K_SPRITE ? 1u << WHY_SHAPE : 1u << WHY_BG_PAGES, 0, 0);
            if ((kind == K_ELEMENT || kind == K_SPRITE) == (v.candidate != 0)) {
                ++escapes;
                if (verbose) {
                    printf("trial %d (%s): the verdict said %s\n", t, kind_names[kind],
                           v.candidate ? "candidate" : "not a candidate");
                }
                continue;
            }
        }
        if (kind == K_ELEMENT || kind == K_SPRITE) {
            if (why == DIRTY2D_PART) {
                ++escapes;
                if (verbose) {
                    printf("trial %d (%s): the finder took a not-BG-only change in part\n", t, kind_names[kind]);
                }
            }
            continue;
        }
        if (kind == K_AFFINE && why != DIRTY2D_BG_KIND) {
            ++escapes;
            if (verbose) {
                printf("trial %d (affine layer): the finder answered %d, wanted the refusal\n", t, why);
            }
            continue;
        }
        if (kind == K_AFFINE) {
            ++wholes;
            continue;
        }
        if (why != DIRTY2D_PART) {
            ++escapes;
            if (verbose) {
                printf("trial %d (%s): the finder refused (%d), the change is BG-pages-only\n", t,
                       kind_names[kind], why);
            }
            continue;
        }
        ++parts;
        empties += n == 0;
        {
            uint64_t a = 0;
            for (uint32_t k = 0; k < n; ++k) {
                a += (uint64_t)(runs[k].x1 - runs[k].x0) * (uint64_t)(runs[k].y1 - runs[k].y0);
            }
            area += (double)a / (256.0 * 192.0);
        }
        /* every changed dot must lie inside one of the runs -- or the kept dots differ from the
         * whole compose's: the partial compose would ghost */
        int changed = 0, out = 0;
        for (int y = 0; y < 192; ++y) {
            for (int x = 0; x < 256; ++x) {
                const size_t at = ((size_t)y * 256u + (size_t)x) * 4u;
                if (memcmp(img_a + at, img_b + at, 4) != 0) {
                    ++changed;
                    int inside = 0;
                    for (uint32_t k = 0; k < n; ++k) {
                        if (x >= runs[k].x0 && x < runs[k].x1 && y >= runs[k].y0 && y < runs[k].y1) {
                            inside = 1;
                        }
                    }
                    if (!inside) {
                        ++out;
                    }
                }
            }
        }
        changed_trials += changed != 0;
        if (out != 0) {
            ++escapes;
            if (verbose) {
                printf("trial %d (%s, engine %c): %d of %d changed dots outside the %u runs\n", t, kind_names[kind],
                       engine_b ? 'B' : 'A', out, changed, n);
            }
        }
    }
    printf("%s: %d trials (%d changed the picture): %d by runs (%d empty, %.1f%% of the screen), "
           "%d refused; %d with a changed dot outside them\n",
#ifdef BGPART2D_SABOTAGE
           "BGPART2D_SABOTAGE",
#else
           "plain",
#endif
           trials, changed_trials, parts, empties,
           parts ? 100.0 * area / parts : 0.0, wholes, escapes);
    return escapes;
}

int main(void)
{
    const int trials = 900;
    fa.bg = calloc(0x80000u + 0x10000u, 1);
    fb.bg = calloc(0x80000u + 0x10000u, 1);
    fa.obj = calloc(0x40000u + 0x8000u, 1);
    fb.obj = calloc(0x40000u + 0x8000u, 1);
    /* the trigger's verdicts (khdays_bgpart_verdict): only a BG-pages-only change, and never in the
     * tutorial or a movie scene */
    {
        int bad = 0;
        bad += !khdays_bgpart_verdict(1u << WHY_BG_PAGES, 0, 0).candidate;
        bad += khdays_bgpart_verdict(1u << WHY_BG_PAGES, 1, 0).candidate;  /* tutorial: never */
        bad += khdays_bgpart_verdict(1u << WHY_BG_PAGES, 0, 1).candidate;  /* a movie: never */
        bad += khdays_bgpart_verdict(1u << WHY_BG_PAGES, 1, 1).candidate;
        bad += khdays_bgpart_verdict((1u << WHY_BG_PAGES) | (1u << WHY_HD), 0, 0).candidate;
        bad += khdays_bgpart_verdict(0u, 0, 0).candidate;
        bad += khdays_bgpart_verdict(1u << WHY_SHAPE, 0, 0).candidate;
        if (bad != 0) {
            printf("FAIL: khdays_bgpart_verdict's %d verdicts wrong\n", bad);
            return 1;
        }
    }
    const int escapes = run(trials, 1);
    /* both builds use the same verdict: with the sabotage the property is violated and this says
     * FAIL (exit 1), which tools/tests/bgpart2d_test.sh expects of the sabotaged build */
    printf("%s\n", escapes == 0 ? "PASS" : "FAIL");
    return escapes == 0 ? 0 : 1;
}
