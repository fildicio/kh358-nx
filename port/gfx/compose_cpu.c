/* The 2D composition on the CPU (see describe.h): compose.h run over the
 * game's memory as the game maps its banks. It is used for the check against
 * the reference renderer and for the tests; the GPU runs the same code
 * (port/shaders/compose2d.hlsl). */
#if defined(_MSC_VER) && !defined(__clang__)
#pragma runtime_checks("", off)
#pragma optimize("gt", on)
#endif

#include "describe.h"

#include <math.h>
#include <string.h>

typedef uint32_t uint;

/* Each thread's own: the game's thread checks the parts, the
 * host's composes the pixels the one-screen picture tells the situation from. */
#if defined(_MSC_VER)
#define KD_THREAD __declspec(thread)
#else
#define KD_THREAD _Thread_local
#endif
static KD_THREAD const uint32_t *kd_desc;
static KD_THREAD const KhdaysGfxMemory *kd_memory;
static KD_THREAD int kd_bg_area, kd_obj_area, kd_bgext_area, kd_objext_area;

static uint kd_read8(int area, uint address)
{
    const uint8_t *page = kd_memory->vram->page[area][address / KHDAYS_VRAM_PAGE];
    return page != NULL ? page[address % KHDAYS_VRAM_PAGE] : 0;
}

static uint kd_read16(int area, uint address)
{
    const uint8_t *page = kd_memory->vram->page[area][address / KHDAYS_VRAM_PAGE];
    return page != NULL ? (uint)(page[address % KHDAYS_VRAM_PAGE] | page[address % KHDAYS_VRAM_PAGE + 1] << 8) : 0;
}

static uint kd_pal16(uint index)
{
    const uint8_t *p = kd_memory->palette + ((kd_desc[KD_FLAGS] & KDF_ENGINE_B) ? 0x400 : 0) + 2 * index;
    return (uint)(p[0] | p[1] << 8);
}

static uint kd_vram16(uint address)
{
    const uint8_t *bank = kd_memory->bank[kd_desc[KD_VRAM] & 3];
    return bank != NULL ? (uint)(bank[address] | bank[address + 1] << 8) : 0;
}

static uint kd_3d(uint x, int line)
{
    return kd_memory->layer3d != NULL ? kd_memory->layer3d[line * 256 + (int)x] : 0;
}

/* The port's elements: their records, their images' texels and
 * what is left out, from the memory the caller gives. */
static uint kd_element(uint i)
{
    return kd_memory->elements != NULL ? kd_memory->elements[i] : 0;
}

static uint kd_el_texel(uint image, uint i)
{
    const uint32_t *texels = kd_memory->element_texels != NULL ? kd_memory->element_texels(image) : NULL;
    return texels != NULL ? texels[i] : 0;
}

static float kd_asfloat(uint u)
{
    float f;
    memcpy(&f, &u, sizeof(f));
    return f;
}

static uint kd_left_out_cell(uint cell)
{
    return kd_memory->left_out_cells != NULL ? (kd_memory->left_out_cells[cell >> 3] >> (cell & 7)) & 1u : 0u;
}

static uint kd_left_out_obj(uint i)
{
    return kd_memory->left_out_obj != NULL ? (kd_memory->left_out_obj[i >> 3] >> (i & 7)) & 1u : 0u;
}

#define KD_FN static inline
#define KD_VOID void
#define KD_DESC(i) (kd_desc[(i)])
#define KD_BG8(a) kd_read8(kd_bg_area, (a))
#define KD_BG16(a) kd_read16(kd_bg_area, (a))
#define KD_OBJ8(a) kd_read8(kd_obj_area, (a))
#define KD_OBJ16(a) kd_read16(kd_obj_area, (a))
#define KD_BGEXT16(a) kd_read16(kd_bgext_area, (a))
#define KD_OBJEXT16(a) kd_read16(kd_objext_area, (a))
#define KD_PAL16(i) kd_pal16((i))
#define KD_VRAM16(a) kd_vram16((a))
#define KD_3D(x, row) kd_3d((x), (row))
#define KD_3D_KNOWN (kd_memory->layer3d != NULL)
/* no tiles drawn instead: the DS's picture (kd_hd_none is 0, not a constant
 * the compiler sees through) */
#define KD_HD_BG(u) (kd_hd_none + 0u * (u))
#define KD_HD_OBJ(u) (kd_hd_none + 0u * (u))
#define KD_HD_FIRST(id) (0u * (id))
#define KD_HD_WIDTH(id) (0u * (id))
#define KD_HD_HEIGHT(id) (0u * (id))
#define KD_HD_INFO(id) (0u * (id))
#define KD_HD_TEXEL(i) (0u * (i))
#define KD_SUB_X 0.0f
#define KD_SUB_Y 0.0f
#define KD_PIXEL 1.0f
#define KD_HD_BILINEAR 0 /* the CPU's compose has no HD tiles; the bilinear branch never taken */
#define KD_HD_FAST 0
#define KD_ELEMENT(i) kd_element((i))
#define KD_EL_TEXEL(image, i) kd_el_texel((image), (i))
#define KD_ASFLOAT(u) kd_asfloat((u))
#define KD_LEFT_OUT_CELL(c) kd_left_out_cell((c))
#define KD_LEFT_OUT_OBJ(i) kd_left_out_obj((i))
/* The sprites that can show in the few pixels being composed (near_line, near_span): a bit a sprite, in OAM order. The
 * walk over all 128, and over every element, at each pixel was most of a picture's time (24 Dec: the results' two
 * screens 85 ms each time on the Switch). */
static KD_THREAD uint32_t kd_near[4];
#define KD_SPRITE_ROW(row, k) kd_near[(k)]
#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
static uint kd_lowest_bit(uint bits)
{
    unsigned long at;
    _BitScanForward(&at, bits);
    return (uint)at;
}
#define KD_LOWEST_BIT(bits) kd_lowest_bit((bits))
#else
#define KD_LOWEST_BIT(bits) ((uint)__builtin_ctz((bits)))
#endif
uint32_t kd_hd_none;

#include "compose.h"

static uint32_t to_rgb888(uint32_t c6)
{
    const uint32_t r = c6 & 63, g = (c6 >> 8) & 63, b = (c6 >> 16) & 63;
    return ((r << 2) | (r >> 4)) << 16 | ((g << 2) | (g >> 4)) << 8 | ((b << 2) | (b >> 4));
}

static void use(const uint32_t *desc, const KhdaysGfxMemory *memory)
{
    const int b = (desc[KD_FLAGS] & KDF_ENGINE_B) != 0;
    kd_memory = memory;
    kd_bg_area = b ? KHDAYS_AREA_BBG : KHDAYS_AREA_ABG;
    kd_obj_area = b ? KHDAYS_AREA_BOBJ : KHDAYS_AREA_AOBJ;
    kd_bgext_area = b ? KHDAYS_AREA_BBGEXT : KHDAYS_AREA_ABGEXT;
    kd_objext_area = b ? KHDAYS_AREA_BOBJEXT : KHDAYS_AREA_AOBJEXT;
    kd_desc = desc;
}

/* The opaque pixels of the tile map entry `entry` shows, bit py * 8 + px as it stands on the map (its flips done): the ones kd_text gives a
 * colour, index 0 being clear. */
static uint64_t tile_opaque(uint entry, uint chars, uint colours256)
{
    const uint tile = entry & 0x3ffu, bytes = colours256 != 0u ? 64u : 32u;
    const uint at = (chars + tile * bytes) & kd_bg_mask();
    const uint8_t *page = kd_memory->vram->page[kd_bg_area][at / KHDAYS_VRAM_PAGE];
    uint64_t words[8], any = 0, bits = 0;
    if (page == NULL) {
        return 0;
    }
    memcpy(words, page + at % KHDAYS_VRAM_PAGE, bytes); /* a tile lies whole in a page */
    for (uint i = 0; i < bytes / 8u; ++i) {
        any |= words[i];
    }
    if (any == 0) {
        return 0;
    }
    for (uint i = 0; i < bytes / 8u; ++i) {
        uint64_t v = words[i];
        if (colours256 != 0u) { /* eight pixels a word: each byte's any bit to its lowest, the eight gathered */
            v |= v >> 4;
            v |= v >> 2;
            v |= v >> 1;
            v &= 0x0101010101010101ull;
            bits |= ((v * 0x0102040810204080ull) >> 56) << (8u * i);
        } else { /* sixteen: each nibble's */
            v |= v >> 2;
            v |= v >> 1;
            v &= 0x1111111111111111ull;
            v = (v | v >> 3) & 0x0303030303030303ull;
            v = (v | v >> 6) & 0x000f000f000f000full;
            v = (v | v >> 12) & 0x000000ff000000ffull;
            bits |= ((v | v >> 24) & 0xffffull) << (16u * i);
        }
    }
    if (entry & 0x400u) {
        bits = (bits >> 1 & 0x5555555555555555ull) | (bits & 0x5555555555555555ull) << 1;
        bits = (bits >> 2 & 0x3333333333333333ull) | (bits & 0x3333333333333333ull) << 2;
        bits = (bits >> 4 & 0x0f0f0f0f0f0f0f0full) | (bits & 0x0f0f0f0f0f0f0f0full) << 4;
    }
    if (entry & 0x800u) {
        bits = (bits >> 8 & 0x00ff00ff00ff00ffull) | (bits & 0x00ff00ff00ff00ffull) << 8;
        bits = (bits >> 16 & 0x0000ffff0000ffffull) | (bits & 0x0000ffff0000ffffull) << 16;
        bits = bits >> 32 | bits << 32;
    }
    return bits;
}

/* The cells a text layer without mosaic covers, tile by tile: what kd_layer over each cell's 64 pixels says, at
 * most four tiles a cell instead. 0: not such a layer (nothing written). */
static int text_covers(int b, uint8_t cells[24][32])
{
    const uint base = KD_LAYERS + (uint)b * KD_LAYER_WORDS, kind = KD_DESC(base + KDL_KIND);
    const uint w = KD_DESC(base + KDL_WIDTH), h = KD_DESC(base + KDL_HEIGHT);
    const uint hofs = KD_DESC(base + KDL_HOFS), vofs = KD_DESC(base + KDL_VOFS);
    const uint map = KD_DESC(base + KDL_MAP), chars = KD_DESC(base + KDL_CHARS), colours256 = kind & KDL_256COLOURS;
    const uint fx = hofs & 7u, fy = vofs & 7u;
    /* the pixels of a tile from column fx on and from row fy on: the screen cell's own tile's share */
    const uint64_t right = (0xffull << fx & 0xffull) * 0x0101010101010101ull, down = ~0ull << (8u * fy);
    uint64_t tiles[2][33];
    if ((kind & 0xffu) != KDK_TEXT || (kind & KDL_MOSAIC) || kd_memory->left_out_cells != NULL || (chars & 63u) != 0u ||
        (map & 1u) != 0u) {
        return 0;
    }
    for (uint cy = 0; cy < 25u; ++cy) {
        const uint y = (cy * 8u + vofs) & (h - 1u);
        const uint screen = map + (y >> 8) * (w > 256u ? 2u : 1u) * 0x800u + ((y >> 3) & 31u) * 64u;
        uint64_t *row = tiles[cy & 1u];
        for (uint cx = 0; cx < 33u; ++cx) {
            const uint sx = (cx * 8u + hofs) & (w - 1u);
            row[cx] = tile_opaque(kd_bg16(screen + (sx >> 8) * 0x800u + ((sx >> 3) & 31u) * 2u), chars, colours256);
        }
        if (cy == 0u) {
            continue;
        }
        for (uint cx = 0; cx < 32u; ++cx) {
            const uint64_t *above = tiles[(cy - 1u) & 1u];
            const uint64_t shown = (((above[cx] & right) | (above[cx + 1u] & ~right)) & down) |
                                   (((row[cx] & right) | (row[cx + 1u] & ~right)) & ~down);
            cells[cy - 1u][cx] = shown != 0;
        }
    }
    return 1;
}

/* How many descriptions a cell is remembered as part of a piece across the middle after it last was: a
 * piece that blinks part of itself keeps its place while it does. LOCKED ON!'s words are off 20 to 24
 * descriptions at a time, its icon staying left of the middle; without this the icon went to the left
 * edge each time. A piece that only shrinks to one side follows it this much later. */
#define MIDDLE_KEPT 40

void khdays_gfx_describe_wide(uint32_t desc[KHDAYS_DESC_WORDS], const KhdaysGfxMemory *memory, int columns)
{
    static uint8_t covered[24][32], seen[24][32];
    static int8_t side[24][32];
    static int stack[24 * 32];
    /* the descriptions since each cell was last in a piece across the middle (MIDDLE_KEPT or more: not
     * lately), and this description's pieces across it */
    static uint8_t since_middle[24][32], across[24][32];
    static int middle_started;
    const uint32_t flags = desc[KD_FLAGS];
    desc[KD_WIDE] = 0;
    memset(desc + KD_SIDES, 0, 48 * sizeof(uint32_t));
    if (columns <= 256 || (flags & KDF_ENGINE_B) || (flags & KDF_DISPLAY_MASK) != 1 || (flags & KDF_FORCED_BLANK) ||
        !(flags & KDF_BG0_IS_3D) || !(flags & (1u << KDF_BG_ON_SHIFT))) {
        middle_started = 0; /* the pieces seen before are forgotten */
        return;
    }
    use(desc, memory);
    if (!middle_started) {
        memset(since_middle, MIDDLE_KEPT, sizeof(since_middle));
        middle_started = 1;
    }
    memset(seen, 0, sizeof(seen));
    memset(side, 0, sizeof(side));
    memset(across, 0, sizeof(across));
    {
        /* The cells layers 1-3 cover: ~150000 pixel reads, ~6 ms on the Switch's game thread, so kept
         * while a layer's words and the versions of only the pages its own map and its characters
         * occupy are the same (opacity reads no palette). Each layer holds alone: the dialog's text
         * bumps the pages no piece of the HUD reads, and the 3D's own scroll (KD_HOFS3D) is read by
         * no layer that can be cached here. */
        enum { PAGES = 8, WORDS = 3 + KD_LAYER_WORDS + PAGES };
        static uint32_t key[3][WORDS];
        static uint8_t key_valid[3];
        static uint8_t covered_l[3][24][32];
        memset(covered, 0, sizeof(covered));
        for (int b = 1; b < 4; ++b) {
            const uint base = KD_LAYERS + (uint)b * KD_LAYER_WORDS;
            uint32_t now[WORDS], pages[PAGES];
            const uint32_t kind = KD_DESC(base + KDL_KIND);
            int cacheable = memory->bg_versions != NULL && (kind & 0xffu) != KDK_3D, npages = 0;
            now[0] = flags;
            now[1] = desc[KD_MOSAIC];
            now[2] = kind;
            memcpy(now + 3, desc + base, KD_LAYER_WORDS * sizeof(uint32_t));
            if (cacheable) {
                /* the pages its map and its characters lie in, of the 32 its engine's BG memory has
                 * (KHDAYS_FRAME_VRAM_PAGE, display/frame_package.h) */
                const uint32_t map = KD_DESC(base + KDL_MAP), chars = KD_DESC(base + KDL_CHARS);
                const uint32_t wt = KD_DESC(base + KDL_WIDTH) / 8u, ht = KD_DESC(base + KDL_HEIGHT) / 8u;
                const uint32_t span = (kind & KDL_256COLOURS) != 0 ? 512u * 64u : 512u * 32u;
                const uint32_t holds[2][2] = {{map, wt * ht * 2u}, {chars, span}};
                for (int s = 0; s < 2; ++s) {
                    const uint32_t first = holds[s][0] / 0x4000u,
                                   last = (holds[s][0] + holds[s][1] - 1u) / 0x4000u;
                    for (uint32_t p = first; p <= last && p < 32u; ++p) {
                        int seen = 0;
                        for (int k = 0; k < npages; ++k)
                            seen |= pages[k] == p;
                        if (!seen && npages < PAGES)
                            pages[npages++] = p;
                    }
                }
                for (int k = 0; k < PAGES; ++k)
                    now[3 + KD_LAYER_WORDS + k] = k < npages ? memory->bg_versions[pages[k]] : 0u;
            }
            if (!cacheable || !key_valid[b - 1] || memcmp(now, key[b - 1], sizeof(now)) != 0) {
                memset(covered_l[b - 1], 0, sizeof(covered_l[b - 1]));
                const int by_tiles = (flags & (1u << (KDF_BG_ON_SHIFT + (uint)b))) && text_covers(b, covered_l[b - 1]);
                for (int cy = 0; cy < 24 && !by_tiles; ++cy) {
                    for (int cx = 0; cx < 32; ++cx) {
                        for (int i = 0; i < 64 && !covered_l[b - 1][cy][cx]; ++i) {
                            const int x = cx * 8 + (i & 7), y = cy * 8 + (i >> 3);
                            if ((flags & (1u << (KDF_BG_ON_SHIFT + (uint)b))) && (kd_layer(b, x, y) & KD_OPAQUE)) {
                                covered_l[b - 1][cy][cx] = 1;
                            }
                        }
                    }
                }
                memcpy(key[b - 1], now, sizeof(now));
                key_valid[b - 1] = (uint8_t)cacheable;
            }
            for (int cy = 0; cy < 24; ++cy) {
                for (int cx = 0; cx < 32; ++cx) {
                    covered[cy][cx] |= covered_l[b - 1][cy][cx];
                }
            }
        }
    }
    /* the pieces: each group of covered cells that touch, and its side */
    for (int cy = 0; cy < 24; ++cy) {
        for (int cx = 0; cx < 32; ++cx) {
            int top = 0, x0 = cx, x1 = cx;
            int8_t s;
            if (!covered[cy][cx] || seen[cy][cx]) {
                continue;
            }
            seen[cy][cx] = 1;
            stack[top++] = cy * 32 + cx;
            for (int i = 0; i < top; ++i) {
                static const int dx[4] = {-1, 1, 0, 0}, dy[4] = {0, 0, -1, 1};
                const int px = stack[i] % 32, py = stack[i] / 32;
                x0 = px < x0 ? px : x0;
                x1 = px > x1 ? px : x1;
                for (int k = 0; k < 4; ++k) {
                    const int nx = px + dx[k], ny = py + dy[k];
                    if (nx >= 0 && nx < 32 && ny >= 0 && ny < 24 && covered[ny][nx] && !seen[ny][nx]) {
                        seen[ny][nx] = 1;
                        stack[top++] = ny * 32 + nx;
                    }
                }
            }
            s = x1 < 16 ? -1 : x0 >= 16 ? 1 : 0;
            for (int i = 0; i < top; ++i) {
                across[stack[i] / 32][stack[i] % 32] = s == 0;
            }
            /* a piece on one side with cells in a piece across the middle a moment ago is taken for what is
             * left of that piece (the rest of it blinked off): it stays in the middle rather than jump to the
             * edge. (Only a piece across the middle itself renews that, so a piece kept here is not kept for
             * good.) */
            for (int i = 0; i < top && s != 0; ++i) {
                if (since_middle[stack[i] / 32][stack[i] % 32] < MIDDLE_KEPT) {
                    s = 0;
                }
            }
            for (int i = 0; i < top; ++i) {
                side[stack[i] / 32][stack[i] % 32] = s;
            }
        }
    }
    for (int cell = 0; cell < 24 * 32; ++cell) {
        uint8_t *since = &since_middle[cell / 32][cell % 32];
        if (across[cell / 32][cell % 32]) {
            *since = 0;
        } else if (*since < MIDDLE_KEPT) {
            ++*since;
        }
    }
    for (int cell = 0; cell < 24 * 32; ++cell) {
        const int8_t s = side[cell / 32][cell % 32];
        if (s != 0) {
            desc[KD_SIDES + cell / 16] |= (uint32_t)(s < 0 ? 1 : 2) << ((cell & 15) * 2);
        }
    }
    desc[KD_WIDE] = (uint32_t)(columns - 256) / 2;
}

/* A picture composed a few pixels at a time: only the sprites and the elements that can show in them are walked, in
 * their own order, so every pixel is the one the whole walk gives (tools/tests/compose_near_test.c). */
enum { NEAR_SPAN = 8, NEAR_ELEMENTS = 64 };
typedef struct Near {
    uint32_t desc[KHDAYS_DESC_WORDS];
    KhdaysGfxMemory memory;
    const KhdaysGfxMemory *whole;
    uint32_t sprites[4];                                   /* the line's */
    uint32_t line_elements[NEAR_ELEMENTS * KE_WORDS];      /* the line's, then the span's */
    uint32_t span_elements[NEAR_ELEMENTS * KE_WORDS];
    uint32_t on_line; /* how many; past NEAR_ELEMENTS (all_elements) every pixel walks them all */
    int all_elements;
} Near;
static KD_THREAD Near near_now;

static uint32_t near_elements(const uint32_t *from, uint32_t count, int x0, int x1, int line, uint32_t *to)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t *r = from + i * KE_WORDS;
        const float ex = kd_asfloat(r[KE_X]), ey = kd_asfloat(r[KE_Y]);
        const float ew = kd_asfloat(r[KE_W]), eh = kd_asfloat(r[KE_H]);
        /* kd_element_texel's own test, of the pixels x0..x1 - 1 together */
        if ((float)x1 <= ex || (float)line + 1.0f <= ey || (float)x0 >= ex + ew || (float)line >= ey + eh) {
            continue;
        }
        if (n == NEAR_ELEMENTS) {
            return NEAR_ELEMENTS + 1u;
        }
        memcpy(to + n * KE_WORDS, r, KE_WORDS * 4u);
        ++n;
    }
    return n;
}

static void near_begin(const uint32_t *desc, const KhdaysGfxMemory *memory)
{
    Near *const n = &near_now;
    memcpy(n->desc, desc, sizeof(n->desc));
    n->memory = *memory;
    n->whole = memory;
    use(n->desc, &n->memory);
}

static void near_line(const uint32_t *desc, int line)
{
    Near *const n = &near_now;
    memset(n->sprites, 0, sizeof(n->sprites));
    for (uint32_t i = 0; i < 128; ++i) {
        const uint32_t *s = desc + KD_SPRITES + i * KD_SPRITE_WORDS;
        const uint32_t box = s[KDS_BOX];
        if ((s[KDS_SIZE] & KDS_SHOWN) != 0u && (((uint32_t)line - (box & 0xffu)) & 0xffu) < ((box >> 16) & 0xffu)) {
            n->sprites[i >> 5] |= 1u << (i & 31u);
        }
    }
    n->all_elements = 0;
    n->on_line = 0;
    if (desc[KD_ELEMENTS] != 0u && n->whole->elements != NULL) {
        n->on_line = near_elements(n->whole->elements, desc[KD_ELEMENTS], 0, 256, line, n->line_elements);
        n->all_elements = n->on_line > NEAR_ELEMENTS;
    }
    n->memory.elements = n->all_elements ? n->whole->elements : n->span_elements;
    n->desc[KD_ELEMENTS] = n->all_elements ? desc[KD_ELEMENTS] : 0u;
}

static void near_span(const uint32_t *desc, int x0, int x1, int line)
{
    Near *const n = &near_now;
    for (uint32_t k = 0; k < 4; ++k) {
        uint32_t bits = n->sprites[k];
        kd_near[k] = 0;
        while (bits != 0u) {
            const uint32_t low = KD_LOWEST_BIT(bits);
            const uint32_t *s = desc + KD_SPRITES + (k * 32u + low) * KD_SPRITE_WORDS;
            const int at = (int)s[KDS_X], width = (int)((s[KDS_BOX] >> 8) & 0xffu);
            bits &= bits - 1u;
            if (at < x1 && at + width > x0) {
                kd_near[k] |= 1u << low;
            }
        }
    }
    if (!n->all_elements && n->on_line != 0u) {
        n->desc[KD_ELEMENTS] = near_elements(n->line_elements, n->on_line, x0, x1, line, n->span_elements);
    }
}

void khdays_gfx_compose_cpu(const uint32_t desc[KHDAYS_DESC_WORDS], const KhdaysGfxMemory *memory, uint32_t *out)
{
    khdays_gfx_compose_cpu_rect(desc, memory, out, 0, 0, 256, 192);
}

/* The one-screen picture's sources (Switch's window thread; the PC's GPU composes them on the
 * card): the screen as kd_pixel gives it with KDF_SPLIT -- the 2D apart from the 3D, 8 bits with
 * KDF_FINE -- which is K in bits 0-23 and 1 + F x 254 in bits 24-31 (compose.h's kd_split), the
 * form the one-screen pass's KO_SOURCE reads (shaders/onescreen.hlsl's upper2d/lower2d). */
void khdays_gfx_compose_cpu_split(const uint32_t desc[KHDAYS_DESC_WORDS], const KhdaysGfxMemory *memory,
                                  uint32_t *out)
{
    near_begin(desc, memory);
    for (int line = 0; line < 192; ++line) {
        near_line(desc, line);
        for (int x = 0; x < 256; ++x) {
            if (x % NEAR_SPAN == 0) {
                near_span(desc, x, x + NEAR_SPAN, line);
            }
            out[line * 256 + x] = kd_pixel(x, line);
        }
    }
}

void khdays_gfx_compose_cpu_rect(const uint32_t desc[KHDAYS_DESC_WORDS], const KhdaysGfxMemory *memory, uint32_t *out,
                                 int x0, int y0, int x1, int y1)
{
    x0 = x0 < 0 ? 0 : x0;
    y0 = y0 < 0 ? 0 : y0;
    x1 = x1 > 256 ? 256 : x1;
    y1 = y1 > 192 ? 192 : y1;
    near_begin(desc, memory);
    for (int line = y0; line < y1; ++line) {
        near_line(desc, line);
        for (int x = x0; x < x1; ++x) {
            if (x == x0 || x % NEAR_SPAN == 0) {
                near_span(desc, x, (x / NEAR_SPAN + 1) * NEAR_SPAN, line);
            }
            out[line * 256 + x] = to_rgb888(kd_pixel(x, line));
        }
    }
}

uint32_t khdays_gfx_pixel_cpu(const uint32_t desc[KHDAYS_DESC_WORDS], const KhdaysGfxMemory *memory, int x, int y)
{
    if (x < 0 || y < 0 || x >= 256 || y >= 192) {
        return 0;
    }
    use(desc, memory);
    memset(kd_near, 0xff, sizeof(kd_near)); /* every sprite, every element */
    return kd_pixel(x, y);
}
