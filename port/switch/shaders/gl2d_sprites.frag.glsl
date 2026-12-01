// gl2d_sprites.frag — the gl2d sprite program's fragment stage, in Gate 4b's model: ONE sprite's
// own picture under the pixel, es_quad's whole algebra (eval_sprite.c's gate-verified model -- the
// gate that PASSED as the raster replay): the box test with its byte-wrapped row (a miss is the
// discard the raster's clipping would make), the plain flips' dot-grid mirror, the double-size
// affine's rotation with its rejected outside, the tile mapping (1D steps, 2D blocks, the
// direct-colour bitmap mode's addresses), the 4/8-bit texels, the palette banks (the sprites' at
// 256 up, the extended one), and the HD tile through the shared kernel (gl2d_kd.glsl).
//
// The output is the raster's own three targets, not the premultiplied blend the ungated draft had:
//   attachment 0 (RGBA8) the colour: R, G, B the kd word's own 8-bit RGB (an HD word's rgb888 as
//                 stored; a DS word's 15-bit colour expanded 5-bit-a-channel, (c << 3) | (c >> 2),
//                 compose's own expansion), A the HD word's seen (0-127, how much of what is under
//                 it shows through; 0 for a DS word, fully its own).
//   attachment 1 (RGBA8) the word's own parts: R the prio, G the mode, B 1 when the word is HD,
//                 A 255.
//   attachment 2 the window target: the window pass alone writes it (255 where a mode-2 sprite
//                 covers); the colour pass's write mask leaves it alone.
// The stack pass (gl2d_stack) rebuilds the kd sprite word from 0 and 1 -- a DS word's 15 bits are
// the expanded bytes' own ((byte >> 3) is the 5-bit channel back), an HD word is
// KD_HD | seen << 24 | rgb -- and answers kd_sprites' (colour, prio, mode, window) with the depth
// target's LESS having already made the selection.
//
// The uniform page is render2d.h's sprite contract: the desc's KD_OBJ word, the engine's
// sprite-memory mask, the HD map's word offset, N, and the pass (0 the colour draw, 1 the window
// draw: only the mode-2 sprites mark, everything else discards, no depth).
#version 460

layout(binding = 0, std430) readonly buffer obj_buf
{
    uint _m0[];
} obj_1; /* the engine's sprites memory: its pages, then its HD map words */

layout(binding = 1, std430) readonly buffer objext_buf
{
    uint _m0[];
} objext_1; /* the engine's extended sprite palettes */

layout(binding = 2, std430) readonly buffer palette_buf
{
    uint _m0[];
} pal_1; /* the description's palette, the sprites' half at index 256 up */

layout(binding = 3, std430) readonly buffer hd_buf
{
    uint _m0[];
} hd_1; /* the HD tiles and the elements' images */

layout(binding = 0, std140) uniform Sprites
{
    uint _obj;
    uint _mask;
    uint _hdoff;
    uint _scale;
    uint _pass;
} spr_;

layout(location = 0) flat in uvec4 v_box; /* x, y, bw, bh */
layout(location = 1) flat in uvec4 v_wh;  /* w, h, the size flags, the tile word */
layout(location = 2) flat in uvec3 v_m;   /* papb, pcpd, the OAM index */
layout(location = 3) in vec2 v_pos;       /* the fragment's own place, output pixels */

layout(location = 0) out vec4 out_color;  /* the colour target: rgb + seen */
layout(location = 1) out vec4 out_meta;    /* the word's parts: prio, mode, hd, the window bit (A --
                                              the window pass alone writes A, its write mask the other
                                              three channels' own; uam holds but 8 image units) */

/* The per-pixel place the shared helpers read (compose2d.hlsl's own pattern). */
float g_sub_x, g_sub_y;
uint g_scale;

#define KD_HD 0x80000000u
#define KD_HD_INDEX 0x40000000u

#define KD_HD_OBJ(u) (obj_1._m0[(u)])
#define KD_BGEXT16(a) ((objext_1._m0[(a) >> 2] >> (((a) & 2u) * 8u)) & 0xffffu) /* kd_ext_color's own read,
    never called on the sprite paths -- the extended sprite palettes are read inline below */
#define KD_HD_FIRST(id) (hd_1._m0[(id) * 4u])
#define KD_HD_WIDTH(id) (hd_1._m0[(id) * 4u + 1u])
#define KD_HD_HEIGHT(id) (hd_1._m0[(id) * 4u + 2u])
#define KD_HD_INFO(id) (hd_1._m0[(id) * 4u + 3u])
#define KD_HD_TEXEL(i) (hd_1._m0[(i)])
#define KD_SUB_X g_sub_x
#define KD_SUB_Y g_sub_y
#define KD_PIXEL (1.0 / float(g_scale))

#include "gl2d_kd.glsl"

/* A 16-bit word of the description's palette (compose2d.hlsl's KD_PAL16). */
uint pal16(uint index)
{
    return (pal_1._m0[(index >> 1)] >> ((index & 1u) * 16u)) & 0xffffu;
}

void main()
{
    const uint n = spr_._scale;
    g_scale = n;
    const float ds_x = v_pos.x / float(n), ds_y = v_pos.y / float(n);
    g_sub_x = fract(ds_x); /* the place inside the DS pixel -- the affine and flip paths' own */
    g_sub_y = fract(ds_y);
    const float sub_x = g_sub_x;
    const float sub_y = g_sub_y;
    const float pixel = 1.0 / float(n);
    const int x = int(floor(ds_x)), row = int(floor(ds_y));
    /* the record's words, the vertex stage's own flat contract */
    const int x_s = int(v_box.x);                       /* GL2D_SV_X, signed */
    const uint y = v_box.y, bw = v_box.z, bh = v_box.w;
    const uint w = v_wh.x, h = v_wh.y;
    const uint flags = v_wh.z;
    const uint tile_word = v_wh.w;
    const uint papb = v_m.x, pcpd = v_m.y;
    const uint mode = (flags >> 21u) & 3u;               /* KDS_MODE_SHIFT */
    const uint prio = (flags >> 23u) & 3u;               /* KDS_PRIO_SHIFT */
    uint tx, ty;
    float fu, fv, ru = pixel, rv = pixel;
    uint r;

    if (spr_._pass != 0u) {
        /* the window draw: no depth, the META target's A alone written (the emitter's write mask holds
         * the colour target and meta's other channels); only the mode-2 sprites mark, all else discards */
        if (mode != 2u) {
            discard;
        }
        out_meta = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }
    if (mode == 2u) {
        discard; /* the sprite window's own sprite: it marks the window pass, it never shows */
    }
    {
        const uint dy = (uint(row) - y) & 0xffu;
        const int dx = x - x_s;
        if (dy >= bh || dx < 0 || dx >= int(bw)) {
            discard; /* not this quad's: the raster would have clipped it away */
        }
        if ((flags & 0x20000u) != 0u) { /* KDS_AFFINE */
            const int pa = kd_s16(papb), pb_ = kd_s16(papb >> 16);
            const int pc = kd_s16(pcpd), pd_ = kd_s16(pcpd >> 16);
            const int rx = dx - int(bw / 2u), ry = int(dy) - int(bh / 2u);
            const int ax = ((pa * rx + pb_ * ry) >> 8) + int(w / 2u);
            const int ay = ((pc * rx + pd_ * ry) >> 8) + int(h / 2u);
            if (ax < 0 || ax >= int(w) || ay < 0 || ay >= int(h)) {
                discard; /* the double-size box's rejected outside */
            }
            tx = uint(ax);
            ty = uint(ay);
            fu = kd_affine_sub(pa * rx + pb_ * ry, pa, pb_);
            fv = kd_affine_sub(pc * rx + pd_ * ry, pc, pd_);
            ru = kd_affine_reach(pa, pb_);
            rv = kd_affine_reach(pc, pd_);
        } else {
            tx = (flags & 0x40000u) != 0u ? w - 1u - uint(dx) : uint(dx); /* KDS_HFLIP */
            ty = (flags & 0x80000u) != 0u ? h - 1u - dy : dy;             /* KDS_VFLIP */
            fu = (flags & 0x40000u) != 0u ? 1.0 - sub_x : sub_x;
            fv = (flags & 0x80000u) != 0u ? 1.0 - sub_y : sub_y;
        }
    }
    {
        const uint obj = spr_._obj;
        const uint tile = tile_word & 0x3ffu;
        const uint pal = (tile_word >> 12) & 15u;
        const uint mask = spr_._mask;
        uint address, hd, index, pair, color;

        if (mode == 3u) { /* the direct-colour bitmap sprite */
            if ((obj & 0x8u) != 0u) { /* KDO_BITMAP_1D */
                address = tile * (((obj & 0x10u) != 0u) ? 256u : 128u) + (ty * w + tx) * 2u;
            } else {
                const uint bmask = (obj & 0x20u) != 0u ? 0x1fu : 0x0fu; /* KDO_BITMAP_WIDE */
                const uint width = (obj & 0x20u) != 0u ? 256u : 128u;
                address = (tile & bmask) * 0x10u + (tile & ~bmask) * 0x80u + (ty * width + tx) * 2u;
            }
            hd = obj_1._m0[spr_._hdoff + ((address & mask) >> 5)];
            if (hd != 0u) {
                r = kd_hd_bitmap(hd, address & mask, fu, fv);
                if (r != 0u) {
                    out_color = vec4(vec3(float(r & 255u), float((r >> 8u) & 255u),
                                           float((r >> 16u) & 255u)) / 255.0,
                                     128.0 / 255.0); /* present, seen 0: KD_HD | rgb888 */
                    out_meta = vec4(float(prio) / 255.0, float(mode) / 255.0, 1.0, 0.0);
                    return;
                }
            }
            {
                const uint a = address & mask & ~1u;
                color = (obj_1._m0[a >> 2] >> ((a & 2u) * 8u)) & 0xffffu;
                if ((color & 0x8000u) == 0u) {
                    discard;
                }
                r = color; /* 0x8000 | c15, the DS opaque word's own shape */
            }
        } else if ((flags & 0x100000u) != 0u) { /* KDS_256COLOURS */
            if ((obj & 0x1u) != 0u) { /* KDO_TILE_1D */
                address = tile * (32u << ((obj >> 1) & 3u)) + ((ty >> 3) * (w >> 3) + (tx >> 3)) * 64u;
            } else {
                address = (tile & ~1u) * 32u + (ty >> 3) * 1024u + (tx >> 3) * 64u;
            }
            hd = obj_1._m0[spr_._hdoff + ((address & mask) >> 5)];
            if (hd != 0u) {
                r = kd_hd(hd, float(tx & 7u) + fu, float(ty & 7u) + fv, ru, rv);
                if ((r & KD_HD) != 0u) {
                    const uint seen = (r >> 24) & 0x7fu;
                    out_color = vec4(vec3(float(r & 255u), float((r >> 8u) & 255u),
                                           float((r >> 16u) & 255u)) / 255.0,
                                     (128.0 + float(seen)) / 255.0); /* present | seen */
                    out_meta = vec4(float(prio) / 255.0, float(mode) / 255.0, 1.0, 0.0);
                    return;
                }
                index = r & 0xffu;
            } else {
                const uint a8 = (address & mask) + (ty & 7u) * 8u + (tx & 7u);
                index = (obj_1._m0[a8 >> 2] >> ((a8 & 3u) * 8u)) & 0xffu;
            }
            if (index == 0u) {
                discard;
            }
            if ((obj & 0x40u) != 0u) { /* KDO_OBJ_EXT_PAL */
                const uint a = (pal * 512u + index * 2u) & 0x1ffeu;
                r = 0x8000u | ((objext_1._m0[a >> 2] >> ((a & 2u) * 8u)) & 0x7fffu);
            } else {
                r = 0x8000u | (pal16(256u + index) & 0x7fffu); /* KD_OPAQUE's own bit */
            }
        } else {
            /* the 16-colour sprite */
            if ((obj & 0x1u) != 0u) {
                address = tile * (32u << ((obj >> 1) & 3u)) + ((ty >> 3) * (w >> 3) + (tx >> 3)) * 32u;
            } else {
                address = tile * 32u + (ty >> 3) * 1024u + (tx >> 3) * 32u;
            }
            hd = obj_1._m0[spr_._hdoff + ((address & mask) >> 5)];
            if (hd != 0u) {
                r = kd_hd(hd, float(tx & 7u) + fu, float(ty & 7u) + fv, ru, rv);
                if ((r & KD_HD) != 0u) {
                    const uint seen = (r >> 24) & 0x7fu;
                    out_color = vec4(vec3(float(r & 255u), float((r >> 8u) & 255u),
                                           float((r >> 16u) & 255u)) / 255.0,
                                     (128.0 + float(seen)) / 255.0); /* present | seen */
                    out_meta = vec4(float(prio) / 255.0, float(mode) / 255.0, 1.0, 0.0);
                    return;
                }
                index = r & 15u;
            } else {
                const uint a8 = (address & mask) + (ty & 7u) * 4u + (tx & 7u) / 2u;
                pair = (obj_1._m0[a8 >> 2] >> ((a8 & 3u) * 8u)) & 0xffu;
                index = (tx & 1u) != 0u ? pair >> 4 : pair & 15u;
            }
            if (index == 0u) {
                discard;
            }
            r = 0x8000u | (pal16(256u + pal * 16u + index) & 0x7fffu);
        }
    }
    /* the DS word (0x8000 | c15): expanded 5-bit-a-channel, compose's own (c << 3) | (c >> 2);
     * byte >> 3 is the 5-bit channel back, so the stack can rebuild the word if it wants it */
    const uint c = r & 0x7fffu;
    const uint r5 = c & 31u, g5 = (c >> 5) & 31u, b5 = (c >> 10) & 31u;
    out_color = vec4(vec3(float((r5 << 3) | (r5 >> 2)), float((g5 << 3) | (g5 >> 2)),
                          float((b5 << 3) | (b5 >> 2))) / 255.0,
                     128.0 / 255.0); /* present, seen 0: a DS sprite is fully its own */
    out_meta = vec4(float(prio) / 255.0, float(mode) / 255.0, 0.0, 0.0);
}
