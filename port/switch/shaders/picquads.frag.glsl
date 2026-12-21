// pic_quads' whole picture (onescreen_deko3d.c, settings.ini pic_quads): the fragment stage, one record's
// quad a draw in the walk's priority order (picquads.vert.glsl: the records run ground first, then the
// shape list backwards). A shape's fragment is ko_pixel_at's per-shape body (port/switch/shaders/
// picquads_math.glsl's koq_shape_at, shared with tools/tests/pic_quads_test.c as C): it replaces the texel
// where the shape shows and discards where it does not, so the first shape shown at the texel -- the walk's
// break (port/gfx/onescreen.h) -- is the last replace standing. An image's fragment is its premultiplied
// contribution (koq_image_at), and the framebuffer's ONE/INV_SRC_ALPHA over the earlier draws IS the walk's
// image stack (DESIGN.md 3). The config word's bit 0 folds the brightness rule (ko_rule) into every
// fragment -- frames without image shapes, where the walk rules each texel once; a frame with images leaves
// its pixels unbrightened and picquads_bright.comp rules the composite once (the mix does not commute).
// The plumbing below (finish3d, x3d_at, backdrop_at, source_at) is picquad.frag.glsl's verbatim and
// nx_texel/image_at onescreen_rest.comp.glsl's (kept there verbatim: the must not drift). uam divides
// integers inexactly: every integer division here is a shift (powers of two only).
#version 460

layout(binding = 0, std430) readonly buffer type_ByteAddressBuffer
{
    uint _m0[];
} shapes;

// the colour keys (hd_pic_walk's shapes may have some), as onescreen_rest.comp.glsl's `keys`
layout(binding = 1, std430) readonly buffer keys
{
    uint _m0[];
} keys_1;

// the HD replacement images (hd_deko3d.c), as onescreen_rest.comp.glsl's `hd`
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
    uint shape_cache;
    uint piece_cache;
    uint key_cache;
    uint fast;
    uint unused7; // hd_2d_text: bit 1 the upper's text, bit 2 the lower's
    uint split_lean;
    uint split_full;
} Params;

layout(binding = 0, r32ui) uniform readonly uimage2D color3d;
layout(binding = 1, r32ui) uniform readonly uimage2D attr3d;
layout(binding = 2, rgba8) uniform readonly image2D upper2d;
layout(binding = 3, rgba8) uniform readonly image2D lower2d;
layout(binding = 5, rgba8) uniform readonly image2D backdrop_image;
layout(binding = 6, r32ui) uniform readonly uimage2D hud_color3d;
layout(binding = 7, r32ui) uniform readonly uimage2D hud_attr3d;
layout(binding = 0) uniform sampler2D upper_text;
layout(binding = 1) uniform sampler2D lower_text;

layout(location = 0) flat in uint shape; /* the vertex stage's record: its shape index, 0xffffffff the ground */
layout(location = 1) in vec2 ds; /* the pixel's place, DS dots (the quad's slack: the test below owns the rect) */
layout(location = 2) flat in uint cfg; /* the draw's config word (bit 0: fold the brightness rule) */

layout(location = 0) out vec4 out_picture;

// x / 2^k rounded toward zero, as C's and HLSL's signed division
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

// --- onescreen.h ------------------------------------------------------------------------------------------
uint ko_bright(uint c, uint master)
{
    uint mode = (master >> 14u) & 3u;
    uint factor = (master & 31u) > 16u ? 16u : (master & 31u);
    uint acc = 0u;
    for (uint n = 0u; n < 3u; ++n)
    {
        uint v = (c >> (8u * n)) & 255u;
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

uint ko_over3d(uint k, uint x3d)
{
    float f = float((k >> 24u) - 1u) / 254.0;
    uint acc = 0u;
    for (uint n = 0u; n < 3u; ++n)
    {
        float v = float((k >> (8u * n)) & 255u) + f * float((x3d >> (8u * n)) & 255u);
        acc |= uint(v > 255.0 ? 255.0 : v + 0.5) << (8u * n);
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

uint ko_ground(float px, float half_x, uvec2 id)
{
    uint x3d = x3d_at(id);
    return ko_rule(((x3d >> 24u) & 1u) != 0u ? (x3d & 0xffffffu) : backdrop_at(id), -1, px, half_x);
}
// --- onescreen_rest.comp.glsl: the HD replacement images (kept there verbatim: the two must not drift) ---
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

// --- the shared code's macro environment (port/gfx/onescreen.h's KO_STEPS words, docs/RENDERING.md) ------
#define KO_FN
#define KO_WORDS 20u
#define KO_FLAGS 0u
#define KO_SRC_X 1u
#define KO_SRC_Y 2u
#define KO_SRC_W 3u
#define KO_SRC_H 4u
#define KO_DST_X1 5u
#define KO_DST_Y1 6u
#define KO_DST_X2 7u
#define KO_DST_Y2 8u
#define KO_FADE 9u
#define KO_OPACITY 13u
#define KO_KEYS 14u
#define KO_KEY_COUNT 15u
#define KO_SCALE_X 16u
#define KO_SCALE_Y 17u
#define KO_SEE_THROUGH 18u
#define KO_ROUND 19u
#define KO_IMAGE_GROUP KO_KEY_COUNT
#define KO_IMAGE_ALPHA KO_ROUND
#define KOF_LOWER 0x1u
#define KOF_MIRROR_X 0x4u
#define KOF_MIRROR_Y 0x8u
#define KOF_REPEAT_X 0x40u
#define KOF_REPEAT_Y 0x80u
#define KOF_FORCE 0x100u
#define KOF_ROUND 0x400u
#define KOF_WEIGHT 0x800u
#define KOF_SEE_THROUGH 0x2000u
#define KOF_DIM 0x4000u
#define KOF_3D 0x8000u
#define KOF_IMAGE 0x10000u
#define KOF_NATIVE_FADE 0x20000u
#define KO_SHAPE(i, w) shape_word(i, w)
#define KO_KEY(at) keys_1._m0[at]
#define KO_KEY_AT(i, k) KO_KEY(KO_SHAPE(i, KO_KEYS) + (k))
#define KO_SOURCE(lower, x, y) source_at(lower, x, y)
#define KO_IMAGE(image, x, y) image_at(image, x, y)
#define KO_X3D(at_x, at_y) x3d_at(uvec2(at_x, at_y))
#define KO_BACKDROP(at_x, at_y) backdrop_at(uvec2(at_x, at_y))
#define KO_ASFLOAT(w) uintBitsToFloat(w)
#define KO_FLOOR(x) floor(x)
#define KO_ABS(x) abs(x)

// the onescreen.h steps picquad.frag has no copy of (its ko_bright/ko_over3d above are the same code)
uint ko_channel(uint c, uint n)
{
    return (c >> (8u * n)) & 255u;
}

uint ko_mix(uint c, uint d, float w)
{
    uint acc = 0u;
    for (uint n = 0u; n < 3u; ++n)
    {
        float v = float(ko_channel(c, n)) * (1.0 - w) + float(ko_channel(d, n)) * w;
        acc |= uint(v < 0.0 ? 0.0 : v > 255.0 ? 255.0 : v + 0.5) << (8u * n);
    }
    return acc;
}

uint ko_bgr555(uint c)
{
    return (ko_channel(c, 0u) >> 3u) | ((ko_channel(c, 1u) >> 3u) << 5u) | ((ko_channel(c, 2u) >> 3u) << 10u);
}

float ko_float(uint i, uint w)
{
    return uintBitsToFloat(shape_word(i, w));
}

float ko_clamp01(float v)
{
    return v < 0.0 ? 0.0 : v > 1.0 ? 1.0 : v;
}

float ko_weight(uint i, float px, float py)
{
    float weight = ko_float(i, KO_OPACITY);
    float f0 = ko_float(i, KO_FADE), f1 = ko_float(i, KO_FADE + 1u);
    float f2 = ko_float(i, KO_FADE + 2u), f3 = ko_float(i, KO_FADE + 3u);
    float left = f0 == 0.0 ? 1.0 : ko_clamp01((px - ko_float(i, KO_DST_X1)) / f0);
    float top = f1 == 0.0 ? 1.0 : ko_clamp01((py - ko_float(i, KO_DST_Y1)) / f1);
    float right = f2 == 0.0 ? 1.0 : ko_clamp01((ko_float(i, KO_DST_X2) - px) / f2);
    float bottom = f3 == 0.0 ? 1.0 : ko_clamp01((ko_float(i, KO_DST_Y2) - py) / f3);
    weight *= (left < right ? left : right) * (top < bottom ? top : bottom);
    return weight;
}

float ko_clamp(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

uint ko_taps(float scale)
{
    return scale > 0.0 && scale < 1.0 ? uint(1.0 / scale + 0.999) : 1u;
}

// the shared quad algebra (tools/tests/pic_quads_test.c compiles this file's text as C against
// port/gfx/onescreen.h -- the two must not drift)
#define KOQ_F(x) float(x)
#define KOQ_U(x) uint(x)
#define KOQ_I(x) int(x)
#include "picquads_math.glsl"

// this stage's own: the texel the record's quad writes. The ground record writes the ground, a shape's
// record replaces it where its shape shows and discards elsewhere (what an earlier-drawn, later-listed
// quad wrote stands -- ko_pixel_at's break), and an image's record is its premultiplied layer
void main()
{
    const uint s = shape;
    const float smax = float(Params.width) - 1.0, tmax = float(Params.height) - 1.0;
    uvec2 at = uvec2(uint(clamp(floor(ds.x * float(Params.scale)), 0.0, smax)),
                     uint(clamp(floor(ds.y * float(Params.scale)), 0.0, tmax)));
    float px = (float(at.x) + 0.5) / float(Params.scale), py = (float(at.y) + 0.5) / float(Params.scale);
    float half_x = float(Params.width) / float(Params.scale) / 2.0;
    uint c;
    uint mark = 0u;
    int from = -1;
    if (s == 0xffffffffu)
    {
        c = koq_ground_at(at.x, at.y);
        mark = koq_mark3d_at(at.x, at.y); // the ground's own mark: the 3D where its word shows it
    }
    else
    {
        uint flags = shape_word(s, 0u);
        if ((flags & KOF_IMAGE) != 0u)
        {
            // the image layer: the walk's stack is the framebuffer's over the earlier draws (the blend
            // state), this fragment one image at its own premultiplied contribution (DESIGN.md 3)
            float a = koq_image_at(px, py, s);
            uint rgb = koq_image_out_rgb;
            if (koq_image_out_clear == 0u)
            {
                // nothing of it at this texel (the walk's `through` stayed 1): what the records before
                // it wrote stands -- the colour AND the mark (koq_image_out_clear's float rule)
                discard;
            }
            // the alpha byte is the fragment's coverage here: the image run's blend clears the mark
            // with alpha factors (ZERO, ZERO) while colour over-s (onescreen_deko3d.c's run draws)
            out_picture = vec4(float(rgb & 255u) / 255.0 * a, float((rgb >> 8u) & 255u) / 255.0 * a,
                               float((rgb >> 16u) & 255u) / 255.0 * a, a);
            return;
        }
        uint r = koq_shape_at(px, py, 1.0 / float(Params.scale), s, at.x, at.y, Params.a_upper, 0u);
        if ((r & KOQ_SHOWN) == 0u)
        {
            discard; /* the ground quad, or an earlier-drawn later-listed shape, holds this texel */
        }
        c = r & 0xffffffu;
        from = int((r >> 25) & 3u) - 1;
        mark = koq_shape_out_mark; // the 3D's where a KOF_3D shape gives the texel, else none
    }
    if ((cfg & 1u) != 0u)
    {
        c = ko_rule(c, from, px, half_x);
    }
    // fsr_mask's mark in the picture's alpha byte (REPORT-quadsfsr.md): 1 where the texel's colour
    // came from the 3D -- the ground's and a KOF_3D shape's fragment writes the 3D's own, a 2D shape's
    // none (koq_shape_out_mark), an image's clears it above. The replace run's alpha factors (ONE,
    // ZERO) write the fragment's mark whole (onescreen_deko3d.c), so the byte ends as ko_pixel_at's
    // KO_MARK3D rule and present_fsr_mask.frag.glsl's masked grow reads it there
    out_picture = vec4(float(c & 255u) / 255.0, float((c >> 8u) & 255u) / 255.0, float((c >> 16u) & 255u) / 255.0,
                       float(mark));
}
