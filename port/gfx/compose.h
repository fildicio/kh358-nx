/* One pixel of a screen's 2D, composed from its frame description (frame.h) the way the DS composes
 * what the game asked for. Shared C/HLSL: the CPU (compose_cpu.c) and the GPU (shaders/compose2d.hlsl)
 * run the same code; the includer defines KD_FN, KD_VOID, KD_DESC, the memories, palettes, 3D and
 * replacements' accessors (KD_*), and the types `uint`, `int` and `float` (docs/RENDERING.md). */

#define KD_OPAQUE 0x8000u

/* Said when the output pixel's place inside its DS pixel can decide the colour (a replacement's or an
 * element's texel), and what kd_pixel found at the pixel (its layers' colours, the topmost sprite): by them
 * compose2d.hlsl's pass at the DS's size tells the dots that are the same at every place. Nothing elsewhere. */
#ifndef KD_PLACE_USED
#define KD_PLACE_USED()
#endif
#ifndef KD_STACK_SEEN
#define KD_STACK_SEEN(color, spr)
#endif

KD_FN int kd_s16(uint v)
{
    return (int)((v & 0xffffu) ^ 0x8000u) - 0x8000;
}

KD_FN uint kd_bg_mask(KD_VOID)
{
    return (KD_DESC(KD_FLAGS) & KDF_ENGINE_B) ? 0x1ffffu : 0x7ffffu;
}

KD_FN uint kd_obj_mask(KD_VOID)
{
    return (KD_DESC(KD_FLAGS) & KDF_ENGINE_B) ? 0x1ffffu : 0x3ffffu;
}

KD_FN uint kd_bg8(uint a)
{
    return KD_BG8(a & kd_bg_mask());
}
KD_FN uint kd_bg16(uint a)
{
    return KD_BG16(a & kd_bg_mask() & ~1u);
}
KD_FN uint kd_obj8(uint a)
{
    return KD_OBJ8(a & kd_obj_mask());
}
KD_FN uint kd_obj16(uint a)
{
    return KD_OBJ16(a & kd_obj_mask() & ~1u);
}

/* --- Tiles drawn instead (HD 2D from mods; not the DS) ----------------------------------
 * A layer's or a sprite's colour is KD_OPAQUE | BGR555, or, from a replaced
 * tile in its own colours, KD_HD | RGB888 (red in bits 0-7). */
#define KD_HD 0x80000000u
#define KD_HD_INDEX 0x40000000u /* from kd_hd: a palette index whose colour is still to be looked up */

KD_FN uint kd_shown(uint c)
{
    return (c & (KD_OPAQUE | KD_HD)) != 0u ? 1u : 0u;
}
KD_FN uint kd_keep(uint c)
{
    return (c & KD_HD) != 0u ? c : (c & 0x7fffu);
}

KD_FN float kd_minf(float a, float b)
{
    return a < b ? a : b;
}
KD_FN float kd_maxf(float a, float b)
{
    return a > b ? a : b;
}

/* A replaced tile in the game's palette: KD_HD_INDEX | the index at (u, v), or 0 where it is clear. */
KD_FN uint kd_hd_index(uint id, uint tile, float u, float v)
{
    const uint info = KD_HD_INFO(id);
    const uint scale = (info >> 8) & 0xffu, columns = info >> 16, side = 8u * scale;
    uint x = (uint)(u * (float)scale), y = (uint)(v * (float)scale), texel;
    x = (x < side ? x : side - 1u) + (tile % columns) * side;
    y = (y < side ? y : side - 1u) + (tile / columns) * side;
    if (x >= KD_HD_WIDTH(id) || y >= KD_HD_HEIGHT(id)) {
        return 0u;
    }
    texel = KD_HD_TEXEL(KD_HD_FIRST(id) + y * KD_HD_WIDTH(id) + x);
    return (texel & 0xffu) != 0u ? KD_HD_INDEX | (texel & 0xffu) : 0u;
}

KD_FN float kd_floorf(float x)
{
    const float t = (float)(int)x;
    return t > x ? t - 1.0f : t;
}

KD_FN int kd_clampi(int x, int lo, int hi)
{
    return x < lo ? lo : x > hi ? hi : x;
}

/* Catmull-Rom's weight for a texel `d` texels from where it is read (0 from 2 on). */
KD_FN float kd_cubic(float d)
{
    const float x = d < 0.0f ? -d : d;
    return x < 1.0f ? (1.5f * x - 2.5f) * x * x + 1.0f : x < 2.0f ? ((-0.5f * x + 2.5f) * x - 4.0f) * x + 2.0f : 0.0f;
}

/* A replaced tile's colour under an output pixel `ru` x `rv` DS pixels wide at (u, v): the texels it
 * covers averaged, or, when it is smaller than a texel, a smooth Catmull-Rom blend of the 4 x 4 around
 * (the texel under it, sharp, for a sheet at the DS's own size).
 * KD_HD | the colour, how much shows through in bits 24-30 (KD_SEE_THROUGH); 0 where clear. */
KD_FN uint kd_hd_colour(uint id, uint tile, float u, float v, float ru, float rv)
{
    const uint info = KD_HD_INFO(id);
    const uint scale = (info >> 8) & 0xffu, columns = info >> 16;
    uint side = 8u * scale; /* a tile's texels across, in the copy read */
    uint width = KD_HD_WIDTH(id), height = KD_HD_HEIGHT(id), first = KD_HD_FIRST(id);
    float texels = kd_maxf(ru, rv) * (float)scale; /* texels under the pixel, across */
    float k, x0, x1, y0, y1, r = 0.0f, g = 0.0f, b = 0.0f, a = 0.0f, area = 0.0f;
    uint x, y, ox, oy, seen;
    if ((info & 8u) != 0u) {
        /* the next smaller copy while its texels still come from one tile each */
        while (texels >= 2.0f && (side & 1u) == 0u) {
            first += width * height;
            width = width > 1u ? width >> 1 : 1u;
            height = height > 1u ? height >> 1 : 1u;
            side >>= 1;
            texels *= 0.5f;
        }
    }
    k = (float)side / 8.0f; /* texels in a DS pixel */
    ox = (tile % columns) * side;
    oy = (tile / columns) * side;
    if (texels < 1.0f && scale == 1u) {
        /* a sheet at the DS's own size: its texels are DS pixels, drawn as the game's own are -- sharp, the
         * texel under the pixel (a 1x sheet blended as an HD one came out blurred) */
        const uint tx = (uint)kd_clampi((int)u, 0, 7), ty = (uint)kd_clampi((int)v, 0, 7);
        uint texel = 0u; /* past the picture: clear */
        if (ox + tx < width && oy + ty < height) {
            texel = KD_HD_TEXEL(first + (oy + ty) * width + ox + tx);
        }
        seen = (uint)((1.0f - (float)(texel >> 24) / 255.0f) * 127.0f + 0.5f);
        return seen >= 127u ? 0u : KD_HD | (seen << 24) | (texel & 0xffffffu);
    }
    if (texels < 1.0f) {
        /* drawn larger than its texels: the 4 x 4 round the pixel's centre, those past the tile's edge
         * read at its edge (the tile beside it in the sheet is not the one beside it on the screen) */
        const float fx = u * k - 0.5f, fy = v * k - 0.5f;
        const float bx = kd_floorf(fx), by = kd_floorf(fy);
        const int last = (int)side - 1;
        if (KD_HD_BILINEAR) {
            /* hd_2d_bilinear: the 2 x 2 round the centre, plain bilinear weights (4 taps, not 16).
             * At 2-3x magnification this is near-indistinguishable from Catmull-Rom on tile art and
             * ~4x less sampling work -- the 2D compose's dominant per-pixel cost. */
            const float sx = fx - bx, sy = fy - by; /* the fractional offset inside the 2 x 2 */
            for (int j = 0; j <= 1; ++j) {
                const float wy = j ? sy : 1.0f - sy;
                const uint ty = (uint)kd_clampi((int)by + j, 0, last);
                for (int i = 0; i <= 1; ++i) {
                    const float w = wy * (i ? sx : 1.0f - sx);
                    const uint tx = (uint)kd_clampi((int)bx + i, 0, last);
                    uint texel = 0u; /* past the picture: clear */
                    float ta;
                    area += w;
                    if (ox + tx < width && oy + ty < height) {
                        texel = KD_HD_TEXEL(first + (oy + ty) * width + ox + tx);
                    }
                    ta = w * (float)(texel >> 24);
                    r += ta * (float)(texel & 255u);
                    g += ta * (float)((texel >> 8) & 255u);
                    b += ta * (float)((texel >> 16) & 255u);
                    a += ta;
                }
            }
        } else {
        for (int j = -1; j <= 2; ++j) {
            const float wy = kd_cubic(fy - (by + (float)j));
            const uint ty = (uint)kd_clampi((int)by + j, 0, last);
            for (int i = -1; i <= 2; ++i) {
                const float w = wy * kd_cubic(fx - (bx + (float)i));
                const uint tx = (uint)kd_clampi((int)bx + i, 0, last);
                uint texel = 0u; /* past the picture: clear */
                float ta;
                area += w;
                if (ox + tx < width && oy + ty < height) {
                    texel = KD_HD_TEXEL(first + (oy + ty) * width + ox + tx);
                }
                ta = w * (float)(texel >> 24);
                r += ta * (float)(texel & 255u);
                g += ta * (float)((texel >> 8) & 255u);
                b += ta * (float)((texel >> 16) & 255u);
                a += ta;
            }
        }
        }
        x1 = x0 = 0.0f; /* the area's loop below reads none */
        y1 = y0 = 0.0f;
    } else {
        x0 = kd_maxf((u - 0.5f * ru) * k, 0.0f);
        x1 = kd_minf((u + 0.5f * ru) * k, (float)side);
        y0 = kd_maxf((v - 0.5f * rv) * k, 0.0f);
        y1 = kd_minf((v + 0.5f * rv) * k, (float)side);
    }
#define KD_HD_AREA_TAP(tx, ty, wy)                                                       \
    {                                                                                    \
        const float w = (wy) * (kd_minf((float)((tx) + 1u), x1) - kd_maxf((float)(tx), x0)); \
        area += w;                                                                       \
        if (ox + (tx) < width && oy + (ty) < height) { /* past the picture: clear */     \
            const uint texel = KD_HD_TEXEL(first + (oy + (ty)) * width + ox + (tx));     \
            const float ta = w * (float)(texel >> 24);                                   \
            r += ta * (float)(texel & 255u);                                             \
            g += ta * (float)((texel >> 8) & 255u);                                      \
            b += ta * (float)((texel >> 16) & 255u);                                     \
            a += ta;                                                                     \
        }                                                                                \
    }
    x = (uint)x0;
    y = (uint)y0;
    if (KD_HD_FAST && (float)(x + 2u) >= x1 && (float)(y + 2u) >= y1) {
        /* hd_2d_fast: the area at most 2 x 2 texels (the mip copy keeps it under 2 across), its taps
         * unrolled -- the loop below's very sums in its order, so the same bits, without its bounds */
        const int x_1 = (float)x < x1, x_2 = (float)(x + 1u) < x1;
        if ((float)y < y1) {
            const float wy = kd_minf((float)(y + 1u), y1) - kd_maxf((float)y, y0);
            if (x_1) KD_HD_AREA_TAP(x, y, wy)
            if (x_2) KD_HD_AREA_TAP(x + 1u, y, wy)
        }
        if ((float)(y + 1u) < y1) {
            const float wy = kd_minf((float)(y + 2u), y1) - kd_maxf((float)(y + 1u), y0);
            if (x_1) KD_HD_AREA_TAP(x, y + 1u, wy)
            if (x_2) KD_HD_AREA_TAP(x + 1u, y + 1u, wy)
        }
    } else {
        for (y = (uint)y0; (float)y < y1; ++y) {
            const float wy = kd_minf((float)(y + 1u), y1) - kd_maxf((float)y, y0);
            for (x = (uint)x0; (float)x < x1; ++x) {
                KD_HD_AREA_TAP(x, y, wy)
            }
        }
    }
#undef KD_HD_AREA_TAP
    if (a <= 0.0f || area <= 0.0f) {
        return 0u;
    }
    /* (Catmull-Rom's weights go below 0 and the sum above: kept within what a texel can be) */
    seen = (uint)((1.0f - kd_minf(a / (area * 255.0f), 1.0f)) * 127.0f + 0.5f);
    if (seen >= 127u) {
        return 0u;
    }
    return KD_HD | (seen << 24) | (uint)(kd_minf(kd_maxf(r / a, 0.0f), 255.0f) + 0.5f) |
           ((uint)(kd_minf(kd_maxf(g / a, 0.0f), 255.0f) + 0.5f) << 8) |
           ((uint)(kd_minf(kd_maxf(b / a, 0.0f), 255.0f) + 0.5f) << 16);
}

/* Replaced tile `entry` (a KD_HD_BG or KD_HD_OBJ word) at (u, v) inside its 8x8 tile, in DS pixels,
 * for an output pixel `ru` x `rv` DS pixels wide. Bitmaps are read by kd_hd_bitmap. */
#ifdef KD_EMPTY_MAP
/* gpu2d_empty (compose2d_split_empty.hlsl): the includer's KD_EMPTY_SUM(id) is picture id's summary's
 * first word (0: none) and KD_EMPTY_WORD(i) a word of it (host/switch/hd_empty.h's layout). */
KD_FN uint kd_empty_bit(uint at, uint bit)
{
    return (KD_EMPTY_WORD(at + 1u + (bit >> 5)) >> (bit & 31u)) & 1u;
}

/* Whether tile `tile` of sheet `id` is clear at every size kd_hd reads: then kd_hd gives 0 at every place,
 * so it is returned without marking the dot. */
KD_FN uint kd_empty_tile(uint id, uint tile)
{
    const uint at = KD_EMPTY_SUM(id);
    uint head;
    if (at == 0u) {
        return 0u;
    }
    head = KD_EMPTY_WORD(at);
    return (head >> 28) == 1u && tile < (head & 0xfffffffu) && kd_empty_bit(at, tile) == 0u ? 1u : 0u;
}
#endif

KD_FN uint kd_hd(uint entry, float u, float v, float ru, float rv)
{
#ifdef KD_EMPTY_MAP
    if (kd_empty_tile((entry >> 20) - 1u, entry & 0xfffffu) != 0u) {
        return 0u;
    }
#endif
    KD_PLACE_USED();
    const uint id = (entry >> 20) - 1u;
    const uint tile = entry & 0xfffffu;
    const uint info = KD_HD_INFO(id);
    if ((info & 4u) != 0u || (info >> 16) == 0u || ((info >> 8) & 0xffu) == 0u || u < 0.0f || v < 0.0f) {
        return 0u;
    }
    return (info & 1u) != 0u ? kd_hd_index(id, tile, u, v) : kd_hd_colour(id, tile, u, v, ru, rv);
}

/* The texel of a replaced bitmap (KHDAYS_REPLACEMENT_BITMAP: a movie's frame) for unit `entry`, at the
 * bitmap's byte `at`, with the output pixel at (fu, fv) inside its DS pixel: KD_HD | its colour, or 0.
 * Its info holds the 32-byte units per row in bits 8-15 and the rows in bits 16-31. */
KD_FN uint kd_hd_bitmap(uint entry, uint at, float fu, float fv)
{
    KD_PLACE_USED();
    const uint id = (entry >> 20) - 1u;
    const uint unit = entry & 0xfffffu;
    const uint info = KD_HD_INFO(id);
    const uint units = (info >> 8) & 0xffu, rows = info >> 16;
    const uint width = KD_HD_WIDTH(id), height = KD_HD_HEIGHT(id);
    uint x, y, texel;
    if ((info & 4u) == 0u || units == 0u || rows == 0u) {
        return 0u;
    }
    x = (uint)(((float)((unit % units) * 16u + ((at & 31u) >> 1)) + fu) * (float)width / (float)(units * 16u));
    y = (uint)(((float)(unit / units) + fv) * (float)height / (float)rows);
    if (x >= width || y >= height) {
        return 0u;
    }
    texel = KD_HD_TEXEL(KD_HD_FIRST(id) + y * width + x);
    return (texel >> 24) >= 128u ? KD_HD | (texel & 0xffffffu) : 0u;
}

/* Where inside its DS texel the output pixel falls: the fraction of an
 * affine coordinate (8 fractional bits) moved to the output pixel's place. */
KD_FN float kd_affine_sub(int at, int along_x, int along_y)
{
    const float f = ((float)at + (float)along_x * KD_SUB_X + (float)along_y * KD_SUB_Y) / 256.0f;
    return f - (float)floor(f);
}

/* How many DS pixels an output pixel spans along an affine picture's axis (steps in 8 fractional bits). */
KD_FN float kd_affine_reach(int along_x, int along_y)
{
    return (float)((along_x < 0 ? -along_x : along_x) + (along_y < 0 ? -along_y : along_y)) / 256.0f * KD_PIXEL;
}

/* --- A layer's colour at (x, row): KD_OPAQUE | BGR555, or 0 ------------------- */

KD_FN uint kd_ext_color(uint slot, uint pal, uint index)
{
    return KD_BGEXT16((slot * 0x2000u + pal * 512u + index * 2u) & 0x7ffeu) & 0x7fffu;
}

KD_FN uint kd_text(uint base, int x, int row)
{
    const uint kind = KD_DESC(base + KDL_KIND);
    const uint w = KD_DESC(base + KDL_WIDTH), h = KD_DESC(base + KDL_HEIGHT);
    const uint y = ((uint)row + KD_DESC(base + KDL_VOFS)) & (h - 1u);
    const uint sx = ((uint)x + KD_DESC(base + KDL_HOFS)) & (w - 1u);
    /* the map is laid out in 256x256 blocks: across first, then down */
    const uint screen = KD_DESC(base + KDL_MAP) + (y >> 8) * (w > 256u ? 2u : 1u) * 0x800u + ((y >> 3) & 31u) * 64u;
    const uint entry = kd_bg16(screen + (sx >> 8) * 0x800u + ((sx >> 3) & 31u) * 2u);
    const uint tile = entry & 0x3ffu;
    const uint px = (entry & 0x400u) ? 7u - (sx & 7u) : (sx & 7u);
    const uint py = (entry & 0x800u) ? 7u - (y & 7u) : (y & 7u);
    const uint chars = KD_DESC(base + KDL_CHARS);
    const uint slot = (kind >> KDL_EXT_SLOT_SHIFT) & 7u;
    const uint at = chars + tile * ((kind & KDL_256COLOURS) ? 64u : 32u);
    const uint hd = KD_HD_BG((at & kd_bg_mask()) >> 5);
    uint index;
    if (KD_LEFT_OUT_CELL((base - KD_LAYERS) / KD_LAYER_WORDS * KE_CELLS + (y >> 3) * 64u + (sx >> 3)) != 0u) {
        return 0u; /* left out: an element stands for it */
    }
    if (hd != 0u) {
        const float fu = (entry & 0x400u) ? 1.0f - KD_SUB_X : KD_SUB_X;
        const float fv = (entry & 0x800u) ? 1.0f - KD_SUB_Y : KD_SUB_Y;
        const uint r = kd_hd(hd, (float)px + fu, (float)py + fv, KD_PIXEL, KD_PIXEL);
        if ((r & KD_HD) != 0u) {
            return r;
        }
        index = r & 0xffu;
    } else if (kind & KDL_256COLOURS) {
        index = kd_bg8(at + py * 8u + px);
    } else {
        const uint pair = kd_bg8(at + py * 4u + px / 2u);
        index = (px & 1u) ? pair >> 4 : pair & 15u;
    }
    if (index == 0u) {
        return 0u;
    }
    if (kind & KDL_256COLOURS) {
        return KD_OPAQUE | (slot != 0u ? kd_ext_color(slot - 1u, entry >> 12, index) : (KD_PAL16(index) & 0x7fffu));
    }
    return KD_OPAQUE | (KD_PAL16((entry >> 12) * 16u + (index & 15u)) & 0x7fffu);
}

KD_FN uint kd_affine(uint base, int x, int row)
{
    const uint kind = KD_DESC(base + KDL_KIND);
    const uint k = kind & 0xffu;
    const int w = (int)KD_DESC(base + KDL_WIDTH), h = (int)KD_DESC(base + KDL_HEIGHT);
    const uint papb = KD_DESC(base + KDL_PAPB), pcpd = KD_DESC(base + KDL_PCPD);
    const int pa = kd_s16(papb), pb = kd_s16(papb >> 16), pc = kd_s16(pcpd), pd = kd_s16(pcpd >> 16);
    /* the reference point for this row, then the step along it */
    const int refx = (int)KD_DESC(base + KDL_REFX) + pb * row;
    const int refy = (int)KD_DESC(base + KDL_REFY) + pd * row;
    int px = (refx + pa * x) >> 8;
    int py = (refy + pc * x) >> 8;
    const uint chars = KD_DESC(base + KDL_CHARS), screen = KD_DESC(base + KDL_MAP);
    const uint slot = (kind >> KDL_EXT_SLOT_SHIFT) & 7u;
    if (kind & KDL_WRAP) {
        px = px & (w - 1);
        py = py & (h - 1);
    } else if (px < 0 || px >= w || py < 0 || py >= h) {
        return 0u;
    }
    if (k == KDK_AFFINE || k == KDK_AFFINE_EXT) {
        const uint entry = k == KDK_AFFINE ? kd_bg8(screen + (uint)((py >> 3) * (w >> 3) + (px >> 3)))
                                           : kd_bg16(screen + (uint)((py >> 3) * (w >> 3) + (px >> 3)) * 2u);
        const uint tx = (entry & 0x400u) && k == KDK_AFFINE_EXT ? 7u - (uint)(px & 7) : (uint)(px & 7);
        const uint ty = (entry & 0x800u) && k == KDK_AFFINE_EXT ? 7u - (uint)(py & 7) : (uint)(py & 7);
        const uint at = chars + (k == KDK_AFFINE ? entry : entry & 0x3ffu) * 64u;
        const uint hd = KD_HD_BG((at & kd_bg_mask()) >> 5);
        uint index;
        if (hd != 0u) {
            const float su = kd_affine_sub(refx + pa * x, pa, pb), sv = kd_affine_sub(refy + pc * x, pc, pd);
            const uint r = kd_hd(hd, (float)tx + ((entry & 0x400u) && k == KDK_AFFINE_EXT ? 1.0f - su : su),
                                 (float)ty + ((entry & 0x800u) && k == KDK_AFFINE_EXT ? 1.0f - sv : sv),
                                 kd_affine_reach(pa, pb), kd_affine_reach(pc, pd));
            if ((r & KD_HD) != 0u) {
                return r;
            }
            index = r & 0xffu;
        } else {
            index = kd_bg8(at + ty * 8u + tx);
        }
        if (index == 0u) {
            return 0u;
        }
        if (k == KDK_AFFINE) {
            return KD_OPAQUE | (KD_PAL16(index) & 0x7fffu);
        }
        return KD_OPAQUE | (slot != 0u ? kd_ext_color(slot - 1u, entry >> 12, index) : (KD_PAL16(index) & 0x7fffu));
    }
    if (k == KDK_BITMAP256 || k == KDK_LARGE_BITMAP) {
        const uint index = kd_bg8(KD_DESC(base + KDL_BITMAP) + (uint)(py * w + px));
        return index != 0u ? KD_OPAQUE | (KD_PAL16(index) & 0x7fffu) : 0u;
    }
    {
        const uint at = KD_DESC(base + KDL_BITMAP) + (uint)(py * w + px) * 2u;
        const uint hd = KD_HD_BG((at & kd_bg_mask()) >> 5);
        uint color;
        if (hd != 0u) {
            /* a movie's frame: the port's own picture of it */
            const uint r = kd_hd_bitmap(hd, at & kd_bg_mask(), kd_affine_sub(refx + pa * x, pa, pb),
                                        kd_affine_sub(refy + pc * x, pc, pd));
            if (r != 0u) {
                return r;
            }
        }
        color = kd_bg16(at);
        return (color & 0x8000u) ? color : 0u; /* bit 15 is its alpha */
    }
}

/* Layer b's colour at (x, row); with mosaic, the colour at the mosaic block's corner. */
KD_FN uint kd_layer(int b, int x, int row)
{
    const uint base = KD_LAYERS + (uint)b * KD_LAYER_WORDS;
    const uint kind = KD_DESC(base + KDL_KIND);
    const uint k = kind & 0xffu;
    if (k == KDK_NONE) {
        return 0u;
    }
    if (k == KDK_3D) {
        const uint sx = ((uint)x + KD_DESC(KD_HOFS3D)) & 511u;
        uint p;
        if (sx >= 256u) {
            return 0u;
        }
        p = KD_3D(sx, row);
        if (((p >> 24) & 31u) == 0u) {
            return 0u;
        }
        return KD_OPAQUE | ((p >> 1) & 31u) | (((p >> 9) & 31u) << 5) | (((p >> 17) & 31u) << 10);
    }
    if (kind & KDL_MOSAIC) {
        const uint mosaic = KD_DESC(KD_MOSAIC);
        const int mw = (int)(mosaic & 31u), mh = (int)((mosaic >> 8) & 31u);
        row = row - row % mh;
        x = x - x % mw;
    }
    return k == KDK_TEXT ? kd_text(base, x, row) : kd_affine(base, x, row);
}

KD_FN uint kd_alpha3d(int x, int row)
{
    const uint sx = ((uint)x + KD_DESC(KD_HOFS3D)) & 511u;
    return sx >= 256u ? 31u : ((KD_3D(sx, row) >> 24) & 31u);
}

/* Whether the 3D at (x, row) is a polygon the one-screen picture moved over
 * its 2D (the game over's orb, KHDAYS_G3D_OVER_2D: bit 29 of the 3D drawn).
 * On the DS it is somewhere else, so it is not that DS pixel's 3D. */
KD_FN uint kd_moved3d(int x, int row)
{
    const uint sx = ((uint)x + KD_DESC(KD_HOFS3D)) & 511u;
    return sx >= 256u ? 0u : ((KD_3D(sx, row) >> 29) & 1u);
}

/* --- The sprites at (x, row) --------------------------------------------------- */

typedef struct KdSprite {
    uint color; /* KD_OPAQUE | BGR555 of the topmost, or 0 */
    uint prio;
    uint mode;
    uint window; /* 1: a sprite-window sprite covers the pixel */
} KdSprite;

KD_FN uint kd_sprite_texel(uint flags, uint tile_word, uint w, uint tx, uint ty, float fu, float fv, float ru, float rv)
{
    const uint obj = KD_DESC(KD_OBJ);
    const uint mode = (flags >> KDS_MODE_SHIFT) & 3u;
    const uint tile = tile_word & 0x3ffu;
    const uint pal = (tile_word >> 12) & 15u;
    if (mode == 3u) {
        uint address, color, hd;
        if (obj & KDO_BITMAP_1D) {
            address = tile * ((obj & KDO_BITMAP_STEP256) ? 256u : 128u) + (ty * w + tx) * 2u;
        } else {
            const uint mask = (obj & KDO_BITMAP_WIDE) ? 0x1fu : 0x0fu;
            const uint width = (obj & KDO_BITMAP_WIDE) ? 256u : 128u;
            address = (tile & mask) * 0x10u + (tile & ~mask) * 0x80u + (ty * width + tx) * 2u;
        }
        hd = KD_HD_OBJ((address & kd_obj_mask()) >> 5);
        if (hd != 0u) {
            /* a movie's frame: the port's own picture of it */
            const uint r = kd_hd_bitmap(hd, address & kd_obj_mask(), fu, fv);
            if (r != 0u) {
                return r;
            }
        }
        color = kd_obj16(address);
        return (color & 0x8000u) ? color : 0u;
    }
    if (flags & KDS_256COLOURS) {
        uint address, index, hd;
        if (obj & KDO_TILE_1D) {
            address = tile * (32u << ((obj >> KDO_TILE_STEP_SHIFT) & 3u)) + ((ty >> 3) * (w >> 3) + (tx >> 3)) * 64u;
        } else {
            address = (tile & ~1u) * 32u + (ty >> 3) * 1024u + (tx >> 3) * 64u;
        }
        hd = KD_HD_OBJ((address & kd_obj_mask()) >> 5);
        if (hd != 0u) {
            const uint r = kd_hd(hd, (float)(tx & 7u) + fu, (float)(ty & 7u) + fv, ru, rv);
            if ((r & KD_HD) != 0u) {
                return r;
            }
            index = r & 0xffu;
        } else {
            index = kd_obj8(address + (ty & 7u) * 8u + (tx & 7u));
        }
        if (index == 0u) {
            return 0u;
        }
        if (obj & KDO_OBJ_EXT_PAL) {
            return KD_OPAQUE | (KD_OBJEXT16((pal * 512u + index * 2u) & 0x1ffeu) & 0x7fffu);
        }
        return KD_OPAQUE | (KD_PAL16(256u + index) & 0x7fffu);
    } else {
        uint address, pair, index, hd;
        if (obj & KDO_TILE_1D) {
            address = tile * (32u << ((obj >> KDO_TILE_STEP_SHIFT) & 3u)) + ((ty >> 3) * (w >> 3) + (tx >> 3)) * 32u;
        } else {
            address = tile * 32u + (ty >> 3) * 1024u + (tx >> 3) * 32u;
        }
        hd = KD_HD_OBJ((address & kd_obj_mask()) >> 5);
        if (hd != 0u) {
            const uint r = kd_hd(hd, (float)(tx & 7u) + fu, (float)(ty & 7u) + fv, ru, rv);
            if ((r & KD_HD) != 0u) {
                return r;
            }
            index = r & 15u;
        } else {
            pair = kd_obj8(address + (ty & 7u) * 4u + (tx & 7u) / 2u);
            index = (tx & 1u) ? pair >> 4 : pair & 15u;
        }
        if (index == 0u) {
            return 0u;
        }
        return KD_OPAQUE | (KD_PAL16(256u + pal * 16u + index) & 0x7fffu);
    }
}

KD_FN KdSprite kd_sprites(int x, int row)
{
    KdSprite acc;
    int i;
    acc.color = 0u;
    acc.prio = 0u;
    acc.mode = 0u;
    acc.window = 0u;
#ifdef KD_SPRITE_ROW
    /* only the sprites whose box reaches the row (KD_SPRITE_ROW: four words of 32, a bit a sprite), in OAM order */
    for (uint k = 0u; k < 4u; ++k) {
        uint bits = KD_SPRITE_ROW(row, k);
        while (bits != 0u) {
            i = (int)(k * 32u + KD_LOWEST_BIT(bits));
            bits &= bits - 1u;
#else
    for (i = 0; i < 128; ++i) {
#endif
        const uint base = KD_SPRITES + (uint)i * KD_SPRITE_WORDS;
        const uint size = KD_DESC(base + KDS_SIZE);
        uint box, dy, bw, bh, w, h, tx, ty, color, mode, prio;
        float fu, fv, ru = KD_PIXEL, rv = KD_PIXEL;
        int dx;
        if (!(size & KDS_SHOWN) || KD_LEFT_OUT_OBJ((uint)i) != 0u) {
            continue;
        }
        box = KD_DESC(base + KDS_BOX);
        bw = (box >> 8) & 0xffu;
        bh = (box >> 16) & 0xffu;
        dy = ((uint)row - (box & 0xffu)) & 0xffu;
        dx = x - (int)KD_DESC(base + KDS_X);
        if (dy >= bh || dx < 0 || dx >= (int)bw) {
            continue;
        }
        w = size & 0xffu;
        h = (size >> 8) & 0xffu;
        if (size & KDS_AFFINE) {
            const uint papb = KD_DESC(base + KDS_PAPB), pcpd = KD_DESC(base + KDS_PCPD);
            const int rx = dx - (int)(bw / 2u), ry = (int)dy - (int)(bh / 2u);
            const int ax = ((kd_s16(papb) * rx + kd_s16(papb >> 16) * ry) >> 8) + (int)(w / 2u);
            const int ay = ((kd_s16(pcpd) * rx + kd_s16(pcpd >> 16) * ry) >> 8) + (int)(h / 2u);
            if (ax < 0 || ax >= (int)w || ay < 0 || ay >= (int)h) {
                continue;
            }
            tx = (uint)ax;
            ty = (uint)ay;
            fu = kd_affine_sub(kd_s16(papb) * rx + kd_s16(papb >> 16) * ry, kd_s16(papb), kd_s16(papb >> 16));
            fv = kd_affine_sub(kd_s16(pcpd) * rx + kd_s16(pcpd >> 16) * ry, kd_s16(pcpd), kd_s16(pcpd >> 16));
            ru = kd_affine_reach(kd_s16(papb), kd_s16(papb >> 16));
            rv = kd_affine_reach(kd_s16(pcpd), kd_s16(pcpd >> 16));
        } else {
            tx = (size & KDS_HFLIP) ? w - 1u - (uint)dx : (uint)dx;
            ty = (size & KDS_VFLIP) ? h - 1u - dy : dy;
            fu = (size & KDS_HFLIP) ? 1.0f - KD_SUB_X : KD_SUB_X;
            fv = (size & KDS_VFLIP) ? 1.0f - KD_SUB_Y : KD_SUB_Y;
        }
        color = kd_sprite_texel(size, KD_DESC(base + KDS_TILE), w, tx, ty, fu, fv, ru, rv);
        if (color == 0u) {
            continue;
        }
        mode = (size >> KDS_MODE_SHIFT) & 3u;
        if (mode == 2u) {
            acc.window = 1u;
            continue;
        }
        prio = (size >> KDS_PRIO_SHIFT) & 3u;
        /* the lowest priority value wins; on a tie, the first sprite in OAM order */
        if (kd_shown(acc.color) == 0u || prio < acc.prio) {
            acc.color = color;
            acc.prio = prio;
            acc.mode = mode;
        }
#ifdef KD_SPRITE_ROW
        }
#endif
    }
    return acc;
}

/* --- Windows, blending, brightness ---------------------------------------------- */

KD_FN uint kd_window_x(uint win, int x)
{
    uint x1, x2;
    if (win & KDW_NONE) {
        return 0u;
    }
    x1 = win & 0x1ffu;
    x2 = (win >> 16) & 0x1ffu;
    if (win & KDW_WRAPS) {
        return ((uint)x >= x1 || (uint)x < x2) ? 1u : 0u;
    }
    return ((uint)x >= x1 && (uint)x < x2) ? 1u : 0u;
}

KD_FN uint kd_window_y(uint window, int row)
{
    return (KD_DESC(KD_WINY + window * 6u + (uint)row / 32u) >> ((uint)row & 31u)) & 1u;
}

KD_FN uint kd_channel(uint c, uint shift)
{
    return (c >> shift) & 31u;
}

KD_FN uint kd_blend(uint a, uint b, uint eva, uint evb)
{
    uint acc = 0u;
    uint shift;
    for (shift = 0u; shift < 15u; shift += 5u) {
        const uint v = (kd_channel(a, shift) * eva + kd_channel(b, shift) * evb) >> 4;
        acc |= (v > 31u ? 31u : v) << shift;
    }
    return acc;
}

KD_FN uint kd_brighten(uint a, uint evy)
{
    uint acc = 0u;
    uint shift;
    for (shift = 0u; shift < 15u; shift += 5u) {
        const uint v = kd_channel(a, shift);
        acc |= (v + (((31u - v) * evy) >> 4)) << shift;
    }
    return acc;
}

KD_FN uint kd_darken(uint a, uint evy)
{
    uint acc = 0u;
    uint shift;
    for (shift = 0u; shift < 15u; shift += 5u) {
        const uint v = kd_channel(a, shift);
        acc |= (v - ((v * evy) >> 4)) << shift;
    }
    return acc;
}

/* The master brightness on the 6-bit intensities: R in bits 0-5, G 8-13, B 16-21. */
KD_FN uint kd_bright(uint color, uint master)
{
    const uint factor = master & 31u;
    const uint mode = (master >> 14) & 3u;
    uint acc = 0u;
    uint n;
    for (n = 0u; n < 3u; ++n) {
        const uint c5 = kd_channel(color, 5u * n);
        uint c = c5 != 0u ? c5 * 2u + 1u : 0u;
        if (mode == 1u) {
            c += (63u - c) * factor / 16u;
        } else if (mode == 2u) {
            c -= c * factor / 16u;
        }
        acc |= c << (8u * n);
    }
    return acc;
}

/* --- In 8 bits per channel (KDF_FINE: when HD textures are drawn; not the DS) -------
 * RGB888 with red in bits 0-7, green 8-15, blue 16-23: the same effects on
 * wider channels. */

KD_FN uint kd_fine(uint bgr555)
{
    uint acc = 0u;
    uint n;
    for (n = 0u; n < 3u; ++n) {
        const uint c = kd_channel(bgr555, 5u * n);
        acc |= ((c << 3) | (c >> 2)) << (8u * n);
    }
    return acc;
}

KD_FN uint kd_blend8(uint a, uint b, uint eva, uint evb)
{
    uint acc = 0u;
    uint shift;
    for (shift = 0u; shift < 24u; shift += 8u) {
        const uint v = (((a >> shift) & 255u) * eva + ((b >> shift) & 255u) * evb) >> 4;
        acc |= (v > 255u ? 255u : v) << shift;
    }
    return acc;
}

KD_FN uint kd_brighten8(uint a, uint evy)
{
    uint acc = 0u;
    uint shift;
    for (shift = 0u; shift < 24u; shift += 8u) {
        const uint v = (a >> shift) & 255u;
        acc |= (v + (((255u - v) * evy) >> 4)) << shift;
    }
    return acc;
}

KD_FN uint kd_darken8(uint a, uint evy)
{
    uint acc = 0u;
    uint shift;
    for (shift = 0u; shift < 24u; shift += 8u) {
        const uint v = (a >> shift) & 255u;
        acc |= (v - ((v * evy) >> 4)) << shift;
    }
    return acc;
}

KD_FN uint kd_bright8(uint color, uint master)
{
    const uint factor = master & 31u;
    const uint mode = (master >> 14) & 3u;
    uint acc = 0u;
    uint shift;
    for (shift = 0u; shift < 24u; shift += 8u) {
        uint c = (color >> shift) & 255u;
        if (mode == 1u) {
            c += (255u - c) * factor / 16u;
        } else if (mode == 2u) {
            c -= c * factor / 16u;
        }
        acc |= c << shift;
    }
    return acc;
}

#define KD_LAYER_SPRITE 4u
#define KD_LAYER_BACKDROP 5u

/* What the windows let show at (x, row): layers 0-3 in bits 0-3, the sprites
 * in bit 4, and the colour effects in bit 5. */
KD_FN uint kd_mask(int x, int row, uint sprite_window)
{
    const uint windows = (KD_DESC(KD_FLAGS) >> KDF_WIN_ON_SHIFT) & 7u;
    uint mask = 0x3fu;
    if (windows != 0u) {
        const uint winin = KD_DESC(KD_WININ), winout = KD_DESC(KD_WINOUT);
        mask = winout & 0x3fu;
        if ((windows & 4u) && sprite_window != 0u) {
            mask = (winout >> 8) & 0x3fu;
        }
        if ((windows & 2u) && kd_window_y(1u, row) != 0u && kd_window_x(KD_DESC(KD_WIN1X), x) != 0u) {
            mask = (winin >> 8) & 0x3fu;
        }
        if ((windows & 1u) && kd_window_y(0u, row) != 0u && kd_window_x(KD_DESC(KD_WIN0X), x) != 0u) {
            mask = winin & 0x3fu;
        }
    }
    return mask;
}

/* Composes the pixel from the layers' colours, the topmost sprite, the window mask and the 3D's alpha:
 * the first two things that show in priority order, with the effects applied. BGR555 before the
 * master brightness; with KDF_FINE RGB888, the 3D layer's own 8-bit colour `fine3d`. */
KD_FN uint kd_compose(uint color[4], KdSprite spr, uint mask, uint alpha3d, uint fine3d)
{
    const uint flags = KD_DESC(KD_FLAGS);
    const uint blendw = KD_DESC(KD_BLEND), coef = KD_DESC(KD_COEF);
    const uint eva = coef & 31u, evb = (coef >> 8) & 31u, evy = (coef >> 16) & 31u;
    const uint effect = (blendw >> 16) & 3u;
    uint layer0 = KD_LAYER_BACKDROP, layer1 = KD_LAYER_BACKDROP;
    uint c0 = KD_DESC(KD_BACKDROP), c1 = KD_DESC(KD_BACKDROP);
    uint found = 0u;
    uint result, p;
    int b;
    for (p = 0u; p < 4u && found < 2u; ++p) {
        if (kd_shown(spr.color) != 0u && spr.prio == p && (mask & 0x10u)) {
            if (found == 0u) {
                layer0 = KD_LAYER_SPRITE;
                c0 = kd_keep(spr.color);
            } else {
                layer1 = KD_LAYER_SPRITE;
                c1 = kd_keep(spr.color);
            }
            ++found;
        }
        for (b = 0; b < 4 && found < 2u; ++b) {
            const uint prio = (KD_DESC(KD_LAYERS + (uint)b * KD_LAYER_WORDS + KDL_KIND) >> 8) & 3u;
            if (prio == p && kd_shown(color[b]) != 0u && (mask & (1u << (uint)b))) {
                if (found == 0u) {
                    layer0 = (uint)b;
                    c0 = kd_keep(color[b]);
                } else {
                    layer1 = (uint)b;
                    c1 = kd_keep(color[b]);
                }
                ++found;
            }
        }
    }
    if ((flags & KDF_FINE) != 0u) {
        const uint is3d = (flags & KDF_BG0_IS_3D) != 0u ? 1u : 0u;
        const uint second = (blendw >> 8) & (1u << layer1);
        const uint f0 = is3d != 0u && layer0 == 0u ? fine3d : (c0 & KD_HD) != 0u ? c0 & 0xffffffu : kd_fine(c0);
        const uint f1 = is3d != 0u && layer1 == 0u ? fine3d : (c1 & KD_HD) != 0u ? c1 & 0xffffffu : kd_fine(c1);
        if (is3d != 0u && layer0 == 0u && second != 0u && (alpha3d < 31u || (effect == 1u && (blendw & 1u)))) {
            return alpha3d < 31u ? kd_blend8(f0, f1, alpha3d / 2u, 16u - alpha3d / 2u) : f0;
        }
        if (mask & 0x20u) {
            if (layer0 == KD_LAYER_SPRITE && (spr.mode == 1u || spr.mode == 3u) && second != 0u) {
                return kd_blend8(f0, f1, eva, evb);
            }
            if (blendw & (1u << layer0)) {
                if (effect == 1u && second != 0u)
                    return kd_blend8(f0, f1, eva, evb);
                if (effect == 2u)
                    return kd_brighten8(f0, evy);
                if (effect == 3u)
                    return kd_darken8(f0, evy);
            }
        }
        return f0;
    }
    /* a replaced tile's own colour, cut down to the DS's 5 bits */
    if ((c0 & KD_HD) != 0u) {
        c0 = ((c0 >> 3) & 31u) | (((c0 >> 11) & 31u) << 5) | (((c0 >> 19) & 31u) << 10);
    }
    if ((c1 & KD_HD) != 0u) {
        c1 = ((c1 >> 3) & 31u) | (((c1 >> 11) & 31u) << 5) | (((c1 >> 19) & 31u) << 10);
    }
    {
        const uint is3d = (flags & KDF_BG0_IS_3D) != 0u ? 1u : 0u;
        const uint second = (blendw >> 8) & (1u << layer1);
        if (is3d != 0u && layer0 == 0u && second != 0u && (alpha3d < 31u || (effect == 1u && (blendw & 1u)))) {
            /* the 3D over a second target blends by its own alpha, never
             * BLDALPHA's (GBATEK: probably EVA = A/2, EVB = 16 - A/2): an
             * opaque 3D pixel stays itself */
            result = alpha3d < 31u ? kd_blend(c0, c1, alpha3d / 2u, 16u - alpha3d / 2u) : c0;
        } else {
            result = c0;
            if (mask & 0x20u) {
                if (layer0 == KD_LAYER_SPRITE && (spr.mode == 1u || spr.mode == 3u) && second != 0u) {
                    result = kd_blend(c0, c1, eva, evb);
                } else if (blendw & (1u << layer0)) {
                    if (effect == 1u && second != 0u) {
                        result = kd_blend(c0, c1, eva, evb);
                    } else if (effect == 2u) {
                        result = kd_brighten(c0, evy);
                    } else if (effect == 3u) {
                        result = kd_darken(c0, evy);
                    }
                }
            }
        }
    }
    return result;
}

/* --- The 2D without the 3D (KDF_SPLIT) ------------------------- */

/* The two topmost layers that show at the pixel, as kd_compose picks them. */
typedef struct KdTop {
    uint layer0;
    uint layer1;
} KdTop;

KD_FN KdTop kd_top(uint color[4], KdSprite spr, uint mask)
{
    KdTop t;
    uint found = 0u, p;
    int b;
    t.layer0 = KD_LAYER_BACKDROP;
    t.layer1 = KD_LAYER_BACKDROP;
    for (p = 0u; p < 4u && found < 2u; ++p) {
        if (kd_shown(spr.color) != 0u && spr.prio == p && (mask & 0x10u)) {
            if (found == 0u) {
                t.layer0 = KD_LAYER_SPRITE;
            } else {
                t.layer1 = KD_LAYER_SPRITE;
            }
            ++found;
        }
        for (b = 0; b < 4 && found < 2u; ++b) {
            const uint prio = (KD_DESC(KD_LAYERS + (uint)b * KD_LAYER_WORDS + KDL_KIND) >> 8) & 3u;
            if (prio == p && kd_shown(color[b]) != 0u && (mask & (1u << (uint)b))) {
                if (found == 0u) {
                    t.layer0 = (uint)b;
                } else {
                    t.layer1 = (uint)b;
                }
                ++found;
            }
        }
    }
    return t;
}

/* The pixel with the 3D's colour X left unknown, for the one-screen pass: the screen shows K + F x X,
 * K in bits 0-23 and in bits 24-31 0 where the 2D does not show over the 3D, else 1 + F x 254. Every
 * blend with the 3D is linear in X, so K and F come from composing with the 3D black and white. With
 * KD_3D_KNOWN the 3D counts as drawn at the pixel. No master brightness (docs/RENDERING.md). */
KD_FN uint kd_split(uint color[4], KdSprite spr, uint mask, int x, int row)
{
    const uint flags = KD_DESC(KD_FLAGS);
    const uint is3d = (flags & KDF_BG0_IS_3D) != 0u && (flags & (1u << KDF_BG_ON_SHIFT)) != 0u ? 1u : 0u;
    const uint blendw = KD_DESC(KD_BLEND);
    const uint a3 = is3d != 0u && KD_3D_KNOWN ? (kd_moved3d(x, row) != 0u ? 0u : kd_alpha3d(x, row)) : 31u;
    uint k, w, f;
    KdTop t;
    if (is3d != 0u) {
        color[0] = a3 != 0u ? KD_OPAQUE : 0u;
    }
    t = kd_top(color, spr, mask);
    if (is3d != 0u && t.layer0 == 0u && t.layer1 == KD_LAYER_BACKDROP && a3 < 31u &&
        ((blendw >> 8) & (1u << KD_LAYER_BACKDROP)) != 0u) {
        /* the 3D, translucent, over the backdrop: blended by its alpha as kd_compose does (the
         * backdrop's share, and the 3D's factor) -- drawn whole it would lose its soft edges */
        const uint eva = a3 / 2u, bd = kd_fine(KD_DESC(KD_BACKDROP) & 0x7fffu);
        uint kb = 0u;
        for (uint sh = 0u; sh < 24u; sh += 8u) {
            kb |= (((bd >> sh) & 255u) * (16u - eva) / 16u) << sh;
        }
        return kb | ((1u + (eva * 254u + 8u) / 16u) << 24);
    }
    if (t.layer0 == KD_LAYER_BACKDROP ||
        (is3d != 0u && t.layer0 == 0u && (a3 >= 31u || t.layer1 == KD_LAYER_BACKDROP))) {
        return 0u;
    }
    if (is3d != 0u && t.layer1 == 0u && (mask & 0x20u) && ((blendw >> 8) & 1u) != 0u) {
        const uint semi = t.layer0 == KD_LAYER_SPRITE && (spr.mode == 1u || spr.mode == 3u) ? 1u : 0u;
        const uint alpha = (blendw & (1u << t.layer0)) != 0u && ((blendw >> 16) & 3u) == 1u ? 1u : 0u;
        if ((semi != 0u || alpha != 0u) && (KD_DESC(KD_COEF) & 31u) == 0u && ((KD_DESC(KD_COEF) >> 8) & 31u) >= 16u) {
            return 0u;
        }
    }
    k = kd_compose(color, spr, mask, a3, 0u);
    w = k;
    if (is3d != 0u && a3 != 0u) {
        color[0] = KD_OPAQUE | 0x7fffu;
        w = kd_compose(color, spr, mask, a3, 0xffffffu);
    }
    if ((flags & KDF_FINE) == 0u) {
        k = kd_fine(k & 0x7fffu);
        w = kd_fine(w & 0x7fffu);
    }
    f = ((w >> 8) & 255u) > ((k >> 8) & 255u) ? ((w >> 8) & 255u) - ((k >> 8) & 255u) : 0u;
    return (k & 0xffffffu) | ((1u + (f * 254u + 127u) / 255u) << 24);
}

/* --- The port's elements (gfx/elements.h) -------------------------------- */

#ifdef KD_EMPTY_MAP
/* gpu2d_empty: whether every texel element `base`'s image can give anywhere in DS pixel (x, row) is clear
 * (its image's 8x8 blocks under the pixel, one texel more each side than the places' u and v can reach:
 * the shaders' rounding of kd_element_texel's divisions stays far inside it). */
KD_FN uint kd_empty_element(uint base, int x, int row, float ex, float ey, float ew, float eh, uint iw, uint ih)
{
    const uint image = KD_ELEMENT(base + KE_IMAGE);
    const uint at = KD_EMPTY_SUM(image);
    uint head, bw, off, bx, by, bx0, bx1, by0, by1;
    int u0, u1, v0, v1;
    float su, sv;
    if (at == 0u || !(ew > 0.0f) || !(eh > 0.0f)) {
        return 0u;
    }
    head = KD_EMPTY_WORD(at);
    if ((head >> 28) != 2u || KD_HD_WIDTH(image) != iw || KD_HD_HEIGHT(image) < ih) {
        return 0u;
    }
    su = (float)iw / ew;
    sv = (float)ih / eh;
    if (!(su <= 16.0f) || !(sv <= 16.0f)) {
        return 0u; /* drawn much smaller than its texels: read as today */
    }
#if defined(KHDAYS_EMPTY_SABOTAGE) && KHDAYS_EMPTY_SABOTAGE == 1
    /* the test's sabotage: only the pixel's left half, no margin */
    u0 = (int)kd_floorf(((float)x - ex) * su);
    u1 = (int)kd_floorf(((float)x + 0.5f - ex) * su);
    v0 = (int)kd_floorf(((float)row - ey) * sv);
    v1 = (int)kd_floorf(((float)row + 1.0f - ey) * sv);
#else
    u0 = (int)kd_floorf(((float)x - ex) * su) - 1;
    u1 = (int)kd_floorf(((float)x + 1.0f - ex) * su) + 1;
    v0 = (int)kd_floorf(((float)row - ey) * sv) - 1;
    v1 = (int)kd_floorf(((float)row + 1.0f - ey) * sv) + 1;
#endif
    bx0 = (uint)kd_clampi(u0, 0, (int)iw - 1) >> 3;
    bx1 = (uint)kd_clampi(u1, 0, (int)iw - 1) >> 3;
    by0 = (uint)kd_clampi(v0, 0, (int)ih - 1) >> 3;
    by1 = (uint)kd_clampi(v1, 0, (int)ih - 1) >> 3;
    if (bx1 - bx0 > 3u || by1 - by0 > 3u) {
        return 0u;
    }
    bw = (iw + 7u) >> 3;
    off = (KD_ELEMENT(base + KE_SLOT) & KES_DIRECT) != 0u ? 0u : (head & 0xfffffffu) * 32u;
    for (by = by0; by <= by1; ++by) {
        for (bx = bx0; bx <= bx1; ++bx) {
            if (kd_empty_bit(at, off + by * bw + bx) != 0u) {
                return 0u;
            }
        }
    }
    return 1u;
}
#endif

/* Element e's texel at the output pixel (x, row), or 0 when the pixel is
 * outside the element or the element is transparent there (a direct
 * element's texel with its alpha, any above 0). */
KD_FN uint kd_element_texel(uint e, int x, int row)
{
    const uint base = e * KE_WORDS;
    if ((KD_DESC(KD_FLAGS) & KDF_SPLIT) != 0u && (KD_ELEMENT(base + KE_SLOT) & KES_PICTURE) != 0u)
        return 0u;
    const float ex = KD_ASFLOAT(KD_ELEMENT(base + KE_X)), ey = KD_ASFLOAT(KD_ELEMENT(base + KE_Y));
    const float ew = KD_ASFLOAT(KD_ELEMENT(base + KE_W)), eh = KD_ASFLOAT(KD_ELEMENT(base + KE_H));
    const uint iw = KD_ELEMENT(base + KE_IW), ih = KD_ELEMENT(base + KE_IH);
    uint u, v, t;
    float fx, fy;
    /* the whole DS pixel outside the element: so is every place in it */
    if ((float)x + 1.0f <= ex || (float)row + 1.0f <= ey || (float)x >= ex + ew || (float)row >= ey + eh || iw == 0u ||
        ih == 0u) {
        return 0u;
    }
#ifdef KD_EMPTY_MAP
    if (kd_empty_element(base, x, row, ex, ey, ew, eh, iw, ih) != 0u) {
        return 0u;
    }
#endif
    /* BLOCKY: an image of DS pixels as whole blocks (KES_BLOCKY), or a texel a DS pixel, drawn on whole DS
     * pixels at a whole number of texels a pixel the same across and down, gives every place of the DS pixel
     * the same texel: the pixel need not be composed place by place for it */
    if (!((float)(int)ex == ex && (float)(int)ey == ey && (float)(int)ew == ew && (float)(int)eh == eh && ew >= 1.0f &&
          eh >= 1.0f && iw % (uint)ew == 0u && ih % (uint)eh == 0u && iw / (uint)ew == ih / (uint)eh &&
          (iw == (uint)ew || (KD_ELEMENT(base + KE_SLOT) & KES_BLOCKY) != 0u))) {
        KD_PLACE_USED();
    }
#ifdef KD_GPU2D_SCREEN_ROWS
    /* gpu2d_screen_rows (compose2d_split_rows.hlsl): each output row's elements as a mask
     * (KD_SCREEN_ROW, write_desc's screen-side twin of KD_ELEMENT_ROW). A miss is bit-identical
     * to the place test below failing on y -- the same fy against the same ey..ey+eh -- so only
     * the sample is skipped: the mark above stands whatever the mask says, and the fold sees the
     * same 0 a transparent texel gives it (kd_fold_slot_step is a no-op on 0). */
    if (e < 64u && (KD_SCREEN_ROW(row, e >> 5) & (1u << (e & 31u))) == 0u) {
        return 0u;
    }
#endif
    fx = (float)x + KD_SUB_X;
    fy = (float)row + KD_SUB_Y;
    if (fx < ex || fy < ey || fx >= ex + ew || fy >= ey + eh) {
        return 0u;
    }
    u = (uint)((fx - ex) * (float)iw / ew);
    v = (uint)((fy - ey) * (float)ih / eh);
    u = u < iw ? u : iw - 1u;
    v = v < ih ? v : ih - 1u;
    t = KD_EL_TEXEL(KD_ELEMENT(base + KE_IMAGE), v * iw + u);
    if ((KD_ELEMENT(base + KE_SLOT) & KES_DIRECT) != 0u) {
        return (t >> 24) != 0u ? t : 0u;
    }
    return (t & KET_OPAQUE) != 0u ? t : 0u;
}

#ifdef KD_ELEMENT_ROW
/* Which of elements 32k..32k+31 can show on `row` (KD_ELEMENT_ROW: the first 64's rows listed, a bit an
 * element; past those, all), so a pixel visits only those, in order. */
KD_FN uint kd_element_bits(int row, uint k, uint count)
{
    const uint left = count - k * 32u;
    const uint bits = left >= 32u ? 0xffffffffu : (1u << left) - 1u;
    return k < 2u ? bits & KD_ELEMENT_ROW(row, k) : bits;
}
#endif

/* A shown colour (BGR555 with KD_OPAQUE, or KD_HD RGB888) as RGB888. */
KD_FN uint kd_rgb8(uint c)
{
    return (c & KD_HD) != 0u ? c & 0xffffffu : kd_fine(c & 0x7fffu);
}

/* t of RGB888 colour a and 1 - t of b. */
KD_FN uint kd_mix8(uint a, uint b, float t)
{
    uint mixed = 0u, s;
    for (s = 0u; s < 24u; s += 8u) {
        const float v = (float)((a >> s) & 255u) * t + (float)((b >> s) & 255u) * (1.0f - t);
        mixed |= (uint)(v + 0.5f) << s;
    }
    return mixed;
}

/* The same in BGR555. */
KD_FN uint kd_mix5(uint a, uint b, float t)
{
    uint mixed = 0u, s;
    for (s = 0u; s < 15u; s += 5u) {
        const float v = (float)((a >> s) & 31u) * t + (float)((b >> s) & 31u) * (1.0f - t);
        mixed |= (uint)(v + 0.5f) << s;
    }
    return mixed;
}

/* A layer's or a sprite's colour that does not cover all of what is under it (the elements', a replaced
 * tile's soft edge): KD_HD, the colour, and in bits 24-30 how much of what is under it shows (1-127 of
 * 127; 0 covers it, as every other colour). */
#define KD_SEE_THROUGH(c) ((((c) & KD_HD) != 0u) ? (((c) >> 24) & 0x7fu) : 0u)

/* Layer b's colour at (x, row) with the elements that take its slot, the topmost over the ones under
 * by its alpha, over the layer's own colour. Where the layer does not show either, the colour says how
 * much the elements let through (KD_SEE_THROUGH), composed with and without it (kd_through).
 *
 * With KD_ELEMENT_BAND defined (compose2d.hlsl, B2), the elements that take a BG layer's slot are drawn
 * apart, as the GPU's quads into per-slot band images (compose2d_deko3d.c): the band's texel at the
 * place asked for is the slot's colour instead of the walk, which only a slot without a band takes. */
KD_FN uint kd_element_layer_walk(int b, int x, int row, uint color)
{
    const uint count = KD_DESC(KD_ELEMENTS);
    float r = 0.0f, g = 0.0f, bl = 0.0f, through = 1.0f; /* the colour so far, weighed; what still shows under it */
    uint e, under = 0u, c;
#ifdef KD_ELEMENT_ROW
    for (uint k = 0u; k * 32u < count && through > 0.0f && under == 0u; ++k) {
        uint bits = kd_element_bits(row, k, count);
        while (bits != 0u && through > 0.0f) {
            e = k * 32u + KD_LOWEST_BIT(bits);
            bits &= bits - 1u;
#else
    for (e = 0u; e < count && through > 0.0f; ++e) {
#endif
        const uint slot = KD_ELEMENT(e * KE_WORDS + KE_SLOT);
        uint t;
        if ((slot & KES_SPRITES) != 0u || (slot & KES_NUMBER_MASK) != (uint)b) {
            continue;
        }
        t = kd_element_texel(e, x, row);
        if (t == 0u) {
            continue;
        }
        if ((slot & KES_DIRECT) != 0u) {
            const float a = (float)(t >> 24) / 255.0f;
            if (a >= 1.0f && through >= 1.0f) {
                return KD_HD | (t & 0xffffffu);
            }
            r += through * a * (float)(t & 255u);
            g += through * a * (float)((t >> 8) & 255u);
            bl += through * a * (float)((t >> 16) & 255u);
            through *= 1.0f - a;
            continue;
        }
        c = KD_OPAQUE | (KD_PAL16(t & 0xffu) & 0x7fffu);
        if ((t & KET_EXTENDED) != 0u) {
            const uint ext = (KD_DESC(KD_LAYERS + (uint)b * KD_LAYER_WORDS + KDL_KIND) >> KDL_EXT_SLOT_SHIFT) & 7u;
            if (ext != 0u) {
                c = KD_OPAQUE | kd_ext_color(ext - 1u, (t >> KET_EXT_PAL_SHIFT) & 15u, t & 0xffu);
            }
        }
        if (through >= 1.0f) {
            return c;
        }
        under = c; /* an indexed texel under the direct ones: it covers the rest */
        break;
    }
#ifdef KD_ELEMENT_ROW
    }
#endif
    if (through >= 1.0f) {
        return color;
    }
    if (under == 0u && kd_shown(color) != 0u) {
        under = color;
    }
    if (under != 0u || through <= 0.0f) {
        const uint u = under != 0u ? kd_rgb8(under) : 0u;
        r += through * (float)(u & 255u);
        g += through * (float)((u >> 8) & 255u);
        bl += through * (float)((u >> 16) & 255u);
        return KD_HD | (uint)(r + 0.5f) | ((uint)(g + 0.5f) << 8) | ((uint)(bl + 0.5f) << 16);
    }
    {
        /* nothing of the layer under them: their own colour, and how much shows through */
        const float k = 1.0f / (1.0f - through);
        const uint seen = (uint)(through * 127.0f + 0.5f);
        return KD_HD |
               (seen < 1u     ? 0u
                : seen > 127u ? 127u
                              : seen)
                   << 24 |
               (uint)(r * k + 0.5f) | ((uint)(g * k + 0.5f) << 8) | ((uint)(bl * k + 0.5f) << 16);
    }
}

/* Layer b's colour at (x, row), the band form (B2): the slot's band image's texel when it has one
 * (KD_ELEMENT_BAND, compose2d.hlsl), else the walk. */
KD_FN uint kd_element_layer(int b, int x, int row, uint color)
{
#ifdef KD_NO_ELEMENTS
    return color; /* the specialised compose (compose2d_noel.hlsl, hd_2d_split): the frame has no elements,
                     so the walk is compiled out -- with none this is what the walk returns anyway */
#else
#ifdef KD_ELEMENT_BAND
    if (KD_BANDS_ON) {
        const uint band = KD_ELEMENT_BAND(b);
        if (band != KD_NO_BAND) {
            return KD_ELEMENT_BAND_AT(b, band, x, row, color);
        }
    }
#endif
    return kd_element_layer_walk(b, x, row, color);
#endif
}

/* The topmost sprite at (x, row) with the elements that take the sprites'
 * slots: an element's opaque texel there wins over the sprites of its
 * priority and below. */
KD_FN KdSprite kd_element_sprites(int x, int row, KdSprite spr)
{
#ifdef KD_NO_ELEMENTS
    return spr; /* compose2d_noel.hlsl: as above, the elements' part compiled out */
#else
    const uint count = KD_DESC(KD_ELEMENTS);
    uint e;
#ifdef KD_ELEMENT_ROW
    for (uint k = 0u; k * 32u < count; ++k) {
        uint bits = kd_element_bits(row, k, count);
        while (bits != 0u) {
            e = k * 32u + KD_LOWEST_BIT(bits);
            bits &= bits - 1u;
#else
    for (e = 0u; e < count; ++e) {
#endif
        const uint slot = KD_ELEMENT(e * KE_WORDS + KE_SLOT);
        const uint prio = slot & KES_NUMBER_MASK;
        uint t;
        if ((slot & KES_SPRITES) == 0u || (kd_shown(spr.color) != 0u && spr.prio < prio)) {
            continue;
        }
        t = kd_element_texel(e, x, row);
        if ((slot & KES_DIRECT) != 0u && (t >> 24) < 128u) {
            t = 0u; /* a sprite's slot takes no part of what is under it: shown from half its alpha */
        }
        if (t != 0u) {
            spr.color = (slot & KES_DIRECT) != 0u ? (KD_HD | (t & 0xffffffu))
                                                  : (KD_OPAQUE | (KD_PAL16(256u + (t & 0xffu)) & 0x7fffu));
            spr.prio = prio;
            spr.mode = (slot >> KES_SEMI_SHIFT) & 1u;
            return spr;
        }
    }
#ifdef KD_ELEMENT_ROW
    }
#endif
    return spr;
#endif
}

#ifdef KD_GPU2D_SPLIT
/* --- gpu2d_split (compose2d_split.hlsl): the elements' five walks as one ------------------- *
 * kd_element_layer_walk runs an element walk per layer slot and kd_element_sprites a fifth one
 * over the sprites' slots: five walks that read the same element records and call the same
 * kd_element_texel per element. The merged pass walks the elements once and keeps one chain per
 * slot -- each chain's floats, op order and value-driven early exits exactly as its own walk has
 * them (kd_fold_slot_step is kd_element_layer_walk's body, kd_fold_slot_finish its tail), so
 * every slot's colour is bit-identical to its walk's and kd_element_texel is called once per
 * element, for the same elements (the same marks). tools/gpu2d_split_proof.c proves both. */

/* A layer slot's chain across the merged walk: kd_element_layer_walk's own state. The four chains
 * are four scalar locals in kd_pixel (not an array): an array a loop indexes goes to scratch
 * memory at DRAM's speed (registers4 in scripts/gen-switch-compute.py), which would cost the
 * merged walk the saving it exists for. */
typedef struct KdFoldSlot {
    uint state;  /* 0 = still walking, 1 = its colour decided (result), 2 = broken with under */
    uint under;  /* the indexed texel under the direct ones (walk's break) */
    uint result; /* the colour its walk returned early */
    uint color;  /* its colour so far (kd_element_layer's argument: its band's or its walk's base) */
    float r, g, bl, through;
} KdFoldSlot;

/* kd_element_layer's start for one slot: its colour kept, or the slot's band's texel instead of
 * any walk (B2), or nothing of it shown. */
KD_FN KdFoldSlot kd_fold_slot_begin(uint b, uint flags, int x, int row, uint color)
{
    KdFoldSlot s;
    s.state = 0u;
    s.under = 0u;
    s.result = 0u;
    s.color = color;
    s.r = 0.0f;
    s.g = 0.0f;
    s.bl = 0.0f;
    s.through = 1.0f;
    if ((flags & (1u << (KDF_BG_ON_SHIFT + b))) == 0u) {
        s.state = 3u; /* not shown: no chain, its colour stays what it is */
        return s;
    }
#ifdef KD_ELEMENT_BAND
    if (KD_BANDS_ON) {
        const uint band = KD_ELEMENT_BAND(b);
        if (band != KD_NO_BAND) {
            s.color = KD_ELEMENT_BAND_AT(b, band, x, row, color);
            s.state = 3u;
        }
    }
#endif
    return s;
}

/* kd_element_layer_walk's body for one element it takes (its continue/break/return as states). */
KD_FN KdFoldSlot kd_fold_slot_step(KdFoldSlot s, uint b, uint eslot, uint t)
{
    if (t == 0u) {
        return s;
    }
    if ((eslot & KES_DIRECT) != 0u) {
        const float a = (float)(t >> 24) / 255.0f;
        if (a >= 1.0f && s.through >= 1.0f) {
            s.result = KD_HD | (t & 0xffffffu);
            s.state = 1u;
            return s;
        }
        s.r += s.through * a * (float)(t & 255u);
        s.g += s.through * a * (float)((t >> 8) & 255u);
        s.bl += s.through * a * (float)((t >> 16) & 255u);
        s.through *= 1.0f - a;
        return s;
    }
    {
        uint c = KD_OPAQUE | (KD_PAL16(t & 0xffu) & 0x7fffu);
        if ((t & KET_EXTENDED) != 0u) {
            const uint ext = (KD_DESC(KD_LAYERS + b * KD_LAYER_WORDS + KDL_KIND) >> KDL_EXT_SLOT_SHIFT) & 7u;
            if (ext != 0u) {
                c = KD_OPAQUE | kd_ext_color(ext - 1u, (t >> KET_EXT_PAL_SHIFT) & 15u, t & 0xffu);
            }
        }
        if (s.through >= 1.0f) {
            s.result = c;
            s.state = 1u;
            return s;
        }
        s.under = c; /* an indexed texel under the direct ones: it covers the rest */
        s.state = 2u;
        return s;
    }
}

/* kd_element_layer_walk's tail for a chain that walked all it takes (its last return). */
KD_FN uint kd_fold_slot_finish(KdFoldSlot s, uint color)
{
    if (s.through >= 1.0f) {
        return color;
    }
    if (s.under == 0u && kd_shown(color) != 0u) {
        s.under = color;
    }
    if (s.under != 0u || s.through <= 0.0f) {
        const uint u = s.under != 0u ? kd_rgb8(s.under) : 0u;
        s.r += s.through * (float)(u & 255u);
        s.g += s.through * (float)((u >> 8) & 255u);
        s.bl += s.through * (float)((u >> 16) & 255u);
        return KD_HD | (uint)(s.r + 0.5f) | ((uint)(s.g + 0.5f) << 8) | ((uint)(s.bl + 0.5f) << 16);
    }
    {
        /* nothing of the layer under them: their own colour, and how much shows through */
        const float k = 1.0f / (1.0f - s.through);
        const uint seen = (uint)(s.through * 127.0f + 0.5f);
        return KD_HD |
               (seen < 1u     ? 0u
                : seen > 127u ? 127u
                              : seen)
                   << 24 |
               (uint)(s.r * k + 0.5f) | ((uint)(s.g * k + 0.5f) << 8) | ((uint)(s.bl * k + 0.5f) << 16);
    }
}

/* The slot's colour at the end of the merged walk: what its own walk would have returned. */
KD_FN uint kd_fold_slot_end(KdFoldSlot s)
{
    if (s.state == 1u) {
        return s.result;
    }
    if (s.state == 3u) {
        return s.color;
    }
    return kd_fold_slot_finish(s, s.color);
}
#endif /* KD_GPU2D_SPLIT */

KD_FN KdSprite kd_no_sprite(KD_VOID)
{
    KdSprite none;
    none.color = 0u;
    none.prio = 0u;
    none.mode = 0u;
    none.window = 0u;
    return none;
}

/* The 3D layer's 8-bit colour at (x, row) (KDF_FINE), or 0 outside the 3D. */
KD_FN uint kd_fine3d(int x, int row)
{
    const uint sx = ((uint)x + KD_DESC(KD_HOFS3D)) & 511u;
    return sx >= 256u ? 0u : KD_3D(sx, row) & 0xffffffu;
}

/* The layer whose elements let what is under them show at the pixel (the
 * first of them), or -1. */
KD_FN int kd_through_layer(uint color[4])
{
    int b;
    for (b = 0; b < 4; ++b) {
        if (KD_SEE_THROUGH(color[b]) != 0u) {
            return b;
        }
    }
    return -1;
}

/* How much of the elements' colour shows: 1 - KD_SEE_THROUGH / 127. */
KD_FN float kd_through_alpha(uint c)
{
    return 1.0f - (float)KD_SEE_THROUGH(c) / 127.0f;
}

/* What lets what is under it show at the pixel: the first such layer, or the topmost sprite
 * (KD_LAYER_SPRITE) when no layer does or the sprite is over the pixel's other layers; else -1. */
KD_FN int kd_through(uint color[4], KdSprite spr, uint mask)
{
    const int layer = kd_through_layer(color);
    if (KD_SEE_THROUGH(spr.color) != 0u && (layer < 0 || kd_top(color, spr, mask).layer0 == KD_LAYER_SPRITE)) {
        return (int)KD_LAYER_SPRITE;
    }
    return layer;
}

/* Two pixels of the one-screen pass (kd_split: K in bits 0-23, and 0, or
 * 1 + F x 254 in bits 24-31, for K + F x X) mixed: t of a, 1 - t of b. */
KD_FN uint kd_mix_split(uint a, uint b, float t)
{
    const float fa = (a >> 24) == 0u ? 1.0f : (float)((a >> 24) - 1u) / 254.0f;
    const float fb = (b >> 24) == 0u ? 1.0f : (float)((b >> 24) - 1u) / 254.0f;
    const uint ka = (a >> 24) == 0u ? 0u : a & 0xffffffu, kb = (b >> 24) == 0u ? 0u : b & 0xffffffu;
    const float f = fa * t + fb * (1.0f - t);
    if ((a >> 24) == 0u && (b >> 24) == 0u) {
        return 0u;
    }
    return kd_mix8(ka, kb, t) | ((1u + (uint)(f * 254.0f + 0.5f)) << 24);
}

/* --- gpu2d_hoists (compose2d_split_hoists.hlsl): the walks' per-dot work once per dot --------- *
 * The split shader's place loop composes a dot's scale x scale places one after another, each its own
 * kd_pixel call: the layer walk, the OAM scan and the fold's plan read only the description and
 * (x, row), the same at every place of the dot -- only the samples and merges move with the place
 * (KD_SUB_X/Y). The first place of a dot captures them (kd_plan_at, its cache keyed on the dot, a
 * fresh capture forced at place 0 so an uninitialised key can never be mistaken for one); the places
 * after it pay only what varies. Every captured value is the walk's own value from the walk's own
 * expressions, and kd_hd, kd_hd_bitmap and kd_element_texel are still called per place with the same
 * arguments -- so every place sees exactly what today's call gives it, marks included. A walk whose
 * sample's maths moves with the place (kd_affine's and the movies' bitmaps') keeps today's call for
 * that layer (mode 2 below): nothing unproven is ever optimised away. Four builds of
 * tools/tests/gpu2d_split_proof.c (off / split / rows / both) and each hoist alone prove the pixels
 * bit-identical over the captured frames. */

#ifdef KD_GPU2D_HOISTS
/* gpu2d_hoists (compose2d_split_hoists.hlsl): the shipping flag turns all three on at once. The
 * proofs keep them apart (each its own -D) to prove each seam's bit-identity on its own. */
#define KD_HOIST_LAYERS 1
#define KD_HOIST_OAM 1
#define KD_HOIST_FOLD 1
#endif

#if defined(KD_HOIST_LAYERS) || defined(KD_HOIST_OAM) || defined(KD_HOIST_FOLD)
static int g_plan_x, g_plan_y; /* the dot the plan holds */
static uint g_plan_valid;      /* its words are filled (zero at start-up: the first capture runs) */
#ifdef KD_PLAN_STATS
/* tools/tests/gpu2d_split_proof.c's coverage counts: captures, the layer plans by mode, the OAM
 * candidates, the fold's elements listed and "here", and the fold's >64 fallbacks */
uint kd_plan_stats[8];
#define KD_PLAN_STAT(i) (++kd_plan_stats[i])
#else
#define KD_PLAN_STAT(i)
#endif
#endif

#ifdef KD_HOIST_LAYERS
/* One layer's plan: 0 its colour is the same at every place (a), 1 kd_text's HD tile samples at the
 * place (a = the HD entry, b = the map entry, c = px | py << 3 | 256colours << 6 | slot << 7 -- its
 * tail the walk's own), 2 today's walk per place */
static uint g_lmode[4], g_la[4], g_lb[4], g_lc[4];
#endif
#if defined(KD_HOIST_OAM) && defined(KD_SPRITE_ROW)
static uint g_ocand[4]; /* the scan's candidates at the dot, a bit a sprite, OAM order by its bits */
#endif
#if defined(KD_HOIST_FOLD) && defined(KD_ELEMENT_ROW)
static uint g_fhere[2]; /* a bit an element: kd_element_texel's whole-DS-pixel test passes at the dot */
static uint g_fplain;    /* more than 64 elements: today's walk (the plan's words hold 64) */
#endif

#ifdef KD_HOIST_LAYERS
/* Layer b's seam at (x, row): kd_layer's walk up to its sample. A colour without a sample resolves
 * here (mode 0), kd_text's HD tile is sampled per place (mode 1), and kd_affine's HD tiles and the
 * movies' bitmaps keep today's walk (mode 2 -- their samples' maths moves with the place). Mosaic
 * moves (x, row) to the block's corner first, as kd_layer does. kd_pixel's KDF_BG_ON gate stays
 * where it is (kd_layer_placed is only asked for a shown layer), so the plan mirrors kd_layer. */
KD_FN void kd_plan_layer(uint b, int x, int row)
{
    const uint base = KD_LAYERS + b * KD_LAYER_WORDS;
    const uint kind = KD_DESC(base + KDL_KIND);
    const uint k = kind & 0xffu;
    g_lmode[b] = 2u;
    g_la[b] = 0u;
    g_lb[b] = 0u;
    g_lc[b] = 0u;
    if (k == KDK_NONE) {
        g_lmode[b] = 0u; /* nothing: kd_layer's own 0 */
        return;
    }
    if (k == KDK_3D) {
        const uint sx = ((uint)x + KD_DESC(KD_HOFS3D)) & 511u;
        uint p;
        g_lmode[b] = 0u;
        if (sx >= 256u) {
            return;
        }
        p = KD_3D(sx, row);
        if (((p >> 24) & 31u) == 0u) {
            return;
        }
        g_la[b] = KD_OPAQUE | ((p >> 1) & 31u) | (((p >> 9) & 31u) << 5) | (((p >> 17) & 31u) << 10);
        return;
    }
    if (kind & KDL_MOSAIC) {
        const uint mosaic = KD_DESC(KD_MOSAIC);
        const int mw = (int)(mosaic & 31u), mh = (int)((mosaic >> 8) & 31u);
        row = row - row % mh;
        x = x - x % mw;
    }
    if (k == KDK_TEXT) {
        const uint w = KD_DESC(base + KDL_WIDTH), h = KD_DESC(base + KDL_HEIGHT);
        const uint y = ((uint)row + KD_DESC(base + KDL_VOFS)) & (h - 1u);
        const uint sx = ((uint)x + KD_DESC(base + KDL_HOFS)) & (w - 1u);
        /* the map is laid out in 256x256 blocks: across first, then down */
        const uint screen =
            KD_DESC(base + KDL_MAP) + (y >> 8) * (w > 256u ? 2u : 1u) * 0x800u + ((y >> 3) & 31u) * 64u;
        const uint entry = kd_bg16(screen + (sx >> 8) * 0x800u + ((sx >> 3) & 31u) * 2u);
        const uint tile = entry & 0x3ffu;
        const uint px = (entry & 0x400u) ? 7u - (sx & 7u) : (sx & 7u);
        const uint py = (entry & 0x800u) ? 7u - (y & 7u) : (y & 7u);
        const uint slot = (kind >> KDL_EXT_SLOT_SHIFT) & 7u;
        const uint at = KD_DESC(base + KDL_CHARS) + tile * ((kind & KDL_256COLOURS) ? 64u : 32u);
        const uint hd = KD_HD_BG((at & kd_bg_mask()) >> 5);
        uint index;
        if (KD_LEFT_OUT_CELL((base - KD_LAYERS) / KD_LAYER_WORDS * KE_CELLS + (y >> 3) * 64u + (sx >> 3)) != 0u) {
            g_lmode[b] = 0u; /* left out: an element stands for it */
            return;
        }
        if (hd != 0u) {
            g_la[b] = hd;
            g_lb[b] = entry;
            g_lc[b] = px | (py << 3) | ((kind & KDL_256COLOURS) != 0u ? 0x40u : 0u) | (slot << 7);
            g_lmode[b] = 1u;
            return;
        }
        if ((kind & KDL_256COLOURS) != 0u) {
            index = kd_bg8(at + py * 8u + px);
        } else {
            const uint pair = kd_bg8(at + py * 4u + px / 2u);
            index = (px & 1u) ? pair >> 4 : pair & 15u;
        }
        g_lmode[b] = 0u;
        if (index == 0u) {
            return;
        }
        if ((kind & KDL_256COLOURS) != 0u) {
            g_la[b] =
                KD_OPAQUE | (slot != 0u ? kd_ext_color(slot - 1u, entry >> 12, index) : (KD_PAL16(index) & 0x7fffu));
        } else {
            g_la[b] = KD_OPAQUE | (KD_PAL16((entry >> 12) * 16u + (index & 15u)) & 0x7fffu);
        }
        return;
    }
    /* kd_affine's walk to its seam */
    {
        const int w = (int)KD_DESC(base + KDL_WIDTH), h = (int)KD_DESC(base + KDL_HEIGHT);
        const uint papb = KD_DESC(base + KDL_PAPB), pcpd = KD_DESC(base + KDL_PCPD);
        const int pa = kd_s16(papb), pb = kd_s16(papb >> 16), pc = kd_s16(pcpd), pd = kd_s16(pcpd >> 16);
        /* the reference point for this row, then the step along it */
        const int refx = (int)KD_DESC(base + KDL_REFX) + pb * row;
        const int refy = (int)KD_DESC(base + KDL_REFY) + pd * row;
        int px = (refx + pa * x) >> 8;
        int py = (refy + pc * x) >> 8;
        const uint slot = (kind >> KDL_EXT_SLOT_SHIFT) & 7u;
        if ((kind & KDL_WRAP) != 0u) {
            px = px & (w - 1);
            py = py & (h - 1);
        } else if (px < 0 || px >= w || py < 0 || py >= h) {
            g_lmode[b] = 0u;
            return;
        }
        if (k == KDK_AFFINE || k == KDK_AFFINE_EXT) {
            const uint screen = KD_DESC(base + KDL_MAP);
            const uint entry = k == KDK_AFFINE ? kd_bg8(screen + (uint)((py >> 3) * (w >> 3) + (px >> 3)))
                                               : kd_bg16(screen + (uint)((py >> 3) * (w >> 3) + (px >> 3)) * 2u);
            const uint tx = (entry & 0x400u) && k == KDK_AFFINE_EXT ? 7u - (uint)(px & 7) : (uint)(px & 7);
            const uint ty = (entry & 0x800u) && k == KDK_AFFINE_EXT ? 7u - (uint)(py & 7) : (uint)(py & 7);
            const uint at = KD_DESC(base + KDL_CHARS) + (k == KDK_AFFINE ? entry : entry & 0x3ffu) * 64u;
            uint index;
            if (KD_HD_BG((at & kd_bg_mask()) >> 5) != 0u) {
                return; /* mode 2: kd_hd's own sample per place */
            }
            index = kd_bg8(at + ty * 8u + tx);
            g_lmode[b] = 0u;
            if (index == 0u) {
                return;
            }
            if (k == KDK_AFFINE) {
                g_la[b] = KD_OPAQUE | (KD_PAL16(index) & 0x7fffu);
            } else {
                g_la[b] =
                    KD_OPAQUE | (slot != 0u ? kd_ext_color(slot - 1u, entry >> 12, index) : (KD_PAL16(index) & 0x7fffu));
            }
            return;
        }
        if (k == KDK_BITMAP256 || k == KDK_LARGE_BITMAP) {
            const uint index = kd_bg8(KD_DESC(base + KDL_BITMAP) + (uint)(py * w + px));
            g_lmode[b] = 0u;
            g_la[b] = index != 0u ? KD_OPAQUE | (KD_PAL16(index) & 0x7fffu) : 0u;
            return;
        }
        {
            const uint at = KD_DESC(base + KDL_BITMAP) + (uint)(py * w + px) * 2u;
            uint color;
            if (KD_HD_BG((at & kd_bg_mask()) >> 5) != 0u) {
                return; /* mode 2: a movie's frame samples at the place (kd_hd_bitmap) */
            }
            color = kd_bg16(at);
            g_lmode[b] = 0u;
            g_la[b] = (color & 0x8000u) ? color : 0u;
        }
    }
}

/* The layer's colour at the place: the plan's, or kd_text's HD sample and its tail, or today's walk */
KD_FN uint kd_layer_placed(int b, int x, int row)
{
    if (g_lmode[b] == 0u) {
        return g_la[b];
    }
    if (g_lmode[b] == 1u) {
        const uint entry = g_lb[b], packed = g_lc[b];
        const float fu = (entry & 0x400u) ? 1.0f - KD_SUB_X : KD_SUB_X;
        const float fv = (entry & 0x800u) ? 1.0f - KD_SUB_Y : KD_SUB_Y;
        const uint r = kd_hd(g_la[b], (float)(packed & 7u) + fu, (float)((packed >> 3) & 7u) + fv, KD_PIXEL, KD_PIXEL);
        uint index;
        if ((r & KD_HD) != 0u) {
            return r;
        }
        index = r & 0xffu;
        if (index == 0u) {
            return 0u;
        }
        if ((packed & 0x40u) != 0u) {
            return KD_OPAQUE | (((packed >> 7) & 7u) != 0u
                                    ? kd_ext_color(((packed >> 7) & 7u) - 1u, entry >> 12, index)
                                    : (KD_PAL16(index) & 0x7fffu));
        }
        return KD_OPAQUE | (KD_PAL16((entry >> 12) * 16u + (index & 15u)) & 0x7fffu);
    }
    return kd_layer(b, x, row);
}
#endif /* KD_HOIST_LAYERS */

#if defined(KD_HOIST_OAM) && defined(KD_SPRITE_ROW)
/* The OAM scan's candidates at (x, row): the sprites kd_sprites would sample here -- its own
 * continues up to its sample, in its own order (the bits walk ascending, as its loops do). */
KD_FN void kd_plan_oam(int x, int row)
{
    uint k;
    for (k = 0u; k < 4u; ++k) {
        uint bits = KD_SPRITE_ROW(row, k), here = 0u;
        while (bits != 0u) {
            const uint i = k * 32u + KD_LOWEST_BIT(bits);
            const uint base = KD_SPRITES + i * KD_SPRITE_WORDS;
            const uint size = KD_DESC(base + KDS_SIZE);
            uint box, dy, bw, bh, w, h;
            int dx;
            bits &= bits - 1u;
            if (!(size & KDS_SHOWN) || KD_LEFT_OUT_OBJ(i) != 0u) {
                continue;
            }
            box = KD_DESC(base + KDS_BOX);
            bw = (box >> 8) & 0xffu;
            bh = (box >> 16) & 0xffu;
            dy = ((uint)row - (box & 0xffu)) & 0xffu;
            dx = x - (int)KD_DESC(base + KDS_X);
            if (dy >= bh || dx < 0 || dx >= (int)bw) {
                continue;
            }
            w = size & 0xffu;
            h = (size >> 8) & 0xffu;
            if (size & KDS_AFFINE) {
                const uint papb = KD_DESC(base + KDS_PAPB), pcpd = KD_DESC(base + KDS_PCPD);
                const int rx = dx - (int)(bw / 2u), ry = (int)dy - (int)(bh / 2u);
                const int ax = ((kd_s16(papb) * rx + kd_s16(papb >> 16) * ry) >> 8) + (int)(w / 2u);
                const int ay = ((kd_s16(pcpd) * rx + kd_s16(pcpd >> 16) * ry) >> 8) + (int)(h / 2u);
                if (ax < 0 || ax >= (int)w || ay < 0 || ay >= (int)h) {
                    continue;
                }
            }
            here |= 1u << (i & 31u);
        }
        g_ocand[k] = here;
    }
}

/* kd_sprites over the captured candidates: its own body, its loop's bits the plan's (a sprite the
 * scan kept is re-derived and sampled exactly as its own walk does) */
KD_FN KdSprite kd_sprites_placed(int x, int row)
{
    KdSprite acc;
    int i;
    acc.color = 0u;
    acc.prio = 0u;
    acc.mode = 0u;
    acc.window = 0u;
    for (uint k = 0u; k < 4u; ++k) {
        uint bits = g_ocand[k];
        while (bits != 0u) {
            i = (int)(k * 32u + KD_LOWEST_BIT(bits));
            bits &= bits - 1u;
            const uint base = KD_SPRITES + (uint)i * KD_SPRITE_WORDS;
            const uint size = KD_DESC(base + KDS_SIZE);
            uint box, dy, bw, bh, w, h, tx, ty, color, mode, prio;
            float fu, fv, ru = KD_PIXEL, rv = KD_PIXEL;
            int dx;
            if (!(size & KDS_SHOWN) || KD_LEFT_OUT_OBJ((uint)i) != 0u) {
                continue;
            }
            box = KD_DESC(base + KDS_BOX);
            bw = (box >> 8) & 0xffu;
            bh = (box >> 16) & 0xffu;
            dy = ((uint)row - (box & 0xffu)) & 0xffu;
            dx = x - (int)KD_DESC(base + KDS_X);
            if (dy >= bh || dx < 0 || dx >= (int)bw) {
                continue;
            }
            w = size & 0xffu;
            h = (size >> 8) & 0xffu;
            if (size & KDS_AFFINE) {
                const uint papb = KD_DESC(base + KDS_PAPB), pcpd = KD_DESC(base + KDS_PCPD);
                const int rx = dx - (int)(bw / 2u), ry = (int)dy - (int)(bh / 2u);
                const int ax = ((kd_s16(papb) * rx + kd_s16(papb >> 16) * ry) >> 8) + (int)(w / 2u);
                const int ay = ((kd_s16(pcpd) * rx + kd_s16(pcpd >> 16) * ry) >> 8) + (int)(h / 2u);
                if (ax < 0 || ax >= (int)w || ay < 0 || ay >= (int)h) {
                    continue;
                }
                tx = (uint)ax;
                ty = (uint)ay;
                fu = kd_affine_sub(kd_s16(papb) * rx + kd_s16(papb >> 16) * ry, kd_s16(papb), kd_s16(papb >> 16));
                fv = kd_affine_sub(kd_s16(pcpd) * rx + kd_s16(pcpd >> 16) * ry, kd_s16(pcpd), kd_s16(pcpd >> 16));
                ru = kd_affine_reach(kd_s16(papb), kd_s16(papb >> 16));
                rv = kd_affine_reach(kd_s16(pcpd), kd_s16(pcpd >> 16));
            } else {
                tx = (size & KDS_HFLIP) ? w - 1u - (uint)dx : (uint)dx;
                ty = (size & KDS_VFLIP) ? h - 1u - dy : dy;
                fu = (size & KDS_HFLIP) ? 1.0f - KD_SUB_X : KD_SUB_X;
                fv = (size & KDS_VFLIP) ? 1.0f - KD_SUB_Y : KD_SUB_Y;
            }
            color = kd_sprite_texel(size, KD_DESC(base + KDS_TILE), w, tx, ty, fu, fv, ru, rv);
            if (color == 0u) {
                continue;
            }
            mode = (size >> KDS_MODE_SHIFT) & 3u;
            if (mode == 2u) {
                acc.window = 1u;
                continue;
            }
            prio = (size >> KDS_PRIO_SHIFT) & 3u;
            /* the lowest priority value wins; on a tie, the first sprite in OAM order */
            if (kd_shown(acc.color) == 0u || prio < acc.prio) {
                acc.color = color;
                acc.prio = prio;
                acc.mode = mode;
            }
        }
    }
    return acc;
}
#endif /* KD_HOIST_OAM */

#if defined(KD_HOIST_FOLD) && defined(KD_ELEMENT_ROW)
/* The fold's plan at (x, row): of the walk's elements (kd_element_bits' own list), those
 * kd_element_texel's whole-DS-pixel test lets through here -- its prelude by its own expressions, so
 * a bit is exactly what the call would find. A miss takes no part in the walk (t = 0 is
 * kd_fold_slot_step's no-op, a sprite's st is 0) and marks nothing (KD_PLACE_USED comes after this
 * test), so the walk visits only the bits and calls exactly as before among them. */
KD_FN void kd_plan_fold(int x, int row)
{
    const uint count = KD_DESC(KD_ELEMENTS);
    g_fhere[0] = 0u;
    g_fhere[1] = 0u;
    g_fplain = count > 64u ? 1u : 0u; /* past the plan's words: today's walk, every element */
    if (g_fplain != 0u) {
        return;
    }
    for (uint k = 0u; k < 2u; ++k) {
        uint bits = kd_element_bits(row, k, count), here = 0u;
        while (bits != 0u) {
            const uint e = k * 32u + KD_LOWEST_BIT(bits);
            const uint base = e * KE_WORDS;
            float ex, ey, ew, eh;
            uint iw, ih;
            bits &= bits - 1u;
            KD_PLAN_STAT(5);
            if ((KD_DESC(KD_FLAGS) & KDF_SPLIT) != 0u && (KD_ELEMENT(base + KE_SLOT) & KES_PICTURE) != 0u) {
                continue;
            }
            ex = KD_ASFLOAT(KD_ELEMENT(base + KE_X));
            ey = KD_ASFLOAT(KD_ELEMENT(base + KE_Y));
            ew = KD_ASFLOAT(KD_ELEMENT(base + KE_W));
            eh = KD_ASFLOAT(KD_ELEMENT(base + KE_H));
            iw = KD_ELEMENT(base + KE_IW);
            ih = KD_ELEMENT(base + KE_IH);
            if ((float)x + 1.0f <= ex || (float)row + 1.0f <= ey || (float)x >= ex + ew || (float)row >= ey + eh ||
                iw == 0u || ih == 0u) {
                continue;
            }
            here |= 1u << (e & 31u);
        }
        g_fhere[k] = here;
    }
}
#endif /* KD_HOIST_FOLD */

#if defined(KD_HOIST_LAYERS) || defined(KD_HOIST_OAM) || defined(KD_HOIST_FOLD)
/* The dot's plan, captured once per dot: every caller that reaches kd_pixel gets it (the split
 * shader's place loop -- one thread a dot, its places after one another -- and the proofs' dot-major
 * drive). The cache is keyed on the dot: the first place of a dot finds the previous dot's key (or a
 * zero-initialised g_plan_valid at start-up) and captures; the places after it find their own dot and
 * reuse. So a dot's per-dot walk runs once however many places it has. */
KD_FN void kd_plan_at(int x, int row)
{
    if (g_plan_valid != 0u && g_plan_x == x && g_plan_y == row) {
        return;
    }
    KD_PLAN_STAT(0);
    g_plan_valid = 1u;
    g_plan_x = x;
    g_plan_y = row;
#ifdef KD_HOIST_LAYERS
    for (uint b = 0u; b < 4u; ++b) {
        kd_plan_layer(b, x, row);
        KD_PLAN_STAT(g_lmode[b] == 0u ? 1 : g_lmode[b] == 1u ? 2 : 3);
    }
#endif
#if defined(KD_HOIST_OAM) && defined(KD_SPRITE_ROW)
    kd_plan_oam(x, row);
    for (uint k = 0u; k < 4u; ++k) {
        uint bits = g_ocand[k];
        while (bits != 0u) {
            bits &= bits - 1u;
            KD_PLAN_STAT(4);
        }
    }
#endif
#if defined(KD_HOIST_FOLD) && defined(KD_ELEMENT_ROW)
    kd_plan_fold(x, row);
    if (g_fplain != 0u) {
        KD_PLAN_STAT(7);
    }
#endif
}
#endif

/* The pixel at (x, row) as the screen shows it, in 6-bit channels as
 * kd_bright gives them (8-bit ones with KDF_FINE). */
KD_FN uint kd_pixel(int x, int row)
{
    const uint flags = KD_DESC(KD_FLAGS);
    const uint display = flags & KDF_DISPLAY_MASK;
    const uint fine = flags & KDF_FINE;
    uint result;
    if (display == 0u || (display == 1u && (flags & KDF_FORCED_BLANK))) {
        if ((flags & KDF_SPLIT) != 0u) {
            return 0x01ffffffu; /* white, shown, with nothing of the 3D */
        }
        return fine != 0u ? 0xffffffu : 0x3f3f3fu; /* white */
    }
    if (display == 2u) {
        result = KD_VRAM16((uint)(row * 256 + x) * 2u) & 0x7fffu;
        if ((flags & KDF_SPLIT) != 0u) {
            return kd_fine(result) | 0x01000000u;
        }
        if (fine != 0u)
            result = kd_fine(result);
    } else if (display == 3u) {
        if ((flags & KDF_SPLIT) != 0u) {
            return 0x01000000u;
        }
        result = 0u; /* the main memory display mode: not modelled, black */
    } else {
        uint color[4];
        KdSprite spr = kd_no_sprite();
        int b;
#if defined(KD_HOIST_LAYERS) || defined(KD_HOIST_OAM) || defined(KD_HOIST_FOLD)
        kd_plan_at(x, row); /* the walks' per-dot work, once per dot (the hoists above) */
#endif
        for (b = 0; b < 4; ++b) {
#ifdef KD_HOIST_LAYERS
            color[b] = (flags & (1u << (KDF_BG_ON_SHIFT + (uint)b))) ? kd_layer_placed(b, x, row) : 0u;
#else
            color[b] = (flags & (1u << (KDF_BG_ON_SHIFT + (uint)b))) ? kd_layer(b, x, row) : 0u;
#endif
        }
        if (flags & KDF_OBJ_ON) {
#ifdef KD_HOIST_OAM
            spr = kd_sprites_placed(x, row);
#else
            spr = kd_sprites(x, row);
#endif
        }
#ifndef KD_NO_ELEMENTS
        if (KD_DESC(KD_ELEMENTS) != 0u) {
#ifdef KD_GPU2D_SPLIT
            /* gpu2d_split: the five element walks merged into one pass over the elements
             * (kd_fold_slot_step / kd_fold_slot_finish above): one record read and one
             * kd_element_texel per element, one chain per slot, each chain's own floats, order
             * and value-driven early exits exactly as its walk has them. A slot with a band (B2)
             * takes its band's texel instead of walking, as kd_element_layer does. */
            {
                const uint count = KD_DESC(KD_ELEMENTS);
                uint live = 0u, spr_found = 0u, spr_take = 0u;
                /* the four chains as four scalar locals (kd_fold_slot_begin): one per slot, each
                 * stepped only by the elements its own walk would take (the `want` bits) */
                KdFoldSlot s0 = kd_fold_slot_begin(0u, flags, x, row, color[0]);
                KdFoldSlot s1 = kd_fold_slot_begin(1u, flags, x, row, color[1]);
                KdFoldSlot s2 = kd_fold_slot_begin(2u, flags, x, row, color[2]);
                KdFoldSlot s3 = kd_fold_slot_begin(3u, flags, x, row, color[3]);
                if (s0.state == 0u)
                    live |= 1u;
                if (s1.state == 0u)
                    live |= 2u;
                if (s2.state == 0u)
                    live |= 4u;
                if (s3.state == 0u)
                    live |= 8u;
                if ((flags & KDF_OBJ_ON) != 0u) {
                    spr_take = 1u;
                    live |= 16u;
                }
#ifdef KD_ELEMENT_ROW
                for (uint k = 0u; k * 32u < count && live != 0u; ++k) {
#ifdef KD_HOIST_FOLD
                    /* the plan's bits: only the elements kd_element_texel marks here (the rest are
                     * its no-ops), or every element when there are more than the plan holds */
                    uint bits = g_fplain != 0u ? kd_element_bits(row, k, count) : g_fhere[k];
#else
                    uint bits = kd_element_bits(row, k, count);
#endif
                    while (bits != 0u && live != 0u) {
                        const uint e = k * 32u + KD_LOWEST_BIT(bits);
                        bits &= bits - 1u;
#else
                for (uint e = 0u; e < count && live != 0u; ++e) {
#endif
                        const uint eslot = KD_ELEMENT(e * KE_WORDS + KE_SLOT);
                        uint t = 0u, want = 0u;
                        if ((live & 1u) != 0u && (eslot & KES_SPRITES) == 0u && (eslot & KES_NUMBER_MASK) == 0u)
                            want |= 1u;
                        if ((live & 2u) != 0u && (eslot & KES_SPRITES) == 0u && (eslot & KES_NUMBER_MASK) == 1u)
                            want |= 2u;
                        if ((live & 4u) != 0u && (eslot & KES_SPRITES) == 0u && (eslot & KES_NUMBER_MASK) == 2u)
                            want |= 4u;
                        if ((live & 8u) != 0u && (eslot & KES_SPRITES) == 0u && (eslot & KES_NUMBER_MASK) == 3u)
                            want |= 8u;
                        if (spr_take != 0u && spr_found == 0u && (eslot & KES_SPRITES) != 0u &&
                            !(kd_shown(spr.color) != 0u && spr.prio < (eslot & KES_NUMBER_MASK))) {
                            want |= 16u;
                        }
                        if (want == 0u) {
                            continue;
                        }
                        t = kd_element_texel(e, x, row); /* one sample for every slot that takes it */
                        if ((want & 1u) != 0u) {
                            s0 = kd_fold_slot_step(s0, 0u, eslot, t);
                            if (s0.state != 0u || s0.through <= 0.0f || s0.under != 0u)
                                live &= ~1u;
                        }
                        if ((want & 2u) != 0u) {
                            s1 = kd_fold_slot_step(s1, 1u, eslot, t);
                            if (s1.state != 0u || s1.through <= 0.0f || s1.under != 0u)
                                live &= ~2u;
                        }
                        if ((want & 4u) != 0u) {
                            s2 = kd_fold_slot_step(s2, 2u, eslot, t);
                            if (s2.state != 0u || s2.through <= 0.0f || s2.under != 0u)
                                live &= ~4u;
                        }
                        if ((want & 8u) != 0u) {
                            s3 = kd_fold_slot_step(s3, 3u, eslot, t);
                            if (s3.state != 0u || s3.through <= 0.0f || s3.under != 0u)
                                live &= ~8u;
                        }
                        if ((want & 16u) != 0u) {
                            /* kd_element_sprites' chain: a sprite's slot takes no part of what is under it */
                            uint st = t;
                            if ((eslot & KES_DIRECT) != 0u && (st >> 24) < 128u) {
                                st = 0u;
                            }
                            if (st != 0u) {
                                spr.color = (eslot & KES_DIRECT) != 0u
                                                ? (KD_HD | (st & 0xffffffu))
                                                : (KD_OPAQUE | (KD_PAL16(256u + (st & 0xffu)) & 0x7fffu));
                                spr.prio = eslot & KES_NUMBER_MASK;
                                spr.mode = (eslot >> KES_SEMI_SHIFT) & 1u;
                                spr_found = 1u;
                                live &= ~16u;
                            }
                        }
#ifdef KD_ELEMENT_ROW
                    }
                }
#else
                }
#endif
                color[0] = kd_fold_slot_end(s0);
                color[1] = kd_fold_slot_end(s1);
                color[2] = kd_fold_slot_end(s2);
                color[3] = kd_fold_slot_end(s3);
            }
#else
            for (b = 0; b < 4; ++b) {
                if (flags & (1u << (KDF_BG_ON_SHIFT + (uint)b))) {
                    color[b] = kd_element_layer(b, x, row, color[b]);
                }
            }
            if (flags & KDF_OBJ_ON) {
                spr = kd_element_sprites(x, row, spr);
            }
#endif /* KD_GPU2D_SPLIT */
        }
#endif
        KD_STACK_SEEN(color, spr);
        {
            const uint mask = kd_mask(x, row, spr.window);
            const int through = kd_through(color, spr, mask);
            const uint alpha3d = (flags & KDF_BG0_IS_3D) != 0u ? kd_alpha3d(x, row) : 31u;
            const uint fine3d = (fine != 0u && (flags & KDF_BG0_IS_3D) != 0u) ? kd_fine3d(x, row) : 0u;
            uint under[4];
            KdSprite spr_under = spr;
            float t = 1.0f;
            for (b = 0; b < 4; ++b) {
                under[b] = color[b];
            }
            if (through >= 0) {
                /* what lets it show through: the pixel with it and without it */
                if (through == (int)KD_LAYER_SPRITE) {
                    t = kd_through_alpha(spr.color);
                    spr_under.color = 0u;
                } else {
                    t = kd_through_alpha(color[through]);
                    under[through] = 0u;
                }
            }
            if ((flags & KDF_SPLIT) != 0u) {
                uint with[4];
                for (b = 0; b < 4; ++b) {
                    with[b] = color[b];
                }
                result = kd_split(with, spr, mask, x, row);
                return through >= 0 ? kd_mix_split(result, kd_split(under, spr_under, mask, x, row), t) : result;
            }
            result = kd_compose(color, spr, mask, alpha3d, fine3d);
            if (through >= 0) {
                const uint below = kd_compose(under, spr_under, mask, alpha3d, fine3d);
                result = fine != 0u ? kd_mix8(result, below, t) : kd_mix5(result, below, t);
            }
        }
    }
    return fine != 0u ? kd_bright8(result, KD_DESC(KD_MASTER)) : kd_bright(result, KD_DESC(KD_MASTER));
}

/* --- Widescreen (as gpu2d.h's KhdaysGpu2dWide had it) ---------------------------- */

/* Where the 8x8 cell under DS column x moved: -1 to the left, 0 nowhere, 1 to the right. */
KD_FN int kd_side(int x, int row)
{
    const uint cell = (uint)(row >> 3) * 32u + (uint)(x >> 3);
    const uint bits = (KD_DESC(KD_SIDES + cell / 16u) >> ((cell & 15u) * 2u)) & 3u;
    return bits == 1u ? -1 : bits == 2u ? 1 : 0;
}

/* Column X of a picture KD_WIDE DS columns wider on each side: the 3D at its own column, the layers
 * 1-3 at the DS column their HUD piece came from, the sprites and windows at the DS column there
 * (docs/RENDERING.md, "Widescreen"). */
KD_FN uint kd_pixel_wide(int column, int row)
{
    const uint flags = KD_DESC(KD_FLAGS);
    const int margin = (int)KD_DESC(KD_WIDE);
    const int x = column - margin;
    const uint hofs = KD_DESC(KD_HOFS3D);
    const int shift = hofs < 256u ? (int)hofs : (int)hofs - 512;
    const int target = column + shift; /* the 3D's column in its wider target */
    uint color[4], mask, alpha3d = 31u, p3, fine3d = 0u;
    KdSprite spr = kd_no_sprite();
    int source = -1, b;
    if (column < 256 && kd_side(column, row) < 0) {
        source = column; /* a piece moved left */
    } else if (x - margin >= 0 && kd_side(x - margin, row) > 0) {
        source = x - margin; /* a piece moved right */
    } else if (x >= 0 && x < 256 && kd_side(x, row) == 0) {
        source = x;
    }
    color[0] = 0u;
    if ((flags & (1u << KDF_BG_ON_SHIFT)) && target >= 0 && target < 256 + 2 * margin) {
        p3 = KD_3D((uint)target, row);
        if (((p3 >> 24) & 31u) != 0u) {
            color[0] = KD_OPAQUE | ((p3 >> 1) & 31u) | (((p3 >> 9) & 31u) << 5) | (((p3 >> 17) & 31u) << 10);
            alpha3d = (p3 >> 24) & 31u;
            fine3d = p3 & 0xffffffu;
        }
    }
    for (b = 1; b < 4; ++b) {
        color[b] = source >= 0 && (flags & (1u << (KDF_BG_ON_SHIFT + (uint)b))) ? kd_layer(b, source, row) : 0u;
    }
    if (x >= 0 && x < 256 && (flags & KDF_OBJ_ON)) {
        spr = kd_sprites(x, row);
    }
#ifndef KD_NO_ELEMENTS
    if (KD_DESC(KD_ELEMENTS) != 0u) {
        /* the elements at their place in the wider picture (in DS columns,
         * the DS's 256 starting at 0): placed by the layout, not moved as
         * pieces */
        for (b = 1; b < 4; ++b) {
            if (flags & (1u << (KDF_BG_ON_SHIFT + (uint)b))) {
                color[b] = kd_element_layer(b, x, row, color[b]);
            }
        }
        if (flags & KDF_OBJ_ON) {
            spr = kd_element_sprites(x, row, spr);
        }
    }
#endif
    if (source >= 0 && source != x) {
        mask = kd_mask(source, row, (flags & KDF_OBJ_ON) ? kd_sprites(source, row).window : 0u);
    } else if (x >= 0 && x < 256) {
        mask = kd_mask(x, row, spr.window);
    } else {
        mask = ((flags >> KDF_WIN_ON_SHIFT) & 7u) != 0u ? KD_DESC(KD_WINOUT) & 0x3fu : 0x3fu;
    }
    {
        const int through = kd_through(color, spr, mask);
        uint result = kd_compose(color, spr, mask, alpha3d, fine3d);
        if (through >= 0) {
            /* what lets it show through: the pixel with it and without it */
            uint under[4];
            KdSprite spr_under = spr;
            float t;
            for (b = 0; b < 4; ++b) {
                under[b] = color[b];
            }
            if (through == (int)KD_LAYER_SPRITE) {
                t = kd_through_alpha(spr.color);
                spr_under.color = 0u;
            } else {
                t = kd_through_alpha(color[through]);
                under[through] = 0u;
            }
            result = (flags & KDF_FINE) != 0u ? kd_mix8(result, kd_compose(under, spr_under, mask, alpha3d, fine3d), t)
                                              : kd_mix5(result, kd_compose(under, spr_under, mask, alpha3d, 0u), t);
        }
        if ((flags & KDF_FINE) != 0u) {
            return kd_bright8(result, KD_DESC(KD_MASTER));
        }
        return kd_bright(result, KD_DESC(KD_MASTER));
    }
}
