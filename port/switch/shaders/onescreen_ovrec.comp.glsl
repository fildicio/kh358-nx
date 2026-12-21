// pic_overlay's RECORD pass (onescreen_deko3d.c): the tiles whose 2D, shapes or pictures changed since their overlay
// was recorded. Written by hand, not generated. It walks each tile's shapes as onescreen_rest.comp does but with the
// ground left symbolic (ko_sym_rest), stores the texel's overlay (top, kx, ku, from) for the replay pass, and draws
// the texel from that very overlay -- so the recording frame and every replay of it show the same texel. Its top
// (bindings, Params, the 3D's finish, the backdrop, source_at) is onescreen_rest.comp's, with its `hd` buffer
// beside the overlay buffer (pic_overlay_images: an image shape
// is premultiplied colour over what is under it, so it folds into top, kx and ku).
// uam divides integers inexactly: every integer division here is a shift (powers of two only).
#version 460
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(binding = 0, std430) readonly buffer type_ByteAddressBuffer
{
    uint _m0[];
} shapes;

// the colour keys (hd_pic_walk's shapes may have some), as onescreen.comp's `keys`
layout(binding = 1, std430) readonly buffer keys
{
    uint _m0[];
} keys_1;

// the HD replacement images (hd_deko3d.c), as onescreen_rest.comp's `hd`
layout(binding = 3, std430) readonly buffer hd
{
    uint _m0[];
} hd_1;

// the overlay (pic_overlay): a texel's premultiplied top and the weights of the 3D and the ground under it
// (ov_pack_lo / ov_pack_hi below), one uvec2 a picture texel, at y * Params.width + x
layout(binding = 4, std430) buffer ovl
{
    uvec2 _m0[];
} ovl_1;

layout(binding = 0, std140) uniform type_Params
{
    uint scale;
    uint width;
    uint height;
    uint has3d;
    uint disp3dcnt;
    uint swap_params;
    uint clear_color;
    uint clear_depth;
    uint fog_color;
    uint fog_offset;
    uint fine;
    uint shape_count;
    uvec4 edge_colors;
    uvec4 fog_table[2];
    uint frame;
    uint rule;
    uint masters;
    uint backdrop;
    uint a_upper;
    uint backdrop_w;
    uint backdrop_h;
    uint hide3d;
    float backdrop_scale;
    float backdrop_x;
    float backdrop_y;
    uint piece_count;
    uint is_animated;
    uint unused2; // the 2D's N (0: the picture's)
    uint cull;
    uint lists;
    uint scale3d;
    uint width3d;
    uint height3d;
    uint smooth3d;
    uint hud3d;
    uint list_tiles_x;
    uint over2d;
    uint shape_cache; // onescreen.comp's tile shape words (this lean pass reads 1-2 shapes: not needed here)
    uint piece_cache; // onescreen.comp's piece walk words (this lean pass has no piece walk)
    uint key_cache; // onescreen.comp's colour keys (this lean pass reads no keys)
    uint fast; // hd_pic_fast: onescreen.comp's lazy ground (this lean pass reads its ground lazily already)
    uint unused7; // hd_2d_text: bit 1 the upper's text, bit 2 the lower's
    uint split_lean; // the lean tiles' list (x | y << 16 each), words in `shapes`
    uint split_full;
    uint walk; // hd_pic_walk: the walk tiles' list (x | y << 16 each), words in `shapes`
} Params;

layout(binding = 0, r32ui) uniform readonly uimage2D color3d;
layout(binding = 1, r32ui) uniform readonly uimage2D attr3d;
layout(binding = 2, rgba8) uniform readonly image2D upper2d;
layout(binding = 3, rgba8) uniform readonly image2D lower2d;
layout(binding = 4, rgba8) uniform writeonly image2D out_picture;
layout(binding = 5, rgba8) uniform readonly image2D backdrop_image;
layout(binding = 6, r32ui) uniform readonly uimage2D hud_color3d;
layout(binding = 7, r32ui) uniform readonly uimage2D hud_attr3d;
layout(binding = 0) uniform sampler2D upper_text;
layout(binding = 1) uniform sampler2D lower_text;

// x / 2^k rounded toward zero, as C's and HLSL's signed division
// fsr_mask: the mark (gfx/onescreen.h's KO_MARK3D), 1 where the texel comes from the 3D layer -- the
// store's alpha byte carries it; the present's masked grow reads it there
uint nx_mark3d;

int div_pow2(int x, uint k)
{
    return x >= 0 ? (x >> k) : -((-x) >> k);
}

uint shape_word(uint i, uint w)
{
    return shapes._m0[i * 20u + w];
}

float shape_float(uint i, uint w)
{
    return uintBitsToFloat(shape_word(i, w));
}

uint pack(vec4 c)
{
    return uint(c.x * 255.0 + 0.5) | (uint(c.y * 255.0 + 0.5) << 8u) | (uint(c.z * 255.0 + 0.5) << 16u) |
           (uint(c.w * 255.0 + 0.5) << 24u);
}

// --- finish3d.hlsli ---------------------------------------------------------------------------------------
int finish_channel5(int c)
{
    return Params.fine != 0u ? ((c << 3) | (c >> 2)) : (c != 0 ? c * 2 + 1 : 0);
}

uint edge_color(uint index)
{
    uint word = Params.edge_colors[index >> 1u];
    return (index & 1u) != 0u ? (word >> 16u) : (word & 0xffffu);
}

uint fog_density(uint index)
{
    return (Params.fog_table[index >> 4u][(index >> 2u) & 3u] >> ((index & 3u) * 8u)) & 0x7fu;
}

uint attr_at(uint hud, ivec2 at)
{
    return hud != 0u ? imageLoad(hud_attr3d, at).x : imageLoad(attr3d, at).x;
}

uint finish3d_texel(uint hud, int w, int h, int x, int y)
{
    uint c = hud != 0u ? imageLoad(hud_color3d, ivec2(x, y)).x : imageLoad(color3d, ivec2(x, y)).x;
    // only the edge marking (bit 5) and the fog (bit 7) below use it: not read without either
    uint att = (Params.disp3dcnt & 0xa0u) != 0u ? attr_at(hud, ivec2(x, y)) : 0u;
    uint cmask = Params.fine != 0u ? 255u : 63u;
    int r = int(c & cmask), g = int((c >> 8u) & cmask), b = int((c >> 16u) & cmask), a = int((c >> 24u) & 31u);
    uint translucent = c >> 31u;
    uint depth = att & 0xffffffu, id = (att >> 24u) & 63u, edge = (att >> 30u) & 1u, fog = att >> 31u;
    if ((Params.disp3dcnt & 0x20u) != 0u && edge != 0u && translucent == 0u)
    {
        uint cd = Params.clear_depth & 0x7fffu;
        uint clear_d = cd * 0x200u + ((cd + 1u) >> 15u) * 0x1ffu;
        uint clear_id = (Params.clear_color >> 24u) & 63u;
        for (int k = 0; k < 4; ++k)
        {
            int nx = x + (k == 0 ? -1 : k == 1 ? 1 : 0), ny = y + (k == 2 ? -1 : k == 3 ? 1 : 0);
            uint nid, nd;
            if (nx < 0 || nx >= w || ny < 0 || ny >= h)
            {
                nid = clear_id;
                nd = clear_d;
            }
            else
            {
                uint natt = attr_at(hud, ivec2(nx, ny));
                nid = (natt >> 24u) & 63u;
                nd = natt & 0xffffffu;
            }
            if (nid != id && depth < nd)
            {
                uint e = edge_color(id >> 3u);
                r = finish_channel5(int(e & 31u));
                g = finish_channel5(int((e >> 5u) & 31u));
                b = finish_channel5(int((e >> 10u) & 31u));
                break;
            }
        }
    }
    if ((Params.disp3dcnt & 0x80u) != 0u && fog != 0u)
    {
        uint wbuffer = (Params.swap_params >> 1u) & 1u;
        uint offset = Params.fog_offset & 0x7fffu;
        uint shift = (Params.disp3dcnt >> 8u) & 15u;
        uint step = 0x400u >> shift;
        int fr = finish_channel5(int(Params.fog_color & 31u)), fg = finish_channel5(int((Params.fog_color >> 5u) & 31u)),
            fb = finish_channel5(int((Params.fog_color >> 10u) & 31u));
        int fa = int((Params.fog_color >> 16u) & 31u);
        uint d = wbuffer != 0u ? depth : (depth >> 9u);
        int density;
        if (step == 0u || d <= offset + step)
        {
            density = int(fog_density(0u));
        }
        else if (d >= offset + step * 32u)
        {
            density = int(fog_density(31u));
        }
        else
        {
            uint n = ((d - offset) >> (10u - shift)) - 1u; // step is 2^(10 - shift)
            uint lo = offset + step * (n + 1u);
            int d0 = int(fog_density(n)), d1 = int(fog_density(n + 1u));
            density = d0 + div_pow2((d1 - d0) * int(d - lo), 10u - shift);
        }
        if (density == 127)
        {
            density = 128;
        }
        if ((Params.disp3dcnt & 0x40u) == 0u)
        {
            r = (fr * density + r * (128 - density)) >> 7;
            g = (fg * density + g * (128 - density)) >> 7;
            b = (fb * density + b * (128 - density)) >> 7;
        }
        a = (fa * density + a * (128 - density)) >> 7;
    }
    return uint(r) | (uint(g) << 8u) | (uint(b) << 16u) | (uint(a) << 24u) | (c & 0x20000000u);
}

uint finished3d(int x, int y)
{
    return finish3d_texel(0u, int(Params.width3d), int(Params.height3d), x, y);
}

uint over3d(uint hud, uint world)
{
    uint ha = (hud >> 24u) & 31u, wa = (world >> 24u) & 31u, k = ha + 1u;
    if (ha == 0u)
    {
        return world;
    }
    if (ha == 31u || wa == 0u)
    {
        return hud;
    }
    return ((((hud & 255u) * k + (world & 255u) * (32u - k)) >> 5u)) |
           (((((hud >> 8u) & 255u) * k + ((world >> 8u) & 255u) * (32u - k)) >> 5u) << 8u) |
           (((((hud >> 16u) & 255u) * k + ((world >> 16u) & 255u) * (32u - k)) >> 5u) << 16u) | (max(ha, wa) << 24u) |
           (hud & 0x20000000u);
}

uint finished3d_at(float px, float py)
{
    int w = int(Params.width3d), h = int(Params.height3d);
    if (Params.smooth3d == 0u)
    {
        return finished3d(clamp(int(floor(px)), 0, w - 1), clamp(int(floor(py)), 0, h - 1));
    }
    int x0 = int(floor(px - 0.5)), y0 = int(floor(py - 0.5));
    float fx = px - 0.5 - float(x0), fy = py - 0.5 - float(y0);
    int ax = clamp(x0, 0, w - 1), bx = clamp(x0 + 1, 0, w - 1);
    int ay = clamp(y0, 0, h - 1), by = clamp(y0 + 1, 0, h - 1);
    uint c0 = finished3d(ax, ay), c1 = finished3d(bx, ay), c2 = finished3d(ax, by), c3 = finished3d(bx, by);
    float w0 = (1.0 - fx) * (1.0 - fy), w1 = fx * (1.0 - fy), w2 = (1.0 - fx) * fy, w3 = fx * fy;
    float a0 = float((c0 >> 24u) & 31u) * w0, a1 = float((c1 >> 24u) & 31u) * w1;
    float a2 = float((c2 >> 24u) & 31u) * w2, a3 = float((c3 >> 24u) & 31u) * w3;
    float r = a0 * float(c0 & 255u) + a1 * float(c1 & 255u) + a2 * float(c2 & 255u) + a3 * float(c3 & 255u);
    float g = a0 * float((c0 >> 8u) & 255u) + a1 * float((c1 >> 8u) & 255u) + a2 * float((c2 >> 8u) & 255u) +
              a3 * float((c3 >> 8u) & 255u);
    float b = a0 * float((c0 >> 16u) & 255u) + a1 * float((c1 >> 16u) & 255u) + a2 * float((c2 >> 16u) & 255u) +
              a3 * float((c3 >> 16u) & 255u);
    float a = a0 + a1 + a2 + a3;
    // the nearest: the first of the largest weights, as the loop's `>` keeps
    uint nearest = c0;
    float best = w0;
    if (w1 > best)
    {
        best = w1;
        nearest = c1;
    }
    if (w2 > best)
    {
        best = w2;
        nearest = c2;
    }
    if (w3 > best)
    {
        nearest = c3;
    }
    uint alpha = uint(a + 0.5);
    if (alpha == 0u)
    {
        return nearest & 0x20ffffffu;
    }
    return uint(r / a + 0.5) | (uint(g / a + 0.5) << 8u) | (uint(b / a + 0.5) << 16u) | (alpha << 24u) |
           (nearest & 0x20000000u);
}

// --- onescreen.hlsl ---------------------------------------------------------------------------------------
uint x3d_at(uvec2 id)
{
    if (Params.has3d == 0u || Params.hide3d != 0u)
    {
        return 0u;
    }
    uint c = Params.scale3d == Params.scale
                 ? finished3d(int(id.x), int(id.y))
                 : finished3d_at((float(id.x) + 0.5) * float(Params.scale3d) / float(Params.scale),
                                 (float(id.y) + 0.5) * float(Params.scale3d) / float(Params.scale));
    if (Params.hud3d != 0u)
    {
        c = over3d(finish3d_texel(1u, int(Params.width), int(Params.height), int(id.x), int(id.y)), c);
    }
    if (((c >> 24u) & 31u) == 0u)
    {
        return 0u;
    }
    uint over = (c & 0x20000000u) != 0u ? (0x2000000u | (((c >> 24u) & 31u) << 26u)) : 0u;
    if (Params.fine != 0u)
    {
        return (c & 0xffffffu) | 0x1000000u | over;
    }
    uint r = c & 63u, g = (c >> 8u) & 63u, b = (c >> 16u) & 63u;
    return ((r << 2u) | (r >> 4u)) | (((g << 2u) | (g >> 4u)) << 8u) | (((b << 2u) | (b >> 4u)) << 16u) | 0x1000000u |
           over;
}

vec4 backdrop_texel(float ix, float iy, int lo_x, int lo_y, int hi_x, int hi_y)
{
    int x0 = int(floor(ix - 0.5)), y0 = int(floor(iy - 0.5));
    float fx = ix - 0.5 - float(x0), fy = iy - 0.5 - float(y0);
    int ax = clamp(x0, lo_x, hi_x), bx = clamp(x0 + 1, lo_x, hi_x);
    int ay = clamp(y0, lo_y, hi_y), by = clamp(y0 + 1, lo_y, hi_y);
    return mix(mix(imageLoad(backdrop_image, ivec2(ax, ay)), imageLoad(backdrop_image, ivec2(bx, ay)), fx),
               mix(imageLoad(backdrop_image, ivec2(ax, by)), imageLoad(backdrop_image, ivec2(bx, by)), fx), fy);
}

// The backdrop picture or colour (never an animated one: the CPU keeps those frames off this shader)
uint backdrop_at(uvec2 id)
{
    if (Params.backdrop_w == 0u)
    {
        return Params.backdrop;
    }
    float px = (float(id.x) + 0.5 - Params.backdrop_x) / Params.backdrop_scale;
    float py = (float(id.y) + 0.5 - Params.backdrop_y) / Params.backdrop_scale;
    return pack(backdrop_texel(px, py, 0, 0, int(Params.backdrop_w) - 1, int(Params.backdrop_h) - 1)) & 0xffffffu;
}

// gen-switch-compute.py's text_overlay
vec4 text_over(vec4 t, uvec2 at, uint which)
{
    if ((Params.unused7 & which) == 0u)
    {
        return t;
    }
    vec4 o = which == 1u ? texelFetch(upper_text, ivec2(at), 0) : texelFetch(lower_text, ivec2(at), 0);
    if (o.w == 0.0)
    {
        return t;
    }
    if (t == vec4(0.0))
    {
        t = vec4(0.0, 0.0, 0.0, 1.0);
    }
    return vec4(o.xyz + (1.0 - o.w) * t.xyz, o.w / 255.0 + (1.0 - o.w) * t.w);
}

// source_at, its 2D at Params.unused2 (gen-switch-compute.py's scale2d), the text at the picture's N
uint source_at(uint lower, float x, float y)
{
    int s2 = int(Params.unused2 != 0u ? Params.unused2 : Params.scale), s = int(Params.scale);
    uvec2 at = uvec2(uint(clamp(int(floor(x * float(s2))), 0, 256 * s2 - 1)),
                     uint(clamp(int(floor(y * float(s2))), 0, 192 * s2 - 1)));
    uvec2 at_n = uvec2(uint(clamp(int(floor(x * float(s))), 0, 256 * s - 1)),
                       uint(clamp(int(floor(y * float(s))), 0, 192 * s - 1)));
    return pack(lower != 0u ? text_over(imageLoad(lower2d, ivec2(at)), at_n, 2u)
                            : text_over(imageLoad(upper2d, ivec2(at)), at_n, 1u));
}


// BEGIN pic_ov_lists
uint ko_key(uint at)
{
    return keys_1._m0[at];
}

uint ko_list(uint at)
{
    return shapes._m0[at];
}
// END pic_ov_lists

// BEGIN pic_ov_common: tools/tests/pic_overlay_test.cpp compiles this part as C++ (as pic_rest_host's), and
// tools/tests/pic_overlay_test.sh checks both overlay shaders carry this text byte for byte.
uint ko_channel(uint c, uint n)
{
    return (c >> (8u * n)) & 255u;
}

uint ko_bright(uint c, uint master)
{
    uint mode = (master >> 14u) & 3u;
    uint factor = (master & 31u) > 16u ? 16u : (master & 31u);
    uint acc = 0u;
    for (uint n = 0u; n < 3u; ++n)
    {
        uint v = ko_channel(c, n);
        if (mode == 1u)
        {
            v += ((255u - v) * factor) >> 4u;
        }
        else if (mode == 2u)
        {
            v -= (v * factor) >> 4u;
        }
        acc |= v << (8u * n);
    }
    return acc;
}

uint ko_rule(uint result, int from, float px, float half_x)
{
    uint upper_master = Params.masters & 0xffffu, lower_master = Params.masters >> 16u;
    if (Params.rule == 1u)
    {
        return ko_bright(result, upper_master);
    }
    if (Params.rule == 2u)
    {
        return ko_bright(result, lower_master);
    }
    if (Params.rule == 3u)
    {
        return ko_bright(result, px < half_x ? upper_master : lower_master);
    }
    if (Params.rule == 4u)
    {
        return from < 0 ? result : ko_bright(result, from == 1 ? lower_master : upper_master);
    }
    return ko_bright(result, ((lower_master >> 14u) & 3u) == 2u ? lower_master : upper_master);
}

// The texel's overlay: its colour is  top + kx * X + ku * U  per channel, X the 3D's colour (0 where none),
// U what is under the 2D (the 3D where it shows, else the backdrop); `from` the screen whose brightness the
// texel takes (-1 the ground's). Packed in 64 bits: top 3 x 11 bits (eighths), kx and ku 13 bits each, from 2.
float ov_t0, ov_t1, ov_t2, ov_kx, ov_ku;
int ov_from;

uint ov_q_top(float t)
{
    float v = t * 8.0f + 0.5f;
    return uint(v < 0.0f ? 0.0f : v > 2047.0f ? 2047.0f : v);
}

uint ov_q_k(float k)
{
    float v = k * 8191.0f + 0.5f;
    return uint(v < 0.0f ? 0.0f : v > 8191.0f ? 8191.0f : v);
}

uint ov_pack_lo()
{
    return ov_q_top(ov_t0) | (ov_q_top(ov_t1) << 11u) | ((ov_q_top(ov_t2) & 1023u) << 22u);
}

uint ov_pack_hi()
{
    return ((ov_q_top(ov_t2) >> 10u) & 1u) | (ov_q_k(ov_kx) << 1u) | (ov_q_k(ov_ku) << 14u) |
           (uint(ov_from + 1) << 27u);
}

void ov_unpack(uint lo, uint hi)
{
    ov_t0 = float(lo & 2047u) / 8.0f;
    ov_t1 = float((lo >> 11u) & 2047u) / 8.0f;
    ov_t2 = float(((lo >> 22u) & 1023u) | ((hi & 1u) << 10u)) / 8.0f;
    ov_kx = float((hi >> 1u) & 8191u) / 8191.0f;
    ov_ku = float((hi >> 14u) & 8191u) / 8191.0f;
    ov_from = int((hi >> 27u) & 3u) - 1;
}

// does the unpacked overlay read the 3D (the ground) at all? (an opaque shape's texel does not)
uint ov_reads_ground()
{
    return ov_kx != 0.0f || ov_ku != 0.0f ? 1u : 0u;
}

// the texel: the rule's brightness on  top + kx * X + ku * U  rounded (x3d: the 3D's word, under: U)
uint ov_eval(uint x3d, uint under, float px, float half_x)
{
    uint c = 0u;
    for (uint n = 0u; n < 3u; ++n)
    {
        float t = n == 0u ? ov_t0 : n == 1u ? ov_t1 : ov_t2;
        float v = t + ov_kx * float(ko_channel(x3d, n)) + ov_ku * float(ko_channel(under, n));
        c |= uint(v < 0.0f ? 0.0f : v > 255.0f ? 255.0f : v + 0.5f) << (8u * n);
    }
    return ko_rule(c, ov_from, px, half_x);
}
// END pic_ov_common

uint nx_texel(uint slot)
{
    uint fmt = slot >> 28;
    if (fmt == 0u)
    {
        return hd_1._m0[slot];
    }
    uint h = (hd_1._m0[(slot & 268435455u) >> 1] >> ((slot & 1u) << 4)) & 65535u;
    uint r = (h >> 11u) & 31u;
    uint g = (h >> 5u) & 63u;
    uint b = h & 31u;
    return ((r << 3) | (r >> 2)) | (((g << 2) | (g >> 4)) << 8) | (((b << 3) | (b >> 2)) << 16) | 4278190080u;
}

uint image_at(uint image, float x, float y)
{
    uint first = nx_texel(image * 4u), w = nx_texel(image * 4u + 1u), h = nx_texel(image * 4u + 2u);
    if (x < 0.0f || y < 0.0f || x >= float(w) || y >= float(h))
    {
        return 0u;
    }
    return nx_texel(first + uint(y) * w + uint(x));
}

// BEGIN pic_ov_walk: tools/tests/pic_overlay_test.cpp compiles this part as C++ against onescreen.h's ko_pixel.
float ov_clamp01(float v)
{
    return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
}

float ov_clampf(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

uint ko_bgr555(uint c)
{
    return (ko_channel(c, 0u) >> 3u) | ((ko_channel(c, 1u) >> 3u) << 5u) | ((ko_channel(c, 2u) >> 3u) << 10u);
}

float ov_weight(uint i, float px, float py)
{
    float weight = shape_float(i, 13u);
    float f0 = shape_float(i, 9u), f1 = shape_float(i, 10u);
    float f2 = shape_float(i, 11u), f3 = shape_float(i, 12u);
    float left = f0 == 0.0f ? 1.0f : ov_clamp01((px - shape_float(i, 5u)) / f0);
    float top = f1 == 0.0f ? 1.0f : ov_clamp01((py - shape_float(i, 6u)) / f1);
    float right = f2 == 0.0f ? 1.0f : ov_clamp01((shape_float(i, 7u) - px) / f2);
    float bottom = f3 == 0.0f ? 1.0f : ov_clamp01((shape_float(i, 8u) - py) / f3);
    weight *= (left < right ? left : right) * (top < bottom ? top : bottom);
    return weight;
}

uint ov_taps(float scale)
{
    return scale > 0.0f && scale < 1.0f ? uint(1.0f / scale + 0.999f) : 1u;
}

// a channel the walk would round to the 8-bit value it holds (ko_mix's own clamp and +0.5)
float ov_round(float v)
{
    return float(uint(v < 0.0f ? 0.0f : v > 255.0f ? 255.0f : v + 0.5f));
}

// The tile's `count` shapes from `first` in its list, as onescreen_rest.comp's ko_pixel_rest walks them but with
// the ground (the 3D, the backdrop) left symbolic: no read of it, the texel's overlay in ov_*. Only the shapes
// of the slim and li classes and images (no 3D shape: the host never sends a tile with one) and over2d 0 (the
// host never sends a frame with a 3D over the 2D: its blend is not linear in the 3D). Where the shape's colour
// takes no ground (an opaque texel, a key-transparent-free tap set) its integers are exactly the walk's.
void ko_sym_rest(float px, float py, float texel, uint first, uint count)
{
    ov_t0 = 0.0f;
    ov_t1 = 0.0f;
    ov_t2 = 0.0f;
    ov_kx = 0.0f;
    ov_ku = 1.0f; // no shape gives the texel: the ground
    ov_from = -1;
    // the images met before the shape that gives the texel (onescreen.h's stack, its groups' fades)
    float image0 = 0.0f, image1 = 0.0f, image2 = 0.0f, through = 1.0f;
    float group0 = 0.0f, group1 = 0.0f, group2 = 0.0f, group_through = 1.0f, group_alpha = 1.0f;
    uint group = 0xffffffffu;
    int image_from = -1;
    for (uint n = 0u; n < count; ++n)
    {
        uint i = ko_list(first + n);
        uint flags = shape_word(i, 0u);
        float x1 = shape_float(i, 5u), y1 = shape_float(i, 6u);
        float x2 = shape_float(i, 7u), y2 = shape_float(i, 8u);
        float sx = shape_float(i, 16u), sy = shape_float(i, 17u);
        float w = shape_float(i, 3u), h = shape_float(i, 4u);
        float fx, fy;
        if (!(((px >= x1 && px <= x2) || (flags & 0x40u) != 0u) && ((py >= y1 && py <= y2) || (flags & 0x80u) != 0u)))
        {
            continue;
        }
        fx = (px - x1) / sx;
        fy = (py - y1) / sy;
        if ((flags & 0x10000u) != 0u)
        {
            uint next_group = (flags & 0x20000u) != 0u ? shape_word(i, 15u) : 0u;
            if (next_group != group)
            {
                image0 += through * group_alpha * group0;
                image1 += through * group_alpha * group1;
                image2 += through * group_alpha * group2;
                through *= 1.0f - (1.0f - group_through) * group_alpha;
                group0 = 0.0f;
                group1 = 0.0f;
                group2 = 0.0f;
                group_through = 1.0f;
                group = next_group;
                group_alpha = (flags & 0x20000u) != 0u ? shape_float(i, 19u) : 1.0f;
            }
            uint t = image_at(shape_word(i, 14u), fx + shape_float(i, 1u), fy + shape_float(i, 2u));
            float i0 = float(ko_channel(t, 0u)), i1 = float(ko_channel(t, 1u)), i2 = float(ko_channel(t, 2u));
            if ((flags & 0x4000u) != 0u)
            {
                float op = shape_float(i, 13u);
                i0 = ov_round(i0 * op);
                i1 = ov_round(i1 * op);
                i2 = ov_round(i2 * op);
            }
            float a = float(t >> 24u) / 255.0f * ((flags & 0x800u) != 0u ? ov_weight(i, px, py) : 1.0f);
            group0 += group_through * a * i0;
            group1 += group_through * a * i1;
            group2 += group_through * a * i2;
            group_through *= 1.0f - a;
            if (a > 0.0f && group_alpha > 0.0f && image_from < 0)
            {
                image_from = (flags & 1u) != 0u ? 1 : 0;
            }
            continue;
        }
        float ax = texel / sx, ay = 0.0f, bx = 0.0f, by = texel / sy;
        if ((flags & 0x400u) != 0u)
        {
            float r = shape_float(i, 19u);
            float dx = r - (fx < w - fx ? fx : w - fx), dy = r - (fy < h - fy ? fy : h - fy);
            if (dx > 0.0f && dy > 0.0f && dx * dx + dy * dy > r * r)
            {
                continue;
            }
        }
        if ((flags & 0xc0u) != 0u)
        {
            float lx = (x2 - x1) / sx, ly = (y2 - y1) / sy;
            if ((flags & 0x40u) != 0u && lx > 0.0f)
            {
                fx = fx - lx * floor(fx / lx);
            }
            if ((flags & 0x80u) != 0u && ly > 0.0f)
            {
                fy = fy - ly * floor(fy / ly);
            }
        }
        if ((flags & 0x4u) != 0u)
        {
            fx = w - fx;
            ax = -ax;
        }
        if ((flags & 0x8u) != 0u)
        {
            fy = h - fy;
            by = -by;
        }
        {
            uint nx = ov_taps(sx), ny = ov_taps(sy);
            uint lower = (flags & 1u) != 0u ? 1u : 0u;
            uint from_a = (lower != 0u) == (Params.a_upper == 0u) ? 1u : 0u;
            float src_x = shape_float(i, 1u), src_y = shape_float(i, 2u);
            float sum0 = 0.0f, sum1 = 0.0f, sum2 = 0.0f, sum_x = 0.0f, sum_u = 0.0f;
            uint shown_count = 0u;
            uint key_first = shape_word(i, 14u), key_count = shape_word(i, 15u);
            uint see = (flags & 0x2000u) != 0u ? shape_word(i, 18u) : 0xffffffffu;
            for (uint j = 0u; j < nx; ++j)
            {
                for (uint m = 0u; m < ny; ++m)
                {
                    float u = (float(j) + 0.5f) / float(nx) - 0.5f, v = (float(m) + 0.5f) / float(ny) - 0.5f;
                    float qx = fx + u * ax + v * bx, qy = fy + u * ay + v * by;
                    uint got, shown;
                    float c0 = 0.0f, c1 = 0.0f, c2 = 0.0f, cx = 0.0f, cu = 1.0f; // not shown: what is under the shape
                    if (nx * ny > 1u)
                    {
                        qx = ov_clampf(qx, 0.0f, w - 0.001f);
                        qy = ov_clampf(qy, 0.0f, h - 0.001f);
                    }
                    got = source_at(lower, src_x + qx, src_y + qy);
                    shown = (flags & 0x100u) != 0u || (got >> 24u) != 0u ? 1u : 0u;
                    for (uint k = 0u; k < key_count; ++k)
                    {
                        if (ko_bgr555(got) == ko_key(key_first + k))
                        {
                            shown = 0u;
                        }
                    }
                    if (shown != 0u)
                    {
                        c0 = float(ko_channel(got, 0u));
                        c1 = float(ko_channel(got, 1u));
                        c2 = float(ko_channel(got, 2u));
                        cu = 0.0f;
                        if (from_a != 0u && (got >> 24u) != 0u)
                        {
                            cx = float((got >> 24u) - 1u) / 254.0f; // ko_over3d: K + F x X
                        }
                        if ((flags & 0x2000u) != 0u && ko_bgr555(got) == (see & 0x7fffu))
                        {
                            float a = float((see >> 16u) & 255u) / 255.0f; // see-through: that colour over U
                            c0 *= a;
                            c1 *= a;
                            c2 *= a;
                            cx *= a;
                            cu = 1.0f - a;
                        }
                        ++shown_count;
                    }
                    sum0 += c0;
                    sum1 += c1;
                    sum2 += c2;
                    sum_x += cx;
                    sum_u += cu;
                }
            }
            if (shown_count == 0u)
            {
                continue;
            }
            float nn = float(nx * ny);
            float t0 = sum0 / nn, t1 = sum1 / nn, t2 = sum2 / nn, kx = sum_x / nn, ku = sum_u / nn;
            if (sum_x == 0.0f && sum_u == 0.0f)
            {
                t0 = float(uint(sum0 / nn + 0.5f)); // takes no ground: the walk's own 8-bit colour
                t1 = float(uint(sum1 / nn + 0.5f));
                t2 = float(uint(sum2 / nn + 0.5f));
            }
            if ((flags & 0x4000u) != 0u)
            {
                float op = shape_float(i, 13u); // dim: toward black, whatever is under it
                if (kx == 0.0f && ku == 0.0f)
                {
                    t0 = ov_round(0.0f * (1.0f - op) + t0 * op);
                    t1 = ov_round(0.0f * (1.0f - op) + t1 * op);
                    t2 = ov_round(0.0f * (1.0f - op) + t2 * op);
                }
                else
                {
                    t0 *= op;
                    t1 *= op;
                    t2 *= op;
                    kx *= op;
                    ku *= op;
                }
            }
            if ((flags & 0x800u) != 0u)
            {
                float wt = ov_weight(i, px, py); // weight: the colour over U at that weight
                t0 *= wt;
                t1 *= wt;
                t2 *= wt;
                kx *= wt;
                ku = (1.0f - wt) + ku * wt;
            }
            ov_t0 = t0;
            ov_t1 = t1;
            ov_t2 = t2;
            ov_kx = kx;
            ov_ku = ku;
            ov_from = (flags & 1u) != 0u ? 1 : 0;
        }
        break;
    }
    image0 += through * group_alpha * group0;
    image1 += through * group_alpha * group1;
    image2 += through * group_alpha * group2;
    through *= 1.0f - (1.0f - group_through) * group_alpha;
    if (through < 1.0f)
    {
        ov_t0 = image0 + through * ov_t0;
        ov_t1 = image1 + through * ov_t1;
        ov_t2 = image2 + through * ov_t2;
        ov_kx *= through;
        ov_ku *= through;
        if (ov_kx * 8191.0f + 0.5f < 1.0f && ov_ku * 8191.0f + 0.5f < 1.0f)
        {
            ov_t0 = ov_round(ov_t0); // stored as taking no ground: the walk's own 8-bit colour
            ov_t1 = ov_round(ov_t1);
            ov_t2 = ov_round(ov_t2);
        }
        if (ov_from < 0)
        {
            ov_from = image_from;
        }
    }
}
// END pic_ov_walk

// the texel's ground and the overlay's colour: nothing read where the overlay says it needs none
uint ov_texel(uvec2 id, float px, float half_x)
{
    uint x3d = 0u, under = 0u;
    if (ov_reads_ground() != 0u)
    {
        x3d = x3d_at(id);
        under = ((x3d >> 24u) & 1u) != 0u ? x3d & 0xffffffu : backdrop_at(id);
    }
    /* fsr_mask: the texel is the 3D's own where it won whole -- the ground's 3D with the walk's
     * defaults over it (t 0, kx 0, ku 1) or a shape showing the 3D at full cover (t 0, kx 1, ku 0);
     * anything else mixes 2D in and is not marked */
    nx_mark3d = ((x3d >> 24u) & 1u) != 0u && ov_t0 == 0.0f && ov_t1 == 0.0f && ov_t2 == 0.0f &&
                        ((ov_kx == 1.0f && ov_ku == 0.0f) || (ov_kx == 0.0f && ov_ku == 1.0f))
                    ? 1u
                    : 0u;
    return ov_eval(x3d, under, px, half_x);
}

void main()
{
    uint entry = shapes._m0[Params.split_full + gl_WorkGroupID.z];
    uint tx = entry & 0xffffu, ty = entry >> 16u;
    uvec2 id = uvec2(tx * 8u * Params.scale + gl_WorkGroupID.x * 8u + gl_LocalInvocationID.x,
                     ty * 8u * Params.scale + gl_WorkGroupID.y * 8u + gl_LocalInvocationID.y);
    if (id.x >= Params.width || id.y >= Params.height)
    {
        return;
    }
    uint tile = ty * Params.list_tiles_x + tx;
    uint first = Params.lists + shapes._m0[Params.lists + tile];
    uint count = Params.lists + shapes._m0[Params.lists + tile + 1u] - first;
    float px = (float(id.x) + 0.5) / float(Params.scale), py = (float(id.y) + 0.5) / float(Params.scale);
    float half_x = float(Params.width) / float(Params.scale) / 2.0;
    ko_sym_rest(px, py, 1.0 / float(Params.scale), first, count);
    uint lo = ov_pack_lo(), hi = ov_pack_hi();
    ovl_1._m0[id.y * Params.width + id.x] = uvec2(lo, hi);
    ov_unpack(lo, hi); // the texel drawn from what is stored: the replay's own
    uint c = ov_texel(id, px, half_x);
    imageStore(out_picture, ivec2(id), vec4(float(c & 255u) / 255.0, float((c >> 8u) & 255u) / 255.0,
                                             float((c >> 16u) & 255u) / 255.0, float(nx_mark3d)));
}
