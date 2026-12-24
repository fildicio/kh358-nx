/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* RASTER2D: the single-target 2D raster's gate and draw list (raster2d_draw.h). Plain C, no GPU: the Switch's
 * compose2d_deko3d.c builds an engine's quads with it, and tools/tests/raster2d_test.c rasterizes the same list on
 * the CPU (khdays_r2d_shade, the fragment's twin) against compose_host.c's kd_pixel to prove the picture. */
#include "raster2d_draw.h"

#include <math.h>
#include <string.h>

#include "../../gfx/frame.h"
#include "hd_empty.h"

const char *const khdays_r2d_reason_name[KHR2D_FB_KINDS] = {"engine", "elements", "effect", "layer", "sprite", "hd", "bounds", "screen"};

#define FAIL(r) (-((int)(r) + 1))
#define R2D_PARAM_WALK (1u << 25) /* params[20]: blend_tail runs for the first thing that shows */

const char *const khdays_r2d_engine_cause_name[KHR2D_EC_KINDS] = {"3d", "not split", "display", "blank", "wide"};
const char *const khdays_r2d_element_cause_name[KHR2D_XC_KINDS] = {"fraction", "finer", "no fine", "semi", "order", "bc/hd",
                                                                   "direct+3d", "direct 2 layers"};

static int left_obj(const uint32_t *desc, uint32_t count, uint32_t i);
enum { EL_SKIP, EL_DRAW, EL_NOMATCH, EL_SEMI };
typedef struct ElPlace {
    int32_t x, y;
    uint32_t w, h, k;
    int semi; /* a sprites' element the DS blends (KES_SEMI_SHIFT): drawn, its pixel blended with the thing under it (blend_tail) */
} ElPlace;
static int element_class(const uint32_t *desc, const uint32_t *r, ElPlace *pl, uint32_t *why);
static const uint32_t *record(const uint32_t *desc, uint32_t e);

/* STEP 5: a 3D engine (BG0 = the 3D, shown) the raster does NOT take; 0 when it does. The split form leaves the 3D out of the
 * picture (kd_split: K + F x X), and where nothing of the 2D is in front of the 3D the pixel is 0 whatever the 3D's alpha is
 * (the 3D's own layer: kd_split's `return 0u'), where a 2D texel is in front it is that texel with alpha 1 (no blend: the gate
 * refuses effect 1 and the semi-transparent). Taken: nothing of the 2D BEHIND the 3D (else the pixel depends on the 3D's alpha per
 * dot: the compose reads layer3d, the raster does not), and the backdrop not a second target (the translucent 3D over the
 * backdrop, kd_split's first branch, also reads the alpha). Priority order: a layer is behind BG0 when its priority is the
 * same or later in the order (higher number, or the same and a higher layer number); the sprites of a priority are in FRONT
 * of the layers of it. Every record in BG0's own slot refuses (where it sits against the 3D is the compose's own walk). */
/* STEP 6: with the 3D layer's words (`l3d_ok') whatever is behind the 3D is no cause any more -- only an element in BG0's own slot
 * is, and (with something behind or the backdrop a second target) a frame without KDF_FINE. *behind is set when something IS
 * behind or the backdrop is a second target: then the 3D needs its MARKER (khdays_r2d_build3d). */
static uint32_t cause_3d(const uint32_t *desc, int l3d_ok, int *behind)
{
    const uint32_t flags = desc[KD_FLAGS], count = desc[KD_ELEMENTS];
    uint32_t prio0, i, refuse = 0u;
    *behind = 0;
    if ((flags & KDF_BG0_IS_3D) == 0u || (flags & (1u << KDF_BG_ON_SHIFT)) == 0u) {
        return 0u; /* BG0 off: kd_split sees no 3D at all */
    }
    if ((desc[KD_LAYERS + KDL_KIND] & 0xffu) != KDK_3D || count > KHR2D_MAX_ELEMENTS) {
        return 1u;
    }
    prio0 = (desc[KD_LAYERS + KDL_KIND] >> 8) & 3u;
#ifndef R2D_SABOTAGE_3DBACKDROP /* the sabotage: the backdrop as a second target (the translucent 3D over it) not seen */
    if (((desc[KD_BLEND] >> 8) & (1u << 5)) != 0u) {
        *behind = 1;
        refuse |= 1u;
    }
#endif
#ifndef R2D_SABOTAGE_3DBEHIND /* the sabotage: whatever is behind the 3D drawn as if it were not (the compose shows it where the 3D is clear) */
    for (uint32_t b = 1u; b < 4u; ++b) {
        const uint32_t kind = desc[KD_LAYERS + b * KD_LAYER_WORDS + KDL_KIND];
        if ((flags & (1u << (KDF_BG_ON_SHIFT + b))) != 0u && (kind & 0xffu) != KDK_NONE && ((kind >> 8) & 3u) >= prio0) {
            *behind = 1;
            refuse |= 1u;
        }
    }
    if ((flags & KDF_OBJ_ON) != 0u) {
        for (i = 0u; i < 128u; ++i) {
            const uint32_t size = desc[KD_SPRITES + i * KD_SPRITE_WORDS + KDS_SIZE];
            if ((size & KDS_SHOWN) != 0u && ((size >> KDS_PRIO_SHIFT) & 3u) > prio0 && !left_obj(desc, count, i)) {
                *behind = 1;
                refuse |= 1u;
            }
        }
    }
#endif
    for (i = 0u; i < count; ++i) {
        const uint32_t *r = record(desc, i);
        const uint32_t slot = r[KE_SLOT], n = slot & KES_NUMBER_MASK;
        ElPlace pl;
        if (element_class(desc, r, &pl, NULL) == EL_SKIP) {
            continue;
        }
        if ((slot & KES_SPRITES) == 0u && n == 0u) {
            return 1u; /* an element in the 3D's own slot: where it sits against the 3D is the compose's own walk */
        }
        if ((slot & KES_SPRITES) != 0u ? n > prio0
                                       : ((desc[KD_LAYERS + n * KD_LAYER_WORDS + KDL_KIND] >> 8) & 3u) >= prio0) {
            *behind = 1;
            refuse |= 1u;
        }
    }
    if (!l3d_ok) {
        return refuse;
    }
#ifndef R2D_SABOTAGE_3DFINE /* the sabotage: the 8-bit arithmetic taken for a frame that is not KDF_FINE */
    if (*behind != 0 && (flags & KDF_FINE) == 0u) {
        return 1u;
    }
#endif
    return 0u;
}

uint32_t khdays_r2d_engine_causes(const uint32_t *desc)
{
    return khdays_r2d_engine_causes3d(desc, 0);
}

uint32_t khdays_r2d_engine_causes3d(const uint32_t *desc, int l3d_ok)
{
    const uint32_t flags = desc[KD_FLAGS];
    uint32_t c = 0u;
    int behind;
#ifdef R2D_SABOTAGE_CAUSES /* the sabotage: a 3D engine is counted as not split (the census would blame the wrong cause) */
    c |= cause_3d(desc, l3d_ok, &behind) != 0u ? 1u << KHR2D_EC_NOSPLIT : 0u;
#else
    c |= cause_3d(desc, l3d_ok, &behind) != 0u ? 1u << KHR2D_EC_3D : 0u;
#endif
    c |= (flags & KDF_SPLIT) == 0u ? 1u << KHR2D_EC_NOSPLIT : 0u;
    c |= (flags & KDF_DISPLAY_MASK) != 1u ? 1u << KHR2D_EC_DISPLAY : 0u;
    c |= (flags & KDF_FORCED_BLANK) != 0u ? 1u << KHR2D_EC_BLANK : 0u;
    c |= desc[KD_WIDE] != 0u ? 1u << KHR2D_EC_WIDE : 0u;
    return c;
}

static int image_readable(const uint32_t *r, const uint32_t *hd, size_t hd_words);
static int layer_direct(const uint32_t *r);

uint32_t khdays_r2d_element_causes(const uint32_t *desc, const uint32_t *hd, size_t hd_words)
{
    const uint32_t count = desc[KD_ELEMENTS];
    uint32_t c = 0u, direct_layers = 0u, sprite_prio = 0u, e;
    if (count > KHR2D_MAX_ELEMENTS) {
        return 0u;
    }
    for (e = 0u; e < count; ++e) {
        const uint32_t *r = record(desc, e);
        ElPlace pl;
        const int cls = element_class(desc, r, &pl, &c);
        if (cls != EL_DRAW) {
            continue;
        }
        if ((r[KE_SLOT] & KES_SPRITES) != 0u) {
            c |= (r[KE_SLOT] & KES_NUMBER_MASK) < sprite_prio ? 1u << KHR2D_XC_ORDER : 0u;
            sprite_prio = (r[KE_SLOT] & KES_NUMBER_MASK) > sprite_prio ? r[KE_SLOT] & KES_NUMBER_MASK : sprite_prio;
        }
        if (layer_direct(r)) {
            direct_layers |= 1u << (r[KE_SLOT] & KES_NUMBER_MASK);
        }
        c |= image_readable(r, hd, hd_words) ? 0u : 1u << KHR2D_XC_BC;
    }
    c |= direct_layers != 0u && (desc[KD_FLAGS] & KDF_BG0_IS_3D) != 0u ? 1u << KHR2D_XC_DIRECT3D : 0u;
    c |= (direct_layers & (direct_layers - 1u)) != 0u ? 1u << KHR2D_XC_DIRECT2 : 0u;
    return c;
}

static uint32_t rd32(const uint8_t *p)
{
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}

/* the memory read the compose does: kd_bg16 / kd_obj16 (masked, even), after the up-front size check */
static uint32_t rd16(const uint8_t *mem, uint32_t at, uint32_t mask)
{
    const uint32_t a = at & mask & ~1u;
    return (uint32_t)mem[a] | ((uint32_t)mem[a + 1u] << 8);
}

static int emit(KhR2dInstance *out, uint32_t cap, uint32_t *n, int32_t sx, int32_t sy, uint32_t at, uint32_t flags)
{
    KhR2dInstance *q;
    if (*n >= cap) {
        return 0;
    }
    q = &out[*n];
    q->sx = (uint32_t)(sx + (int32_t)KHR2D_BIAS);
    q->sy = (uint32_t)(sy + (int32_t)KHR2D_BIAS);
    q->at = at;
    q->flags = flags;
    ++*n;
    return 1;
}

static int pow2_in(uint32_t v, uint32_t lo, uint32_t hi)
{
    return v >= lo && v <= hi && (v & (v - 1u)) == 0u;
}

/* What the compose's kd_element_texel makes of one element record, for this frame. */

static const uint32_t *record(const uint32_t *desc, uint32_t e)
{
    return desc + KHDAYS_DESC_WORDS + KHR2D_EL_AT + e * KE_WORDS;
}

/* EL_SKIP: it draws nothing here (its layer / the sprites are off, a one-screen picture in the split form, no texels);
 * EL_DRAW: its box and `k' texels a DS pixel are the compose's own (whole DS pixels, whole texels a pixel: every place
 * of a DS pixel reads the same texel, which a BLOCKY image of k-sized blocks promises for k > 1); EL_SEMI: a sprites'
 * element the DS blends; EL_NOMATCH: anything the raster cannot make byte for byte -- a fractional place or a direct colour cut to 5 bits.
 * EL_DRAW's k is the texels a DS pixel, or 0: the image is read at each output place (nearest, kd_element_texel's float algebra). */
static int element_class(const uint32_t *desc, const uint32_t *r, ElPlace *pl, uint32_t *why)
{
    const uint32_t flags = desc[KD_FLAGS], slot = r[KE_SLOT], iw = r[KE_IW], ih = r[KE_IH];
    const int sprites = (slot & KES_SPRITES) != 0u;
    float v[4];
    uint32_t i;
    if ((slot & KES_PICTURE) != 0u) {
        return EL_SKIP;
    }
    if (sprites ? (flags & KDF_OBJ_ON) == 0u : (flags & (1u << (KDF_BG_ON_SHIFT + (slot & KES_NUMBER_MASK)))) == 0u) {
        return EL_SKIP;
    }
    if (iw == 0u || ih == 0u) {
        return EL_SKIP;
    }
    pl->semi = sprites && ((slot >> KES_SEMI_SHIFT) & 1u) != 0u;
    if ((slot & KES_DIRECT) != 0u && (flags & KDF_FINE) == 0u) {
        if (why != NULL) {
            *why |= 1u << KHR2D_XC_NOFINE; /* a direct colour is cut to 5 bits there */
        }
        return EL_NOMATCH;
    }
    for (i = 0u; i < 4u; ++i) {
        memcpy(&v[i], &r[KE_X + i], 4);
        if (!(v[i] > -16384.0f && v[i] < 16384.0f) || v[i] != (float)(int)v[i]) {
            if (why != NULL) {
                *why |= 1u << KHR2D_XC_FRACTION;
            }
            return EL_NOMATCH;
        }
    }
    if (v[2] < 1.0f || v[3] < 1.0f) {
        if (why != NULL) {
            *why |= 1u << KHR2D_XC_FRACTION;
        }
        return EL_NOMATCH;
    }
    pl->x = (int32_t)v[0];
    pl->y = (int32_t)v[1];
    pl->w = (uint32_t)v[2];
    pl->h = (uint32_t)v[3];
    if (iw % pl->w == 0u && ih % pl->h == 0u && iw / pl->w == ih / pl->h && iw / pl->w <= 255u &&
        (iw == pl->w || (slot & KES_BLOCKY) != 0u)
#ifdef R2D_SABOTAGE_FINER /* the sabotage: every image drawn as a whole-pixel one (k texels a DS pixel), the nearest-per-place read lost */
        || 1
#endif
    ) {
        pl->k = iw / pl->w ? iw / pl->w : 1u;
        return EL_DRAW;
    }
    /* any other image is sampled by the compose per output place (kd_element_texel's nearest read at a non-integer ratio, or
     * magnified): k = 0 says "the place decides" (shade_element's general read, which needs the output place) */
    pl->k = 0u;
    return EL_DRAW;
}

/* a direct image in a LAYER's slot: its alpha blends over the layer's own colour and shows what is under it (the fold in
 * khdays_r2d_dot) */
static int layer_direct(const uint32_t *r)
{
    return (r[KE_SLOT] & KES_DIRECT) != 0u && (r[KE_SLOT] & KES_SPRITES) == 0u;
}

/* an element's texel at `slot' (its entry's first slot + the texel's index): the compose's nx_texel
 * (gen-switch-compute.py's word form). Format 0 (bits 28-31) is the word itself; hd_rgb16's format 1 two RGB565
 * halves a word from slot / 2, expanded (c << 3) | (c >> 2) a channel, opaque. */
/* a word of the description or the HD buffer, 0 past `words' (params[21] / [22]): uam drops the SSBO bounds check
 * (fincs-edit in its nv50_ir_lowering_nvc0.cpp), so on the Switch a read past a buffer is a GPU page fault, not the
 * 0 a robust PC driver gives -- the fragment's desc_word / hd_word, read for read */
static uint32_t word_in(const uint32_t *mem, uint32_t i, uint32_t words)
{
#ifdef R2D_SABOTAGE_UNBOUNDED /* the sabotage: the read trusted as it is */
    (void)words;
    return mem[i];
#else
    return i < words ? mem[i] : 0u;
#endif
}

static uint32_t hd_texel(const uint32_t *hd, uint32_t slot, uint32_t words)
{
    uint32_t h, r, g, b;
    if ((slot >> 28) == 0u) {
        return word_in(hd, slot, words);
    }
    h = (word_in(hd, (slot & 0x0fffffffu) >> 1, words) >> ((slot & 1u) << 4)) & 0xffffu;
    r = (h >> 11) & 31u;
    g = (h >> 5) & 63u;
    b = h & 31u;
#ifdef R2D_SABOTAGE_RGB16 /* the sabotage: the 565 channels widened without their low bits */
    return (r << 3) | ((g << 2) << 8) | ((b << 3) << 16) | 0xff000000u;
#endif
    return ((r << 3) | (r >> 2)) | (((g << 2) | (g >> 4)) << 8) | (((b << 3) | (b >> 2)) << 16) | 0xff000000u;
}

/* an element's texels must all be inside the HD buffer in a format hd_texel reads: the fragment trusts the entry, so a
 * BC image (formats 2 / 3: hd_deko3d.c's write_entry; nx_texel cannot read it either) or one past the buffer's end
 * reads far outside it -- a GPU page fault, not a wrong colour (the Moogle shop's, when format 1 was read raw too) */
static int image_readable(const uint32_t *r, const uint32_t *hd, size_t hd_words)
{
    const uint64_t at = (uint64_t)r[KE_IMAGE] * 4u, n = (uint64_t)r[KE_IW] * r[KE_IH];
    uint64_t first;
#ifdef R2D_SABOTAGE_PACKED /* the sabotage: the HD entry trusted as it is */
    return 1;
#endif
    if (hd == NULL || at + 3u >= hd_words || n == 0u) {
        return 0;
    }
    first = hd[at];
    if ((first >> 28) == 0u) {
        return first + n <= hd_words;
    }
    first &= 0x0fffffffu;
    return (hd[at] >> 28) == 1u && first + n <= 0x10000000u && (first + n - 1u) >> 1 < hd_words;
}

/* A replaced tile's sheet (a map word: bits 20-31 the picture + 1, 0-19 the tile): every texel the sampler can ask for, the smaller
 * copies after it included (info bit 3), inside the HD buffer in a format hd_texel reads. `seen' remembers the answer a sheet. */
#define KHR2D_SHEETS 4096u
static int sheet_readable(uint32_t entry, const uint32_t *hd, size_t hd_words, uint8_t *seen)
{
    const uint32_t id = (entry >> 20) - 1u;
    uint64_t n = 0u, first;
    uint32_t w, h, info, side;
    if (hd == NULL || id >= KHR2D_SHEETS || (size_t)id * 4u + 3u >= hd_words) {
        return 0;
    }
    if (seen[id] != 0u) {
        return seen[id] == 1u;
    }
    seen[id] = 2u;
    first = hd[id * 4u];
    w = hd[id * 4u + 1u];
    h = hd[id * 4u + 2u];
    info = hd[id * 4u + 3u];
    if (w == 0u || h == 0u || w > 16384u || h > 16384u || ((info >> 8) & 0xffu) > KHR2D_HD_MAX_SCALE) {
        return 0;
    }
    n = (uint64_t)w * h;
    if ((info & 8u) != 0u) {
        for (side = 8u * ((info >> 8) & 0xffu); side != 0u && (side & 1u) == 0u; side >>= 1) {
            w = w > 1u ? w >> 1 : 1u;
            h = h > 1u ? h >> 1 : 1u;
            n += (uint64_t)w * h;
        }
    }
    if ((first >> 28) == 0u) {
        seen[id] = first + n <= hd_words ? 1u : 2u;
    } else {
        first &= 0x0fffffffu;
        seen[id] = (hd[id * 4u] >> 28) == 1u && first + n <= 0x10000000u && (first + n - 1u) >> 1 < hd_words ? 1u : 2u;
    }
    return seen[id] == 1u;
}

/* Tiles with no texel that shows make no quad (the field's frame: 2,091 of its 2,162 replaced tiles). Looked at once a frame each: most
 * of a screen's empty cells name the same one. `key' is never 0. */
#define BLANK_SLOTS 1024u
typedef struct Blanks {
    uint32_t key[BLANK_SLOTS];
    uint8_t blank[BLANK_SLOTS];
} Blanks;

/* a replaced tile whose sheet sheet_readable passed: clear in its picture and in every smaller copy the sampler can take (it never reads
 * past the tile's own side); an index or a packed tile only when nothing at all is there */
static int hd_blank(uint32_t entry, const uint32_t *hd, Blanks *seen)
{
    const uint32_t slot = (entry * 2654435761u) >> 22, id = (entry >> 20) - 1u, tile = entry & 0xfffffu;
    const uint32_t info = hd[id * 4u + 3u], scale = (info >> 8) & 0xffu, columns = info >> 16;
    uint32_t first = hd[id * 4u], width = hd[id * 4u + 1u], height = hd[id * 4u + 2u], side = 8u * scale, x, y, any = 0u;
#ifdef R2D_SABOTAGE_G9BLANK /* the sabotage: a tile clear in its first row taken for an empty one */
    const uint32_t rows = 1u;
#else
    const uint32_t rows = 0xffffffffu;
#endif
    if (seen->key[slot] == entry) {
        return seen->blank[slot];
    }
    if ((info & 4u) == 0u && columns != 0u && scale != 0u) {
        const uint32_t cx = tile % columns, cy = tile / columns;
        if ((first >> 28) != 0u) { /* packed: no alpha, every texel shows (past the picture too: not worth a look) */
            any = 1u;
        }
        while (any == 0u) {
            const uint32_t show = (info & 1u) != 0u ? 0xffu : 0xff000000u;
            for (y = cy * side; y < (cy + 1u) * side && y < height && y - cy * side < rows && any == 0u; ++y) {
                for (x = cx * side; x < (cx + 1u) * side && x < width; ++x) {
                    any |= hd[first + y * width + x] & show;
                }
            }
            if ((info & 8u) == 0u || (side & 1u) != 0u) {
                break;
            }
            first += width * height;
            width = width > 1u ? width >> 1 : 1u;
            height = height > 1u ? height >> 1 : 1u;
            side >>= 1;
        }
    }
    seen->key[slot] = entry;
    seen->blank[slot] = any == 0u;
    return any == 0u;
}

/* a DS tile (at `at' of the memory, `bytes' 32 or 64) all index 0 */
static int tile_blank(uint32_t at, uint32_t bytes, const uint8_t *mem, uint32_t mask, Blanks *seen)
{
    const uint32_t key = (at << 1) | (bytes >> 6) | 0x80000000u, slot = (key * 2654435761u) >> 22;
    uint32_t any = 0u, i;
    if (seen->key[slot] == key) {
        return seen->blank[slot];
    }
#ifdef R2D_SABOTAGE_TILEBLANK /* the sabotage: a tile empty in its first half taken for an empty one */
    bytes /= 2u;
#endif
    for (i = 0u; i < bytes && any == 0u; i += 4u) {
        any = rd32(mem + ((at + i) & mask));
    }
    seen->key[slot] = key;
    seen->blank[slot] = any == 0u;
    return any == 0u;
}

/* the tile offset (a multiple of 8) of a box's first piece that touches the screen */
static uint32_t first_piece(int32_t origin)
{
    return origin > -8 ? 0u : ((uint32_t)(-origin - 8) / 8u + 1u) * 8u;
}

static uint32_t empty_sums;
void khdays_r2d_set_empty(uint32_t sums_at) { empty_sums = sums_at; }

/* The bits of an element's image that show (hd_empty.h's KHDAYS_EMPTY_BLOCKS: one an 8x8 texel block), copied once an element: the HD
 * buffer is slow to read. 0 when the picture has none (changing, packed, a tile sheet), or one that is not of this size. */
#define EMPTY_BITS 2048u /* words: pictures to 2048 x 2048 */
typedef struct Shows {
    uint32_t bits[EMPTY_BITS], bw, iw, ih;
} Shows;
static int image_shows(const uint32_t *r, const uint32_t *hd, size_t hd_words, Shows *s)
{
    const uint32_t id = r[KE_IMAGE], iw = r[KE_IW], ih = r[KE_IH];
    const uint64_t blocks = (uint64_t)((iw + 7u) / 8u) * ((ih + 7u) / 8u), per = (blocks + 31u) / 32u;
    uint32_t at;
    if (empty_sums == 0u || hd == NULL || (uint64_t)empty_sums + id >= hd_words || per == 0u || per > EMPTY_BITS || hd[id * 4u + 1u] != iw ||
        hd[id * 4u + 2u] != ih || (hd[id * 4u] >> 28) != 0u) {
        return 0;
    }
    at = hd[empty_sums + id];
    if (at == 0u || (uint64_t)at + 1u + 2u * per > hd_words || hd[at] != ((KHDAYS_EMPTY_BLOCKS << 28) | (uint32_t)per)) {
        return 0;
    }
    memcpy(s->bits, hd + at + 1u + ((r[KE_SLOT] & KES_DIRECT) != 0u ? 0u : (uint32_t)per), (size_t)per * 4u);
    s->bw = (iw + 7u) / 8u;
    s->iw = iw;
    s->ih = ih;
    return 1;
}

/* whether any texel the piece at (rx, ry) of the box can read shows */
static int piece_shows(const Shows *s, const ElPlace *pl, uint32_t rx, uint32_t ry)
{
    uint32_t x0, x1, y0, y1, x, y;
    if (pl->k != 0u) { /* every k-th texel */
        x0 = rx * pl->k;
        x1 = (rx + 8u) * pl->k;
        y0 = ry * pl->k;
        y1 = (ry + 8u) * pl->k;
    } else { /* read at the output place, in floats: two DS pixels to spare on every side */
        x0 = (uint32_t)((uint64_t)(rx > 2u ? rx - 2u : 0u) * s->iw / pl->w);
        x1 = (uint32_t)((uint64_t)(rx + 10u) * s->iw / pl->w) + 1u;
        y0 = (uint32_t)((uint64_t)(ry > 2u ? ry - 2u : 0u) * s->ih / pl->h);
        y1 = (uint32_t)((uint64_t)(ry + 10u) * s->ih / pl->h) + 1u;
    }
    x1 = x1 < s->iw ? x1 : s->iw;
    y1 = y1 < s->ih ? y1 : s->ih;
#ifdef R2D_SABOTAGE_G9PIECE /* the sabotage: only the piece's first block looked at */
    x1 = x0 + 1u < x1 ? x0 + 1u : x1;
    y1 = y0 + 1u < y1 ? y0 + 1u : y1;
#endif
    for (y = y0 / 8u; y * 8u < y1; ++y) {
        for (x = x0 / 8u; x * 8u < x1; ++x) {
            const uint32_t bit = y * s->bw + x;
            if (((s->bits[bit >> 5] >> (bit & 31u)) & 1u) != 0u) {
                return 1;
            }
        }
    }
    return 0;
}

/* element e's pieces: one quad an 8x8 of its box that touches the 256x192 screen */
static int emit_element(const uint32_t *hd, size_t hd_words, const uint32_t *desc, uint32_t e, const ElPlace *pl, uint32_t layer, KhR2dInstance *out,
                        uint32_t cap, uint32_t *n)
{
    const uint32_t slot = record(desc, e)[KE_SLOT];
    const uint32_t ext = (desc[KD_LAYERS + (layer & 3u) * KD_LAYER_WORDS + KDL_KIND] >> KDL_EXT_SLOT_SHIFT) & 7u;
    uint32_t f = (KHR2D_PM_ELEMENT << KHR2D_PM_SHIFT) | (layer << KHR2D_LAYER_SHIFT) | (e << KHR2D_EL_INDEX_SHIFT) |
                 (pl->k << KHR2D_EL_K_SHIFT);
    Shows shows;
    const int known = image_shows(record(desc, e), hd, hd_words, &shows);
    uint32_t rx, ry;
    if ((slot & KES_SPRITES) != 0u) {
        f |= KHR2D_F_OBJ;
    } else {
        f |= ext << KHR2D_EL_EXT_SHIFT;
    }
    for (ry = first_piece(pl->y); ry < pl->h && pl->y + (int32_t)ry < 192; ry += 8u) {
        for (rx = first_piece(pl->x); rx < pl->w && pl->x + (int32_t)rx < 256; rx += 8u) {
            if (known && !piece_shows(&shows, pl, rx, ry)) {
                continue;
            }
            if (!emit(out, cap, n, pl->x + (int32_t)rx, pl->y + (int32_t)ry, rx | (ry << 16), f)) {
                return 0;
            }
        }
    }
    return 1;
}

/* a slot's elements, the topmost (the first record) last: a layer's, or the sprites' of one priority */
static int emit_slot(const uint32_t *hd, size_t hd_words, const uint32_t *desc, uint32_t count, int sprites, uint32_t number, KhR2dInstance *out, uint32_t cap,
                     uint32_t *n)
{
    uint32_t e;
    for (e = count; e-- > 0u;) {
        const uint32_t *r = record(desc, e);
        ElPlace pl;
        if (((r[KE_SLOT] & KES_SPRITES) != 0u) != (sprites != 0) || (r[KE_SLOT] & KES_NUMBER_MASK) != number ||
            element_class(desc, r, &pl, NULL) != EL_DRAW) {
            continue;
        }
        if (!emit_element(hd, hd_words, desc, e, &pl, sprites ? 4u : number, out, cap, n)) {
            return 0;
        }
    }
    return 1;
}

/* the parts the elements stand for (KD_LEFT_OUT): a text layer's map cell, a sprite. Cells past the bits the port
 * writes are never read: the caller refuses the frame. */
static uint32_t left_at(const uint32_t *desc, uint32_t count)
{
    return KHDAYS_DESC_WORDS + KHR2D_EL_AT + count * KE_WORDS;
}

static int left_cell(const uint32_t *desc, uint32_t count, uint32_t c)
{
#ifdef R2D_SABOTAGE_LEFTOUT /* the sabotage: nothing left out */
    return 0;
#else
    return desc[KD_LEFT_OUT] != 0u && ((desc[left_at(desc, count) + (c >> 5)] >> (c & 31u)) & 1u) != 0u;
#endif
}

static int left_obj(const uint32_t *desc, uint32_t count, uint32_t i)
{
#ifdef R2D_SABOTAGE_LEFTOUT
    return 0;
#else
    return desc[KD_LEFT_OUT] != 0u &&
           ((desc[left_at(desc, count) + KE_LEFT_CELL_WORDS + (i >> 5)] >> (i & 31u)) & 1u) != 0u;
#endif
}

uint32_t khdays_r2d_blockers(const uint32_t *desc, int l3d_ok, const uint32_t *hd, size_t hd_words)
{
    const uint32_t flags = desc[KD_FLAGS], count = desc[KD_ELEMENTS] <= KHR2D_MAX_ELEMENTS ? desc[KD_ELEMENTS] : 0u;
    uint32_t c = khdays_r2d_engine_causes3d(desc, l3d_ok & KHR2D_3D_WORDS) != 0u ? 1u << KHR2D_FB_ENGINE : 0u, i, prio = 0u;
    for (i = (flags & KDF_BG0_IS_3D) != 0u ? 1u : 0u; i < 4u; ++i) {
        const uint32_t base = KD_LAYERS + i * KD_LAYER_WORDS, kind = desc[base + KDL_KIND];
        if ((flags & (1u << (KDF_BG_ON_SHIFT + i))) != 0u && (kind & 0xffu) != KDK_NONE &&
            ((kind & 0xffu) != KDK_TEXT || (kind & KDL_MOSAIC) != 0u || !pow2_in(desc[base + KDL_WIDTH], 8u, 1024u) ||
             !pow2_in(desc[base + KDL_HEIGHT], 8u, 1024u))) {
            c |= 1u << KHR2D_FB_LAYER;
        }
    }
    for (i = 0u; i < 128u && (flags & KDF_OBJ_ON) != 0u; ++i) {
        const uint32_t sb = KD_SPRITES + i * KD_SPRITE_WORDS, size = desc[sb + KDS_SIZE], box = desc[sb + KDS_BOX];
        const uint32_t w = size & 0xffu, h = (size >> 8) & 0xffu;
        if ((size & KDS_SHOWN) != 0u && !left_obj(desc, count, i) &&
            (((size >> KDS_MODE_SHIFT) & 3u) != 0u || (size & KDS_AFFINE) != 0u || w < 8u || w > 64u || h < 8u || h > 64u ||
             (w & 7u) != 0u || (h & 7u) != 0u || ((box >> 8) & 0xffu) != w || ((box >> 16) & 0xffu) != h)) {
            c |= 1u << KHR2D_FB_SPRITE;
        }
    }
    for (i = 0u; i < count; ++i) {
        const uint32_t *r = record(desc, i);
        ElPlace pl;
        const int cls = element_class(desc, r, &pl, NULL);
        const int sprites = (r[KE_SLOT] & KES_SPRITES) != 0u;
        c |= cls == EL_NOMATCH || (cls == EL_DRAW && sprites && (r[KE_SLOT] & KES_NUMBER_MASK) < prio) ? 1u << KHR2D_FB_ELEMENTS : 0u;
        prio = cls == EL_DRAW && sprites && (r[KE_SLOT] & KES_NUMBER_MASK) > prio ? r[KE_SLOT] & KES_NUMBER_MASK : prio;
        c |= cls == EL_DRAW && !image_readable(r, hd, hd_words) ? 1u << KHR2D_FB_HD : 0u;
    }
    return c;
}

int khdays_r2d_build(const uint32_t *desc, const uint8_t *bg, size_t bg_bytes, const uint8_t *obj, size_t obj_bytes,
                     const uint32_t *hd, size_t hd_words, KhR2dInstance *out, uint32_t cap, uint32_t params[KHR2D_PARAM_WORDS])
{
    return khdays_r2d_build3d(desc, bg, bg_bytes, obj, obj_bytes, hd, hd_words, 0, out, cap, params);
}

int khdays_r2d_build3d(const uint32_t *desc, const uint8_t *bg, size_t bg_bytes, const uint8_t *obj, size_t obj_bytes,
                       const uint32_t *hd, size_t hd_words, int l3d_ok, KhR2dInstance *out, uint32_t cap,
                       uint32_t params[KHR2D_PARAM_WORDS])
{
    const uint32_t flags = desc[KD_FLAGS];
    const int engine_b = (flags & KDF_ENGINE_B) != 0u;
    const uint32_t bgmask = engine_b ? 0x1ffffu : 0x7ffffu, objmask = engine_b ? 0x1ffffu : 0x3ffffu;
    const uint32_t hd_bg = engine_b ? 0x8000u : 0x20000u, hd_obj = engine_b ? 0x8000u : 0x10000u;
    const uint32_t count = desc[KD_ELEMENTS];
    uint32_t n = 0u, mode_scan, e, sprite_prio = 0u, unplain = 0u, direct_layers = 0u;
    int blend_walk = 0, is3d_on;
    uint32_t order[4], prio_of[4], shown = 0u, tiles = 0u;
    int p, i;

    const uint32_t *const hd_all = hd; /* the HD buffer (the map's word is `hd' in the layers' loop) */
    int marker = 0, behind;
    const int blend3d = (l3d_ok & (KHR2D_3D_WORDS | KHR2D_3D_BLEND)) == (KHR2D_3D_WORDS | KHR2D_3D_BLEND);
    const int gather_ok = (l3d_ok & KHR2D_GATHER) != 0 &&
                          ((flags & KDF_BG0_IS_3D) == 0u || (l3d_ok & KHR2D_3D_WORDS) != 0);
    int gather = 0, gather_all = 0;
    Blanks blank_hd, blank_bg, blank_obj;
    uint8_t sheet[KHR2D_SHEETS]; /* the replaced tiles' sheets looked at: 0 not yet, 1 readable, 2 not */
    l3d_ok &= KHR2D_3D_WORDS;
    memset(sheet, 0, sizeof(sheet));
    memset(&blank_hd, 0, sizeof(blank_hd));
    memset(&blank_bg, 0, sizeof(blank_bg));
    memset(&blank_obj, 0, sizeof(blank_obj));
    is3d_on = (flags & KDF_BG0_IS_3D) != 0u && (flags & (1u << KDF_BG_ON_SHIFT)) != 0u;
    if (khdays_r2d_engine_causes3d(desc, l3d_ok) != 0u) {
        return FAIL(KHR2D_FB_ENGINE);
    }
    if (l3d_ok && cause_3d(desc, 1, &behind) == 0u && behind != 0) {
        marker = (flags & KDF_BG0_IS_3D) != 0u && (flags & (1u << KDF_BG_ON_SHIFT)) != 0u;
    }
#ifdef R2D_SABOTAGE_3DMARK /* the sabotage: the 3D's marker not drawn (what is behind the 3D shows as if the 3D were not there) */
    marker = 0;
#endif
    if (count > KHR2D_MAX_ELEMENTS) {
        return FAIL(KHR2D_FB_BOUNDS);
    }
    /* brighten / darken are per-pixel (the shader's lift, kd_brighten / kd_darken's arithmetic, EVY past 16 included: the
     * compose's own carry between channels); a BLEND (effect 1) and a semi-transparent sprites' element need the pixel under
     * them, which the walk has (blend_tail: the next thing that shows -- the 3D too, STEP 8 -- else the backdrop), without direct
     * images in a layer's slot (their fold mixes with the layer's own colour: not combined with it). */
    blend_walk = (((desc[KD_BLEND] >> 16) & 3u) == 1u) ? 1 : 0;
    /* every read below is inside these sizes: the masks bound the memories, the HD maps sit at hd_bg / hd_obj words */
    if (bg_bytes < (size_t)bgmask + 1u || obj_bytes < (size_t)objmask + 1u ||
        bg_bytes < ((size_t)hd_bg + (bgmask >> 5) + 1u) * 4u || obj_bytes < ((size_t)hd_obj + (objmask >> 5) + 1u) * 4u) {
        return FAIL(KHR2D_FB_BOUNDS);
    }
    /* the layers: shown ones in kd_compose's order, which is priority then layer number; the draw takes them reversed */
    for (i = 0; i < 4; ++i) {
        const uint32_t kind = desc[KD_LAYERS + (uint32_t)i * KD_LAYER_WORDS + KDL_KIND];
        if ((flags & (1u << (KDF_BG_ON_SHIFT + (uint32_t)i))) == 0u) {
            continue;
        }
        /* a layer of no kind draws no tiles, but an element still takes its slot */
        if (i == 0 && (flags & KDF_BG0_IS_3D) != 0u) {
            /* the 3D (engine_causes passed it: nothing behind, no element in its slot): no tiles, the picture leaves it out */
        } else if ((kind & 0xffu) != KDK_NONE) {
            if ((kind & 0xffu) != KDK_TEXT || (kind & KDL_MOSAIC) != 0u) {
                return FAIL(KHR2D_FB_LAYER);
            }
            if (!pow2_in(desc[KD_LAYERS + (uint32_t)i * KD_LAYER_WORDS + KDL_WIDTH], 8u, 1024u) ||
                !pow2_in(desc[KD_LAYERS + (uint32_t)i * KD_LAYER_WORDS + KDL_HEIGHT], 8u, 1024u)) {
                return FAIL(KHR2D_FB_LAYER);
            }
            tiles |= 1u << i;
        }
        order[shown] = (uint32_t)i;
        prio_of[shown] = (kind >> 8) & 3u;
        ++shown;
    }
    /* the sprites: every shown one must be a plain one, wherever it is (a mode-1 sprite blends, a mode-2 one is the
     * window): checked before anything is drawn */
    if ((flags & KDF_OBJ_ON) != 0u) {
        for (mode_scan = 0u; mode_scan < 128u; ++mode_scan) {
            const uint32_t sb = KD_SPRITES + mode_scan * KD_SPRITE_WORDS, size = desc[sb + KDS_SIZE];
            const uint32_t w = size & 0xffu, h = (size >> 8) & 0xffu, box = desc[sb + KDS_BOX];
            if ((size & KDS_SHOWN) == 0u || left_obj(desc, count, mode_scan)) {
                continue;
            }
            if (((size >> KDS_MODE_SHIFT) & 3u) != 0u || (size & KDS_AFFINE) != 0u || w < 8u || w > 64u || h < 8u ||
                h > 64u || (w & 7u) != 0u || (h & 7u) != 0u || ((box >> 8) & 0xffu) != w || ((box >> 16) & 0xffu) != h) {
                return FAIL(KHR2D_FB_SPRITE);
            }
        }
    }
    /* the elements: every one the frame can show must be one the raster makes exactly; the sprites' slots keep the
     * compose's own pick (the FIRST record that shows wins whatever its priority), which only equals the priority order
     * when the records are in it */
    for (e = 0u; e < count; ++e) {
        const uint32_t *r = record(desc, e);
        ElPlace pl;
        const int cls = element_class(desc, r, &pl, NULL);
#ifndef R2D_SABOTAGE_SEMI /* the sabotage: a semi-transparent element drawn as an opaque one */
        blend_walk |= cls == EL_DRAW && pl.semi;
#endif
        if (cls == EL_NOMATCH) {
            return FAIL(KHR2D_FB_ELEMENTS);
        }
        if (cls == EL_DRAW && (r[KE_SLOT] & KES_SPRITES) != 0u) {
            if ((r[KE_SLOT] & KES_NUMBER_MASK) < sprite_prio) {
                return FAIL(KHR2D_FB_ELEMENTS);
            }
            sprite_prio = r[KE_SLOT] & KES_NUMBER_MASK;
        }
        if (cls == EL_DRAW && layer_direct(r)) {
            direct_layers |= 1u << (r[KE_SLOT] & KES_NUMBER_MASK);
        }
        unplain |= cls == EL_DRAW && !image_readable(r, hd, hd_words);
    }
    /* direct images in a layer's slot: kd_pixel lets the FIRST layer (lowest number) that lets what is under it show do so; one
     * layer's fold is exact, two layers' would need each one's colour at the dot. And not over the 3D, whose alpha it would mix with. */
#ifdef R2D_SABOTAGE_DIRECT2 /* the sabotage: direct images in two layers' slots taken */
    if (direct_layers != 0u && (flags & KDF_BG0_IS_3D) != 0u) {
#elif defined(R2D_SABOTAGE_DIRECT3D) /* the sabotage: direct images over the 3D taken */
    if ((direct_layers & (direct_layers - 1u)) != 0u) {
#else
    if (direct_layers != 0u && ((flags & KDF_BG0_IS_3D) != 0u || (direct_layers & (direct_layers - 1u)) != 0u)) {
#endif
        if (!gather_ok) {
            return FAIL(KHR2D_FB_ELEMENTS);
        }
        gather = 1;
    }
    if (blend_walk != 0 && ((is3d_on && !blend3d) || direct_layers != 0u)) {
        if (!gather_ok) {
            return FAIL(KHR2D_FB_EFFECT);
        }
        gather = 1;
        gather_all = is3d_on && !blend3d;
    }
#ifndef R2D_SABOTAGE_B3MARK /* the sabotage: the 3D left out of the walk (the blend takes what is behind it, or the backdrop) */
    if (blend_walk != 0 && is3d_on) {
        marker = 1; /* STEP 8: the 3D can be the second thing of any blend, with nothing behind it too: it needs its place */
    }
#endif
    if (unplain != 0u) { /* after the loop: an elements / effect refusal keeps its own reason */
        return FAIL(KHR2D_FB_HD);
    }
#ifdef R2D_SABOTAGE_ELORDER /* the sabotage: every element drawn first, under the layers and sprites */
    for (p = 0; p < 8; ++p) {
        if (!emit_slot(hd_all, hd_words, desc, count, p >= 4, (uint32_t)p & 3u, out, cap, &n)) {
            return FAIL(KHR2D_FB_BOUNDS);
        }
    }
#endif
    /* the quads, back to front: priority 3 down to 0; within one, the layers 3 down to 0 and then its sprites,
     * the highest OAM index first (the lowest wins a tie) */
#ifdef R2D_SABOTAGE_PRIORITY /* the sabotage: the priorities drawn the wrong way round */
    for (p = 0; p <= 3; ++p) {
#else
    for (p = 3; p >= 0; --p) {
#endif
        int k;
        for (k = 3; k >= 0; --k) {
            uint32_t s;
            for (s = 0u; s < shown; ++s) {
                const uint32_t b = order[s];
                if (b != (uint32_t)k || prio_of[s] != (uint32_t)p) {
                    continue;
                }
                if (marker && b == 0u) { /* the 3D layer's place in the order: a quad a cell, met by the dot's walk (khdays_r2d_dot) */
                    uint32_t cy, cx;
                    for (cy = 0u; cy < KHR2D_CELLS_Y; ++cy) {
                        for (cx = 0u; cx < KHR2D_CELLS_X; ++cx) {
                            if (!emit(out, cap, &n, (int32_t)(cx * 8u), (int32_t)(cy * 8u), 0u,
                                      (KHR2D_PM_ELEMENT << KHR2D_PM_SHIFT) | (KHR2D_EL_MARKER << KHR2D_EL_INDEX_SHIFT))) {
                                return FAIL(KHR2D_FB_BOUNDS);
                            }
                        }
                    }
                }
                if ((tiles & (1u << b)) != 0u) {
                    const uint32_t base = KD_LAYERS + b * KD_LAYER_WORDS, kind = desc[base + KDL_KIND];
                    const uint32_t w = desc[base + KDL_WIDTH], h = desc[base + KDL_HEIGHT];
                    const uint32_t hofs = desc[base + KDL_HOFS] & (w - 1u), vofs = desc[base + KDL_VOFS] & (h - 1u);
                    const uint32_t chars = desc[base + KDL_CHARS], map = desc[base + KDL_MAP];
                    const uint32_t c256 = (kind & KDL_256COLOURS) != 0u, slot = (kind >> KDL_EXT_SLOT_SHIFT) & 7u;
                    uint32_t i0, j0;
                    for (j0 = 0u; j0 < 25u; ++j0) {
                        for (i0 = 0u; i0 < 33u; ++i0) {
                            const int32_t sx = (int32_t)(i0 * 8u) - (int32_t)(hofs & 7u);
                            const int32_t sy = (int32_t)(j0 * 8u) - (int32_t)(vofs & 7u);
                            const uint32_t sxs = (((hofs >> 3) + i0) & (w / 8u - 1u)) * 8u;
                            const uint32_t sys = (((vofs >> 3) + j0) & (h / 8u - 1u)) * 8u;
                            uint32_t screen, entry, tile, at, f, hd;
                            const uint32_t *const hd_buf = hd_all;
                            if (sx >= 256 || sy >= 192) {
                                continue;
                            }
                            screen = map + (sys >> 8) * (w > 256u ? 2u : 1u) * 0x800u + ((sys >> 3) & 31u) * 64u;
                            entry = rd16(bg, screen + (sxs >> 8) * 0x800u + ((sxs >> 3) & 31u) * 2u, bgmask);
                            if (desc[KD_LEFT_OUT] != 0u) {
                                const uint32_t cell = b * KE_CELLS + (sys >> 3) * 64u + (sxs >> 3);
                                if ((cell >> 5) >= KE_LEFT_CELL_WORDS) {
                                    return FAIL(KHR2D_FB_BOUNDS); /* a bit the port never wrote */
                                }
                                if (left_cell(desc, count, cell)) {
                                    continue;
                                }
                            }
                            tile = entry & 0x3ffu;
                            at = (chars + tile * (c256 ? 64u : 32u)) & bgmask;
                            hd = rd32(bg + ((size_t)hd_bg + (at >> 5)) * 4u);
                            if (hd != 0u) {
                                if (!gather_ok || !sheet_readable(hd, hd_buf, hd_words, sheet)) {
                                    return FAIL(KHR2D_FB_HD);
                                }
                                if (hd_blank(hd, hd_buf, &blank_hd)) {
                                    continue;
                                }
                                gather = 1;
                                at |= KHR2D_AT_HD;
                            } else if (tile_blank(at, c256 ? 64u : 32u, bg, bgmask, &blank_bg)) {
                                continue;
                            }
                            f = (c256 ? KHR2D_F_256 : 0u) | ((entry & 0x400u) != 0u ? KHR2D_F_HFLIP : 0u) |
                                ((entry & 0x800u) != 0u ? KHR2D_F_VFLIP : 0u) | (b << KHR2D_LAYER_SHIFT);
                            if (c256 && slot != 0u) {
                                f |= (KHR2D_PM_BGEXT << KHR2D_PM_SHIFT) |
                                     (((slot - 1u) * 0x2000u + (entry >> 12) * 512u) << KHR2D_PARAM_SHIFT);
                            } else if (!c256) {
                                f |= (entry >> 12) * 16u << KHR2D_PARAM_SHIFT;
                            }
                            if (!emit(out, cap, &n, sx, sy, at, f)) {
                                return FAIL(KHR2D_FB_BOUNDS);
                            }
                        }
                    }
                }
#ifndef R2D_SABOTAGE_ELORDER
                if (!emit_slot(hd_all, hd_words, desc, count, 0, b, out, cap, &n)) {
                    return FAIL(KHR2D_FB_BOUNDS);
                }
#endif
            }
        }
        if ((flags & KDF_OBJ_ON) != 0u) {
            for (i = 127; i >= 0; --i) {
                const uint32_t sb = KD_SPRITES + (uint32_t)i * KD_SPRITE_WORDS, size = desc[sb + KDS_SIZE];
                const uint32_t tile_word = desc[sb + KDS_TILE], box = desc[sb + KDS_BOX];
                const uint32_t w = size & 0xffu, h = (size >> 8) & 0xffu, wt = w / 8u, ht = h / 8u;
                const uint32_t c256 = (size & KDS_256COLOURS) != 0u, tile = tile_word & 0x3ffu, pal = (tile_word >> 12) & 15u;
                const uint32_t o = desc[KD_OBJ], step = (o >> KDO_TILE_STEP_SHIFT) & 3u, y0 = box & 0xffu;
                const int64_t x0 = (int32_t)desc[sb + KDS_X];
                uint32_t tu, tv;
                if ((size & KDS_SHOWN) == 0u || (uint32_t)((size >> KDS_PRIO_SHIFT) & 3u) != (uint32_t)p ||
                    left_obj(desc, count, (uint32_t)i)) {
                    continue;
                }
                for (tv = 0u; tv < ht; ++tv) {
                    for (tu = 0u; tu < wt; ++tu) {
                        const int64_t sx = x0 + (int64_t)tu * 8;
                        const uint32_t yy = (y0 + tv * 8u) & 255u;
                        const uint32_t uu = (size & KDS_HFLIP) != 0u ? wt - 1u - tu : tu;
                        const uint32_t vv = (size & KDS_VFLIP) != 0u ? ht - 1u - tv : tv;
                        uint32_t addr, at, f;
                        int copy;
                        if (sx + 8 <= 0 || sx >= 256) {
                            continue;
                        }
                        if ((o & KDO_TILE_1D) != 0u) {
                            addr = tile * (32u << step) + (vv * wt + uu) * (c256 ? 64u : 32u);
                        } else if (c256) {
                            addr = (tile & ~1u) * 32u + vv * 1024u + uu * 64u;
                        } else {
                            addr = tile * 32u + vv * 1024u + uu * 32u;
                        }
                        at = addr & objmask;
                        {
                            const uint32_t entry = rd32(obj + ((size_t)hd_obj + (at >> 5)) * 4u);
                            if (entry != 0u) {
                                if (!gather_ok || !sheet_readable(entry, hd, hd_words, sheet)) {
                                    return FAIL(KHR2D_FB_HD);
                                }
                                if (hd_blank(entry, hd, &blank_hd)) {
                                    continue;
                                }
                                gather = 1;
                                at |= KHR2D_AT_HD;
                            } else if (tile_blank(at, c256 ? 64u : 32u, obj, objmask, &blank_obj)) {
                                continue;
                            }
                        }
                        at |= (uint32_t)p << KHR2D_AT_PRIO_SHIFT; /* what the gather's sprite is over */
                        f = KHR2D_F_OBJ | (c256 ? KHR2D_F_256 : 0u) | ((size & KDS_HFLIP) != 0u ? KHR2D_F_HFLIP : 0u) |
                            ((size & KDS_VFLIP) != 0u ? KHR2D_F_VFLIP : 0u) | (4u << KHR2D_LAYER_SHIFT);
                        if (c256 && (o & KDO_OBJ_EXT_PAL) != 0u) {
                            f |= (KHR2D_PM_OBJEXT << KHR2D_PM_SHIFT) | ((pal * 512u) << KHR2D_PARAM_SHIFT);
                        } else {
                            f |= (c256 ? 256u : 256u + pal * 16u) << KHR2D_PARAM_SHIFT;
                        }
                        /* a sprite's rows wrap at 256: a tile that straddles the end is drawn again above the screen */
                        for (copy = 0; copy < 2; ++copy) {
                            const int32_t sy = copy == 0 ? (int32_t)yy : (int32_t)yy - 256;
                            if (sy + 8 <= 0 || sy >= 192) {
                                continue;
                            }
                            if (!emit(out, cap, &n, (int32_t)sx, sy, at, f)) {
                                return FAIL(KHR2D_FB_BOUNDS);
                            }
                        }
                    }
                }
            }
#ifndef R2D_SABOTAGE_ELORDER
            if (!emit_slot(hd_all, hd_words, desc, count, 1, (uint32_t)p, out, cap, &n)) {
                return FAIL(KHR2D_FB_BOUNDS);
            }
#endif
        }
    }
    params[0] = bgmask;
    params[1] = objmask;
    params[2] = KHDAYS_DESC_WORDS;
#ifdef R2D_SABOTAGE_WINDOW /* the sabotage: the windows ignored */
    params[3] = 0u;
#else
    params[3] = (flags >> KDF_WIN_ON_SHIFT) & 7u;
#endif
    params[4] = desc[KD_WININ];
    params[5] = desc[KD_WINOUT];
    params[6] = desc[KD_WIN0X];
    params[7] = desc[KD_WIN1X];
    for (i = 0; i < 12; ++i) {
        params[8 + i] = desc[KD_WINY + (uint32_t)i];
    }
    /* the brightness effect (0 when there is none): first targets, the effect, EVY, and which arithmetic (KDF_FINE) */
    params[20] = 0u;
    /* the fragment's read bounds: the description up to its element records' end, the HD buffer whole */
    params[21] = left_at(desc, count);
    params[22] = hd != NULL ? (uint32_t)(hd_words < 0xffffffffu ? hd_words : 0xffffffffu) : 0u;
    params[23] = desc[KD_BLEND]; /* the 3D's marker, and the blend of blend_tail */
#ifndef R2D_SABOTAGE_BRIGHT /* the sabotage: brighten / darken ignored */
    if (((desc[KD_BLEND] >> 16) & 3u) >= 2u) {
        params[20] = (desc[KD_BLEND] & 0x3fu) | (((desc[KD_BLEND] >> 16) & 3u) << 8) | (((desc[KD_COEF] >> 16) & 31u) << 16) |
                     ((flags & KDF_FINE) != 0u ? 1u << 24 : 0u);
    }
#endif
    if (blend_walk != 0) { /* the two-thing walk (blend_tail): bit 25, and the arithmetic's bit 24 (the blend's own, effect or not) */
        params[20] |= R2D_PARAM_WALK | ((flags & KDF_FINE) != 0u ? 1u << 24 : 0u);
    }
    if (gather != 0) { /* STEP 9: the gather's frame (its shader), and the arithmetic's bit 24 */
        params[20] |= KHR2D_PARAM_GATHER | (gather_all ? KHR2D_PARAM_ALL : 0u) | ((flags & KDF_FINE) != 0u ? 1u << 24 : 0u);
    }
    return (int)n;
}

/* kd_window_x / kd_window_y / kd_mask's window part (compose.h), on the params page */
static uint32_t win_x(uint32_t win, int x)
{
    uint32_t x1, x2;
    if ((win & KDW_NONE) != 0u) {
        return 0u;
    }
    x1 = win & 0x1ffu;
    x2 = (win >> 16) & 0x1ffu;
    if ((win & KDW_WRAPS) != 0u) {
        return ((uint32_t)x >= x1 || (uint32_t)x < x2) ? 1u : 0u;
    }
    return ((uint32_t)x >= x1 && (uint32_t)x < x2) ? 1u : 0u;
}

#ifdef R2D_SABOTAGE_MARK /* the sabotage: the picture's alpha byte (the 3D mark) lost: opaque everywhere */
#define R2D_ALPHA (255u << 24)
#else
#define R2D_ALPHA (1u << 24)
#endif

/* kd_brighten / kd_darken (5-bit channels, `bits' 5, `top' 31) or kd_brighten8 / kd_darken8 (`bits' 8, `top' 255) on a whole colour:
 * each channel's result is ORed in at its shift, as the compose does -- an EVY past 16 carries into the channel above (a brighten
 * past `top', a darken below 0 wraps the unsigned value), so the caller takes the channels from the word after */
static uint32_t lift_acc(uint32_t c, uint32_t bits, uint32_t top, uint32_t fx)
{
    const uint32_t evy = (fx >> 16) & 31u;
    uint32_t acc = 0u, n;
    for (n = 0u; n < 3u; ++n) {
        const uint32_t v = (c >> (bits * n)) & top;
        uint32_t x = ((fx >> 8) & 3u) == 2u ? v + (((top - v) * evy) >> 4) : v - ((v * evy) >> 4);
#ifdef R2D_SABOTAGE_EVY /* the sabotage: each channel kept inside its own bits (no carry into the next one) */
        x &= top;
#endif
        acc |= x << (bits * n);
    }
    return acc;
}

/* the effect word that applies to a pixel of `layer' under the window mask `mask', else 0: the layer is a first
 * target and the window lets the effects show (kd_compose's `mask & 0x20' and `blendw & (1 << layer0)') */
static uint32_t effect_of(const uint32_t params[KHR2D_PARAM_WORDS], uint32_t mask, uint32_t layer)
{
    const uint32_t w = params[20];
#ifdef R2D_SABOTAGE_EFFWIN /* the sabotage: the windows' effect bit ignored */
    mask |= 0x20u;
#endif
#ifdef R2D_SABOTAGE_EFFTARGET /* the sabotage: every layer a first target */
    layer = 0u;
    return ((w >> 8) & 3u) != 0u && ((mask >> 5) & 1u) != 0u ? w | 1u : 0u;
#endif
    return ((w >> 8) & 3u) != 0u && ((mask >> 5) & 1u) != 0u && ((w >> layer) & 1u) != 0u ? w : 0u;
}

/* BGR555 as the fragment writes it (kd_fine), brightened first on 5 bits, or after it on 8 (KDF_FINE) */
static uint32_t expand555(uint32_t col)
{
    uint32_t out = 0u, n;
    for (n = 0u; n < 3u; ++n) {
        const uint32_t v = (col >> (5u * n)) & 31u;
        out |= ((v << 3) | (v >> 2)) << (8u * n);
    }
    return out;
}

static uint32_t pack555(uint32_t col, uint32_t fx)
{
#ifdef R2D_SABOTAGE_FINE5 /* the sabotage: the 5-bit and the 8-bit arithmetic swapped */
    const uint32_t fine = fx != 0u && ((fx >> 24) & 1u) == 0u;
#else
    const uint32_t fine = fx != 0u && ((fx >> 24) & 1u) != 0u; /* bit 24 alone: the walk's and the gather's are above it */
#endif
    if (fx != 0u && !fine) {
        col = lift_acc(col, 5u, 31u, fx) & 0x7fffu;
    }
    col = expand555(col);
    if (fine) {
        col = lift_acc(col, 8u, 255u, fx) & 0xffffffu;
    }
    return col | R2D_ALPHA;
}

/* The output place inside the DS dot the walk is for (the shader's place_x / place_y, R.d.x the scale): the compose composes an
 * output pixel at its own place, KD_SUB_X = (place + 0.5) / scale, and an element whose image is not read a texel a DS pixel
 * (k == 0 in its quad) reads a texel by that place. `place_dep' says a record of that kind was reached inside its box in the
 * walk since the place was set: only then can another place of the dot differ, so the caller walks every place of the dot. */
static uint32_t g_scale = 1u, g_place_x, g_place_y;
static int g_place_dep;

void khdays_r2d_set_place(uint32_t scale, uint32_t place_x, uint32_t place_y)
{
    g_scale = scale != 0u ? scale : 1u;
    g_place_x = place_x;
    g_place_y = place_y;
    g_place_dep = 0;
}

int khdays_r2d_place_dep(void)
{
    return g_place_dep;
}

/* an element quad's texel (kd_element_texel's, then kd_element_layer_walk's / kd_element_sprites' colour for it) */
static uint32_t shade_element(const KhR2dInstance *in, int tx, int ty, int dot_x, int dot_y,
                              const uint32_t params[KHR2D_PARAM_WORDS], const uint32_t *desc, const uint8_t *bgext,
                              const uint32_t *hd, uint32_t fx, uint32_t *fold_t, uint32_t *fold_fx)
{
    const uint32_t f = in->flags, k = f >> KHR2D_EL_K_SHIFT, dw = params[21], hw = params[22];
    const uint32_t r = params[2] + KHR2D_EL_AT + ((f >> KHR2D_EL_INDEX_SHIFT) & 0xfffu) * KE_WORDS;
    const uint32_t rx = (in->at & 0xffffu) + (uint32_t)tx, ry = (in->at >> 16) + (uint32_t)ty;
    const int sprites = (f & KHR2D_F_OBJ) != 0u;
    const uint32_t ew_bits = word_in(desc, r + KE_W, dw), eh_bits = word_in(desc, r + KE_H, dw);
    const uint32_t first = word_in(hd, word_in(desc, r + KE_IMAGE, dw) * 4u, hw), iw = word_in(desc, r + KE_IW, dw);
    float ew, eh;
    uint32_t t, i;
    memcpy(&ew, &ew_bits, 4);
    memcpy(&eh, &eh_bits, 4);
    if (rx >= (uint32_t)ew || ry >= (uint32_t)eh) {
        return 0u;
    }
    if (k == 0u) {
        /* kd_element_texel's own read at the output place (fx, fy = the dot + KD_SUB_X / Y), nearest: the place test, then
         * u = (fx - ex) * iw / ew, v likewise, clamped into the image. Float as the compose does it (-ffp-contract=off: the
         * product and the quotient are never fused with an add) */
        const uint32_t ih = word_in(desc, r + KE_IH, dw);
        const uint32_t ex_bits = word_in(desc, r + KE_X, dw), ey_bits = word_in(desc, r + KE_Y, dw);
        float ex, ey, pfx, pfy;
        uint32_t u, v;
        memcpy(&ex, &ex_bits, 4);
        memcpy(&ey, &ey_bits, 4);
        g_place_dep = 1;
        pfx = (float)dot_x + ((float)g_place_x + 0.5f) / (float)g_scale;
        pfy = (float)dot_y + ((float)g_place_y + 0.5f) / (float)g_scale;
        if (pfx < ex || pfy < ey || pfx >= ex + ew || pfy >= ey + eh || iw == 0u || ih == 0u) {
            return 0u;
        }
#ifdef R2D_SABOTAGE_FINER2 /* the sabotage: the place inside the DS pixel ignored (the pixel's corner) */
        u = (uint32_t)(((float)dot_x - ex) * (float)iw / ew);
        v = (uint32_t)(((float)dot_y - ey) * (float)ih / eh);
#else
        u = (uint32_t)((pfx - ex) * (float)iw / ew);
        v = (uint32_t)((pfy - ey) * (float)ih / eh);
#endif
        u = u < iw ? u : iw - 1u;
        v = v < ih ? v : ih - 1u;
        t = hd_texel(hd, first + v * iw + u, hw);
    } else
#ifdef R2D_SABOTAGE_ELTEXEL /* the sabotage: a BLOCKY image read a texel a DS pixel */
    {
        (void)k;
        t = hd_texel(hd, first + ry * iw + rx, hw);
    }
#else
    {
        t = hd_texel(hd, first + ry * k * iw + rx * k, hw);
    }
#endif
    if ((word_in(desc, r + KE_SLOT, dw) & KES_DIRECT) != 0u) {
        if (!sprites) {
#ifndef R2D_SABOTAGE_DIRECT /* the sabotage: a layer's direct image drawn as if it were a sprites' (opaque from half its alpha) */
            if ((t >> 24) == 0u) {
                return 0u;
            }
            *fold_t = t; /* the alpha blends: khdays_r2d_dot folds the layer */
            *fold_fx = fx;
            return (t & 0xffffffu) | R2D_ALPHA;
#endif
        }
        if ((t >> 24) < 128u) { /* a sprites' slot takes no part of what is under it */
            return 0u;
        }
        if (fx != 0u) { /* a direct colour is 8 bits, in KDF_FINE only (the gate) */
            t = (t & 0xff000000u) | (lift_acc(t & 0xffffffu, 8u, 255u, fx) & 0xffffffu);
        }
        return (t & 0xffffffu) | R2D_ALPHA;
    }
    if ((t & KET_OPAQUE) == 0u) {
        return 0u;
    }
    if (!sprites && (t & KET_EXTENDED) != 0u && ((f >> KHR2D_EL_EXT_SHIFT) & 7u) != 0u) {
        const uint32_t a = ((((f >> KHR2D_EL_EXT_SHIFT) & 7u) - 1u) * 0x2000u + ((t >> KET_EXT_PAL_SHIFT) & 15u) * 512u +
                            (t & 0xffu) * 2u) & 0x7ffeu;
        return pack555(((uint32_t)bgext[a] | ((uint32_t)bgext[a + 1u] << 8)) & 0x7fffu, fx);
    }
    i = (sprites ? 256u : 0u) + (t & 0xffu);
    return pack555((word_in(desc, params[2] + (i >> 1), dw) >> ((i & 1u) * 16u)) & 0x7fffu, fx);
}

/* kd_mask's window part on the params page: the layer mask (bits 0-3 the layers, 4 the sprites, 5 the effects) at the DS dot */
static uint32_t dot_window_mask(const uint32_t params[KHR2D_PARAM_WORDS], int dot_x, int dot_y)
{
    const uint32_t windows = params[3];
    uint32_t mask = 0x3fu;
    if (windows != 0u) {
        mask = params[5] & 0x3fu;
        if ((windows & 2u) != 0u && ((params[8 + 6 + (uint32_t)dot_y / 32u] >> ((uint32_t)dot_y & 31u)) & 1u) != 0u &&
            win_x(params[7], dot_x) != 0u) {
            mask = (params[4] >> 8) & 0x3fu;
        }
        if ((windows & 1u) != 0u && ((params[8 + (uint32_t)dot_y / 32u] >> ((uint32_t)dot_y & 31u)) & 1u) != 0u &&
            win_x(params[6], dot_x) != 0u) {
            mask = params[4] & 0x3fu;
        }
    }
    return mask;
}

/* `raw' (the fold's reads of the layer under a direct image): no brightness, the colour as the layer has it; `fold_t' is set (to
 * the texel) when the record is a direct image in a layer's slot, `fold_fx' to the effect word its layer has here */
static uint32_t shade_dot(const KhR2dInstance *in, int tx, int ty, int dot_x, int dot_y, const uint32_t params[KHR2D_PARAM_WORDS],
                       const uint32_t *desc, const uint8_t *bg, const uint8_t *obj, const uint8_t *bgext,
                       const uint8_t *objext, const uint32_t *hd, int raw, uint32_t *fold_t, uint32_t *fold_fx)
{
    const uint32_t f = in->flags, windows = params[3];
    const uint8_t *const mem = (f & KHR2D_F_OBJ) != 0u ? obj : bg;
    const uint32_t mmask = (f & KHR2D_F_OBJ) != 0u ? params[1] : params[0];
#ifdef R2D_SABOTAGE_FLIP /* the sabotage: the horizontal flip ignored */
    const uint32_t px = (uint32_t)tx;
#else
    const uint32_t px = (f & KHR2D_F_HFLIP) != 0u ? 7u - (uint32_t)tx : (uint32_t)tx;
#endif
    const uint32_t py = (f & KHR2D_F_VFLIP) != 0u ? 7u - (uint32_t)ty : (uint32_t)ty;
    const uint32_t pm = (f >> KHR2D_PM_SHIFT) & 3u, param = f >> KHR2D_PARAM_SHIFT;
    uint32_t index, col, a, mask = 0x3fu, fx;
    if (tx < 0 || tx > 7 || ty < 0 || ty > 7 || dot_y < 0 || dot_y > 191) {
        return 0u;
    }
    if (windows != 0u) {
        mask = dot_window_mask(params, dot_x, dot_y);
        if (((mask >> ((f >> KHR2D_LAYER_SHIFT) & 7u)) & 1u) == 0u) {
            return 0u;
        }
    }
    fx = raw ? 0u : effect_of(params, mask, (f >> KHR2D_LAYER_SHIFT) & 7u);
    if (pm == KHR2D_PM_ELEMENT) {
        return shade_element(in, tx, ty, dot_x, dot_y, params, desc, bgext, hd, fx, fold_t, fold_fx);
    }
    if ((f & KHR2D_F_256) != 0u) {
        index = mem[(in->at + py * 8u + px) & mmask];
    } else {
        const uint32_t pair = mem[(in->at + py * 4u + (px >> 1)) & mmask];
        index = (px & 1u) != 0u ? pair >> 4 : pair & 15u;
    }
    if (index == 0u) {
        return 0u;
    }
    if (pm == KHR2D_PM_BGEXT) {
        a = (param + index * 2u) & 0x7ffeu;
        col = (uint32_t)bgext[a] | ((uint32_t)bgext[a + 1u] << 8);
    } else if (pm == KHR2D_PM_OBJEXT) {
        a = (param + index * 2u) & 0x1ffeu;
        col = (uint32_t)objext[a] | ((uint32_t)objext[a + 1u] << 8);
    } else {
        const uint32_t i = param + index;
        col = (word_in(desc, params[2] + (i >> 1), params[21]) >> ((i & 1u) * 16u)) & 0xffffu;
    }
    return pack555(col & 0x7fffu, fx);
}

uint32_t khdays_r2d_shade(const KhR2dInstance *in, int tx, int ty, int dot_x, int dot_y, const uint32_t params[KHR2D_PARAM_WORDS],
                          const uint32_t *desc, const uint8_t *bg, const uint8_t *obj, const uint8_t *bgext,
                          const uint8_t *objext, const uint32_t *hd)
{
    uint32_t fold_t = 0u, fold_fx = 0u;
    uint32_t c = shade_dot(in, tx, ty, dot_x, dot_y, params, desc, bg, obj, bgext, objext, hd, 0, &fold_t, &fold_fx);
#ifdef R2D_SABOTAGE_MASTER /* the sabotage: KD_MASTER applied here (the screen pass applies it, never the 2D picture) */
    if (c != 0u) {
        const uint32_t m = desc[KD_MASTER], factor = m & 31u;
        uint32_t n;
        for (n = 0u; n < 24u; n += 8u) {
            uint32_t v = (c >> n) & 255u;
            v = ((m >> 14) & 3u) == 1u ? v + (255u - v) * factor / 16u : ((m >> 14) & 3u) == 2u ? v - v * factor / 16u : v;
            c = (c & ~(255u << n)) | ((v & 255u) << n);
        }
    }
#endif
    return c;
}

/* kd_mix8 / kd_mix_split (compose.h) on the split form's words: t of a, 1 - t of b */
static uint32_t mix_split(uint32_t a, uint32_t b, float t)
{
    const float fa = (a >> 24) == 0u ? 1.0f : (float)((a >> 24) - 1u) / 254.0f;
    const float fb = (b >> 24) == 0u ? 1.0f : (float)((b >> 24) - 1u) / 254.0f;
    const uint32_t ka = (a >> 24) == 0u ? 0u : a & 0xffffffu, kb = (b >> 24) == 0u ? 0u : b & 0xffffffu;
    const float f = fa * t + fb * (1.0f - t);
    uint32_t mixed = 0u, sh;
    if ((a >> 24) == 0u && (b >> 24) == 0u) {
        return 0u;
    }
    for (sh = 0u; sh < 24u; sh += 8u) {
        const float v = (float)((ka >> sh) & 255u) * t + (float)((kb >> sh) & 255u) * (1.0f - t);
        mixed |= (uint32_t)(v + 0.5f) << sh;
    }
    return mixed | ((1u + (uint32_t)(f * 254.0f + 0.5f)) << 24);
}

static int dot_record(const KhR2dInstance *in, int dot_x, int dot_y, int raw, const uint32_t params[KHR2D_PARAM_WORDS],
                      const uint32_t *desc, const uint8_t *bg, const uint8_t *obj, const uint8_t *bgext, const uint8_t *objext,
                      const uint32_t *hd, uint32_t *word, uint32_t *fold_t, uint32_t *fold_fx)
{
    const int tx = dot_x - ((int)in->sx - (int)KHR2D_BIAS), ty = dot_y - ((int)in->sy - (int)KHR2D_BIAS);
    if (tx < 0 || tx > 7 || ty < 0 || ty > 7) {
        return 0;
    }
    *fold_t = 0u;
    *word = shade_dot(in, tx, ty, dot_x, dot_y, params, desc, bg, obj, bgext, objext, hd, raw, fold_t, fold_fx);
    return *word != 0u;
}

/* kd_element_layer_walk's walk of a layer's slot from the record `kk' (a direct texel `t'), then what kd_pixel makes of a layer
 * that lets what is under it show: the first layer to do so (the gate: the only one with direct images) mixed with the pixel
 * without it (kd_through, kd_mix_split) */
static uint32_t fold_layer(const KhR2dInstance *inst, const uint32_t *list, uint32_t kk, uint32_t t, uint32_t fxl, int dot_x,
                           int dot_y, const uint32_t params[KHR2D_PARAM_WORDS], const uint32_t *desc, const uint8_t *bg,
                           const uint8_t *obj, const uint8_t *bgext, const uint8_t *objext, const uint32_t *hd)
{
    const uint32_t layer = (inst[list[kk]].flags >> KHR2D_LAYER_SHIFT) & 7u;
    float r = 0.0f, g = 0.0f, bl = 0.0f, through = 1.0f;
    uint32_t k = kk, under = 0u, rgb = 0u, seen = 0u, word, ft, ffx, n_word = 0u;
    int have_under = 0, solid = 0;
    for (;;) {
        int found = 0;
        if ((t >> 24) == 255u && through >= 1.0f) {
            rgb = t & 0xffffffu;
            solid = 1;
            break;
        }
        {
            const float a = (float)(t >> 24) / 255.0f;
            r += through * a * (float)(t & 255u);
            g += through * a * (float)((t >> 8) & 255u);
            bl += through * a * (float)((t >> 16) & 255u);
            through *= 1.0f - a;
        }
        if (!(through > 0.0f)) {
            break;
        }
        while (k > 0u) {
            const KhR2dInstance *in;
            --k;
            in = &inst[list[k]];
            if (((in->flags >> KHR2D_LAYER_SHIFT) & 7u) != layer) {
                continue;
            }
            if (dot_record(in, dot_x, dot_y, 1, params, desc, bg, obj, bgext, objext, hd, &word, &ft, &ffx)) {
                found = 1;
                break;
            }
        }
        if (!found) {
            break;
        }
        if (ft != 0u) {
            t = ft;
            continue;
        }
        under = word & 0xffffffu;
        have_under = 1;
        break;
    }
    if (!solid) {
        if (have_under || !(through > 0.0f)) {
            r += through * (float)(under & 255u);
            g += through * (float)((under >> 8) & 255u);
            bl += through * (float)((under >> 16) & 255u);
            rgb = (uint32_t)(r + 0.5f) | ((uint32_t)(g + 0.5f) << 8) | ((uint32_t)(bl + 0.5f) << 16);
        } else {
            const float kf = 1.0f / (1.0f - through);
            seen = (uint32_t)(through * 127.0f + 0.5f);
            seen = seen < 1u ? 0u : seen > 127u ? 127u : seen;
            rgb = (uint32_t)(r * kf + 0.5f) | ((uint32_t)(g * kf + 0.5f) << 8) | ((uint32_t)(bl * kf + 0.5f) << 16);
        }
    }
    if (fxl != 0u) { /* the layer's own brightness, on the 8-bit colour (KDF_FINE: the gate) */
        rgb = lift_acc(rgb & 0xffffffu, 8u, 255u, fxl) & 0xffffffu;
    }
    rgb |= R2D_ALPHA;
#ifdef R2D_SABOTAGE_FOLDMIX /* the sabotage: a layer that lets the pixel under it show is drawn as its own colour, opaque */
    seen = 0u;
#endif
    if (seen == 0u) {
        return rgb;
    }
    /* what the pixel is with the layer taken out: the next record of any other layer or the sprites that shows */
    for (k = kk; k > 0u;) {
        const KhR2dInstance *in;
        --k;
        in = &inst[list[k]];
        if (((in->flags >> KHR2D_LAYER_SHIFT) & 7u) == layer) {
            continue;
        }
        if (dot_record(in, dot_x, dot_y, 0, params, desc, bg, obj, bgext, objext, hd, &n_word, &ft, &ffx)) {
            break;
        }
        n_word = 0u;
    }
    return mix_split(rgb, n_word, 1.0f - (float)seen / 127.0f);
}

static int is_marker(const KhR2dInstance *in)
{
    return ((in->flags >> KHR2D_PM_SHIFT) & 3u) == KHR2D_PM_ELEMENT &&
           ((in->flags >> KHR2D_EL_INDEX_SHIFT) & 0xfffu) == KHR2D_EL_MARKER;
}

/* the 3D's alpha (1..31) at the dot where the marker `in' shows it, else 0: outside the marker's cell, the window hiding layer 0, a
 * clear or moved 3D dot (kd_alpha3d / kd_moved3d; past the 3D's 256 columns the 3D is opaque). The shader's marker_piece. */
static uint32_t marker_alpha(const KhR2dInstance *in, int dot_x, int dot_y, const uint32_t params[KHR2D_PARAM_WORDS],
                             const uint32_t *desc, const uint32_t *l3d)
{
    const uint32_t sx = ((uint32_t)dot_x + desc[KD_HOFS3D]) & 511u;
    uint32_t w;
    if (in->sx - KHR2D_BIAS > (uint32_t)dot_x || (uint32_t)dot_x - (in->sx - KHR2D_BIAS) > 7u ||
        in->sy - KHR2D_BIAS > (uint32_t)dot_y || (uint32_t)dot_y - (in->sy - KHR2D_BIAS) > 7u) {
        return 0u;
    }
    if (params[3] != 0u && (dot_window_mask(params, dot_x, dot_y) & 1u) == 0u) {
        return 0u; /* the windows hide layer 0 here */
    }
    if (sx >= 256u) {
        return 31u;
    }
    w = l3d != NULL ? l3d[(uint32_t)dot_y * 256u + sx] : 0u;
#ifdef R2D_SABOTAGE_B3MOVED /* the sabotage: a moved 3D dot counted as the 3D's */
    return (w >> 24) & 31u;
#endif
    return ((w >> 29) & 1u) != 0u ? 0u : (w >> 24) & 31u;
}

/* kd_blend8 / kd_brighten8 / kd_darken8 (compose.h) */
static uint32_t blend8(uint32_t a, uint32_t b, uint32_t eva, uint32_t evb)
{
    uint32_t acc = 0u, sh;
    for (sh = 0u; sh < 24u; sh += 8u) {
        const uint32_t v = (((a >> sh) & 255u) * eva + ((b >> sh) & 255u) * evb) >> 4;
        acc |= (v > 255u ? 255u : v) << sh;
    }
    return acc;
}

static uint32_t brighten8(uint32_t a, uint32_t evy)
{
    uint32_t acc = 0u, sh;
    for (sh = 0u; sh < 24u; sh += 8u) {
        const uint32_t v = (a >> sh) & 255u;
        acc |= (v + (((255u - v) * evy) >> 4)) << sh;
    }
    return acc;
}

static uint32_t darken8(uint32_t a, uint32_t evy)
{
    uint32_t acc = 0u, sh;
    for (sh = 0u; sh < 24u; sh += 8u) {
        const uint32_t v = (a >> sh) & 255u;
        acc |= (v - ((v * evy) >> 4)) << sh;
    }
    return acc;
}

/* STEP 6: kd_split where the 3D layer is the front-most thing that shows (a3 = its alpha at the dot, 1..31, not the moved ones):
 * `c1' / `l1' the next thing behind it (the colour as the layer has it, its layer 0-3, 4 the sprites; `found' 0: nothing, the backdrop).
 * The 3D alone (an opaque 3D, or translucent over nothing the backdrop blends with) is 0 -- the one-screen pass draws the 3D itself;
 * else K + F x X with K, F from composing the 3D black and white (kd_compose's 8-bit arithmetic, kd_split's alpha byte). */
static uint32_t split_3d(const uint32_t params[KHR2D_PARAM_WORDS], const uint32_t *desc, uint32_t a3, uint32_t mask, int found,
                         uint32_t l1, uint32_t c1)
{
    const uint32_t blendw = params[23], effect = (blendw >> 16) & 3u, evy = (desc[KD_COEF] >> 16) & 31u;
    uint32_t k, w, f, pass;
    if (a3 >= 31u) {
        return 0u;
    }
    if (!found) {
        uint32_t kb = 0u, sh;
        const uint32_t eva = a3 / 2u, bd = desc[KD_BACKDROP] & 0x7fffu;
#ifdef R2D_SABOTAGE_3DBACKDROP /* the sabotage: the translucent 3D over the backdrop (a second target) is the 3D alone */
        return 0u;
#endif
        if (((blendw >> 8) & (1u << 5)) == 0u) {
            return 0u;
        }
        for (sh = 0u; sh < 24u; sh += 8u) {
            const uint32_t c5 = (bd >> (sh / 8u * 5u)) & 31u, c8 = (c5 << 3) | (c5 >> 2);
            kb |= (c8 * (16u - eva) / 16u) << sh;
        }
        return kb | ((1u + (eva * 254u + 8u) / 16u) << 24);
    }
    for (pass = 0u; pass < 2u; ++pass) {
        const uint32_t f0 = pass == 0u ? 0u : 0xffffffu;
        uint32_t r = f0;
        if (((blendw >> 8) & (1u << l1)) != 0u
#ifdef R2D_SABOTAGE_3DBLEND /* the sabotage: the 3D's alpha never blends with the thing behind it */
            && 0
#endif
        ) {
            r = blend8(f0, c1, a3 / 2u, 16u - a3 / 2u);
        } else if ((mask & 0x20u) != 0u && (blendw & 1u) != 0u) {
            r = effect == 2u ? brighten8(f0, evy) : effect == 3u ? darken8(f0, evy) : f0;
        }
        if (pass == 0u) {
            k = r;
        } else {
            w = r;
        }
    }
    f = ((w >> 8) & 255u) > ((k >> 8) & 255u) ? ((w >> 8) & 255u) - ((k >> 8) & 255u) : 0u;
    return (k & 0xffffffu) | ((1u + (f * 254u + 127u) / 255u) << 24);
}

/* whether the record is a semi-transparent sprites' element (KES_SEMI_SHIFT: the compose's spr.mode 1 of kd_element_sprites) */
static int record_semi(const KhR2dInstance *in, const uint32_t params[KHR2D_PARAM_WORDS], const uint32_t *desc)
{
    const uint32_t f = in->flags, e = (f >> KHR2D_EL_INDEX_SHIFT) & 0xfffu;
    if (((f >> KHR2D_PM_SHIFT) & 3u) != KHR2D_PM_ELEMENT || (f & KHR2D_F_OBJ) == 0u || e == KHR2D_EL_MARKER) {
        return 0;
    }
    return ((word_in(desc, params[2] + KHR2D_EL_AT + e * KE_WORDS + KE_SLOT, params[21]) >> KES_SEMI_SHIFT) & 1u) != 0u;
}

/* kd_compose's blend (kd_blend on 5 bits, kd_blend8 with KDF_FINE) of the first thing that shows (record `kk' of the list) with the
 * second: `plain' is the word without it (the first thing, brightened when its layer is a first target of a
 * brighter / darker). Taken when the window lets the effects show (mask bit 5) and either the first is a semi-transparent
 * sprites' element, or BLDCNT's effect is 1 and its layer a first target -- and the second thing (the next record of another
 * layer or the sprites that shows, as kd_top's second pick; else the backdrop, layer 5) is a second target. EVA / EVB are the
 * compose's own (5 bits each, not cut to 16): the sum saturates, 31 on 5 bits, 255 on 8.
 * STEP 8: the second thing can be the 3D (its marker, where it shows). Its colour is not known here, so the word is kd_split's
 * K + F x X: K the blend with the 3D black, F from the blend with it white; a blend that leaves the 3D whole (EVA 0, EVB 16 or more)
 * is 0, the 3D alone. */
static uint32_t blend_mix(uint32_t c0, uint32_t c1, uint32_t eva, uint32_t evb, int fine)
{
    uint32_t rgb = 0u, n;
    for (n = 0u; n < 24u; n += 8u) {
        const uint32_t a = (c0 >> n) & 255u, b = (c1 >> n) & 255u;
        uint32_t v;
        if (fine) {
            v = (a * eva + b * evb) >> 4;
            v = v > 255u ? 255u : v;
        } else {
            v = ((a >> 3) * eva + (b >> 3) * evb) >> 4;
            v = v > 31u ? 31u : v;
            v = (v << 3) | (v >> 2);
        }
        rgb |= v << n;
    }
    return rgb;
}

static uint32_t blend_tail(const KhR2dInstance *inst, const uint32_t *list, uint32_t kk, uint32_t plain, int dot_x, int dot_y,
                           const uint32_t params[KHR2D_PARAM_WORDS], const uint32_t *desc, const uint8_t *bg, const uint8_t *obj,
                           const uint8_t *bgext, const uint8_t *objext, const uint32_t *hd, const uint32_t *l3d)
{
    const KhR2dInstance *in0 = &inst[list[kk]];
    const uint32_t layer0 = (in0->flags >> KHR2D_LAYER_SHIFT) & 7u, blendw = params[23], effect = (blendw >> 16) & 3u;
    const uint32_t mask = dot_window_mask(params, dot_x, dot_y), coef = desc[KD_COEF], eva = coef & 31u, evb = (coef >> 8) & 31u;
#ifdef R2D_SABOTAGE_BLEND5 /* the sabotage: the 8-bit arithmetic on a frame without KDF_FINE */
    const int fine = 1;
#else
    const int fine = ((params[20] >> 24) & 1u) != 0u;
#endif
    uint32_t c0 = 0u, c1 = 0u, l1 = 5u, word, ft, ffx, k;
    int found = 0, under3d = 0;
#ifdef R2D_SABOTAGE_BLEND /* the sabotage: a blend drawn as if there were none (the blend factor lost) */
    return plain;
#endif
    if ((mask & 0x20u) == 0u) {
        return plain;
    }
    if (!record_semi(in0, params, desc) && !(effect == 1u && ((blendw >> layer0) & 1u) != 0u)) {
        return plain;
    }
    for (k = kk; k > 0u;) {
        const KhR2dInstance *in;
        --k;
        in = &inst[list[k]];
        if (((in->flags >> KHR2D_LAYER_SHIFT) & 7u) == layer0) {
            continue;
        }
        if (is_marker(in)) {
            if (marker_alpha(in, dot_x, dot_y, params, desc, l3d) == 0u) {
                continue;
            }
            found = 1;
            under3d = 1;
            l1 = 0u;
            break;
        }
        if (dot_record(in, dot_x, dot_y, 1, params, desc, bg, obj, bgext, objext, hd, &word, &ft, &ffx)) {
            found = 1;
            l1 = (in->flags >> KHR2D_LAYER_SHIFT) & 7u;
            c1 = word & 0xffffffu;
            break;
        }
    }
    if (!found) { /* the backdrop (layer 5) */
#ifdef R2D_SABOTAGE_BLENDBACK /* the sabotage: nothing under the thing is not a second target either */
        return plain;
#endif
        c1 = expand555(desc[KD_BACKDROP] & 0x7fffu);
    }
    if (((blendw >> 8) & (1u << l1)) == 0u
#ifdef R2D_SABOTAGE_B3SECOND /* the sabotage: the 3D blended though it is no second target */
        && !under3d
#endif
    ) {
        return plain;
    }
#ifndef R2D_SABOTAGE_B3CLEAR /* the sabotage: a blend that shows only the 3D is given a share of the picture */
    if (under3d && eva == 0u && evb >= 16u) {
        return 0u;
    }
#endif
    if (!dot_record(in0, dot_x, dot_y, 1, params, desc, bg, obj, bgext, objext, hd, &word, &ft, &ffx)) {
        return plain;
    }
    c0 = word & 0xffffffu;
#ifndef R2D_SABOTAGE_B3SHARE /* the sabotage: the 3D under a blend counted as black, none of it shows */
    if (under3d) {
        const uint32_t kb = blend_mix(c0, 0u, eva, evb, fine), wb = blend_mix(c0, 0xffffffu, eva, evb, fine);
        const uint32_t kg = (kb >> 8) & 255u, wg = (wb >> 8) & 255u, f = wg > kg ? wg - kg : 0u;
        return kb | ((1u + khdays_r2d_div255(f * 254u + 127u)) << 24);
    }
#endif
    return blend_mix(c0, c1, eva, evb, fine) | R2D_ALPHA;
}

/* ---- STEP 9: the gather (raster2d_gather.comp.glsl, line for line) -------------------------------------------------------------
 * One walk of the cell's list from its last record: each layer's colour as kd_layer and kd_element_layer_walk make it, the topmost sprite
 * as kd_sprites and kd_element_sprites do; then kd_pixel's own end -- kd_through, kd_split with and without what lets the pixel under it
 * show, kd_mix_split. The colours are 8 bits a channel with G_SHOWN, and in bits 24-30 how much shows through (KD_SEE_THROUGH):
 * a 5-bit colour widened by kd_fine loses nothing, >> 3 gives it back. The windows are not looked at in the walk, as the compose's. */
#define G_SHOWN 0x80000000u
#define G_SEEN(c) (((c) >> 24) & 0x7fu)

static float g_min(float a, float b) { return a < b ? a : b; }
static float g_max(float a, float b) { return a > b ? a : b; }
static float g_floor(float x) { const float t = (float)(int)x; return t > x ? t - 1.0f : t; }
static int g_clamp(int x, int lo, int hi) { return x < lo ? lo : x > hi ? hi : x; }
static float g_cubic(float d)
{
    const float x = d < 0.0f ? -d : d;
    return x < 1.0f ? (1.5f * x - 2.5f) * x * x + 1.0f : x < 2.0f ? ((-0.5f * x + 2.5f) * x - 4.0f) * x + 2.0f : 0.0f;
}

/* kd_hd_colour (hd_2d_bilinear off): the sheet's colour under an output pixel `reach' DS pixels wide at (u, v) of the tile */
static uint32_t hd_tile_colour(const uint32_t *hd, uint32_t hw, uint32_t id, uint32_t tile, float u, float v, float reach)
{
    const uint32_t info = word_in(hd, id * 4u + 3u, hw), scale = (info >> 8) & 0xffu, columns = info >> 16;
    uint32_t first = word_in(hd, id * 4u, hw), width = word_in(hd, id * 4u + 1u, hw), height = word_in(hd, id * 4u + 2u, hw);
    uint32_t side = 8u * scale, ox, oy, seen, n;
    float texels = reach * (float)scale, k, r = 0.0f, g = 0.0f, b = 0.0f, a = 0.0f, area = 0.0f;
    float x0 = 0.0f, x1 = 0.0f, y0 = 0.0f, y1 = 0.0f, fx = 0.0f, fy = 0.0f;
    int smooth, bx = 0, by = 0, nx, ny, i;
    if ((info & 8u) != 0u) {
        while (texels >= 2.0f && (side & 1u) == 0u) {
            first += width * height;
            width = width > 1u ? width >> 1 : 1u;
            height = height > 1u ? height >> 1 : 1u;
            side >>= 1;
            texels *= 0.5f;
        }
    }
    k = (float)side / 8.0f;
    ox = (tile % columns) * side;
    oy = (tile / columns) * side;
    if (texels < 1.0f && scale == 1u) {
        const uint32_t tx = (uint32_t)g_clamp((int)u, 0, 7), ty = (uint32_t)g_clamp((int)v, 0, 7);
        const uint32_t t = ox + tx < width && oy + ty < height ? hd_texel(hd, first + (oy + ty) * width + ox + tx, hw) : 0u;
        seen = (uint32_t)((1.0f - (float)(t >> 24) / 255.0f) * 127.0f + 0.5f);
        return seen >= 127u ? 0u : G_SHOWN | (seen << 24) | (t & 0xffffffu);
    }
    smooth = texels < 1.0f;
    if (smooth) { /* the 4 x 4 round the centre */
        fx = u * k - 0.5f;
        fy = v * k - 0.5f;
        bx = (int)g_floor(fx) - 1;
        by = (int)g_floor(fy) - 1;
        nx = ny = 4;
    } else { /* the texels the pixel covers */
        x0 = g_max((u - 0.5f * reach) * k, 0.0f);
        x1 = g_min((u + 0.5f * reach) * k, (float)side);
        y0 = g_max((v - 0.5f * reach) * k, 0.0f);
        y1 = g_min((v + 0.5f * reach) * k, (float)side);
        bx = (int)x0;
        by = (int)y0;
        for (nx = 0; (float)(bx + nx) < x1; ++nx) {}
        for (ny = 0; (float)(by + ny) < y1; ++ny) {}
    }
    n = (uint32_t)(nx * ny);
    for (i = 0; i < (int)n; ++i) { /* one flat loop, the compose's order: a row's texels, then the next row */
        const int px = bx + i % nx, py = by + i / nx;
        uint32_t tx, ty, t = 0u;
        float w, ta;
        if (smooth) {
            w = g_cubic(fy - (float)py) * g_cubic(fx - (float)px);
            tx = (uint32_t)g_clamp(px, 0, (int)side - 1);
            ty = (uint32_t)g_clamp(py, 0, (int)side - 1);
        } else {
            w = (g_min((float)(py + 1), y1) - g_max((float)py, y0)) * (g_min((float)(px + 1), x1) - g_max((float)px, x0));
            tx = (uint32_t)px;
            ty = (uint32_t)py;
        }
        area += w;
        if (ox + tx < width && oy + ty < height) { /* past the picture: clear */
            t = hd_texel(hd, first + (oy + ty) * width + ox + tx, hw);
        }
        ta = w * (float)(t >> 24);
        r += ta * (float)(t & 255u);
        g += ta * (float)((t >> 8) & 255u);
        b += ta * (float)((t >> 16) & 255u);
        a += ta;
    }
    if (a <= 0.0f || area <= 0.0f) {
        return 0u;
    }
    seen = (uint32_t)((1.0f - g_min(a / (area * 255.0f), 1.0f)) * 127.0f + 0.5f);
#ifdef R2D_SABOTAGE_G9SEEN /* the sabotage: a replaced tile's soft edge drawn opaque */
    seen = seen >= 127u ? 127u : 0u;
#endif
    if (seen >= 127u) {
        return 0u;
    }
    return G_SHOWN | (seen << 24) | (uint32_t)(g_min(g_max(r / a, 0.0f), 255.0f) + 0.5f) |
           ((uint32_t)(g_min(g_max(g / a, 0.0f), 255.0f) + 0.5f) << 8) |
           ((uint32_t)(g_min(g_max(b / a, 0.0f), 255.0f) + 0.5f) << 16);
}

/* a replaced tile's colour at the output place (kd_text's and kd_sprite_texel's `hd != 0' branch): kd_hd, then an index's palette */
static uint32_t hd_tile(const KhR2dInstance *in, int tx, int ty, const uint32_t params[KHR2D_PARAM_WORDS], const uint32_t *desc,
                        const uint8_t *bg, const uint8_t *obj, const uint8_t *bgext, const uint8_t *objext, const uint32_t *hd)
{
    const uint32_t f = in->flags, hw = params[22], is_obj = f & KHR2D_F_OBJ, mask = is_obj != 0u ? params[1] : params[0];
    /* the map past the pages: 1 word a 32 bytes, at the memory's size (the mask + 1) -- engine A's layers 0x20000 words in */
    const uint32_t entry = rd32((is_obj != 0u ? obj : bg) + (mask + 1u) + ((in->at & mask) >> 5) * 4u);
    const uint32_t id = (entry >> 20) - 1u, tile = entry & 0xfffffu, info = word_in(hd, id * 4u + 3u, hw);
    const uint32_t scale = (info >> 8) & 0xffu, columns = info >> 16, pm = (f >> KHR2D_PM_SHIFT) & 3u, param = f >> KHR2D_PARAM_SHIFT;
    const float sub_x = ((float)g_place_x + 0.5f) / (float)g_scale, sub_y = ((float)g_place_y + 0.5f) / (float)g_scale;
#ifdef R2D_SABOTAGE_G9FLIP /* the sabotage: the place inside a flipped replaced tile's pixel not flipped */
    const float fu = sub_x, fv = sub_y;
#else
    const float fu = (f & KHR2D_F_HFLIP) != 0u ? 1.0f - sub_x : sub_x, fv = (f & KHR2D_F_VFLIP) != 0u ? 1.0f - sub_y : sub_y;
#endif
    const float u = (float)((f & KHR2D_F_HFLIP) != 0u ? 7 - tx : tx) + fu, v = (float)((f & KHR2D_F_VFLIP) != 0u ? 7 - ty : ty) + fv;
    uint32_t x, y, side, index, col, a;
    g_place_dep = 1;
    if ((info & 4u) != 0u || columns == 0u || scale == 0u) {
        return 0u;
    }
    if ((info & 1u) == 0u) {
        return hd_tile_colour(hd, hw, id, tile, u, v, 1.0f / (float)g_scale);
    }
    side = 8u * scale;
    x = (uint32_t)(u * (float)scale);
    y = (uint32_t)(v * (float)scale);
    x = (x < side ? x : side - 1u) + (tile % columns) * side;
    y = (y < side ? y : side - 1u) + (tile / columns) * side;
    if (x >= word_in(hd, id * 4u + 1u, hw) || y >= word_in(hd, id * 4u + 2u, hw)) {
        return 0u;
    }
    index = hd_texel(hd, word_in(hd, id * 4u, hw) + y * word_in(hd, id * 4u + 1u, hw) + x, hw) & 0xffu;
    if (index == 0u) {
        return 0u;
    }
    if ((f & KHR2D_F_256) == 0u) {
        index &= 15u;
        if (index == 0u && is_obj != 0u) { /* a sprite cuts the index before it looks, a layer after */
            return 0u;
        }
    }
    if (pm == KHR2D_PM_BGEXT) {
        a = (param + index * 2u) & 0x7ffeu;
        col = (uint32_t)bgext[a] | ((uint32_t)bgext[a + 1u] << 8);
    } else if (pm == KHR2D_PM_OBJEXT) {
        a = (param + index * 2u) & 0x1ffeu;
        col = (uint32_t)objext[a] | ((uint32_t)objext[a + 1u] << 8);
    } else {
        a = param + index;
        col = (word_in(desc, params[2] + (a >> 1), params[21]) >> ((a & 1u) * 16u)) & 0xffffu;
    }
    return G_SHOWN | expand555(col & 0x7fffu);
}

typedef struct Gathered {
    uint32_t color[4], sprite, sprite_prio, sprite_semi, mask, a3;
    int is3d;
} Gathered;

/* kd_top's pick (kd_compose's too): the two things in front at the dot, `skip' (0-3, 4 the sprite; 5 none) taken out */
static void top_two(const Gathered *s, const uint32_t *desc, uint32_t skip, uint32_t layer[2])
{
    uint32_t found = 0u, i;
    layer[0] = layer[1] = 5u;
    for (i = 0u; i < 20u && found < 2u; ++i) { /* a priority's sprite, then its layers */
        const uint32_t p = i / 5u, b = i % 5u == 0u ? 4u : i % 5u - 1u;
        const uint32_t prio = b == 4u ? s->sprite_prio : (desc[KD_LAYERS + b * KD_LAYER_WORDS + KDL_KIND] >> 8) & 3u;
        const uint32_t c = b == 4u ? s->sprite : s->color[b];
        if (b != skip && prio == p && (c & G_SHOWN) != 0u && (s->mask & (1u << b)) != 0u) {
            layer[found++] = b;
        }
    }
}

/* kd_compose on the two things picked, the 3D's colour `x3d' (0 or 0xffffff): 8 bits a channel, a 5-bit frame's widened */
static uint32_t compose_two(const Gathered *s, const uint32_t *desc, const uint32_t layer[2], uint32_t x3d, int fine)
{
    const uint32_t blendw = desc[KD_BLEND], coef = desc[KD_COEF], effect = (blendw >> 16) & 3u, l0 = layer[0], l1 = layer[1];
    const uint32_t second = (blendw >> 8) & (1u << l1), fx = (effect << 8) | (((coef >> 16) & 31u) << 16);
    uint32_t c[2], n;
    for (n = 0u; n < 2u; ++n) {
        const uint32_t l = layer[n];
        c[n] = l == 5u ? expand555(desc[KD_BACKDROP] & 0x7fffu) : l == 4u ? s->sprite : l == 0u && s->is3d ? x3d : s->color[l];
        c[n] &= 0xffffffu;
    }
    if (s->is3d && l0 == 0u && second != 0u && (s->a3 < 31u || (effect == 1u && (blendw & 1u) != 0u))) {
        return s->a3 < 31u ? blend_mix(c[0], c[1], s->a3 / 2u, 16u - s->a3 / 2u, fine) : c[0];
    }
    if ((s->mask & 0x20u) != 0u) {
        const uint32_t first = (blendw >> l0) & 1u;
        if (second != 0u && ((l0 == 4u && s->sprite_semi != 0u) || (first != 0u && effect == 1u))) {
            return blend_mix(c[0], c[1], coef & 31u, (coef >> 8) & 31u, fine);
        }
        if (first != 0u && effect >= 2u) {
            if (fine) {
                return lift_acc(c[0], 8u, 255u, fx) & 0xffffffu;
            }
            n = ((c[0] >> 3) & 31u) | (((c[0] >> 11) & 31u) << 5) | (((c[0] >> 19) & 31u) << 10);
            return expand555(lift_acc(n, 5u, 31u, fx) & 0x7fffu);
        }
    }
    if (!fine) { /* a direct colour is cut to the DS's 5 bits */
        return expand555(((c[0] >> 3) & 31u) | (((c[0] >> 11) & 31u) << 5) | (((c[0] >> 19) & 31u) << 10));
    }
    return c[0];
}

/* kd_split: the word with the 3D's colour left out */
static uint32_t split_word(const Gathered *s, const uint32_t *desc, uint32_t skip, int fine)
{
    const uint32_t blendw = desc[KD_BLEND], coef = desc[KD_COEF];
    uint32_t layer[2], k, w, f;
    top_two(s, desc, skip, layer);
    if (s->is3d && layer[0] == 0u && layer[1] == 5u && s->a3 < 31u && ((blendw >> 8) & 32u) != 0u) {
        const uint32_t eva = s->a3 / 2u, bd = expand555(desc[KD_BACKDROP] & 0x7fffu);
        uint32_t kb = 0u, sh;
        for (sh = 0u; sh < 24u; sh += 8u) {
            kb |= ((((bd >> sh) & 255u) * (16u - eva)) >> 4) << sh;
        }
        return kb | ((1u + ((eva * 254u + 8u) >> 4)) << 24);
    }
    if (layer[0] == 5u || (s->is3d && layer[0] == 0u && (s->a3 >= 31u || layer[1] == 5u))) {
        return 0u;
    }
    if (s->is3d && layer[1] == 0u && (s->mask & 0x20u) != 0u && ((blendw >> 8) & 1u) != 0u) {
        const int semi = layer[0] == 4u && s->sprite_semi != 0u, alpha = ((blendw >> layer[0]) & 1u) != 0u && ((blendw >> 16) & 3u) == 1u;
        if ((semi || alpha) && (coef & 31u) == 0u && ((coef >> 8) & 31u) >= 16u) {
            return 0u;
        }
    }
    k = compose_two(s, desc, layer, 0u, fine);
    w = compose_two(s, desc, layer, 0xffffffu, fine);
    f = ((w >> 8) & 255u) > ((k >> 8) & 255u) ? ((w >> 8) & 255u) - ((k >> 8) & 255u) : 0u;
    return k | ((1u + khdays_r2d_div255(f * 254u + 127u)) << 24);
}

/* whether nothing further back can change the dot, the thing just found (`l') being shown by the window: no colour so far lets anything
 * through, and two solid things are found -- or one, that no blend takes, with no translucent 3D that could be over it */
static int gather_enough(const Gathered *s, const uint32_t *desc, uint32_t any_seen, uint32_t solid, uint32_t l)
{
    const uint32_t blendw = desc[KD_BLEND];
    if (any_seen != 0u || solid == 0u || ((s->mask >> l) & 1u) == 0u) {
        return 0;
    }
#ifdef R2D_SABOTAGE_G9ENOUGH /* the sabotage: the walk stops at the first thing, a blend or not */
    return 1;
#endif
    if (solid >= 2u) {
        return 1;
    }
    return !(s->is3d && s->a3 != 0u && s->a3 != 31u) &&
           ((s->mask & 0x20u) == 0u || (!(l == 4u && s->sprite_semi != 0u) && !(((blendw >> l) & 1u) != 0u && ((blendw >> 16) & 3u) == 1u)));
}

static uint32_t khdays_r2d_gather(const KhR2dInstance *inst, const uint32_t *list, uint32_t count, int dot_x, int dot_y,
                                  const uint32_t params[KHR2D_PARAM_WORDS], const uint32_t *desc, const uint8_t *bg, const uint8_t *obj,
                                  const uint8_t *bgext, const uint8_t *objext, const uint32_t *hd, const uint32_t *l3d)
{
    const uint32_t flags = desc[KD_FLAGS];
    const int fine = ((params[20] >> 24) & 1u) != 0u;
    uint32_t open[KHR2D_PARAM_WORDS], k, b, cur = 5u, done = 0u, through = 5u, layer[2], word;
    uint32_t w3d = 0u, any_seen = 0u, solid = 0u;
    float r = 0.0f, g = 0.0f, bl = 0.0f, left = 1.0f;
    Gathered s;
    memset(&s, 0, sizeof(s));
    memcpy(open, params, sizeof(open));
    s.mask = dot_window_mask(params, dot_x, dot_y);
    s.is3d = (flags & KDF_BG0_IS_3D) != 0u && (flags & (1u << KDF_BG_ON_SHIFT)) != 0u;
    s.a3 = 31u;
    if (s.is3d) {
        const uint32_t sx = ((uint32_t)dot_x + desc[KD_HOFS3D]) & 511u;
        w3d = sx < 256u && l3d != NULL ? l3d[(uint32_t)dot_y * 256u + sx] : 0u;
        s.a3 = sx >= 256u ? 31u : ((w3d >> 29) & 1u) != 0u ? 0u : (w3d >> 24) & 31u;
    }
    open[3] = 0u; /* no window in the walk: kd_through looks at a layer the window hides too */
    open[20] = 0u;
    for (k = count + 1u; k > 0u; --k) {
        const KhR2dInstance *in = k > 1u ? &inst[list[k - 2u]] : NULL; /* the last turn only closes the last layer */
        const uint32_t l = in != NULL ? (in->flags >> KHR2D_LAYER_SHIFT) & 7u : 5u;
        uint32_t c, t = 0u, tfx = 0u;
        int tx, ty;
        if (in != NULL && is_marker(in)) {
            continue; /* the 3D is read from its words below */
        }
        if (l != cur) {
            if (cur < 4u && left < 1.0f && done != 2u) { /* direct images with nothing of the layer under them: kd_element_layer_walk's end */
                if (!(left > 0.0f)) {
                    s.color[cur] = G_SHOWN | (uint32_t)(r + 0.5f) | ((uint32_t)(g + 0.5f) << 8) | ((uint32_t)(bl + 0.5f) << 16);
                } else {
                    const float kf = 1.0f / (1.0f - left);
                    uint32_t seen = (uint32_t)(left * 127.0f + 0.5f);
                    seen = seen > 127u ? 127u : seen;
                    s.color[cur] = G_SHOWN | (seen << 24) | (uint32_t)(r * kf + 0.5f) | ((uint32_t)(g * kf + 0.5f) << 8) |
                                   ((uint32_t)(bl * kf + 0.5f) << 16);
                }
                any_seen |= G_SEEN(s.color[cur]);
            }
            cur = l;
            done = l == 4u && (s.sprite & G_SHOWN) != 0u ? 2u : 0u;
            r = g = bl = 0.0f;
            left = 1.0f;
        }
        if (in == NULL || done != 0u) {
            continue;
        }
        tx = dot_x - ((int)in->sx - (int)KHR2D_BIAS);
        ty = dot_y - ((int)in->sy - (int)KHR2D_BIAS);
        if (tx < 0 || tx > 7 || ty < 0 || ty > 7) {
            continue;
        }
        if (((in->flags >> KHR2D_PM_SHIFT) & 3u) != KHR2D_PM_ELEMENT && (in->at & KHR2D_AT_HD) != 0u) {
            c = hd_tile(in, tx, ty, params, desc, bg, obj, bgext, objext, hd);
        } else {
            c = shade_dot(in, tx, ty, dot_x, dot_y, open, desc, bg, obj, bgext, objext, hd, 1, &t, &tfx);
            c = c != 0u ? G_SHOWN | (c & 0xffffffu) : 0u;
        }
        if (c == 0u) {
            continue;
        }
        if (l == 4u) { /* the first sprite that shows: its priority's elements come before its sprites, the lowest priority first */
            const int element = ((in->flags >> KHR2D_PM_SHIFT) & 3u) == KHR2D_PM_ELEMENT;
            s.sprite = c;
            s.sprite_prio = element ? word_in(desc, params[2] + KHR2D_EL_AT + ((in->flags >> KHR2D_EL_INDEX_SHIFT) & 0xfffu) * KE_WORDS + KE_SLOT,
                                              params[21]) & KES_NUMBER_MASK
                                    : (in->at >> KHR2D_AT_PRIO_SHIFT) & 3u;
            s.sprite_semi = (uint32_t)record_semi(in, params, desc);
            done = 2u;
            any_seen |= G_SEEN(c);
            solid += (s.mask >> 4) & 1u;
            if (gather_enough(&s, desc, any_seen, solid, 4u)) {
                break;
            }
            continue;
        }
        if (t != 0u) { /* a direct image in the layer's slot */
            const float a = (float)(t >> 24) / 255.0f;
            if (a >= 1.0f && left >= 1.0f) {
                s.color[l] = G_SHOWN | (t & 0xffffffu);
                done = 2u;
                solid += (s.mask >> l) & 1u;
                if (gather_enough(&s, desc, any_seen, solid, l)) {
                    break;
                }
                continue;
            }
            r += left * a * (float)(t & 255u);
            g += left * a * (float)((t >> 8) & 255u);
            bl += left * a * (float)((t >> 16) & 255u);
            left *= 1.0f - a;
            done = left > 0.0f ? 0u : 1u;
            continue;
        }
        if (left < 1.0f) { /* the layer's own colour under them: it covers the rest */
            r += left * (float)(c & 255u);
            g += left * (float)((c >> 8) & 255u);
            bl += left * (float)((c >> 16) & 255u);
            c = G_SHOWN | (uint32_t)(r + 0.5f) | ((uint32_t)(g + 0.5f) << 8) | ((uint32_t)(bl + 0.5f) << 16);
        }
        s.color[l] = c;
        done = 2u;
        any_seen |= G_SEEN(c);
        solid += (s.mask >> l) & 1u;
        if (gather_enough(&s, desc, any_seen, solid, l)) {
            break;
        }
    }
    if (s.is3d) {
        s.color[0] = ((w3d >> 24) & 31u) != 0u ? G_SHOWN : 0u; /* kd_layer's 3D, for kd_through alone */
    }
    for (b = 4u; b > 0u; --b) { /* kd_through_layer: the lowest layer that lets what is under it show */
        through = G_SEEN(s.color[b - 1u]) != 0u ? b - 1u : through;
    }
    if (G_SEEN(s.sprite) != 0u) {
        top_two(&s, desc, 5u, layer);
#ifdef R2D_SABOTAGE_G9SPRITE /* the sabotage: a see-through sprite over a see-through layer loses to it */
        layer[0] = 5u;
#endif
        through = through == 5u || layer[0] == 4u ? 4u : through;
    }
    if (s.is3d) {
        s.color[0] = s.a3 != 0u ? G_SHOWN : 0u;
    }
    word = split_word(&s, desc, 5u, fine);
#ifndef R2D_SABOTAGE_G9MIX /* the sabotage: what is under a see-through colour not mixed in */
    if (through != 5u) {
        const uint32_t seen = G_SEEN(through == 4u ? s.sprite : s.color[through]);
        word = mix_split(word, split_word(&s, desc, through, fine), 1.0f - (float)seen / 127.0f);
    }
#endif
    return word;
}

uint32_t khdays_r2d_dot(const KhR2dInstance *inst, const uint32_t *list, uint32_t count, int dot_x, int dot_y,
                        const uint32_t params[KHR2D_PARAM_WORDS], const uint32_t *desc, const uint8_t *bg, const uint8_t *obj,
                        const uint8_t *bgext, const uint8_t *objext, const uint32_t *hd, const uint32_t *l3d)
{
    uint32_t k, word, ft, ffx;
    if ((params[20] & KHR2D_PARAM_GATHER) != 0u) {
        return khdays_r2d_gather(inst, list, count, dot_x, dot_y, params, desc, bg, obj, bgext, objext, hd, l3d);
    }
    for (k = count; k > 0u; --k) {
        const KhR2dInstance *in = &inst[list[k - 1u]];
        if (is_marker(in)) { /* the 3D layer's place in the order */
            const uint32_t mask = dot_window_mask(params, dot_x, dot_y);
            const uint32_t a3 = marker_alpha(in, dot_x, dot_y, params, desc, l3d);
            uint32_t c1 = 0u, l1 = 5u, j;
            int found = 0;
            if (a3 == 0u) {
                continue; /* the 3D layer is not shown at this dot */
            }
            for (j = k - 1u; j > 0u && a3 < 31u;) {
                const KhR2dInstance *under = &inst[list[--j]];
                if (dot_record(under, dot_x, dot_y, 1, params, desc, bg, obj, bgext, objext, hd, &word, &ft, &ffx)) {
                    found = 1;
                    l1 = (under->flags >> KHR2D_LAYER_SHIFT) & 7u;
                    c1 = word & 0xffffffu;
                    break;
                }
            }
            return split_3d(params, desc, a3, mask, found, l1, c1);
        }
        if (dot_record(in, dot_x, dot_y, 0, params, desc, bg, obj, bgext, objext, hd, &word, &ft, &ffx)) {
            if (ft != 0u) {
                return fold_layer(inst, list, k - 1u, ft, ffx, dot_x, dot_y, params, desc, bg, obj, bgext, objext, hd);
            }
            if ((params[20] & R2D_PARAM_WALK) != 0u) {
                return blend_tail(inst, list, k - 1u, word, dot_x, dot_y, params, desc, bg, obj, bgext, objext, hd, l3d);
            }
            return word;
        }
    }
    return 0u;
}

/* the cells an instance's box touches, clipped to the screen: sx / sy carry KHR2D_BIAS, so (s >> 3) - 1 is the cell of dot
 * s - 8 whatever its sign. Returns 0 when the box misses the screen. */
static int cell_span(const KhR2dInstance *in, int *x0, int *x1, int *y0, int *y1)
{
    if (in->sx > 0xffffu || in->sy > 0xffffu) {
        return 0;
    }
    *x0 = (int)(in->sx >> 3) - 1;
    *x1 = (int)((in->sx + 7u) >> 3) - 1;
    *y0 = (int)(in->sy >> 3) - 1;
    *y1 = (int)((in->sy + 7u) >> 3) - 1;
#ifdef R2D_SABOTAGE_BINLAST /* the sabotage: a straddling instance loses its last column and row of cells */
    if (*x1 > *x0) {
        --*x1;
    }
    if (*y1 > *y0) {
        --*y1;
    }
#endif
    *x0 = *x0 < 0 ? 0 : *x0;
    *y0 = *y0 < 0 ? 0 : *y0;
    *x1 = *x1 > (int)KHR2D_CELLS_X - 1 ? (int)KHR2D_CELLS_X - 1 : *x1;
    *y1 = *y1 > (int)KHR2D_CELLS_Y - 1 ? (int)KHR2D_CELLS_Y - 1 : *y1;
    return *x0 <= *x1 && *y0 <= *y1;
}

uint32_t khdays_r2d_bin(const KhR2dInstance *inst, int n, uint32_t *bins)
{
    uint32_t fill[KHR2D_CELLS], total = 0u;
    int x0, x1, y0, y1, i, x, y;
    for (i = 0; i < (int)KHR2D_CELLS; ++i) {
        bins[2 * i + 1] = 0u;
    }
#ifdef R2D_SABOTAGE_EMPTYBIN /* the sabotage: an empty frame returns no words at all (a zero-size copy and binding) */
    if (n == 0) {
        return 0u;
    }
#endif
    for (i = 0; i < n; ++i) {
        if (cell_span(&inst[i], &x0, &x1, &y0, &y1)) {
            for (y = y0; y <= y1; ++y) {
                for (x = x0; x <= x1; ++x) {
                    ++bins[2u * ((uint32_t)y * KHR2D_CELLS_X + (uint32_t)x) + 1u];
                }
            }
        }
    }
    for (i = 0; i < (int)KHR2D_CELLS; ++i) { /* the lists, one after another */
        bins[2 * i] = KHR2D_BIN_HEAD + total;
        total += bins[2 * i + 1];
        fill[i] = 0u;
    }
    if (total > 4u * KHR2D_MAX_INSTANCES) { /* cannot happen for n <= KHR2D_MAX_INSTANCES: stay inside the block anyway */
        for (i = 0; i < (int)KHR2D_CELLS; ++i) {
            bins[2 * i + 1] = 0u;
        }
        return KHR2D_BIN_HEAD;
    }
    for (i = 0; i < n; ++i) { /* in draw order, so each list is too */
        if (cell_span(&inst[i], &x0, &x1, &y0, &y1)) {
            for (y = y0; y <= y1; ++y) {
                for (x = x0; x <= x1; ++x) {
                    const uint32_t c = (uint32_t)y * KHR2D_CELLS_X + (uint32_t)x;
                    bins[bins[2u * c] + fill[c]++] = (uint32_t)i;
                }
            }
        }
    }
    return KHR2D_BIN_HEAD + total;
}

uint32_t khdays_r2d_mark_cells(const KhR2dInstance *inst, int n, const uint32_t *desc, const uint32_t params[KHR2D_PARAM_WORDS], uint32_t *bins)
{
    const int all = (params[20] & KHR2D_PARAM_ALL) != 0u;
    uint32_t marked = 0u, c, i;
    (void)n;
    if ((params[20] & KHR2D_PARAM_GATHER) == 0u) {
        return 0u;
    }
    for (c = 0u; c < KHR2D_CELLS; ++c) {
        const uint32_t first = bins[2u * c], count = bins[2u * c + 1u];
        int need = all;
        for (i = 0u; i < count && !need; ++i) {
            const KhR2dInstance *in = &inst[bins[first + i]];
            if (((in->flags >> KHR2D_PM_SHIFT) & 3u) != KHR2D_PM_ELEMENT) {
                need = (in->at & KHR2D_AT_HD) != 0u;
            } else if (!is_marker(in)) {
#ifndef R2D_SABOTAGE_G9CELLS /* the sabotage: a direct image's cell left to the first shader */
                need = layer_direct(record(desc, (in->flags >> KHR2D_EL_INDEX_SHIFT) & 0xfffu));
#endif
            }
        }
        if (need) {
            bins[2u * c + 1u] |= KHR2D_CELL_GATHER;
            ++marked;
        }
    }
    return marked;
}

int khdays_r2d_extents(int n, uint32_t bin_words, uint32_t bin_at_bytes, uint32_t *records_bytes, uint32_t *bind_bytes,
                       uint32_t *copy_bytes)
{
    if (n < 0 || (uint32_t)n > KHR2D_MAX_INSTANCES || bin_words < KHR2D_BIN_HEAD || bin_words > KHR2D_BIN_WORDS ||
        bin_at_bytes < (uint32_t)n * (uint32_t)sizeof(KhR2dInstance)) {
        return 0;
    }
    *records_bytes = (uint32_t)(n > 0 ? n : 1) * (uint32_t)sizeof(KhR2dInstance);
    *copy_bytes = bin_words * 4u;
    *bind_bytes = bin_at_bytes + *copy_bytes;
    return *records_bytes != 0u && *copy_bytes != 0u && *bind_bytes != 0u;
}

int khdays_r2d_areas(const KhR2dAreas *areas, uint32_t block_bytes, uint32_t page[KHR2D_PAGE_WORDS])
{
    for (uint32_t k = 0; k < KHR2D_AREAS; ++k) {
        if ((areas->at[k] & 3u) != 0u || (areas->bytes[k] & 3u) != 0u || areas->at[k] > block_bytes ||
            areas->bytes[k] > block_bytes - areas->at[k]) {
            return 0;
        }
    }
    for (uint32_t k = 0; k < KHR2D_AREAS; ++k) {
        page[KHR2D_AREA_AT + k] = areas->at[k] / 4u;
#ifdef R2D_SABOTAGE_AREAS /* the sabotage: the size words are bytes, not words (the shader would read past an area) */
        page[KHR2D_AREA_AT + KHR2D_AREAS + k] = areas->bytes[k];
#else
        page[KHR2D_AREA_AT + KHR2D_AREAS + k] = areas->bytes[k] / 4u;
#endif
    }
    return 1;
}

/* ---- PICDIRTY: the cells' signatures (raster2d_draw.h) ---- */
static uint64_t sig_mix(uint64_t h, uint64_t w)
{
    h = (h ^ w) * 0x9e3779b97f4a7c15ull;
    return h ^ (h >> 32);
}

static uint64_t sig_bytes(uint64_t h, const uint8_t *from, uint32_t bytes) /* a multiple of 8 */
{
    for (uint32_t k = 0; k < bytes; k += 8u) {
        uint64_t w;
        memcpy(&w, from + k, 8);
        h = sig_mix(h, w);
    }
    return h;
}

/* the palettes in blocks, hashed when first asked for: 32 rows of 16 colours, 64 and 16 banks of 256 */
typedef struct {
    const KhR2dCellInput *in;
    uint64_t row[32], bgext[64], objext[16];
    uint8_t row_ok[32], bgext_ok[64], objext_ok[16];
    uint32_t el_key; /* the element whose pieces are being made (its index, slot kind and palette slot), + 1 */
    uint64_t el;
} SigPalettes;

static uint64_t sig_row(SigPalettes *p, uint32_t r)
{
    r &= 31u;
    if (!p->row_ok[r]) {
        p->row_ok[r] = 1;
        p->row[r] = sig_bytes(1u, (const uint8_t *)(p->in->desc + KHDAYS_DESC_WORDS + r * 8u), 32u);
    }
    return p->row[r];
}

static uint64_t sig_ext(SigPalettes *p, int obj, uint32_t bank)
{
    uint64_t *at = obj ? &p->objext[bank & 15u] : &p->bgext[bank & 63u];
    uint8_t *ok = obj ? &p->objext_ok[bank & 15u] : &p->bgext_ok[bank & 63u];
    if (!*ok) {
        *ok = 1;
        *at = sig_bytes(2u, (obj ? p->in->objext + (bank & 15u) * 512u : p->in->bgext + (bank & 63u) * 512u), 512u);
    }
    return *at;
}

/* the colours a tile's record can name: `count' from its parameter on */
static uint64_t sig_colours(SigPalettes *p, uint64_t h, uint32_t flags, uint32_t count)
{
    const uint32_t mode = (flags >> KHR2D_PM_SHIFT) & 3u, param = flags >> KHR2D_PARAM_SHIFT;
    if (mode == KHR2D_PM_DIRECT) {
        for (uint32_t r = param >> 4; r <= (param + count - 1u) >> 4; ++r) {
            h = sig_mix(h, sig_row(p, r));
        }
    } else {
        for (uint32_t b = param >> 9; b <= (param + 2u * count - 1u) >> 9; ++b) {
            h = sig_mix(h, sig_ext(p, mode == KHR2D_PM_OBJEXT, b));
        }
    }
    return h;
}

/* a picture: which one, its header in the HD buffer (where, how large, what kind) and how often it was filled */
static uint64_t sig_picture(const KhR2dCellInput *in, uint64_t h, uint32_t id)
{
    h = sig_mix(h, id);
#ifndef R2D_SABOTAGE_SIGFILL /* the sabotage: a refilled picture not seen */
    h = sig_mix(h, in->fills != NULL ? in->fills(id) : 0u);
#endif
    if (in->hd != NULL && (size_t)id * 4u + 4u <= in->hd_words) {
        h = sig_bytes(h, (const uint8_t *)(in->hd + (size_t)id * 4u), 16u);
    }
    return h;
}

static uint64_t sig_record(const KhR2dCellInput *in, SigPalettes *pal, const KhR2dInstance *i)
{
    const uint32_t flags = i->flags;
    uint64_t h = sig_mix(sig_mix(3u, i->sx | (uint64_t)i->sy << 32), i->at);
    if (((flags >> KHR2D_PM_SHIFT) & 3u) == KHR2D_PM_ELEMENT) {
        const uint32_t index = (flags >> KHR2D_EL_INDEX_SHIFT) & 0xfffu;
        const uint32_t ext = (flags >> KHR2D_EL_EXT_SHIFT) & 7u;
        const uint32_t *r;
        if (index == KHR2D_EL_MARKER) {
            return sig_mix(h, flags);
        }
        h = sig_mix(h, flags & ~(0xfffu << KHR2D_EL_INDEX_SHIFT)); /* the record itself, not its place in the list */
        if (pal->el_key == (index << 4 | ext << 1 | (flags & KHR2D_F_OBJ) >> 3) + 1u) {
            return sig_mix(h, pal->el); /* the same element's next piece */
        }
        pal->el_key = (index << 4 | ext << 1 | (flags & KHR2D_F_OBJ) >> 3) + 1u;
        r = in->desc + KHDAYS_DESC_WORDS + KHR2D_EL_AT + index * KE_WORDS;
        pal->el = sig_bytes(11u, (const uint8_t *)r, KE_WORDS * 4u);
        pal->el = sig_picture(in, pal->el, r[KE_IMAGE]);
        if ((r[KE_SLOT] & KES_DIRECT) == 0u) {
#ifndef R2D_SABOTAGE_SIGELPAL /* the sabotage: an element's palette not seen */
            const uint32_t half = (flags & KHR2D_F_OBJ) != 0u ? 16u : 0u;
            for (uint32_t k = 0; k < 16u; ++k) {
                pal->el = sig_mix(pal->el, sig_row(pal, half + k));
            }
            for (uint32_t k = 0; k < 16u && ext != 0u && half == 0u; ++k) {
                pal->el = sig_mix(pal->el, sig_ext(pal, 0, (ext - 1u) * 16u + k));
            }
#endif
        }
        return sig_mix(h, pal->el);
    }
    {
        const int obj = (flags & KHR2D_F_OBJ) != 0u, wide = (flags & KHR2D_F_256) != 0u;
        const uint32_t mask = in->params[obj ? 1 : 0], from = i->at & mask;
        const uint8_t *mem = obj ? in->obj : in->bg;
        const uint32_t bytes = wide ? 64u : 32u;
        h = sig_mix(h, flags);
#ifndef R2D_SABOTAGE_SIGTILE /* the sabotage: a tile's own texels not seen */
        for (uint32_t k = 0; k < bytes; k += 4u) {
            uint32_t w;
            memcpy(&w, mem + ((from + k) & mask & ~3u), 4);
            h = sig_mix(h, w);
        }
#endif
        if ((i->at & KHR2D_AT_HD) != 0u) {
            const uint32_t *map = obj ? in->obj_map : in->bg_map;
            const uint32_t entry = map != NULL ? map[from >> 5] : 0u;
            h = sig_mix(h, entry);
            h = sig_picture(in, h, (entry >> 20) - 1u);
            h = sig_colours(pal, h, flags, 256u);
        } else {
#ifndef R2D_SABOTAGE_SIGPAL /* the sabotage: a tile's palette not seen */
            h = sig_colours(pal, h, flags, wide ? 256u : 16u);
#endif
        }
    }
    return h;
}

/* the dots of 8 from `x' a window's columns take (win_x), a bit each */
static uint32_t sig_win_x(uint32_t win, uint32_t x)
{
    const uint32_t x1 = win & 0x1ffu, x2 = (win >> 16) & 0x1ffu;
    uint32_t bits = 0u;
    if ((win & 0x80000000u) != 0u) {
        return 0u;
    }
    for (uint32_t k = 0; k < 8u; ++k) {
        const uint32_t at = x + k;
        bits |= (uint32_t)((win & 0x40000000u) != 0u ? at >= x1 || at < x2 : at >= x1 && at < x2) << k;
    }
    return bits;
}

void khdays_r2d_cell_sigs(const KhR2dCellInput *in, uint64_t sig[KHR2D_CELLS])
{
    static uint64_t rec[KHR2D_MAX_INSTANCES];
    static SigPalettes pal;
    const uint32_t *desc = in->desc, *params = in->params;
    const int is3d = in->l3d != NULL && (desc[KD_FLAGS] & KDF_BG0_IS_3D) != 0u;
    const int gather = (params[20] & KHR2D_PARAM_GATHER) != 0u;
    uint64_t all = 5u;
    memset(&pal, 0, sizeof(pal));
    pal.in = in;
    /* what every cell reads: the masks, the windows' switches and masks, the effect, the blend and its coefficients, the backdrop, the
     * 3D's scroll, the layers' priorities, the scale. Not params[21] and [22] (the reads' bounds) nor the windows' places (below) */
    for (uint32_t k = 0; k < 6u; ++k) {
        all = sig_mix(all, params[k]);
    }
    all = sig_mix(sig_mix(all, params[20]), params[23]);
#ifndef R2D_SABOTAGE_SIGGLOBAL /* the sabotage: the blend's coefficients not seen */
    all = sig_mix(sig_mix(sig_mix(all, desc[KD_FLAGS]), desc[KD_BACKDROP]), desc[KD_COEF]);
#endif
    all = sig_mix(sig_mix(all, desc[KD_HOFS3D]), in->scale);
    for (uint32_t b = 0; b < 4u; ++b) {
        all = sig_mix(all, desc[KD_LAYERS + b * KD_LAYER_WORDS + KDL_KIND]);
    }
    for (int k = 0; k < in->n; ++k) {
        rec[k] = sig_record(in, &pal, &in->inst[k]);
    }
    for (uint32_t c = 0; c < KHR2D_CELLS; ++c) {
        const uint32_t cx = c % KHR2D_CELLS_X * 8u, cy = c / KHR2D_CELLS_X * 8u;
        const uint32_t first = in->bins[2u * c], word = in->bins[2u * c + 1u], count = word & KHR2D_CELL_COUNT;
        uint64_t h = sig_mix(all, word); /* the count, and which shader */
        int alpha = is3d && gather && (count != 0u || (word & KHR2D_CELL_GATHER) != 0u);
        for (uint32_t k = 0; k < count; ++k) {
            const uint32_t i = in->bins[first + k];
            const uint32_t flags = in->inst[i].flags;
            h = sig_mix(h, rec[i]);
            alpha |= is3d && ((flags >> KHR2D_PM_SHIFT) & 3u) == KHR2D_PM_ELEMENT &&
                     ((flags >> KHR2D_EL_INDEX_SHIFT) & 0xfffu) == KHR2D_EL_MARKER;
        }
#ifndef R2D_SABOTAGE_SIGWIN /* the sabotage: a window that moved not seen */
        for (uint32_t w = 0; w < 2u; ++w) { /* the windows where this cell is */
            const uint32_t rows = params[3] >> w & 1u ? params[8u + w * 6u + (cy >> 5)] >> (cy & 31u) & 255u : 0u;
            h = sig_mix(h, rows != 0u ? rows << 8 | sig_win_x(params[6u + w], cx) : 0u);
        }
#endif
        if (alpha) { /* the 3D as the shaders read it: how much of it shows, never its colour */
#ifndef R2D_SABOTAGE_SIG3D /* the sabotage: the 3D's alpha not seen */
            for (uint32_t y = 0; y < 8u; ++y) {
                uint64_t row = 0u;
                for (uint32_t x = 0; x < 8u; ++x) {
                    const uint32_t sx = (cx + x + desc[KD_HOFS3D]) & 511u;
                    row = row << 8 | (sx < 256u ? in->l3d[(cy + y) * 256u + sx] >> 24 & 0x3fu : 0x80u);
                }
                h = sig_mix(h, row);
            }
#endif
        }
        sig[c] = h;
    }
}

uint32_t khdays_r2d_keep_cells(uint32_t *bins, const uint64_t *was, const uint64_t *now, uint32_t refresh, uint32_t left[2])
{
    uint32_t kept = 0u;
    left[0] = left[1] = 0u;
    for (uint32_t c = 0; c < KHR2D_CELLS; ++c) {
        uint32_t *word = &bins[2u * c + 1u];
        if (was != NULL && was[c] == now[c] && c / KHR2D_CELLS_X != refresh) {
            *word = KHR2D_CELL_KEPT;
            ++kept;
        } else {
            ++left[(*word & KHR2D_CELL_GATHER) != 0u ? 1 : 0];
        }
    }
    return kept;
}

void khdays_r2d_quad_sigs(const uint32_t *quads, uint32_t n, uint32_t words, const uint64_t *keys, uint64_t common, uint64_t sig[KHR2D_CELLS])
{
    for (uint32_t k = 0; k < n; ++k) {
        const uint32_t *q = quads + (size_t)k * words;
        float b[4];
        int x0 = 0, y0 = 0, x1 = (int)KHR2D_CELLS_X - 1, y1 = (int)KHR2D_CELLS_Y - 1;
        uint64_t h = sig_mix(sig_mix(7u, keys[k]), common);
        memcpy(b, q, sizeof(b));
        for (uint32_t w = 0; w < words; ++w) {
            h = sig_mix(h, q[w]);
        }
        if (b[0] > -4096.0f && b[1] > -4096.0f && b[2] < 4096.0f && b[3] < 4096.0f && b[0] <= b[2] && b[1] <= b[3]) {
            const int l = (int)floorf(b[0]) - 1, t = (int)floorf(b[1]) - 1, r = (int)ceilf(b[2]) + 1, d = (int)ceilf(b[3]) + 1;
            if (r <= 0 || d <= 0 || l >= 256 || t >= 192) {
                continue;
            }
            x0 = l < 0 ? 0 : l / 8;
            y0 = t < 0 ? 0 : t / 8;
            x1 = (r - 1) / 8 < x1 ? (r - 1) / 8 : x1;
            y1 = (d - 1) / 8 < y1 ? (d - 1) / 8 : y1;
        }
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                uint64_t *s = &sig[(uint32_t)y * KHR2D_CELLS_X + (uint32_t)x];
                *s = sig_mix(*s, h);
            }
        }
    }
}
