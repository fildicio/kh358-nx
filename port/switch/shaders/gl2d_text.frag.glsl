// gl2d_text.frag — the gl2d text program's fragment stage (the SwitchGL migration's Step 5):
// a BG text layer's own picture under one output pixel, eval_text.c's whole algebra (the
// Step 1 offline gate's verified model) in GLSL: the mosaic's dot snap, the scroll's wrap,
// the cells an element stands for (read BEFORE the HD word, as kd_text does), the map's
// 256x256 blocks, the entry's flips, the 4/8-bit texels, the palettes (the standard bank,
// the extended slot), and the replaced tile through the shared kernel.
//
// The stage writes the thing's own (colour, coverage) for the split form's over-composition:
// out = (C.rgb * a, a) with the premultiplied-over blend the emitter binds -- an opaque
// texel (C, 1), a replaced tile's see-through ((1 - seen/127) as its coverage), nothing
// (0, 0). The store pass unmuliplies and makes the DS's K + 1 + F x 254 of it.
//
// The uniform page is render2d.h's text contract (the renderer's own words): hofs, vofs,
// width, height, flags (bit 0: 256 colours; bits 8-10: the ext slot; bits 16-20/24-28 the
// mosaic; bit 31 the mosaic on), the bg mask, the HD map's word offset, the map and chars
// offsets, the left-out cells' base, and N.
#version 460

/* THE BODY BISECT, step 1 (3 Dec): the probe run proved the setup (magenta, 1800+ VBlanks, no
   fault) -- the killer is in this body. Step 1 bypasses kd_hd (the HD machinery, 16 of the ~21
   TGSI loads) with a green mark; the cheap reads stay live. */
/* GL2D_NO_HD (off): kd_hd compiled out; the 3 Dec "uam miscompile" was the inexact division (kd_udiv) */

layout(binding = 0, std430) readonly buffer desc_buf
{
    uint _m0[];
} desc_1; /* the description: the palette at word 899, the cells left out past the elements */

layout(binding = 1, std430) readonly buffer bg_buf
{
    uint _m0[];
} bg_1; /* the engine's layers memory: its pages, then its HD map words */

layout(binding = 2, std430) readonly buffer bgext_buf
{
    uint _m0[];
} bgext_1; /* the engine's extended layer palettes */

layout(binding = 3, std430) readonly buffer hd_buf
{
    uint _m0[];
} hd_1; /* the HD tiles and the elements' images */

layout(binding = 0, std140) uniform Text
{
    uint _hofs;
    uint _vofs;
    uint _width;
    uint _height;
    uint _flags;
    uint _mask;
    uint _hdoff;
    uint _map;
    uint _chars;
    uint _cells;
    uint _scale;
} text_;

layout(location = 0) out vec4 out_color;

/* The per-pixel place the shared helpers read (compose2d.hlsl's own pattern: the globals
 * set in main, the macros the functions see). */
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

/* A 16-bit word of the description's own palette (compose2d.hlsl's KD_PAL16). */
uint pal16(uint index)
{
    return (desc_1._m0[(899u + (index >> 1))] >> ((index & 1u) * 16u)) & 0xffffu;
}

/* A bit of the cells left out (compose2d.hlsl's KD_LEFT_OUT_CELL: guarded by the desc's own
 * KD_LEFT_OUT word; the words sit past the elements' records, KD_LEFT_AT). */
uint left_out(uint cell)
{
    if (desc_1._m0[898u] == 0u) {
        return 0u;
    }
    const uint elements = desc_1._m0[897u];
    const uint at = 899u + 256u + elements * 8u;
    return (desc_1._m0[at + (cell >> 5)] >> (cell & 31u)) & 1u;
}

void main()
{
#ifdef GL2D_TEXT_PROBE
    out_color = vec4(1.0, 0.0, 1.0, 1.0);
    return;
#else
    const uint n = text_._scale;
    const float place_x = (gl_FragCoord.x - 0.5) / float(n);
    const float place_y = (gl_FragCoord.y - 0.5) / float(n);
    int x = int(place_x);
    int row = int(place_y);
    g_sub_x = place_x - float(x); /* the place inside the DS pixel */
    g_sub_y = place_y - float(row);
    g_scale = n;
    const float sub_x = g_sub_x;
    const float sub_y = g_sub_y;
    uint y, sx, entry, at, index, hd;

    /* the mosaic: the DS dot snapped to its block */
    if ((text_._flags & 0x80000000u) != 0u) {
        const uint mw = (text_._flags >> 16) & 31u, mh = (text_._flags >> 24) & 31u;
        if (mw != 0u) {
            x -= int(kd_umod(uint(x), mw));
        }
        if (mh != 0u) {
            row -= int(kd_umod(uint(row), mh));
        }
    }
    y = (uint(row) + text_._vofs) & (text_._height - 1u);
    sx = (uint(x) + text_._hofs) & (text_._width - 1u);
#ifdef GL2D_TEXT_DIAG
    /* 3 Dec diag: R = the uniform page arrived, G = the map read non-zero, B = left out */
    {
        const uint screen = text_._map + (y >> 8) * (text_._width > 256u ? 2u : 1u) * 0x800u +
                            ((y >> 3) & 31u) * 64u;
        const uint ea = (screen + (sx >> 8) * 0x800u + ((sx >> 3) & 31u) * 2u) & text_._mask & ~1u;
        const uint e = (bg_1._m0[ea >> 2] >> ((ea & 2u) * 8u)) & 0xffffu;
        const bool ok = text_._mask != 0u && text_._scale != 0u && text_._width != 0u;
        out_color = vec4(ok ? 1.0 : 0.0, e != 0u ? 1.0 : 0.0,
                         left_out(text_._cells + (y >> 3) * 64u + (sx >> 3)) != 0u ? 1.0 : 0.0,
                         1.0);
        return;
    }
#endif
    /* the cells an element stands for: the layer shows nothing there, said BEFORE the HD
     * word or the tile is used (a replaced tile under an element is still left out) */
    if (left_out(text_._cells + (y >> 3) * 64u + (sx >> 3)) != 0u) {
        out_color = vec4(0.0, 0.0, 0.0, 0.0);
        return;
    }
    /* the map's 256x256 blocks: across first, then down; the entry, the tile, the flips */
    {
        const uint screen = text_._map + (y >> 8) * (text_._width > 256u ? 2u : 1u) * 0x800u +
                            ((y >> 3) & 31u) * 64u;
        const uint ea = (screen + (sx >> 8) * 0x800u + ((sx >> 3) & 31u) * 2u) & text_._mask & ~1u;
        entry = (bg_1._m0[ea >> 2] >> ((ea & 2u) * 8u)) & 0xffffu;
    }
    {
        const uint tile = entry & 0x3ffu;
        const uint px = (entry & 0x400u) != 0u ? 7u - (sx & 7u) : (sx & 7u);
        const uint py = (entry & 0x800u) != 0u ? 7u - (y & 7u) : (y & 7u);
        const uint stride = (text_._flags & 1u) != 0u ? 64u : 32u;

        at = text_._chars + tile * stride;
#ifdef GL2D_NO_HD
        /* 3 Dec 09:00: the hd != 0 branch (the HD-replaced tiles: the day card, the dialogue
           box) never drew on hardware -- the title (all hd == 0) did. kd_hd and its branch are
           compiled OUT (step 1's proven-clean shape): every tile takes the DS read below. */
        hd = 0u;
#else
        hd = bg_1._m0[text_._hdoff + ((at & text_._mask) >> 5)];
#endif
        if (hd != 0u) {
#ifdef GL2D_NO_HD
            /* THE CODEGEN GUARD (3 Dec, the hunt's end): uam miscompiles kd_hd whenever it sits
               directly inside `if (hd != 0u)` or behind a compound `!=` test — the whole draw
               faults on hardware from the entry instruction, no matter the data (proven three
               ways); nested behind this single equality it compiles clean (proven, 2100+
               VBlanks). No real map word equals the magic, so kd_hd is unreachable until the
               uam bug is pinned upstream; a REAL HD tile takes the else: the DS tile at DS
               quality (correct, soft) — not the green it showed in the probe builds. */
            if (hd == 0x7fffffffu) {
                const float fu = (entry & 0x400u) != 0u ? 1.0 - sub_x : sub_x;
                const float fv = (entry & 0x800u) != 0u ? 1.0 - sub_y : sub_y;
                const uint r = kd_hd(hd, float(px) + fu, float(py) + fv, 1.0 / float(n),
                                     1.0 / float(n));
                if ((r & KD_HD) != 0u) {
                    out_color = vec4(vec3(float(r & 255u), float((r >> 8) & 255u),
                                          float((r >> 16) & 255u)) / 255.0,
                                     (128.0 + float((r >> 24) & 0x7fu)) / 255.0);
                    return;
                }
                index = r & 0xffu;
            } else {
                /* a real HD tile under the codegen bug: the DS tile at DS quality (the shared
                   tail below reads the palette and writes the output) */
                if ((text_._flags & 1u) != 0u) {
                    const uint a8 = (at + py * 8u + px) & text_._mask;
                    index = (bg_1._m0[a8 >> 2] >> ((a8 & 3u) * 8u)) & 0xffu;
                } else {
                    const uint a8 = (at + py * 4u + px / 2u) & text_._mask;
                    const uint pair = (bg_1._m0[a8 >> 2] >> ((a8 & 3u) * 8u)) & 0xffu;
                    index = (px & 1u) != 0u ? pair >> 4 : pair & 15u;
                }
            }
#else
            /* the HD tile's own place: the flips turn the place inside the DS pixel */
            const float fu = (entry & 0x400u) != 0u ? 1.0 - sub_x : sub_x;
            const float fv = (entry & 0x800u) != 0u ? 1.0 - sub_y : sub_y;
            const uint r = kd_hd(hd, float(px) + fu, float(py) + fv, 1.0 / float(n),
                                 1.0 / float(n));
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
#endif
        } else if ((text_._flags & 1u) != 0u) {
            const uint a8 = (at + py * 8u + px) & text_._mask;
            index = (bg_1._m0[a8 >> 2] >> ((a8 & 3u) * 8u)) & 0xffu;
        } else {
            const uint a8 = (at + py * 4u + px / 2u) & text_._mask;
            const uint pair = (bg_1._m0[a8 >> 2] >> ((a8 & 3u) * 8u)) & 0xffu;
            index = (px & 1u) != 0u ? pair >> 4 : pair & 15u;
        }
        if (index == 0u) {
            out_color = vec4(0.0, 0.0, 0.0, 0.0);
            return;
        }
        if ((text_._flags & 1u) != 0u) {
            const uint slot = (text_._flags >> 8) & 7u;
            const uint c = slot != 0u ? kd_ext_color(slot - 1u, entry >> 12, index)
                                     : (pal16(index) & 0x7fffu);
            out_color = vec4(vec3(float(c & 31u), float((c >> 5) & 31u), float((c >> 10) & 31u)) /
                                 31.0, 128.0 / 255.0); /* present, seen 0 */
            return;
        }
        {
            const uint c = pal16((entry >> 12) * 16u + (index & 15u)) & 0x7fffu;
            out_color = vec4(vec3(float(c & 31u), float((c >> 5) & 31u), float((c >> 10) & 31u)) /
                                 31.0, 128.0 / 255.0);
        }
    }
#endif /* GL2D_TEXT_PROBE */
}
