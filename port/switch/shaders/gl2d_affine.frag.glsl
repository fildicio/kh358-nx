// gl2d_affine.frag — the gl2d affine program's fragment stage (the SwitchGL migration's
// Step 5): an affine/bitmap layer's own picture under one output pixel, eval_affine.c's
// whole algebra (the Step 1 half-step's gate-verified model) in GLSL: the mosaic snap, the
// transform at the DS dot (the reference point moved down its row, the matrix step along
// it), the wrap or the outside read, kd_affine's own forms -- the affine map's 8/16-bit
// entries with the extended form's flips, the 64-byte tiles, the 256-colour and direct
// bitmaps read straight, the movie frame's own HD read -- and the HD tile through the
// shared kernel with the affine sub/reach (the sub-pixel only inside the HD sample).
//
// The output is the text stage's own contract: the thing's (colour, coverage)
// premultiplied for the over-composition -- (C.rgb * a, a) -- so the store pass makes the
// DS's K + 1 + F x 254 of the accumulated stack.
//
// The uniform page is render2d.h's affine contract: papb, pcpd, refx, refy, width, height,
// flags (bits 0-7 the kind; bit 8 the wrap; bits 12-14 the ext slot; 16-20/24-28 the
// mosaic; bit 31 the mosaic on), the bg mask, the HD map's word offset, the map, chars and
// bitmap offsets, and N.
#version 460

layout(binding = 0, std430) readonly buffer bg_buf
{
    uint _m0[];
} bg_1; /* the engine's layers memory: its pages, then its HD map words */

layout(binding = 1, std430) readonly buffer bgext_buf
{
    uint _m0[];
} bgext_1; /* the engine's extended layer palettes */

layout(binding = 2, std430) readonly buffer palette_buf
{
    uint _m0[];
} pal_1; /* the description's palette, 256 words of 16-bit colours */

layout(binding = 3, std430) readonly buffer hd_buf
{
    uint _m0[];
} hd_1; /* the HD tiles and the elements' images */

layout(binding = 0, std140) uniform Affine
{
    uint _papb;
    uint _pcpd;
    uint _refx;
    uint _refy;
    uint _width;
    uint _height;
    uint _flags;
    uint _mask;
    uint _hdoff;
    uint _map;
    uint _chars;
    uint _bitmap;
    uint _scale;
} aff_;

layout(location = 0) out vec4 out_color;

/* The per-pixel place the shared helpers read (compose2d.hlsl's own pattern). */
float g_sub_x, g_sub_y;
uint g_scale;

#define KD_HD 0x80000000u
#define KD_HD_INDEX 0x40000000u

#define KD_HD_BG(u) (bg_1._m0[(u)])
#define KD_HD_FIRST(id) (hd_1._m0[(id) * 4u])
#define KD_HD_WIDTH(id) (hd_1._m0[(id) * 4u + 1u])
#define KD_HD_HEIGHT(id) (hd_1._m0[(id) * 4u + 2u])
#define KD_HD_INFO(id) (hd_1._m0[(id) * 4u + 3u])
#define KD_HD_TEXEL(i) (hd_1._m0[(i)])
#define KD_BGEXT16(a) ((bgext_1._m0[(a) >> 2] >> (((a) & 2u) * 8u)) & 0xffffu)
#define KD_SUB_X g_sub_x
#define KD_SUB_Y g_sub_y
#define KD_PIXEL (1.0 / float(g_scale))

#include "gl2d_kd.glsl"

/* A 16-bit word of the description's palette (compose2d.hlsl's KD_PAL16: the layers' half). */
uint pal16(uint index)
{
    return (pal_1._m0[(index >> 1)] >> ((index & 1u) * 16u)) & 0xffffu;
}

/* The target contract's form of a BGR555 | KD_OPAQUE colour (render2d.h): R, G, B the 5-bit
 * channels expanded -- /31.0 is exactly (c << 3) | (c >> 2) once stored -- A the PRESENT bit
 * (bit 7: a colour drew here; an all-zero texel is the clear, and a black palette entry is
 * neither), seen 0. */
vec4 opaque555(uint c)
{
    return vec4(vec3(float(c & 31u), float((c >> 5) & 31u), float((c >> 10) & 31u)) / 31.0,
                128.0 / 255.0);
}

void main()
{
    const uint n = aff_._scale;
    const float place_x = (gl_FragCoord.x - 0.5) / float(n);
    const float place_y = (gl_FragCoord.y - 0.5) / float(n);
    int x = int(place_x);
    int row = int(place_y);
    g_sub_x = place_x - float(x);
    g_sub_y = place_y - float(row);
    g_scale = n;
    const float pixel = 1.0 / float(n);
    const uint mask = aff_._mask;
    const uint k = aff_._flags & 0xffu;
    const int w = int(aff_._width), h = int(aff_._height);
    const int pa = kd_s16(aff_._papb), pb = kd_s16(aff_._papb >> 16), pc = kd_s16(aff_._pcpd),
              pd_ = kd_s16(aff_._pcpd >> 16);
    int refx, refy, px, py;
    uint at, entry, index, hd;

    /* the mosaic: the DS dot snapped to its block, before the transform */
    if ((aff_._flags & 0x80000000u) != 0u) {
        const uint mw = (aff_._flags >> 16) & 31u, mh = (aff_._flags >> 24) & 31u;
        if (mw != 0u) {
            x -= int(kd_umod(uint(x), mw));
        }
        if (mh != 0u) {
            row -= int(kd_umod(uint(row), mh));
        }
    }
    /* the reference point for this row, then the step along it */
    refx = int(aff_._refx) + pb * row;
    refy = int(aff_._refy) + pd_ * row;
    px = (refx + pa * x) >> 8;
    py = (refy + pc * x) >> 8;
    if ((aff_._flags & 0x100u) != 0u) { /* the wrap */
        px = px & (w - 1);
        py = py & (h - 1);
    } else if (px < 0 || px >= w || py < 0 || py >= h) {
        out_color = vec4(0.0, 0.0, 0.0, 0.0);
        return;
    }

    if (k == 2u || k == 3u) { /* the affine, the extended affine */
        const uint ea = uint((py >> 3) * (w >> 3) + (px >> 3));
        entry = k == 2u
            ? ((bg_1._m0[(aff_._map + ea) >> 2] >> (((aff_._map + ea) & 3u) * 8u)) & 0xffu)
            : ((bg_1._m0[(aff_._map + ea * 2u) >> 2] >> (((aff_._map + ea * 2u) & 2u) * 8u)) & 0xffffu);
        {
            const uint tx = (entry & 0x400u) != 0u && k == 3u ? 7u - uint(px & 7) : uint(px & 7);
            const uint ty = (entry & 0x800u) != 0u && k == 3u ? 7u - uint(py & 7) : uint(py & 7);
            at = aff_._chars + (k == 2u ? entry : entry & 0x3ffu) * 64u;
            hd = bg_1._m0[aff_._hdoff + ((at & mask) >> 5)];
            if (hd != 0u) {
                const float su = kd_affine_sub(refx + pa * x, pa, pb);
                const float sv = kd_affine_sub(refy + pc * x, pc, pd_);
                const uint r = kd_hd(hd, float(tx) + ((entry & 0x400u) != 0u && k == 3u ? 1.0 - su : su),
                                     float(ty) + ((entry & 0x800u) != 0u && k == 3u ? 1.0 - sv : sv),
                                     kd_affine_reach(pa, pb), kd_affine_reach(pc, pd_));
#ifdef GL2D_HD_DIAG
                /* 3 Dec diag: R = kd_hd said clear, G = an HD colour, B = the table word readable */
                out_color = vec4(r == 0u ? 1.0 : 0.0, (r & KD_HD) != 0u ? 1.0 : 0.0,
                                 KD_HD_INFO((hd >> 20) - 1u) != 0u ? 1.0 : 0.0, 1.0);
                return;
#endif
                if ((r & KD_HD) != 0u) {
                    out_color = vec4(vec3(float(r & 255u), float((r >> 8) & 255u),
                                          float((r >> 16) & 255u)) / 255.0,
                                     (128.0 + float((r >> 24) & 0x7fu)) / 255.0); /* present | seen */
                    return;
                }
                index = r & 0xffu;
            } else {
                const uint a8 = (at + ty * 8u + tx) & mask;
                index = (bg_1._m0[a8 >> 2] >> ((a8 & 3u) * 8u)) & 0xffu;
            }
            if (index == 0u) {
                out_color = vec4(0.0, 0.0, 0.0, 0.0);
                return;
            }
            if (k == 2u) {
                out_color = opaque555(pal16(index) & 0x7fffu);
                return;
            }
            const uint slot = (aff_._flags >> 12) & 7u;
            out_color = opaque555(slot != 0u ? kd_ext_color(slot - 1u, entry >> 12, index)
                                            : (pal16(index) & 0x7fffu));
            return;
        }
    }
    if (k == 4u || k == 6u) { /* the 256-colour bitmaps */
        const uint a8 = (aff_._bitmap + uint(py * w + px)) & mask;
        index = (bg_1._m0[a8 >> 2] >> ((a8 & 3u) * 8u)) & 0xffu;
        if (index == 0u) {
            out_color = vec4(0.0, 0.0, 0.0, 0.0);
            return;
        }
        out_color = opaque555(pal16(index) & 0x7fffu);
        return;
    }
    { /* k == 5: the direct-colour bitmap, bit 15 its alpha; a movie's frame its own HD read */
        const uint byte_at = (aff_._bitmap + uint(py * w + px) * 2u) & mask & ~1u;
        hd = bg_1._m0[aff_._hdoff + (((aff_._bitmap + uint(py * w + px) * 2u) & mask) >> 5)];
        uint color;
        if (hd != 0u) {
            const uint r = kd_hd_bitmap(hd, (aff_._bitmap + uint(py * w + px) * 2u) & mask,
                                        kd_affine_sub(refx + pa * x, pa, pb),
                                        kd_affine_sub(refy + pc * x, pc, pd_));
            if (r != 0u) {
                out_color = vec4(vec3(float(r & 255u), float((r >> 8) & 255u),
                                      float((r >> 16) & 255u)) / 255.0, 128.0 / 255.0); /* present, seen 0 */
                return;
            }
        }
        color = (bg_1._m0[byte_at >> 2] >> ((byte_at & 2u) * 8u)) & 0xffffu;
        if ((color & 0x8000u) == 0u) {
            out_color = vec4(0.0, 0.0, 0.0, 0.0);
            return;
        }
        const uint c = color & 0x7fffu;
        out_color = vec4(vec3(float(c & 31u), float((c >> 5) & 31u), float((c >> 10) & 31u)) /
                             31.0, 128.0 / 255.0); /* present, seen 0 */
    }
}
