/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* hd_2d_dirty's rectangle: see dirty2d.h. Every read below follows compose.h's own (the line it mirrors
 * named), so a dot outside the rectangle reads the same bytes in both composes. */
#include "dirty2d.h"

#include <math.h>
#include <string.h>

#include "../../gfx/elements.h"
#include "../../gfx/frame.h"

uint32_t khdays_dirty2d_full_every = KHDAYS_DIRTY2D_FULL_EVERY;

#ifdef FULL_EVERY_SABOTAGE
/* The test's sabotage (full_every_test.sh): the setting ignored -- the constant's interval always
 * wins, the bug a #define turned setting invites at one use site. The test must catch this. */
void khdays_dirty2d_set_full_every(uint32_t n)
{
    (void)n;
}
#else
void khdays_dirty2d_set_full_every(uint32_t n)
{
    khdays_dirty2d_full_every = n < 1u ? 1u : n;
}
#endif

#define DW 256
#define DH 192
#define PAL_WORDS 256u /* the palettes after the description: 256 words, the layers' 256 entries then the sprites' */
#define PAGE_BYTES 0x4000u

typedef struct Box {
    int x0, y0, x1, y1;
} Box;

static void box_add(Box *b, int x0, int y0, int x1, int y1)
{
    x0 = x0 < 0 ? 0 : x0;
    y0 = y0 < 0 ? 0 : y0;
    x1 = x1 > DW ? DW : x1;
    y1 = y1 > DH ? DH : y1;
    if (x1 <= x0 || y1 <= y0) {
        return;
    }
    if (b->x1 <= b->x0) {
        b->x0 = x0, b->y0 = y0, b->x1 = x1, b->y1 = y1;
        return;
    }
    b->x0 = x0 < b->x0 ? x0 : b->x0;
    b->y0 = y0 < b->y0 ? y0 : b->y0;
    b->x1 = x1 > b->x1 ? x1 : b->x1;
    b->y1 = y1 > b->y1 ? y1 : b->y1;
}

/* a sprite's box (kd_sprites: rows box.y .. + bh wrapping at 256, columns X .. X + bw) */
static void sprite_box(Box *b, const uint32_t *d, uint32_t i)
{
    const uint32_t base = KD_SPRITES + i * KD_SPRITE_WORDS;
    const uint32_t box = d[base + KDS_BOX];
    const int x = (int)d[base + KDS_X], y = (int)(box & 0xffu);
    const int bw = (int)((box >> 8) & 0xffu), bh = (int)((box >> 16) & 0xffu);
    if (!(d[base + KDS_SIZE] & KDS_SHOWN)) {
        return;
    }
    box_add(b, x, y, x + bw, y + bh);
    if (y + bh > 256) {
        box_add(b, x, 0, x + bw, y + bh - 256); /* its rows past 255 wrap to the top */
    }
}

/* an element's place (kd_element_texel: dot x shows it when x + 1 > ex and x < ex + ew), a dot round it */
static int element_box(Box *b, const uint32_t *r)
{
    float ex, ey, ew, eh;
    memcpy(&ex, &r[KE_X], 4);
    memcpy(&ey, &r[KE_Y], 4);
    memcpy(&ew, &r[KE_W], 4);
    memcpy(&eh, &r[KE_H], 4);
    if (!isfinite(ex) || !isfinite(ey) || !isfinite(ew) || !isfinite(eh)) {
        return 0;
    }
    if (ew <= 0.0f || eh <= 0.0f) {
        return 1; /* no dot inside it */
    }
    if (ex > 4096.0f || ey > 4096.0f || ex + ew < -4096.0f || ey + eh < -4096.0f) {
        return 1; /* far off the screen */
    }
    box_add(b, (int)floorf(ex) - 1, (int)floorf(ey) - 1, (int)ceilf(ex + ew) + 1, (int)ceilf(ey + eh) + 1);
    return 1;
}

static int bit(const uint32_t *set, uint32_t i)
{
    return (int)((set[i >> 5] >> (i & 31u)) & 1u);
}

/* the 32-byte units of an area whose bytes or HD word differ, of the pages that may */
static int units_changed(uint32_t *set, uint32_t bytes, uint32_t pages, const uint8_t *was, const uint8_t *now,
                         const uint32_t *hd_was, const uint32_t *hd_now)
{
    int any = 0;
    memset(set, 0, bytes / 32u / 8u);
    for (uint32_t page = 0; page < bytes / PAGE_BYTES; ++page) {
        if (!((pages >> page) & 1u)) {
            continue;
        }
        for (uint32_t u = page * (PAGE_BYTES / 32u); u < (page + 1u) * (PAGE_BYTES / 32u); ++u) {
            if (memcmp(was + u * 32u, now + u * 32u, 32u) != 0 || hd_was[u] != hd_now[u]) {
                set[u >> 5] |= 1u << (u & 31u);
                any = 1;
            }
        }
    }
    return any;
}

/* any unit of [start, start + len) changed, each byte's address masked as kd_obj8/kd_bg8 mask it */
static int range_changed(const uint32_t *set, uint32_t start, uint32_t len, uint32_t mask)
{
    for (uint32_t off = 0; off < len; off += 16u) {
        if (bit(set, ((start + off) & mask) >> 5)) {
            return 1;
        }
    }
    return len != 0u && bit(set, ((start + len - 1u) & mask) >> 5);
}

/* the bytes sprite i reads (kd_sprite_texel over tx < w, ty < h) changed, or the palette entries it reads */
static int sprite_reads_changed(const uint32_t *d, uint32_t i, const uint32_t *obj_set, int obj_any,
                                const uint32_t *pal_set, uint32_t mask)
{
    const uint32_t base = KD_SPRITES + i * KD_SPRITE_WORDS, size = d[base + KDS_SIZE];
    const uint32_t obj = d[KD_OBJ], w = size & 0xffu, h = (size >> 8) & 0xffu;
    const uint32_t tile = d[base + KDS_TILE] & 0x3ffu, pal = (d[base + KDS_TILE] >> 12) & 15u;
    const uint32_t mode = (size >> KDS_MODE_SHIFT) & 3u;
    uint32_t start, len;
    if (!(size & KDS_SHOWN) || w == 0u || h == 0u) {
        return 0;
    }
    if (mode == 3u) {
        if (obj & KDO_BITMAP_1D) {
            start = tile * ((obj & KDO_BITMAP_STEP256) ? 256u : 128u);
            len = w * h * 2u;
        } else {
            const uint32_t m = (obj & KDO_BITMAP_WIDE) ? 0x1fu : 0x0fu;
            const uint32_t width = (obj & KDO_BITMAP_WIDE) ? 256u : 128u;
            start = (tile & m) * 0x10u + (tile & ~m) * 0x80u;
            len = ((h - 1u) * width + w) * 2u;
        }
        return obj_any && range_changed(obj_set, start, len, mask);
    }
    const uint32_t tile_bytes = (size & KDS_256COLOURS) ? 64u : 32u;
    if (obj & KDO_TILE_1D) {
        start = tile * (32u << ((obj >> KDO_TILE_STEP_SHIFT) & 3u));
        len = ((h + 7u) >> 3) * ((w + 7u) >> 3) * tile_bytes;
    } else {
        start = ((size & KDS_256COLOURS) ? tile & ~1u : tile) * 32u;
        len = (((h + 7u) >> 3) - 1u) * 1024u + ((w + 7u) >> 3) * tile_bytes;
    }
    if (obj_any && range_changed(obj_set, start, len, mask)) {
        return 1;
    }
    /* KD_PAL16(256 + index): the 256-colour ones any of the sprites' entries, the 16-colour ones their row */
    for (uint32_t k = (size & KDS_256COLOURS) ? 0u : pal * 16u; k < ((size & KDS_256COLOURS) ? 256u : pal * 16u + 16u);
         ++k) {
        if (bit(pal_set, k)) {
            return 1;
        }
    }
    return 0;
}

/* element `i` of the older records and `j` of the newer draw otherwise: a word, its image's fills, or (an indexed one in
 * the sprites' slots) the sprites' palette */
static int element_changed(const KhdaysDirty2dInput *in, const uint32_t *was, const uint32_t *now, uint32_t i,
                           uint32_t j, int obj_pal_any)
{
    const uint32_t *rw = was + i * KE_WORDS, *rn = now + j * KE_WORDS;
    return memcmp(rw, rn, KE_WORDS * 4u) != 0 ||
           (in->was_fills != NULL && in->now_fills != NULL && in->was_fills[i] != in->now_fills[j]) ||
           (obj_pal_any && (rn[KE_SLOT] & KES_SPRITES) && !(rn[KE_SLOT] & KES_DIRECT));
}

/* gpu2d_follow: every dot layer `l` of description `d` shows something at (kd_text not 0) added to the box. A cell
 * shows nothing when it is left out, or when its tile's bytes are all 0 and no HD tile stands for them. Returns 0 for
 * a layer that is not a text one (not followed). `left` its left-out bits (NULL: none). */
static int layer_box(Box *b, const uint32_t *d, uint32_t l, const uint8_t *bg, const uint32_t *hd, uint32_t mask,
                     const uint32_t *left)
{
    const uint32_t base = KD_LAYERS + l * KD_LAYER_WORDS, kind = d[base + KDL_KIND];
    uint32_t shows[KE_CELLS / 32u];
    int any = 0;
    if (!((d[KD_FLAGS] >> (KDF_BG_ON_SHIFT + l)) & 1u) || (kind & 0xffu) == KDK_NONE) {
        return 1;
    }
    const uint32_t w = d[base + KDL_WIDTH], h = d[base + KDL_HEIGHT];
    if ((kind & 0xffu) != KDK_TEXT || w < 8u || h < 8u || w > 512u || h > 512u || (w & (w - 1u)) != 0u ||
        (h & (h - 1u)) != 0u) {
        return 0;
    }
    const uint32_t tile_bytes = (kind & KDL_256COLOURS) ? 64u : 32u;
    memset(shows, 0, sizeof(shows));
    for (uint32_t cy = 0; cy < h / 8u; ++cy) {
        const uint32_t screen = d[base + KDL_MAP] + (cy >> 5) * (w > 256u ? 2u : 1u) * 0x800u + (cy & 31u) * 64u;
        for (uint32_t cx = 0; cx < w / 8u; ++cx) {
            const uint32_t c = cy * 64u + cx;
            const uint32_t at = (screen + (cx >> 5) * 0x800u + (cx & 31u) * 2u) & mask & ~1u;
            const uint32_t entry = (uint32_t)bg[at] | (uint32_t)bg[at + 1u] << 8;
            const uint32_t tile_at = d[base + KDL_CHARS] + (entry & 0x3ffu) * tile_bytes;
            uint32_t seen = 0;
            if (left != NULL && bit(left, l * KE_CELLS + c)) {
                continue;
            }
            for (uint32_t k = 0; k < tile_bytes && seen == 0u; ++k) {
                seen = (uint32_t)bg[(tile_at + k) & mask] | hd[((tile_at + k) & mask) >> 5];
            }
            if (seen != 0u) {
                shows[c >> 5] |= 1u << (c & 31u);
                any = 1;
            }
        }
    }
    for (int row = 0; row < DH && any; ++row) {
        const uint32_t y = ((uint32_t)row + d[base + KDL_VOFS]) & (h - 1u);
        for (int x = 0; x < DW;) {
            const uint32_t sx = ((uint32_t)x + d[base + KDL_HOFS]) & (w - 1u);
            const int run = (int)(8u - (sx & 7u));
            if (bit(shows, (y >> 3) * 64u + (sx >> 3))) {
                box_add(b, x, row, x + run, row + 1);
            }
            x += run;
        }
    }
    return 1;
}

/* two descriptions' heads and layers: 1 the same but for `*layers` (a bit per layer whose own words or on bit
 * differ), 0 another register differs */
static int head_followed(const uint32_t *was, const uint32_t *now, uint32_t *layers)
{
    const uint32_t on = 15u << KDF_BG_ON_SHIFT;
    *layers = ((was[KD_FLAGS] ^ now[KD_FLAGS]) & on) >> KDF_BG_ON_SHIFT;
    if (((was[KD_FLAGS] ^ now[KD_FLAGS]) & ~on) != 0u ||
        memcmp(was + 1, now + 1, (KD_LAYERS - 1u) * 4u) != 0 ||
        memcmp(was + KD_LAYERS + 4u * KD_LAYER_WORDS, now + KD_LAYERS + 4u * KD_LAYER_WORDS,
               (KD_SPRITES - KD_LAYERS - 4u * KD_LAYER_WORDS) * 4u) != 0) {
        return 0;
    }
    for (uint32_t l = 0; l < 4u; ++l) {
        const uint32_t base = KD_LAYERS + l * KD_LAYER_WORDS;
        if (memcmp(was + base, now + base, KD_LAYER_WORDS * 4u) != 0) {
            *layers |= 1u << l;
        }
    }
    return 1;
}

int khdays_dirty2d_rect(const KhdaysDirty2dInput *in, KhdaysDirty2dRect *rect)
{
    const uint32_t was_words = in->follow && in->was_words != 0u ? in->was_words : in->words;
    uint32_t layers = 0;
    const uint32_t *was = in->was, *now = in->now;
    static uint32_t bg_set[0x80000u / 32u / 32u], obj_set[0x40000u / 32u / 32u];
    uint32_t pal_set[256u / 32u];
    uint32_t cell_set[4][KE_CELLS / 32u];
    Box b = {0, 0, 0, 0};
    int obj_pal_any = 0, cells_any = 0;
    rect->x0 = rect->y0 = rect->x1 = rect->y1 = 0;
    if (in->words < KHDAYS_DESC_WORDS + PAL_WORDS || was_words < KHDAYS_DESC_WORDS + PAL_WORDS) {
        return DIRTY2D_SHAPE;
    }
    if (in->other_changed) {
        return DIRTY2D_OTHER;
    }
    if (memcmp(was, now, KD_SPRITES * 4u) != 0 && !(in->follow && head_followed(was, now, &layers))) {
        return DIRTY2D_HEAD;
    }
    if (memcmp(was + KD_WIDE, now + KD_WIDE, (KD_ELEMENTS - KD_WIDE) * 4u) != 0) {
        return DIRTY2D_TAIL;
    }
    if ((was[KD_ELEMENTS] != now[KD_ELEMENTS] && !in->follow) || was[KD_LEFT_OUT] != now[KD_LEFT_OUT]) {
        return DIRTY2D_SHAPE;
    }
    if ((now[KD_FLAGS] & KDF_DISPLAY_MASK) != 1u) {
        return DIRTY2D_BG_KIND; /* a VRAM or memory display, or none: not the layers' compose */
    }
    const int engine_b = (now[KD_FLAGS] & KDF_ENGINE_B) != 0u;
    const uint32_t bg_mask = engine_b ? 0x1ffffu : 0x7ffffu, obj_mask = engine_b ? 0x1ffffu : 0x3ffffu;
    const uint32_t count = now[KD_ELEMENTS], was_count = was[KD_ELEMENTS];
    const uint32_t rec_at = KHDAYS_DESC_WORDS + PAL_WORDS;
    const int left = now[KD_LEFT_OUT] != 0u;
    const uint32_t left_words = left ? KE_LEFT_CELL_WORDS + KE_LEFT_OBJ_WORDS : 0u;
    if (count > in->words / KE_WORDS || was_count > was_words / KE_WORDS ||
        rec_at + count * KE_WORDS + left_words > in->words ||
        rec_at + was_count * KE_WORDS + left_words > was_words) {
        return DIRTY2D_SHAPE;
    }
    const uint32_t *const left_now = now + rec_at + count * KE_WORDS;
    const uint32_t *const left_was = was + rec_at + was_count * KE_WORDS;

    /* the palettes: the layers' any entry (the backdrop, every layer and the indexed elements read them) */
    if (memcmp(was + KHDAYS_DESC_WORDS, now + KHDAYS_DESC_WORDS, PAL_WORDS / 2u * 4u) != 0) {
        return DIRTY2D_BG_PALETTE;
    }
    memset(pal_set, 0, sizeof(pal_set));
    for (uint32_t k = 0; k < 256u; ++k) {
        const uint32_t wi = KHDAYS_DESC_WORDS + PAL_WORDS / 2u + (k >> 1), sh = (k & 1u) * 16u;
        if (((was[wi] >> sh) & 0xffffu) != ((now[wi] >> sh) & 0xffffu)) {
            pal_set[k >> 5] |= 1u << (k & 31u);
            obj_pal_any = 1;
        }
    }

    /* the memories' changed units: a byte or its HD tile's word */
    const int bg_any = units_changed(bg_set, bg_mask + 1u, in->bg_pages_changed, in->bg_was, in->bg_now,
                                     in->bg_hd_was, in->bg_hd_now);
    const int obj_any = units_changed(obj_set, obj_mask + 1u, in->obj_pages_changed, in->obj_was, in->obj_now,
                                      in->obj_hd_was, in->obj_hd_now);

    /* the parts left out: a text layer's map cell (KD_LEFT_OUT_CELL), a sprite (KD_LEFT_OUT_OBJ) */
    memset(cell_set, 0, sizeof(cell_set));
    if (left) {
        for (uint32_t k = 0; k < KE_LEFT_CELL_WORDS; ++k) {
            const uint32_t diff = left_was[k] ^ left_now[k];
            if (diff != 0u) {
                cell_set[k / (KE_CELLS / 32u)][k % (KE_CELLS / 32u)] |= diff;
                cells_any = 1;
            }
        }
    }

    /* gpu2d_follow: a layer whose own words changed: all it shows, before and after; with its kind (its priority, its
     * extended palette) or its on bit, the elements standing in its slot too (kd_element_layer reads both) */
    for (uint32_t l = 0; l < 4u; ++l) {
        const uint32_t kind_at = KD_LAYERS + l * KD_LAYER_WORDS + KDL_KIND;
        if (!((layers >> l) & 1u)) {
            continue;
        }
        if (!layer_box(&b, was, l, in->bg_was, in->bg_hd_was, bg_mask, left ? left_was : NULL) ||
            !layer_box(&b, now, l, in->bg_now, in->bg_hd_now, bg_mask, left ? left_now : NULL)) {
            return DIRTY2D_HEAD;
        }
        if (was[kind_at] != now[kind_at] || (((was[KD_FLAGS] ^ now[KD_FLAGS]) >> (KDF_BG_ON_SHIFT + l)) & 1u)) {
            for (int side = 0; side < 2; ++side) {
                const uint32_t *r = (side ? now : was) + rec_at;
                for (uint32_t k = 0; k < (side ? count : was_count); ++k, r += KE_WORDS) {
                    if ((r[KE_SLOT] & (KES_SPRITES | KES_NUMBER_MASK)) == l && !element_box(&b, r)) {
                        return DIRTY2D_FLOAT;
                    }
                }
            }
        }
    }

    /* the layers: a text layer's map cells whose entry, tile bytes or left-out bit changed, followed to
     * the screen through its scroll (kd_text); any other kind over a changed byte composes whole */
    for (uint32_t l = 0; l < 4u && (bg_any || cells_any); ++l) {
        const uint32_t base = KD_LAYERS + l * KD_LAYER_WORDS, kind = now[base + KDL_KIND], k = kind & 0xffu;
        int layer_cells = 0;
        if ((layers >> l) & 1u) {
            continue; /* followed above, whole */
        }
        if (k == KDK_NONE || k == KDK_3D) {
            for (uint32_t c = 0; c < KE_CELLS / 32u; ++c) {
                if (cell_set[l][c] != 0u) {
                    return DIRTY2D_BG_KIND; /* a left-out bit of a layer kd_text does not read: not expected */
                }
            }
            continue;
        }
        if (k != KDK_TEXT) {
            if (bg_any) {
                return DIRTY2D_BG_KIND;
            }
            for (uint32_t c = 0; c < KE_CELLS / 32u; ++c) {
                if (cell_set[l][c] != 0u) {
                    return DIRTY2D_BG_KIND;
                }
            }
            continue;
        }
        const uint32_t w = now[base + KDL_WIDTH], h = now[base + KDL_HEIGHT];
        const uint32_t map = now[base + KDL_MAP], chars = now[base + KDL_CHARS];
        const uint32_t tile_bytes = (kind & KDL_256COLOURS) ? 64u : 32u;
        if (w < 8u || h < 8u || w > 512u || h > 512u || (w & (w - 1u)) != 0u || (h & (h - 1u)) != 0u) {
            return DIRTY2D_BG_KIND;
        }
        /* the map cell's own dirty bit (cell_set's indexing is KD_LEFT_OUT_CELL's: (y >> 3) * 64 + (sx >> 3)) */
        for (uint32_t cy = 0; cy < h / 8u && bg_any; ++cy) {
            const uint32_t y = cy * 8u;
            const uint32_t screen = map + (y >> 8) * (w > 256u ? 2u : 1u) * 0x800u + ((y >> 3) & 31u) * 64u;
            for (uint32_t cx = 0; cx < w / 8u; ++cx) {
                const uint32_t sx = cx * 8u;
                const uint32_t at = (screen + (sx >> 8) * 0x800u + ((sx >> 3) & 31u) * 2u) & bg_mask & ~1u;
                const uint32_t e_was = (uint32_t)in->bg_was[at] | (uint32_t)in->bg_was[at + 1u] << 8;
                const uint32_t e_now = (uint32_t)in->bg_now[at] | (uint32_t)in->bg_now[at + 1u] << 8;
                const uint32_t tile_at = chars + (e_now & 0x3ffu) * tile_bytes;
                if (e_was != e_now || range_changed(bg_set, tile_at, tile_bytes, bg_mask)) {
                    cell_set[l][(cy * 64u + cx) >> 5] |= 1u << ((cy * 64u + cx) & 31u);
                }
            }
        }
        for (uint32_t c = 0; c < KE_CELLS / 32u && !layer_cells; ++c) {
            layer_cells = cell_set[l][c] != 0u;
        }
        if (!layer_cells) {
            continue;
        }
        /* to the screen: row r reads map row (r + vofs) & (h - 1), dot x column (x + hofs) & (w - 1) */
        const uint32_t hofs = now[base + KDL_HOFS], vofs = now[base + KDL_VOFS];
        for (int row = 0; row < DH; ++row) {
            const uint32_t y = ((uint32_t)row + vofs) & (h - 1u);
            int x = 0;
            while (x < DW) {
                const uint32_t sx = ((uint32_t)x + hofs) & (w - 1u);
                const int run = (int)(8u - (sx & 7u));
                const uint32_t c = (y >> 3) * 64u + (sx >> 3);
                if (bit(cell_set[l], c)) {
                    box_add(&b, x, row, x + run, row + 1);
                }
                x += run;
            }
        }
    }

    /* the sprites: a changed one at its old and new boxes; an unchanged one where what it reads changed */
    for (uint32_t i = 0; i < 128u; ++i) {
        const uint32_t base = KD_SPRITES + i * KD_SPRITE_WORDS;
        int changed = memcmp(was + base, now + base, KD_SPRITE_WORDS * 4u) != 0;
        if (changed) {
            sprite_box(&b, was, i);
            sprite_box(&b, now, i);
            continue;
        }
        if (left && bit(left_was + KE_LEFT_CELL_WORDS, i) != bit(left_now + KE_LEFT_CELL_WORDS, i)) {
            changed = 1;
        }
        if (changed || ((obj_any || obj_pal_any) &&
                        sprite_reads_changed(now, i, obj_set, obj_any, pal_set, obj_mask))) {
            sprite_box(&b, now, i);
        }
    }

    /* the elements: a record whose words or image's fills changed, at both places; the sprites' slots'
     * indexed ones read the sprites' palette */
    {
        const uint32_t least = count < was_count ? count : was_count;
        uint32_t head = 0, tail = 0; /* the elements the same at both ends: another count's change is between them */
        if (count != was_count) {
            while (head < least && !element_changed(in, was + rec_at, now + rec_at, head, head, obj_pal_any)) {
                ++head;
            }
            while (tail < least - head && !element_changed(in, was + rec_at, now + rec_at, was_count - 1u - tail,
                                                           count - 1u - tail, obj_pal_any)) {
                ++tail;
            }
            for (uint32_t k = head; k < was_count - tail; ++k) {
                if (!element_box(&b, was + rec_at + k * KE_WORDS)) {
                    return DIRTY2D_FLOAT;
                }
            }
            for (uint32_t k = head; k < count - tail; ++k) {
                if (!element_box(&b, now + rec_at + k * KE_WORDS)) {
                    return DIRTY2D_FLOAT;
                }
            }
        } else {
            for (uint32_t k = 0; k < count; ++k) {
                if (element_changed(in, was + rec_at, now + rec_at, k, k, obj_pal_any) &&
                    (!element_box(&b, was + rec_at + k * KE_WORDS) || !element_box(&b, now + rec_at + k * KE_WORDS))) {
                    return DIRTY2D_FLOAT;
                }
            }
        }
    }

    /* the layers' mosaic reads the dot at its block's corner: a change reaches the block's other dots */
    if (b.x1 > b.x0 && (now[KD_MOSAIC] & 0x1f1fu) != 0u) {
        int mosaic = 0;
        for (uint32_t l = 0; l < 4u; ++l) {
            mosaic |= (now[KD_LAYERS + l * KD_LAYER_WORDS + KDL_KIND] & KDL_MOSAIC) != 0u;
        }
        if (mosaic) {
            box_add(&b, b.x0 - 16, b.y0 - 16, b.x1 + 16, b.y1 + 16);
        }
    }
    if (b.x1 > b.x0) {
        rect->x0 = b.x0 & ~7;
        rect->y0 = b.y0 & ~7;
        rect->x1 = (b.x1 + 7) & ~7;
        rect->y1 = (b.y1 + 7) & ~7;
    }
    return DIRTY2D_PART;
}

/* BGPART (gpu2d_bgpart): the changed BG dots' rects when the BG pages are the ONLY change -- the two
 * built descriptions byte-identical (checked here), only bg_was/bg_now (and their HD words) differing.
 * One rect per run of changed 8-dot groups per 8-row band (tighter than the finder's whole box: a map
 * change in one corner of the screen composes that corner), the mosaic dilation as the finder's.
 * `groups` and `box` always come out (step 0's census: how much of the BG changes when its pages do).
 * Refused as the finder is (non-PART returns keep the compose whole, always safe) and on too many runs
 * (over runs_max: DIRTY2D_SHAPE). runs_n == 0 with DIRTY2D_PART is "the pages differ but no dot does". */
int khdays_dirty2d_bg_runs(const KhdaysDirty2dInput *in, KhdaysDirty2dRect *runs, uint32_t runs_max,
                           uint32_t *runs_n, uint32_t *groups, KhdaysDirty2dRect *box)
{
    static uint32_t bg_set[0x80000u / 32u / 32u];
    static uint32_t dots[DH * (DW / 32u)];
    uint32_t cell_set[4][KE_CELLS / 32u];
    const uint32_t *now = in->now;
    Box b = {0, 0, 0, 0};
    uint32_t n = 0, g = 0;
    *runs_n = 0;
    *groups = 0;
    box->x0 = box->y0 = box->x1 = box->y1 = 0;
    if (in->words < KHDAYS_DESC_WORDS + PAL_WORDS) {
        return DIRTY2D_SHAPE;
    }
    if (in->other_changed || in->obj_pages_changed != 0u ||
        memcmp(in->was, in->now, in->words * 4u) != 0) {
        return DIRTY2D_OTHER; /* not a BG-pages-only change */
    }
    if ((now[KD_FLAGS] & KDF_DISPLAY_MASK) != 1u) {
        return DIRTY2D_BG_KIND;
    }
    const uint32_t bg_mask = (now[KD_FLAGS] & KDF_ENGINE_B) ? 0x1ffffu : 0x7ffffu;
    const int bg_any = units_changed(bg_set, bg_mask + 1u, in->bg_pages_changed, in->bg_was, in->bg_now,
                                     in->bg_hd_was, in->bg_hd_now);
    memset(dots, 0, sizeof(dots));
    memset(cell_set, 0, sizeof(cell_set));
    /* the layers: the finder's text-layer walk (map entry or tile bytes changed, followed to the
     * screen through its scroll) marking the dots instead of one box */
    for (uint32_t l = 0; l < 4u && bg_any; ++l) {
        const uint32_t base = KD_LAYERS + l * KD_LAYER_WORDS, kind = now[base + KDL_KIND], k = kind & 0xffu;
        if (k == KDK_NONE || k == KDK_3D) {
            continue;
        }
        if (k != KDK_TEXT) {
            return DIRTY2D_BG_KIND; /* a changed byte under a rotated layer: the whole compose */
        }
        const uint32_t w = now[base + KDL_WIDTH], h = now[base + KDL_HEIGHT];
        const uint32_t map = now[base + KDL_MAP], chars = now[base + KDL_CHARS];
        const uint32_t tile_bytes = (kind & KDL_256COLOURS) ? 64u : 32u;
        if (w < 8u || h < 8u || w > 512u || h > 512u || (w & (w - 1u)) != 0u || (h & (h - 1u)) != 0u) {
            return DIRTY2D_BG_KIND;
        }
        for (uint32_t cy = 0; cy < h / 8u; ++cy) {
            const uint32_t y = cy * 8u;
            const uint32_t screen = map + (y >> 8) * (w > 256u ? 2u : 1u) * 0x800u + ((y >> 3) & 31u) * 64u;
            for (uint32_t cx = 0; cx < w / 8u; ++cx) {
                const uint32_t sx = cx * 8u;
                const uint32_t at = (screen + (sx >> 8) * 0x800u + ((sx >> 3) & 31u) * 2u) & bg_mask & ~1u;
                const uint32_t e_was = (uint32_t)in->bg_was[at] | (uint32_t)in->bg_was[at + 1u] << 8;
                const uint32_t e_now = (uint32_t)in->bg_now[at] | (uint32_t)in->bg_now[at + 1u] << 8;
                const uint32_t tile_at = chars + (e_now & 0x3ffu) * tile_bytes;
#ifdef BGPART2D_SABOTAGE
                /* sabotage: the map entries' changes ignored -- a remapped cell's dots ghost */
                if (range_changed(bg_set, tile_at, tile_bytes, bg_mask)) {
#else
                if (e_was != e_now || range_changed(bg_set, tile_at, tile_bytes, bg_mask)) {
#endif
                    cell_set[l][(cy * 64u + cx) >> 5] |= 1u << ((cy * 64u + cx) & 31u);
                }
            }
        }
        /* to the dots: row r reads map row (r + vofs) & (h - 1), dot x column (x + hofs) & (w - 1) */
        const uint32_t hofs = now[base + KDL_HOFS], vofs = now[base + KDL_VOFS];
        for (int row = 0; row < DH; ++row) {
            const uint32_t y = ((uint32_t)row + vofs) & (h - 1u);
            int x = 0;
            while (x < DW) {
                const uint32_t sx = ((uint32_t)x + hofs) & (w - 1u);
                const int run = (int)(8u - (sx & 7u));
                const uint32_t c = (y >> 3) * 64u + (sx >> 3);
                if (bit(cell_set[l], c)) {
                    /* (a cell cut by the right edge: its dots past it are the next row's bits, past the last row no one's) */
                    for (int dx = 0; dx < run && x + dx < DW; ++dx) {
                        dots[row * (DW / 32u) + (uint32_t)(x + dx) / 32u] |= 1u << ((x + dx) & 31);
                    }
                }
                x += run;
            }
        }
    }
    /* the 8-dot group grid: a group whose dots any changed dot touches (the union's rect form) */
    uint32_t grp[DH / 8u];
    for (uint32_t gy = 0; gy < DH / 8u; ++gy) {
        uint32_t row = 0;
        for (int dy = 0; dy < 8; ++dy) {
            for (int x = 0; x < DW; ++x) {
                if ((dots[(gy * 8u + (uint32_t)dy) * (DW / 32u) + (uint32_t)x / 32u] >> (x & 31)) & 1u) {
                    row |= 1u << (x >> 3);
                }
            }
        }
        grp[gy] = row;
    }
    /* the layers' mosaic reads the dot at its block's corner: a change reaches the block's other dots
     * (16 dots = 2 groups each way -- a superset of any 16-dot mosaic block, as the finder's box) */
    if ((now[KD_MOSAIC] & 0x1f1fu) != 0u) {
        int mosaic = 0;
        for (uint32_t l = 0; l < 4u; ++l) {
            mosaic |= (now[KD_LAYERS + l * KD_LAYER_WORDS + KDL_KIND] & KDL_MOSAIC) != 0u;
        }
        if (mosaic) {
            uint32_t wide[DH / 8u];
            for (uint32_t gy = 0; gy < DH / 8u; ++gy) {
                uint32_t row = 0;
                for (int gx = 0; gx < (int)(DW / 8u); ++gx) {
                    for (int dy = -2; dy <= 2; ++dy) {
                        const int gy2 = (int)gy + dy;
                        for (int dx = -2; dx <= 2; ++dx) {
                            const int gx2 = gx + dx;
                            if (gy2 >= 0 && gy2 < (int)(DH / 8u) && gx2 >= 0 && gx2 < (int)(DW / 8u) &&
                                ((grp[gy2] >> gx2) & 1u)) {
                                row |= 1u << gx;
                            }
                        }
                    }
                }
                wide[gy] = row;
            }
            memcpy(grp, wide, sizeof(grp));
        }
    }
    /* the runs: per band the runs of changed groups, one rect each (8-dot groups: the union's form) */
    for (uint32_t gy = 0; gy < DH / 8u; ++gy) {
        int gx = 0;
        while (gx < (int)(DW / 8u)) {
            if (((grp[gy] >> gx) & 1u) == 0u) {
                ++gx;
                continue;
            }
            int gx1 = gx;
            while (gx1 < (int)(DW / 8u) && ((grp[gy] >> gx1) & 1u)) {
                ++gx1;
            }
            if (n >= runs_max) {
                return DIRTY2D_SHAPE; /* too many runs for the union's list: the whole compose */
            }
            runs[n].x0 = gx * 8;
            runs[n].y0 = (int)gy * 8;
            runs[n].x1 = gx1 * 8;
            runs[n].y1 = (int)(gy + 1u) * 8;
            ++n;
            g += (uint32_t)(gx1 - gx);
            box_add(&b, gx * 8, (int)gy * 8, gx1 * 8, (int)(gy + 1u) * 8);
            gx = gx1;
        }
    }
    *runs_n = n;
    *groups = g;
    if (b.x1 > b.x0) {
        box->x0 = b.x0;
        box->y0 = b.y0;
        box->x1 = b.x1;
        box->y1 = b.y1;
    }
    return DIRTY2D_PART;
}

uint32_t khdays_dirty2d_step(KhdaysDirty2dRun *run, const KhdaysDirty2dStep *s, int *part, int *keep3d)
{
    /* the true whole compose owed: due by age, or now that nothing changes (a still picture would keep
     * a wrong pixel until something moved) */
    const int refresh = khdays_dirty2d_refresh_due(run, s->idle);
    const uint32_t flags = !refresh && s->clean && s->reuse && run->reuse_ok && run->reuse_scale == s->scale &&
                                   run->reuse_age + 1u < khdays_dirty2d_full_every
                               ? 1u
                               : 0u;
    /* hd_2d_reuse's whole compose (its flag off while it is on) composes every dot: done in part, the
     * dots it kept wrongly outside the rectangle would never be composed again */
    const int reuse_whole = s->reuse && !flags;
    *part = !refresh && s->clean && s->dirty && !s->bands && !reuse_whole && run->part_ok &&
            run->part_scale == s->scale && run->part_sig == s->sig &&
            run->part_age + 1u < khdays_dirty2d_full_every && s->why == DIRTY2D_PART;
    *keep3d = s->keep3d && !refresh;
    run->reuse_ok = s->clean;
    run->reuse_scale = s->scale;
    run->reuse_age = flags ? run->reuse_age + 1u : 0u;
    run->part_ok = s->clean;
    run->part_scale = s->scale;
    run->part_sig = s->sig;
    run->part_age = *part ? run->part_age + 1u : 0u;
    if (flags || *part) {
        run->owed_age = run->owed ? run->owed_age + 1u : 0u;
        run->owed = 1;
    } else if (!*keep3d) {
        run->owed = 0; /* every dot composed: nothing kept */
        run->owed_age = 0u;
    } else if (run->owed) {
        ++run->owed_age;
    }
    return flags;
}

int khdays_dirty2d_owed(const KhdaysDirty2dRun *run)
{
    return run->owed;
}

uint32_t khdays_dirty2d_settle = 12u; /* profile_switch.c's default: a settings.ini without the line keeps it */
void khdays_dirty2d_set_settle(uint32_t n)
{
    khdays_dirty2d_settle = n < 1u ? 1u : n;
}

int khdays_dirty2d_idle(KhdaysDirty2dRun *run, int same)
{
    run->owed_for = run->owed ? run->owed_for + 1u : 0u;
    run->still = !same ? 0u : run->still < UINT32_MAX ? run->still + 1u : run->still;
#ifdef SETTLE_SABOTAGE
    return 0; /* never repaid at a still picture: the test must fail */
#else
    return same && run->owed &&
           (run->still >= khdays_dirty2d_settle || run->owed_for >= 2u * khdays_dirty2d_settle);
#endif
}
