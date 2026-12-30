/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* hd_2d_dirty's proof (port/host/switch/dirty2d.c): every DS dot whose composed colour changes between
 * two frames lies inside the rectangle khdays_dirty2d_rect gives -- so composing only that rectangle and
 * keeping the rest of the last image is the whole compose, bit for bit.
 *
 * Synthetic engines (A and B: text layers of every size, 16- and 256-colour tiles, scrolled; sprites of
 * every size in 1D and 2D mapping, 16/256 colours and bitmaps, wrapping rows, affine, priorities, the
 * sprite window; elements direct and indexed in layer and sprite slots; parts left out), each trial one
 * random change of one input, both frames composed whole by compose_host.c (compose.h, the GPU's own
 * source) and compared dot by dot.
 *
 *     cc -O2 -std=c11 -I port -I port/host/switch/gl2d -o dirty2d_test \
 *        tools/tests/dirty2d_test.c port/host/switch/dirty2d.c -lm
 *     (tools/tests/dirty2d_test.sh does all of it)
 *     ./dirty2d_test            # PASS: no changed dot outside a rectangle
 *     ./dirty2d_test sabotage   # each sabotage of the rectangle's inputs must be caught (exit 0 if all are)
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "compose_host.c"
#include "../../port/host/switch/dirty2d.h"
#include "../../port/host/switch/pic_marks.h"

#define PAGE 0x4000u
#define WORDS 0x8000u
#define HD_WORDS 0x40000u

static uint32_t rnd_state = 12345u;
static uint32_t rnd(void)
{
    uint32_t x = rnd_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return rnd_state = x;
}
static uint32_t rn(uint32_t n)
{
    return rnd() % n;
}

typedef struct Frame {
    uint32_t desc[WORDS];
    uint8_t *bg, *obj; /* pages, then the HD map's words (compose_host's layout) */
    uint32_t fills[64];
} Frame;

static uint32_t hd[HD_WORDS];
static uint32_t bg_bytes, obj_bytes;
static int engine_b;

static float fl(uint32_t u)
{
    float f;
    memcpy(&f, &u, 4);
    return f;
}
static uint32_t uf(float f)
{
    uint32_t u;
    memcpy(&u, &f, 4);
    return u;
}

static void random_sprite(uint32_t *d, uint32_t i)
{
    static const uint32_t sizes[12][2] = {{8, 8},  {16, 16}, {32, 32}, {64, 64}, {16, 8}, {32, 8},
                                          {32, 16}, {64, 32}, {8, 16}, {8, 32},  {16, 32}, {32, 64}};
    const uint32_t base = KD_SPRITES + i * KD_SPRITE_WORDS;
    const uint32_t *s = sizes[rn(12)];
    uint32_t size = s[0] | s[1] << 8, bw = s[0], bh = s[1];
    if (rn(5) != 0) {
        size |= KDS_SHOWN;
    }
    if (rn(3) == 0) {
        size |= KDS_256COLOURS;
    }
    if (rn(8) == 0) {
        size |= 3u << KDS_MODE_SHIFT; /* a bitmap */
    } else if (rn(10) == 0) {
        size |= 2u << KDS_MODE_SHIFT; /* the sprite window */
    } else if (rn(6) == 0) {
        size |= 1u << KDS_MODE_SHIFT;
    }
    if (rn(6) == 0) {
        size |= KDS_AFFINE;
        if (rn(2)) {
            bw *= 2u, bh *= 2u; /* double size */
        }
        d[base + KDS_PAPB] = ((uint32_t)(rn(512) - 256) & 0xffffu) | ((uint32_t)(rn(512) - 256) & 0xffffu) << 16;
        d[base + KDS_PCPD] = ((uint32_t)(rn(512) - 256) & 0xffffu) | ((uint32_t)(rn(512) - 256) & 0xffffu) << 16;
    } else {
        size |= rn(2) ? KDS_HFLIP : 0u;
        size |= rn(2) ? KDS_VFLIP : 0u;
        d[base + KDS_PAPB] = d[base + KDS_PCPD] = 0u;
    }
    size |= rn(4) << KDS_PRIO_SHIFT;
    d[base + KDS_X] = (uint32_t)((int)rn(300) - 40);
    d[base + KDS_BOX] = rn(256) | bw << 8 | bh << 16;
    d[base + KDS_SIZE] = size;
    d[base + KDS_TILE] = rn(1024) | rn(16) << 12;
}

static void random_record(uint32_t *r, uint32_t k)
{
    static const uint32_t images[3] = {1, 2, 3};
    const uint32_t image = images[rn(3)];
    r[KE_SLOT] = rn(4) | (rn(3) == 0 ? KES_SPRITES : 0u) | (rn(2) ? KES_DIRECT : 0u);
    r[KE_X] = uf((float)((int)rn(300) - 30) + (float)rn(4) * 0.25f);
    r[KE_Y] = uf((float)((int)rn(220) - 20) + (float)rn(4) * 0.25f);
    r[KE_W] = uf((float)(1 + rn(80)) + (float)rn(4) * 0.25f);
    r[KE_H] = uf((float)(1 + rn(60)) + (float)rn(4) * 0.25f);
    r[KE_IMAGE] = image;
    r[KE_IW] = 16u;
    r[KE_IH] = 16u;
    (void)k;
}

static uint32_t hd_entry(void)
{
    return 5u << 20 | rn(64);
}

static void build(Frame *f)
{
    uint32_t *d = f->desc;
    memset(d, 0, sizeof(f->desc));
    d[KD_FLAGS] = 1u | KDF_OBJ_ON | 0xfu << KDF_BG_ON_SHIFT | KDF_SPLIT | KDF_FINE | (engine_b ? KDF_ENGINE_B : 0u);
    d[KD_OBJ] = rn(2) ? KDO_TILE_1D | rn(4) << KDO_TILE_STEP_SHIFT : 0u;
    d[KD_OBJ] |= rn(2) ? KDO_BITMAP_1D : 0u;
    d[KD_BACKDROP] = rnd() & 0x7fffu;
    d[KD_WIN0X] = d[KD_WIN1X] = KDW_NONE;
    d[KD_MOSAIC] = 0x0101u;
    if (rn(3) == 0) { /* the sprite window on: sprites of mode 2 hide layers */
        d[KD_FLAGS] |= 4u << KDF_WIN_ON_SHIFT;
        d[KD_WININ] = 0x3f3fu;
        d[KD_WINOUT] = rnd() & 0x3f3fu;
    }
    for (uint32_t l = 0; l < 4; ++l) {
        const uint32_t base = KD_LAYERS + l * KD_LAYER_WORDS;
        static const uint32_t dims[4][2] = {{256, 256}, {512, 256}, {256, 512}, {512, 512}};
        const uint32_t *dim = dims[rn(4)];
        d[base + KDL_KIND] = (l == 3 && rn(3) == 0 ? KDK_NONE : KDK_TEXT) | rn(4) << 8 |
                             (rn(3) == 0 ? KDL_256COLOURS : 0u);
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
    for (uint32_t i = 0; i < 128u; ++i) {
        random_sprite(d, i);
    }
    d[KD_ELEMENTS] = 12u;
    for (uint32_t k = 0; k < 12u; ++k) {
        random_record(d + KHDAYS_DESC_WORDS + 256u + k * KE_WORDS, k);
        f->fills[k] = 1u;
    }
    d[KD_LEFT_OUT] = 1u;
    {
        uint32_t *left = d + KHDAYS_DESC_WORDS + 256u + 12u * KE_WORDS;
        for (uint32_t k = 0; k < 24u; ++k) {
            const uint32_t c = rn(4u * KE_CELLS);
            left[c >> 5] |= 1u << (c & 31u);
        }
        left[KE_LEFT_CELL_WORDS + rn(4)] |= 1u << rn(32);
    }
    for (uint32_t a = 0; a < bg_bytes; ++a) {
        f->bg[a] = (uint8_t)rnd();
    }
    for (uint32_t a = 0; a < obj_bytes; ++a) {
        f->obj[a] = (uint8_t)rnd();
    }
    /* the HD maps: some 32-byte units replaced by tiles of HD image 4 (an indexed one) */
    for (uint32_t u = 0; u < bg_bytes / 32u; ++u) {
        ((uint32_t *)(f->bg + bg_bytes))[u] = rn(8) == 0 ? hd_entry() : 0u;
    }
    for (uint32_t u = 0; u < obj_bytes / 32u; ++u) {
        ((uint32_t *)(f->obj + obj_bytes))[u] = rn(8) == 0 ? hd_entry() : 0u;
    }
}

#define DESC_USED (KHDAYS_DESC_WORDS + 256u + 12u * KE_WORDS + KE_LEFT_CELL_WORDS + KE_LEFT_OBJ_WORDS)

/* the compose's element images: per record its image's fills (each image's texels a function of them) */
static uint32_t img_fill[4], tile_fill;
static void set_fills(Frame *f)
{
    for (uint32_t k = 0; k < f->desc[KD_ELEMENTS]; ++k) {
        f->fills[k] = img_fill[f->desc[KHDAYS_DESC_WORDS + 256u + k * KE_WORDS + KE_IMAGE] & 3u];
    }
}
static void fill_images(void)
{
    hd[16] = 0x5000u, hd[17] = 64u, hd[18] = 64u, hd[19] = 1u | 1u << 8 | 8u << 16;
    for (uint32_t t = 0; t < 64u * 64u; ++t) {
        hd[0x5000u + t] = ((t + tile_fill * 977u) * 0x9e3779b1u) >> 24;
    }
    for (uint32_t k = 1; k <= 3; ++k) {
        hd[k * 4u] = 0x1000u * k;
        for (uint32_t t = 0; t < 256u; ++t) {
            const uint32_t v = img_fill[k] * 0x9e3779b1u ^ (t * 0x85ebca6bu) ^ k;
            hd[0x1000u * k + t] = (v & 3u) == 0u ? 0u : v; /* some texels clear */
        }
    }
}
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

enum { SAB_NONE, SAB_BG_PAGES, SAB_OBJ_PAGES, SAB_FILLS, SAB_SHRINK, SAB_LEFT, SABS_OLD, SAB_TILE_SIG = SABS_OLD, SABS };
static const char *const sab_names[SABS] = {"none", "BG pages hidden", "OBJ pages hidden", "fills hidden",
                                            "rectangle 8 dots short", "left-out bits ignored", "a tile's picture not followed"};

/* gpu2d_follow (pic_marks.h, dirty2d.h's `follow`): 0 as before it */
static int follow;
static uint32_t sig_table[8];
static uint32_t sig_get(uint32_t id)
{
    return sig_table[id & 7u];
}
static KhdaysPicMarks marks;

static Frame fa, fb;

static int run(int sabotage, int trials, int verbose)
{
    static uint8_t img_a[256 * 192 * 4], img_b[256 * 192 * 4];
    int escapes = 0, parts = 0, empties = 0, wholes = 0, changed_trials = 0;
    double area = 0.0;
    rnd_state = 12345u;
    for (int t = 0; t < trials; ++t) {
        engine_b = (t & 1) != 0;
        bg_bytes = engine_b ? 0x20000u : 0x80000u;
        obj_bytes = engine_b ? 0x20000u : 0x40000u;
        img_fill[1] = 11u, img_fill[2] = 22u, img_fill[3] = 33u;
        build(&fa);
        set_fills(&fa);
        memcpy(fb.desc, fa.desc, sizeof(fa.desc));
        memcpy(fb.bg, fa.bg, bg_bytes + bg_bytes / 8u);
        memcpy(fb.obj, fa.obj, obj_bytes + obj_bytes / 8u);
        uint32_t bg_pages = 0, obj_pages = 0;
        int other = 0;
        const uint32_t kind = follow ? 13u + rn(8) : rn(13);
        const uint32_t was_words = fa.desc[KD_ELEMENTS] * KE_WORDS + DESC_USED - 12u * KE_WORDS;
        uint32_t now_words = was_words;
        tile_fill = 0u;
        if (follow) { /* most tiles clear, as a real screen's: what a scroll must be bounded by */
            const uint32_t keep = 1u + rn(12);
            for (uint32_t u = 0; u < bg_bytes / 32u; ++u) {
                if (u % 13u > keep) {
                    memset(fa.bg + u * 32u, 0, 32u);
                    /* some with an HD tile over DS bytes all 0: shown all the same */
                    ((uint32_t *)(fa.bg + bg_bytes))[u] = rn(3) == 0 ? hd_entry() : 0u;
                }
            }
            for (uint32_t l = 0; l < 4u; ++l) { /* and a screen's map: a few cells of it */
                const uint32_t map = fa.desc[KD_LAYERS + l * KD_LAYER_WORDS + KDL_MAP];
                const uint32_t from = rn(0x700u) & ~1u;
                for (uint32_t k = 0; k < 0x2000u; k += 2u) {
                    if ((k & 0x7ffu) < from || (k & 0x7ffu) > from + 0x100u) {
                        fa.bg[(map + k) & (bg_bytes - 1u)] = 1u; /* a tile kept clear below, for either kind */
                        fa.bg[(map + k + 1u) & (bg_bytes - 1u)] = 0u;
                    }
                }
            }
            for (uint32_t l = 0; l < 4u; ++l) {
                const uint32_t chars = fa.desc[KD_LAYERS + l * KD_LAYER_WORDS + KDL_CHARS];
                for (uint32_t k = 32u; k < 128u; ++k) {
                    fa.bg[(chars + k) & (bg_bytes - 1u)] = 0u;
                    ((uint32_t *)(fa.bg + bg_bytes))[((chars + k) & (bg_bytes - 1u)) >> 5] = 0u;
                }
            }
            memcpy(fb.bg, fa.bg, bg_bytes + bg_bytes / 8u);
        }
        sig_table[4] = 100u;
        for (uint32_t k = 1; k <= 3; ++k) {
            sig_table[k] = img_fill[k];
        }
        khdays_pic_marks_keep(&marks, (const uint32_t *)(fa.bg + bg_bytes), bg_bytes / 32u, sig_get);
        khdays_pic_marks_keep(&marks, (const uint32_t *)(fa.obj + obj_bytes), obj_bytes / 32u, sig_get);
        uint32_t *d = fb.desc;
        uint32_t *left = d + KHDAYS_DESC_WORDS + 256u + 12u * KE_WORDS;
        switch (kind) {
        case 0: { /* tile bytes under a layer */
            const uint32_t l = rn(4), base = KD_LAYERS + l * KD_LAYER_WORDS;
            const uint32_t at = (d[base + KDL_CHARS] + rn(1024) * 32u + rn(32)) & (bg_bytes - 1u);
            fb.bg[at] ^= (uint8_t)(1u + rn(255));
            bg_pages |= 1u << (at / PAGE);
            break;
        }
        case 1: { /* a map entry */
            const uint32_t l = rn(4), base = KD_LAYERS + l * KD_LAYER_WORDS;
            const uint32_t at = (d[base + KDL_MAP] + rn(0x2000u)) & (bg_bytes - 1u);
            fb.bg[at] ^= (uint8_t)(1u + rn(255));
            bg_pages |= 1u << (at / PAGE);
            break;
        }
        case 2: { /* a run of BG bytes anywhere */
            const uint32_t at = rn(bg_bytes - 256u);
            for (uint32_t k = 0; k < 1u + rn(200); ++k) {
                fb.bg[at + k] = (uint8_t)rnd();
            }
            bg_pages |= 1u << (at / PAGE) | 1u << ((at + 255u) / PAGE);
            break;
        }
        case 3: { /* OBJ bytes */
            const uint32_t at = rn(obj_bytes - 64u);
            for (uint32_t k = 0; k < 1u + rn(64); ++k) {
                fb.obj[at + k] ^= (uint8_t)(1u + rn(255));
            }
            obj_pages |= 1u << (at / PAGE) | 1u << ((at + 63u) / PAGE);
            break;
        }
        case 4: /* a sprite's words */
            random_sprite(d, rn(128));
            break;
        case 5: { /* a sprite moved */
            const uint32_t base = KD_SPRITES + rn(128) * KD_SPRITE_WORDS;
            d[base + KDS_X] += (uint32_t)((int)rn(9) - 4);
            d[base + KDS_BOX] = (d[base + KDS_BOX] & ~0xffu) | ((d[base + KDS_BOX] + rn(5)) & 0xffu);
            break;
        }
        case 6: { /* a sprite palette entry */
            const uint32_t k = 128u + rn(128);
            d[KHDAYS_DESC_WORDS + k] ^= 1u << rn(31);
            break;
        }
        case 7: { /* an element's record */
            uint32_t *r = d + KHDAYS_DESC_WORDS + 256u + rn(12) * KE_WORDS;
            if (rn(2)) {
                r[KE_X] = uf(fl(r[KE_X]) + (float)((int)rn(9) - 4) * 0.5f);
            } else {
                random_record(r, 0);
            }
            break;
        }
        case 8: /* an image refilled (its fills counted on) */
            img_fill[1 + rn(3)] += 1u;
            break;
        case 9: { /* a part left out, or back in */
            if (rn(3) == 0) {
                left[KE_LEFT_CELL_WORDS + rn(4)] ^= 1u << rn(32);
            } else {
                const uint32_t c = rn(4u * KE_CELLS);
                left[c >> 5] ^= 1u << (c & 31u);
            }
            break;
        }
        case 13: { /* a layer scrolled */
            const uint32_t base = KD_LAYERS + rn(4) * KD_LAYER_WORDS;
            d[base + (rn(2) ? KDL_HOFS : KDL_VOFS)] = rn(512);
            break;
        }
        case 14: /* a layer turned on or off */
            d[KD_FLAGS] ^= 1u << (KDF_BG_ON_SHIFT + rn(4));
            break;
        case 15: { /* a layer's priority, its map, its tiles */
            const uint32_t base = KD_LAYERS + rn(4) * KD_LAYER_WORDS, w = rn(3);
            if (w == 0u) {
                d[base + KDL_KIND] ^= (1u + rn(3)) << 8;
            } else if (w == 1u) {
                d[base + KDL_MAP] = rn(bg_bytes / 0x800u) * 0x800u;
            } else {
                d[base + KDL_CHARS] = rn(bg_bytes / 0x4000u) * 0x4000u;
            }
            break;
        }
        case 16: /* elements taken out or put in, in the middle of the others */
        case 17: {
            const uint32_t n = 1u + rn(3), at = rn(12u - n), rec = KHDAYS_DESC_WORDS + 256u;
            const uint32_t tail = DESC_USED - rec - (at + n) * KE_WORDS;
            if (kind == 16u) {
                memmove(d + rec + at * KE_WORDS, d + rec + (at + n) * KE_WORDS, tail * 4u);
                d[KD_ELEMENTS] -= n;
            } else {
                memmove(d + rec + (at + n) * KE_WORDS, d + rec + at * KE_WORDS, (tail + n * KE_WORDS) * 4u);
                for (uint32_t k = 0; k < n; ++k) {
                    random_record(d + rec + (at + k) * KE_WORDS, k);
                }
                d[KD_ELEMENTS] += n;
            }
            now_words = DESC_USED - 12u * KE_WORDS + d[KD_ELEMENTS] * KE_WORDS;
            break;
        }
        case 18: /* a tiles' picture refilled, its words the same */
            tile_fill = 1u + rn(1000);
            sig_table[4] += tile_fill;
            break;
        case 19: { /* an element's picture refilled and a layer scrolled, together */
            img_fill[1 + rn(3)] += 1u;
            d[KD_LAYERS + rn(4) * KD_LAYER_WORDS + KDL_VOFS] += 16u;
            break;
        }
        case 20: { /* a scroll with the map written ahead of it, as a list's */
            const uint32_t base = KD_LAYERS + rn(4) * KD_LAYER_WORDS;
            const uint32_t at = (d[base + KDL_MAP] + rn(0x7c0u)) & (bg_bytes - 1u) & ~63u;
            for (uint32_t k = 0; k < 64u; ++k) {
                fb.bg[at + k] = (uint8_t)rnd();
            }
            bg_pages |= 1u << (at / PAGE);
            d[base + KDL_VOFS] += 16u;
            break;
        }
        case 12: { /* a 32-byte unit's HD tile, BG or OBJ */
            const int obj = rn(2) != 0;
            const uint32_t units = (obj ? obj_bytes : bg_bytes) / 32u, u = rn(units);
            uint32_t *map = (uint32_t *)(obj ? fb.obj + obj_bytes : fb.bg + bg_bytes);
            map[u] = map[u] != 0u && rn(2) ? 0u : hd_entry();
            if (obj) {
                obj_pages |= 1u << (u * 32u / PAGE);
            } else {
                bg_pages |= 1u << (u * 32u / PAGE);
            }
            break;
        }
        case 10: { /* the layers' scroll: a whole compose */
            d[KD_LAYERS + rn(4) * KD_LAYER_WORDS + KDL_HOFS] += 1u + rn(7);
            break;
        }
        default: { /* several at once: a sprite and BG bytes and an element */
            random_sprite(d, rn(128));
            const uint32_t l = rn(4), base = KD_LAYERS + l * KD_LAYER_WORDS;
            const uint32_t at = (d[base + KDL_CHARS] + rn(1024) * 32u) & (bg_bytes - 1u);
            fb.bg[at] ^= 0x5au;
            bg_pages |= 1u << (at / PAGE);
            random_record(d + KHDAYS_DESC_WORDS + 256u + rn(12) * KE_WORDS, 0);
            break;
        }
        }
        set_fills(&fb);
        img_fill[0] = 0u;
        /* frame a's images, then b's */
        {
            uint32_t now_fill[4];
            memcpy(now_fill, img_fill, sizeof(now_fill));
            img_fill[1] = 11u, img_fill[2] = 22u, img_fill[3] = 33u;
            const uint32_t tile_now = tile_fill;
            tile_fill = 0u;
            fill_images();
            tile_fill = tile_now;
            compose2(&fa, img_a);
            memcpy(img_fill, now_fill, sizeof(now_fill));
            fill_images();
            compose2(&fb, img_b);
        }
        KhdaysDirty2dInput in;
        KhdaysDirty2dRect rect;
        memset(&in, 0, sizeof(in));
        in.was = fa.desc;
        in.now = fb.desc;
        in.words = now_words;
        in.follow = follow;
        in.was_words = was_words;
        if (follow && sabotage != SAB_TILE_SIG) {
            in.bg_pages_changed = bg_pages |= khdays_pic_marks_tiles(&marks, (uint32_t *)(fa.bg + bg_bytes),
                                                                     (const uint32_t *)(fb.bg + bg_bytes),
                                                                     bg_bytes / PAGE, PAGE / 32u, sig_get);
            obj_pages |= khdays_pic_marks_tiles(&marks, (uint32_t *)(fa.obj + obj_bytes),
                                                (const uint32_t *)(fb.obj + obj_bytes), obj_bytes / PAGE, PAGE / 32u, sig_get);
        }
        in.was_fills = sabotage == SAB_FILLS ? NULL : fa.fills;
        in.now_fills = sabotage == SAB_FILLS ? NULL : fb.fills;
        in.bg_was = fa.bg;
        in.bg_now = fb.bg;
        in.bg_hd_was = (const uint32_t *)(fa.bg + bg_bytes);
        in.bg_hd_now = (const uint32_t *)(fb.bg + bg_bytes);
        in.bg_pages_changed = sabotage == SAB_BG_PAGES ? 0u : bg_pages;
        in.obj_was = fa.obj;
        in.obj_now = fb.obj;
        in.obj_hd_was = (const uint32_t *)(fa.obj + obj_bytes);
        in.obj_hd_now = (const uint32_t *)(fb.obj + obj_bytes);
        in.obj_pages_changed = sabotage == SAB_OBJ_PAGES ? 0u : obj_pages;
        in.other_changed = other;
        uint32_t left_saved[KE_LEFT_CELL_WORDS + KE_LEFT_OBJ_WORDS];
        if (sabotage == SAB_LEFT) { /* the rectangle told the old bits as the new */
            memcpy(left_saved, left, sizeof(left_saved));
            memcpy(left, fa.desc + KHDAYS_DESC_WORDS + 256u + 12u * KE_WORDS, sizeof(left_saved));
        }
        const int why = khdays_dirty2d_rect(&in, &rect);
        if (sabotage == SAB_LEFT) {
            memcpy(left, left_saved, sizeof(left_saved));
        }
        if (sabotage == SAB_SHRINK && rect.x1 > rect.x0) {
            rect.x1 -= 8;
        }
        int changed = 0, out = 0;
        for (int y = 0; y < 192; ++y) {
            for (int x = 0; x < 256; ++x) {
                const size_t at = ((size_t)y * 256u + (size_t)x) * 4u;
                if (memcmp(img_a + at, img_b + at, 4) != 0) {
                    ++changed;
                    if (why == DIRTY2D_PART && (x < rect.x0 || x >= rect.x1 || y < rect.y0 || y >= rect.y1)) {
                        ++out;
                    }
                }
            }
        }
        changed_trials += changed != 0;
        if (why == DIRTY2D_PART) {
            ++parts;
            empties += rect.x1 <= rect.x0;
            area += rect.x1 > rect.x0 ? (double)(rect.x1 - rect.x0) * (rect.y1 - rect.y0) / (256.0 * 192.0) : 0.0;
        } else {
            ++wholes;
        }
        if (out != 0) {
            ++escapes;
            if (verbose) {
                printf("trial %d (engine %c, change %u): %d of %d changed dots outside [%d,%d)x[%d,%d)\n", t,
                       engine_b ? 'B' : 'A', kind, out, changed, rect.x0, rect.x1, rect.y0, rect.y1);
            }
        }
    }
    printf("%s: %d trials (%d changed the picture): %d by rectangle (%d empty, %.1f%% of the screen on average), "
           "%d whole; %d with a changed dot outside its rectangle\n",
           sab_names[sabotage], trials, changed_trials, parts, empties, parts ? 100.0 * area / parts : 0.0, wholes,
           escapes);
    return escapes;
}

/* compose2d_deko3d.c's write_desc takes KD_MASTER out of the split form's description: it must not show in any display
 * mode. Without KDF_SPLIT it must (or this test sees nothing). */
static int master_seen(void)
{
    static uint8_t img_a[256 * 192 * 4], img_b[256 * 192 * 4];
    int split = 0, whole = 0;
    rnd_state = 777u;
    for (int t = 0; t < 64; ++t) {
        engine_b = t & 1;
        bg_bytes = engine_b ? 0x20000u : 0x80000u;
        obj_bytes = engine_b ? 0x20000u : 0x40000u;
        build(&fa);
        fa.desc[KD_BLEND] = rnd() & 0x33f3fu;
        fa.desc[KD_COEF] = rn(17) | rn(17) << 8 | rn(17) << 16;
        fa.desc[KD_FLAGS] = (fa.desc[KD_FLAGS] & ~7u) | (t % 8 < 5 ? 1u : t % 8 == 5 ? 0u : t % 8 == 6 ? 3u : 5u);
        if (!engine_b && rn(2)) {
            fa.desc[KD_FLAGS] |= KDF_BG0_IS_3D;
            fa.desc[KD_LAYERS + KDL_KIND] = (fa.desc[KD_LAYERS + KDL_KIND] & ~0xffu) | KDK_3D;
        }
        for (int plain = 0; plain < 2; ++plain) {
            if (plain) {
                fa.desc[KD_FLAGS] &= ~(uint32_t)KDF_SPLIT;
            }
            fa.desc[KD_MASTER] = 0u;
            compose2(&fa, img_a);
            fa.desc[KD_MASTER] = (1u + rn(2)) << 14 | (1u + rn(16));
            compose2(&fa, img_b);
            *(plain ? &whole : &split) += memcmp(img_a, img_b, sizeof(img_a)) != 0;
        }
    }
    printf("master brightness: %d of 64 split frames changed by it (0 wanted), %d of 64 whole ones\n", split, whole);
    return split != 0 || whole < 32;
}

int main(int argc, char **argv)
{
    const char *asked = getenv("DIRTY2D_TRIALS"); /* the sanitizers' build and the sabotages need fewer */
    const int trials = asked != NULL && atoi(asked) > 0 ? atoi(asked) : 600;
    fa.bg = calloc(0x80000u + 0x10000u, 1);
    fb.bg = calloc(0x80000u + 0x10000u, 1);
    fa.obj = calloc(0x40000u + 0x8000u, 1);
    fb.obj = calloc(0x40000u + 0x8000u, 1);
    if (argc > 1 && strcmp(argv[1], "sabotage") == 0) {
        int caught = 0;
        for (int s = 1; s < SABS; ++s) {
            follow = s >= SABS_OLD;
            const int escapes = run(s, trials, 0);
            caught += escapes != 0;
            printf("  sabotage \"%s\": %s\n", sab_names[s], escapes != 0 ? "CAUGHT" : "MISSED");
        }
        printf("%s\n", caught == SABS - 1 ? "SABOTAGE CAUGHT: all" : "SABOTAGE MISSED");
        return caught == SABS - 1 ? 0 : 1;
    }
    int escapes = run(SAB_NONE, trials, 1);
    follow = 1;
    escapes += run(SAB_NONE, trials * 2, 1);
    escapes += master_seen();
    printf("%s\n", escapes == 0 ? "PASS" : "FAIL");
    return escapes == 0 ? 0 : 1;
}
