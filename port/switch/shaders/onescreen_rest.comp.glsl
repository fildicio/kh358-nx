// pic_fast's full tiles (onescreen_deko3d.c): written by hand, not generated. The tiles hd_pic_split sends to the
// generated onescreen.comp (see-through, KH2 HUD images, 3D, round, repeat, any other shape), drawn by
// port/gfx/onescreen.h's ko_pixel_at line for line (its ko_pixel_fast walk) without onescreen.comp's ~10 KB of
// shared memory a group, its barriers and its spills: the picture's costliest tiles. Its own shader, so
// onescreen.comp's, onescreen_lean.comp's and onescreen_walk.comp's binaries stay the ones proven on the hardware.
// Its top (bindings, Params, the 3D's finish, the backdrop, source_at) is onescreen_walk.comp.glsl's.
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

// the HD replacement images (hd_deko3d.c), as onescreen.comp's `hd`
layout(binding = 3, std430) readonly buffer hd
{
    uint _m0[];
} hd_1;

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

// --- pic_fast: the full tiles' texel (onescreen.h's ko_pixel_at, line for line) ---------------------------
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

uint ko_x3d(uint at_x, uint at_y)
{
    return x3d_at(uvec2(at_x, at_y));
}

uint ko_backdrop(uint at_x, uint at_y)
{
    return backdrop_at(uvec2(at_x, at_y));
}

uint ko_key(uint at)
{
    return keys_1._m0[at];
}

uint ko_list(uint at)
{
    return shapes._m0[at];
}

// BEGIN pic_rest_host: tools/tests/pic_rest_test.cpp compiles this part as C++ against onescreen.h.
// Float literals carry `f` so C++ computes them in float as the GPU does.
uint image_at(uint image, float x, float y)
{
    uint first = nx_texel(image * 4u), w = nx_texel(image * 4u + 1u), h = nx_texel(image * 4u + 2u);
    if (x < 0.0f || y < 0.0f || x >= float(w) || y >= float(h))
    {
        return 0u;
    }
    return nx_texel(first + uint(y) * w + uint(x));
}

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

uint ko_mix(uint c, uint d, float w)
{
    uint acc = 0u;
    for (uint n = 0u; n < 3u; ++n)
    {
        float v = float(ko_channel(c, n)) * (1.0f - w) + float(ko_channel(d, n)) * w;
        acc |= uint(v < 0.0f ? 0.0f : v > 255.0f ? 255.0f : v + 0.5f) << (8u * n);
    }
    return acc;
}

uint ko_over3d(uint k, uint x3d)
{
    float f = float((k >> 24u) - 1u) / 254.0f;
    uint acc = 0u;
    for (uint n = 0u; n < 3u; ++n)
    {
        float v = float(ko_channel(k, n)) + f * float(ko_channel(x3d, n));
        acc |= uint(v > 255.0f ? 255.0f : v + 0.5f) << (8u * n);
    }
    return acc;
}

uint ko_bgr555(uint c)
{
    return (ko_channel(c, 0u) >> 3u) | ((ko_channel(c, 1u) >> 3u) << 5u) | ((ko_channel(c, 2u) >> 3u) << 10u);
}

float ko_clamp01(float v)
{
    return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
}

float ko_clampf(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

float ko_weight(uint i, float px, float py)
{
    float weight = shape_float(i, 13u);
    float f0 = shape_float(i, 9u), f1 = shape_float(i, 10u);
    float f2 = shape_float(i, 11u), f3 = shape_float(i, 12u);
    float left = f0 == 0.0f ? 1.0f : ko_clamp01((px - shape_float(i, 5u)) / f0);
    float top = f1 == 0.0f ? 1.0f : ko_clamp01((py - shape_float(i, 6u)) / f1);
    float right = f2 == 0.0f ? 1.0f : ko_clamp01((shape_float(i, 7u) - px) / f2);
    float bottom = f3 == 0.0f ? 1.0f : ko_clamp01((shape_float(i, 8u) - py) / f3);
    weight *= (left < right ? left : right) * (top < bottom ? top : bottom);
    return weight;
}

uint ko_taps(float scale)
{
    return scale > 0.0f && scale < 1.0f ? uint(1.0f / scale + 0.999f) : 1u;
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

// The tile's `count` shapes from `first` in its list, every effect (3D, images and their native fade, round,
// repeat, see-through, keys, taps, mirror, force, weight, dim): ko_pixel_fast's walk (given 0). The ground (the
// 3D, the backdrop) is read lazily as there, but from two places only -- the taps' and the end's -- so the 3D's
// finish is inlined twice, not at each of ko_pixel_at's seven reads; the same reads give the same values.
// over2d: the 3D drawn over all the 2D this frame (1 reads bit 25 always, as ko_pixel does).
uint ko_pixel_rest(float px, float py, float texel, uint at_x, uint at_y, uint first, uint count, float half_x,
                   uint over2d)
{
    uint x3d = 0u, under_backdrop = 0u;
    uint have_x3d = 0u, have_backdrop = 0u, have_under = 0u;
    uint under = 0u, result = 0u;
    float image_r = 0.0f, image_g = 0.0f, image_b = 0.0f, through = 1.0f;
    float group_r = 0.0f, group_g = 0.0f, group_b = 0.0f, group_through = 1.0f, group_alpha = 1.0f;
    uint img_group = 0xffffffffu;
    int image_from = -1;
    int from = -1;
    uint hit = 0u, hit_kind = 0u; // the shape that gives the texel: 0 none, 1 a 3D one, 2 its colour
    uint colour = 0u;
    nx_mark3d = 0u; /* a shape shows here unless the ground's mark below replaces it */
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
        if ((flags & 0x8000u) != 0u)
        {
            hit = i;
            hit_kind = 1u;
            break;
        }
        fx = (px - x1) / sx;
        fy = (py - y1) / sy;
        if ((flags & 0x10000u) != 0u)
        {
            uint next_group = (flags & 0x20000u) != 0u ? shape_word(i, 15u) : 0u;
            if (next_group != img_group)
            {
#ifndef PIC_REST_SABOTAGE
                image_r += through * group_alpha * group_r;
                image_g += through * group_alpha * group_g;
                image_b += through * group_alpha * group_b;
                through *= 1.0f - (1.0f - group_through) * group_alpha;
#endif
                group_r = 0.0f;
                group_g = 0.0f;
                group_b = 0.0f;
                group_through = 1.0f;
                img_group = next_group;
                group_alpha = (flags & 0x20000u) != 0u ? shape_float(i, 19u) : 1.0f;
            }
            uint t = image_at(shape_word(i, 14u), fx + shape_float(i, 1u), fy + shape_float(i, 2u));
            uint rgb = (flags & 0x4000u) != 0u ? ko_mix(0u, t & 0xffffffu, shape_float(i, 13u)) : t & 0xffffffu;
            float a = float(t >> 24u) / 255.0f * ((flags & 0x800u) != 0u ? ko_weight(i, px, py) : 1.0f);
            group_r += group_through * a * float(rgb & 255u);
            group_g += group_through * a * float((rgb >> 8u) & 255u);
            group_b += group_through * a * float((rgb >> 16u) & 255u);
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
            uint nx = ko_taps(sx), ny = ko_taps(sy);
            uint lower = (flags & 1u) != 0u ? 1u : 0u;
            uint from_a = (lower != 0u) == (Params.a_upper == 0u) ? 1u : 0u;
            float src_x = shape_float(i, 1u), src_y = shape_float(i, 2u);
            float sum0 = 0.0f, sum1 = 0.0f, sum2 = 0.0f;
            uint shown_count = 0u;
            uint key_first = shape_word(i, 14u), key_count = shape_word(i, 15u);
            uint see = (flags & 0x2000u) != 0u ? shape_word(i, 18u) : 0xffffffffu; // never a BGR555 colour
            for (uint j = 0u; j < nx; ++j)
            {
                for (uint m = 0u; m < ny; ++m)
                {
                    float u = (float(j) + 0.5f) / float(nx) - 0.5f, v = (float(m) + 0.5f) / float(ny) - 0.5f;
                    float qx = fx + u * ax + v * bx, qy = fy + u * ay + v * by;
                    uint got, shown, c;
                    if (nx * ny > 1u)
                    {
                        qx = ko_clampf(qx, 0.0f, w - 0.001f);
                        qy = ko_clampf(qy, 0.0f, h - 0.001f);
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
                    // shown over the 3D: the 3D; not shown, or the see-through colour: what is under the shape
                    uint over_hit = shown != 0u && from_a != 0u && (got >> 24u) != 0u ? 1u : 0u;
                    uint see_hit = shown != 0u && ko_bgr555(got) == (see & 0x7fffu) ? 1u : 0u;
                    uint want_under = (shown == 0u || see_hit != 0u) && have_under == 0u ? 1u : 0u;
                    if ((want_under != 0u || over_hit != 0u) && have_x3d == 0u)
                    {
                        x3d = ko_x3d(at_x, at_y);
                        have_x3d = 1u;
                    }
                    if (want_under != 0u)
                    {
                        if (have_backdrop == 0u)
                        {
                            under_backdrop = ko_backdrop(at_x, at_y);
                            have_backdrop = 1u;
                        }
                        under = ((x3d >> 24u) & 1u) != 0u ? x3d & 0xffffffu : under_backdrop;
                        have_under = 1u;
                    }
                    if (shown != 0u)
                    {
                        c = over_hit != 0u ? ko_over3d(got, x3d) : got & 0xffffffu;
                        if (see_hit != 0u)
                        {
                            c = ko_mix(under, c, float((see >> 16u) & 255u) / 255.0f);
                        }
                        ++shown_count;
                    }
                    else
                    {
                        c = under;
                    }
                    sum0 += float(ko_channel(c, 0u));
                    sum1 += float(ko_channel(c, 1u));
                    sum2 += float(ko_channel(c, 2u));
                }
            }
            if (shown_count == 0u)
            {
                continue;
            }
            {
                float nn = float(nx * ny);
                colour = uint(sum0 / nn + 0.5f) | (uint(sum1 / nn + 0.5f) << 8u) | (uint(sum2 / nn + 0.5f) << 16u);
            }
        }
        hit = i;
        hit_kind = 2u;
        break;
    }
    image_r += through * group_alpha * group_r;
    image_g += through * group_alpha * group_g;
    image_b += through * group_alpha * group_b;
    through *= 1.0f - (1.0f - group_through) * group_alpha;
    {
        // the end: the giving shape's dim, weight and the 3D over it, or the ground where none gives the texel
        uint flags = shape_word(hit, 0u);
        uint weighs = hit_kind == 2u && (flags & 0x800u) != 0u ? 1u : 0u;
        uint want_under = (hit_kind != 2u || weighs != 0u) && have_under == 0u ? 1u : 0u;
        if ((want_under != 0u || (hit_kind == 2u && over2d != 0u)) && have_x3d == 0u)
        {
            x3d = ko_x3d(at_x, at_y);
            have_x3d = 1u;
        }
        if (want_under != 0u)
        {
            if (have_backdrop == 0u)
            {
                under_backdrop = ko_backdrop(at_x, at_y);
                have_backdrop = 1u;
            }
            under = ((x3d >> 24u) & 1u) != 0u ? x3d & 0xffffffu : under_backdrop;
            have_under = 1u;
        }
        if (hit_kind == 1u)
        {
            result = (flags & 0x4000u) != 0u ? ko_mix(0u, under, shape_float(hit, 13u)) : under;
            from = -1;
            nx_mark3d = ((x3d >> 24u) & 1u) != 0u ? 1u : 0u; /* it shows the 3D itself where the 3D is */
        }
        else if (hit_kind == 2u)
        {
            if ((flags & 0x4000u) != 0u)
            {
                colour = ko_mix(0u, colour, shape_float(hit, 13u));
            }
            if (weighs != 0u)
            {
                colour = ko_mix(under, colour, ko_weight(hit, px, py));
            }
            result = colour;
            from = (flags & 1u) != 0u ? 1 : 0;
            nx_mark3d = 0u; /* a 2D shape's texel won: no 3D mark, whatever blends over it below */
            if (over2d != 0u && ((x3d >> 25u) & 1u) != 0u)
            {
                result = ko_mix(result, x3d & 0xffffffu, float((x3d >> 26u) & 31u) / 31.0f);
                /* a 3D drawn over all the 2D won where it covers the texel whole (its alpha 31) */
                nx_mark3d = ((x3d >> 26u) & 31u) == 31u && ((x3d >> 24u) & 1u) != 0u ? 1u : 0u;
            }
        }
        else
        {
            result = under;
            nx_mark3d = ((x3d >> 24u) & 1u) != 0u ? 1u : 0u; /* no shape showed: the 3D where it is */
        }
    }
    if (through < 1.0f)
    {
        result = uint(image_r + through * float(result & 255u) + 0.5f) |
                 (uint(image_g + through * float((result >> 8u) & 255u) + 0.5f) << 8u) |
                 (uint(image_b + through * float((result >> 16u) & 255u) + 0.5f) << 16u);
        if (from < 0)
        {
            from = image_from;
        }
        nx_mark3d = 0u; /* the images' pixels covered part of the texel: 2D content in it */
    }
    return ko_rule(result, from, px, half_x);
}
// END pic_rest_host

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
    // hd_pic_fast off: onescreen.comp's ko_pixel, whose end always reads the 3D's bit 25
    uint over2d = Params.fast != 0u ? (Params.over2d != 0u ? 1u : 0u) : 1u;
    uint c = ko_pixel_rest(px, py, 1.0 / float(Params.scale), id.x, id.y, first, count, half_x, over2d);
    imageStore(out_picture, ivec2(id), vec4(float(c & 255u) / 255.0, float((c >> 8u) & 255u) / 255.0,
                                             float((c >> 16u) & 255u) / 255.0, float(nx_mark3d)));
}
