// pic_raster's picture quads (onescreen_deko3d.c, settings.ini pic_raster): the fragment stage. The plain
// tile's texel as onescreen_lean.comp.glsl computes it (port/gfx/onescreen.h's ko_ground and ko_pixel_lean,
// the 3D's finish inlined): record 0's quad is the ground (the 3D where its word says it shows, the backdrop
// where it does not), any other record's shape draws its source texel where it is shown and DISCARDS where
// it is not -- what the ground quad or an earlier-drawn, later-listed shape wrote stands, which is
// ko_pixel_at's "first shape shown gives the texel" (port/gfx/onescreen.h's break) with the records drawn
// the shape list backwards (port/gfx/onescreen_raster.h). The algebra below is onescreen_lean.comp.glsl's
// line for line (kept there verbatim: the two must not drift); only main() is this stage's own. A shape
// outside its destination rectangle discards too (the vertex quad keeps one output texel of slack for the
// walk's inclusive edges). uam divides integers inexactly: every integer division here is a shift (powers of
// two only).
#version 460

layout(binding = 0, std430) readonly buffer type_ByteAddressBuffer
{
    uint _m0[];
} shapes;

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

layout(location = 0) out vec4 out_picture;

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
// this stage's own: the texel at the pixel's place. Record 0's ground quad writes it; a shape's quad
// replaces it where its shape shows and discards elsewhere (ko_pixel_lean's two falls to the ground are the
// discard here: what an earlier-drawn quad wrote stands)
void main()
{
    const uint s = shape;
    const float smax = float(Params.width) - 1.0, tmax = float(Params.height) - 1.0;
    uvec2 at = uvec2(uint(clamp(floor(ds.x * float(Params.scale)), 0.0, smax)),
                     uint(clamp(floor(ds.y * float(Params.scale)), 0.0, tmax)));
    float px = (float(at.x) + 0.5) / float(Params.scale), py = (float(at.y) + 0.5) / float(Params.scale);
    float half_x = float(Params.width) / float(Params.scale) / 2.0;
    uint c;
    if (s == 0xffffffffu)
    {
        c = ko_ground(px, half_x, at);
        nx_mark3d = ((x3d_at(at) >> 24u) & 1u) != 0u ? 1u : 0u; /* the ground's 3D where it shows */
    }
    else
    {
        uint flags = shape_word(s, 0u);
        float x1 = shape_float(s, 5u), y1 = shape_float(s, 6u);
        float x2 = shape_float(s, 7u), y2 = shape_float(s, 8u);
        uint lower = (flags & 1u) != 0u ? 1u : 0u;
        if (!(px >= x1 && px <= x2 && py >= y1 && py <= y2))
        {
            discard; /* the ground quad, or an earlier-drawn later-listed shape, holds this texel */
        }
        uint got = source_at(lower, shape_float(s, 1u) + (px - x1) / shape_float(s, 16u),
                             shape_float(s, 2u) + (py - y1) / shape_float(s, 17u));
        if ((got >> 24u) == 0u)
        {
            discard; /* not shown over the 3D: what is under the shape (onescreen.h's walk goes on) */
        }
        uint result;
        if ((lower != 0u) == (Params.a_upper == 0u) && (got >> 24u) > 1u)
        {
            result = ko_over3d(got, x3d_at(at));
        }
        else
        {
            result = got & 0xffffffu;
        }
        c = ko_rule(result, lower != 0u ? 1 : 0, px, half_x);
        nx_mark3d = 0u; /* a shape's texel won: no 3D mark (the lean pass's rule, line for line) */
    }
    out_picture = vec4(float(c & 255u) / 255.0, float((c >> 8u) & 255u) / 255.0, float((c >> 16u) & 255u) / 255.0,
                       float(nx_mark3d));
}
