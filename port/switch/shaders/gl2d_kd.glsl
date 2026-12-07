// gl2d_kd.glsl — the shared kd_* helpers for the gl2d fragment stages (the .dksh of the
// SwitchGL migration's Step 5), compose.h's own code in GLSL, macro-parameterized the same
// way: the including stage defines the KD_* accessors (the storage buffers it binds) and
// the constants (KD_HD, KD_SUB_X, KD_PIXEL, ...), this file the functions. Included
// textually by scripts/gen-dksh.py.
//
// The functions are line-for-line with port/gfx/compose.h, verified there against the
// per-pixel emulator by the Steps 1-4 offline gates (and the same algebra the Switch's
// own compute shader has run since the port's first HD build): the float helpers, kd_fine
// (the 5-to-8 channel expansion), kd_ext_color, the affine helpers, and the HD tile kernel
// (kd_hd with its colour and index forms and the movie bitmap's own).

float kd_minf(float a, float b) { return a < b ? a : b; }
float kd_maxf(float a, float b) { return a > b ? a : b; }

/* A signed 16-bit half of a word. */
int kd_s16(uint v) { return int((v & 0xffffu) ^ 0x8000u) - 0x8000; }

float kd_floorf(float x)
{
    const float t = float(int(x));
    return t > x ? t - 1.0 : t;
}

int kd_clampi(int x, int lo, int hi) { return x < lo ? lo : (x > hi ? hi : x); }

/* Exact a / b and a % b for a variable b != 0 (scripts/spirv-exact-idiv.py's rule, by hand):
 * uam lowers an integer division by a variable to a float reciprocal that is off by one when
 * the quotient is whole (6 / 3 -> 1), which picked the wrong tile of an HD sheet (3 Dec: the
 * dialogue box clear, junk tiles). The float estimate, then integer correction steps. */
uint kd_udiv(uint a, uint b)
{
    uint q = uint(float(a) / float(b));
    if (q * b > a) {
        q -= 1u;
    }
    if (q * b > a) {
        q -= 1u;
    }
    if (a - q * b >= b) {
        q += 1u;
    }
    if (a - q * b >= b) {
        q += 1u;
    }
    return q;
}

uint kd_umod(uint a, uint b) { return a - kd_udiv(a, b) * b; }

/* Catmull-Rom's weight for a texel `d` texels from where it is read (0 from 2 on). */
float kd_cubic(float d)
{
    const float x = d < 0.0 ? -d : d;
    return x < 1.0 ? (1.5 * x - 2.5) * x * x + 1.0 : (x < 2.0 ? ((-0.5 * x + 2.5) * x - 4.0) * x + 2.0 : 0.0);
}

/* A BGR555 colour's channels as 8 bits (compose.h's kd_fine). */
uint kd_fine(uint bgr555)
{
    uint acc = 0u;
    uint n;
    for (n = 0u; n < 3u; ++n) {
        const uint c = (bgr555 >> (5u * n)) & 31u;
        acc |= (c * 8u + (c >> 2)) << (8u * n);
    }
    return acc;
}

/* The engine's extended layer palettes: kd_ext_color (the KET_EXTENDED elements' and the
 * extended text layers' colour). */
uint kd_ext_color(uint slot, uint pal, uint index)
{
    return KD_BGEXT16((slot * 0x2000u + pal * 512u + index * 2u) & 0x7ffeu) & 0x7fffu;
}

/* Where inside its DS texel the output pixel falls: the fraction of an affine coordinate
 * (8 fractional bits) moved to the output pixel's place (compose.h's kd_affine_sub). */
float kd_affine_sub(int at, int along_x, int along_y)
{
    const float f = (float(at) + float(along_x) * KD_SUB_X + float(along_y) * KD_SUB_Y) / 256.0;
    return f - kd_floorf(f);
}

/* How many DS pixels an output pixel spans along an affine picture's axis. */
float kd_affine_reach(int along_x, int along_y)
{
    return float((along_x < 0 ? -along_x : along_x) + (along_y < 0 ? -along_y : along_y)) / 256.0 * KD_PIXEL;
}

/* hd_rgb16 (hd_deko3d.c's packing): an opaque picture's texels are two RGB565 halfwords per
 * word, its entry's first texel's slot carrying the format in bits 28-29 (0: the word itself).
 * The texel reads become nx_texel(slot), which returns the decoded RGBA8 word -- or the word
 * itself for a plain slot, so a table read (KD_HD_FIRST and friends, always below the texels)
 * passes through unchanged. All shifts, no division (uam's rule below kd_udiv). */
uint nx_texel(uint slot)
{
    uint fmt = slot >> 28;
    if (fmt == 0u) {
        return KD_HD_TEXEL(slot);
    }
    uint h = (KD_HD_TEXEL((slot & 268435455u) >> 1) >> ((slot & 1u) << 4)) & 65535u;
    uint r = (h >> 11u) & 31u;
    uint g = (h >> 5u) & 63u;
    uint b = h & 31u;
    return ((r << 3) | (r >> 2)) | (((g << 2) | (g >> 4)) << 8) | (((b << 3) | (b >> 2)) << 16) | 4278190080u;
}

/* A replaced tile in the game's palette: KD_HD_INDEX | the index at (u, v), or 0 where it
 * is clear (compose.h's kd_hd_index). */
uint kd_hd_index(uint id, uint tile, float u, float v)
{
    const uint info = KD_HD_INFO(id);
    const uint scale = (info >> 8) & 0xffu, columns = info >> 16, side = 8u * scale;
    uint x = uint(u * float(scale)), y = uint(v * float(scale)), texel;
    x = (x < side ? x : side - 1u) + kd_umod(tile, columns) * side;
    y = (y < side ? y : side - 1u) + kd_udiv(tile, columns) * side;
    if (x >= KD_HD_WIDTH(id) || y >= KD_HD_HEIGHT(id)) {
        return 0u;
    }
    texel = nx_texel(KD_HD_FIRST(id) + y * KD_HD_WIDTH(id) + x);
    return (texel & 0xffu) != 0u ? KD_HD_INDEX | (texel & 0xffu) : 0u;
}

/* A replaced tile's colour under an output pixel `ru` x `rv` DS pixels wide at (u, v): the
 * texels it covers averaged, or, when it is smaller than a texel, a smooth Catmull-Rom
 * blend of the 4 x 4 around (the texel under it, sharp, for a sheet at the DS's own size).
 * KD_HD | the colour, how much shows through in bits 24-30 (KD_SEE_THROUGH); 0 where
 * clear (compose.h's kd_hd_colour, line for line). */
uint kd_hd_colour(uint id, uint tile, float u, float v, float ru, float rv)
{
    const uint info = KD_HD_INFO(id);
    const uint scale = (info >> 8) & 0xffu, columns = info >> 16;
    uint side = 8u * scale; /* a tile's texels across, in the copy read */
    uint width = KD_HD_WIDTH(id), height = KD_HD_HEIGHT(id), first = KD_HD_FIRST(id);
    float texels = kd_maxf(ru, rv) * float(scale); /* texels under the pixel, across */
    float k, x0, x1, y0, y1, r = 0.0, g = 0.0, b = 0.0, a = 0.0, area = 0.0;
    uint x, y, ox, oy, seen;
    if ((info & 8u) != 0u) {
        /* the next smaller copy while its texels still come from one tile each */
        while (texels >= 2.0 && (side & 1u) == 0u) {
            first += width * height;
            width = width > 1u ? width >> 1 : 1u;
            height = height > 1u ? height >> 1 : 1u;
            side >>= 1;
            texels *= 0.5;
        }
    }
    k = float(side) / 8.0; /* texels in a DS pixel */
    ox = kd_umod(tile, columns) * side;
    oy = kd_udiv(tile, columns) * side;
    if (texels < 1.0 && scale == 1u) {
        /* a sheet at the DS's own size: its texels are DS pixels, drawn as the game's own
         * are -- sharp, the texel under the pixel */
        const uint tx = uint(kd_clampi(int(u), 0, 7)), ty = uint(kd_clampi(int(v), 0, 7));
        uint texel = 0u; /* past the picture: clear */
        if (ox + tx < width && oy + ty < height) {
            texel = nx_texel(first + (oy + ty) * width + ox + tx);
        }
        seen = uint((1.0 - float(texel >> 24) / 255.0) * 127.0 + 0.5);
        return seen >= 127u ? 0u : KD_HD | (seen << 24) | (texel & 0xffffffu);
    }
    if (texels < 1.0) {
        /* drawn larger than its texels: the 4 x 4 round the pixel's centre, those past
         * the tile's edge read at its edge (the tile beside it in the sheet is not the
         * one beside it on the screen) */
        const float fx = u * k - 0.5, fy = v * k - 0.5;
        const float bx = kd_floorf(fx), by = kd_floorf(fy);
        const int last = int(side) - 1;
        for (int j = -1; j <= 2; ++j) {
            const float wy = kd_cubic(fy - (by + float(j)));
            const uint ty = uint(kd_clampi(int(by) + j, 0, last));
            for (int i = -1; i <= 2; ++i) {
                const float w = wy * kd_cubic(fx - (bx + float(i)));
                const uint tx = uint(kd_clampi(int(bx) + i, 0, last));
                uint texel = 0u; /* past the picture: clear */
                float ta;
                area += w;
                if (ox + tx < width && oy + ty < height) {
                    texel = nx_texel(first + (oy + ty) * width + ox + tx);
                }
                ta = w * float(texel >> 24);
                r += ta * float(texel & 255u);
                g += ta * float((texel >> 8) & 255u);
                b += ta * float((texel >> 16) & 255u);
                a += ta;
            }
        }
        x1 = x0 = 0.0; /* the area's loop below reads none */
        y1 = y0 = 0.0;
    } else {
        x0 = kd_maxf((u - 0.5 * ru) * k, 0.0);
        x1 = kd_minf((u + 0.5 * ru) * k, float(side));
        y0 = kd_maxf((v - 0.5 * rv) * k, 0.0);
        y1 = kd_minf((v + 0.5 * rv) * k, float(side));
    }
    for (y = uint(y0); float(y) < y1; ++y) {
        const float wy = kd_minf(float(y + 1u), y1) - kd_maxf(float(y), y0);
        for (x = uint(x0); float(x) < x1; ++x) {
            const float w = wy * (kd_minf(float(x + 1u), x1) - kd_maxf(float(x), x0));
            uint texel;
            float ta;
            area += w;
            if (ox + x >= width || oy + y >= height) {
                continue; /* past the picture: clear */
            }
            texel = nx_texel(first + (oy + y) * width + ox + x);
            ta = w * float(texel >> 24);
            r += ta * float(texel & 255u);
            g += ta * float((texel >> 8) & 255u);
            b += ta * float((texel >> 16) & 255u);
            a += ta;
        }
    }
    if (a <= 0.0 || area <= 0.0) {
        return 0u;
    }
    /* (Catmull-Rom's weights go below 0 and the sum above: kept within what a texel can be) */
    seen = uint((1.0 - kd_minf(a / (area * 255.0), 1.0)) * 127.0 + 0.5);
    if (seen >= 127u) {
        return 0u;
    }
    return KD_HD | (seen << 24) | (uint(kd_minf(kd_maxf(r / a, 0.0), 255.0) + 0.5)) |
           (uint(kd_minf(kd_maxf(g / a, 0.0), 255.0) + 0.5) << 8) |
           (uint(kd_minf(kd_maxf(b / a, 0.0), 255.0) + 0.5) << 16);
}

/* Replaced tile `entry` (a KD_HD_BG or KD_HD_OBJ word) at (u, v) inside its 8x8 tile, in
 * DS pixels, for an output pixel `ru` x `rv` DS pixels wide (compose.h's kd_hd). */
uint kd_hd(uint entry, float u, float v, float ru, float rv)
{
    const uint id = (entry >> 20) - 1u;
    const uint tile = entry & 0xfffffu;
    const uint info = KD_HD_INFO(id);
    if ((info & 4u) != 0u || (info >> 16) == 0u || ((info >> 8) & 0xffu) == 0u || u < 0.0 || v < 0.0) {
        return 0u;
    }
    return (info & 1u) != 0u ? kd_hd_index(id, tile, u, v) : kd_hd_colour(id, tile, u, v, ru, rv);
}

/* The texel of a replaced bitmap (a movie's frame) for unit `entry`, at the bitmap's byte
 * `at`, with the output pixel at (fu, fv) inside its DS pixel (compose.h's kd_hd_bitmap).
 * Its info holds the 32-byte units per row in bits 8-15 and the rows in bits 16-31. */
uint kd_hd_bitmap(uint entry, uint at, float fu, float fv)
{
    const uint id = (entry >> 20) - 1u;
    const uint unit = entry & 0xfffffu;
    const uint info = KD_HD_INFO(id);
    const uint units = (info >> 8) & 0xffu, rows = info >> 16;
    const uint width = KD_HD_WIDTH(id), height = KD_HD_HEIGHT(id);
    uint x, y, texel;
    if ((info & 4u) == 0u || units == 0u || rows == 0u) {
        return 0u;
    }
    x = uint(((float(kd_umod(unit, units) * 16u + ((at & 31u) >> 1)) + fu) * float(width)) / float(units * 16u));
    y = uint(((float(kd_udiv(unit, units)) + fv) * float(height)) / float(rows));
    if (x >= width || y >= height) {
        return 0u;
    }
    texel = nx_texel(KD_HD_FIRST(id) + y * width + x);
    return (texel >> 24) >= 128u ? KD_HD | (texel & 0xffffffu) : 0u;
}
