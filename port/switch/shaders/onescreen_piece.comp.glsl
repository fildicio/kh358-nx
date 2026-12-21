// pic_piece_lean's tiles (onescreen_deko3d.c): written by hand, not generated. onescreen_lean.comp.glsl's pass
// (no shape, or one plain shape) over an ANIMATED picture's tile that a piece can reach: its ground is the flat
// word and the tile's pieces (port/shaders/onescreen.hlsl's animated_at, the generated shader's own piece walk
// line for line: the tile's piece list from the CPU's bins, the atlas on backdrop_image, the corners' colours, the
// three blends), then the 3D and the rule as the lean's ko_ground. Few registers (the generated shader's tile
// walk shares one 40000-line body with the shapes' machinery), so many more warps run at once.
// uam divides integers inexactly: every integer division here is a shift (powers of two only).
#version 460
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

layout(binding = 0, std430) readonly buffer type_ByteAddressBuffer
{
    uint _m0[];
} shapes;

// the animated picture's pieces (ui/composition.h KhdaysPiece, 32 words each): the generated shader's binding 2
layout(binding = 2, std430) readonly buffer pieces
{
    uint _m0[];
} pieces_1;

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

// BEGIN pic_piece_walk: tools/tests/pic_piece_test.cpp compiles this part as C++ (its GLSL shim) against a plain reference
vec4 backdrop_texel(float ix, float iy, int lo_x, int lo_y, int hi_x, int hi_y)
{
    int x0 = int(floor(ix - 0.5)), y0 = int(floor(iy - 0.5));
    float fx = ix - 0.5 - float(x0), fy = iy - 0.5 - float(y0);
    int ax = clamp(x0, lo_x, hi_x), bx = clamp(x0 + 1, lo_x, hi_x);
    int ay = clamp(y0, lo_y, hi_y), by = clamp(y0 + 1, lo_y, hi_y);
    return mix(mix(imageLoad(backdrop_image, ivec2(ax, ay)), imageLoad(backdrop_image, ivec2(bx, ay)), fx),
               mix(imageLoad(backdrop_image, ivec2(ax, by)), imageLoad(backdrop_image, ivec2(bx, by)), fx), fy);
}

// This tile's pieces: the CPU's bins list them after the shapes' (bins[tiles + 1 + t] to bins[tiles + 2 + t], the
// words absolute from Params.lists), in the pieces' own order; set once per invocation by main.
uint piece_first, piece_count;

// An animated picture at (px, py) of its texels: the flat word, then each listed piece whose rectangle holds the
// point, its atlas texels times its corners' colours blended across it (animated_at, onescreen.hlsl)
vec3 animated_at(float px, float py)
{
    vec3 c = vec3(float(Params.backdrop & 255u), float((Params.backdrop >> 8u) & 255u),
                  float((Params.backdrop >> 16u) & 255u)) * vec3(0.0039215688593685626983642578125);
    for (uint n = 0u; n < piece_count; ++n)
    {
        uint at = shapes._m0[piece_first + n] * 32u;
        float x0 = uintBitsToFloat(pieces_1._m0[at]), y0 = uintBitsToFloat(pieces_1._m0[at + 1u]);
        float x1 = uintBitsToFloat(pieces_1._m0[at + 2u]), y1 = uintBitsToFloat(pieces_1._m0[at + 3u]);
        if (px < x0 || py < y0 || px >= x1 || py >= y1)
        {
            continue;
        }
        float u = uintBitsToFloat(pieces_1._m0[at + 4u]), v = uintBitsToFloat(pieces_1._m0[at + 5u]);
        float w = uintBitsToFloat(pieces_1._m0[at + 6u]), h = uintBitsToFloat(pieces_1._m0[at + 7u]);
        float fx = (px - x0) / (x1 - x0), fy = (py - y0) / (y1 - y0);
        int lo_x = int(min(u, u + w)), lo_y = int(min(v, v + h));
        int hi_x = int(max(u, u + w)) - 1, hi_y = int(max(v, v + h)) - 1;
        vec4 s = backdrop_texel(u + fx * w, v + fy * h, lo_x, lo_y, hi_x, hi_y);
        uint a = at + 8u, b = at + 12u, d = at + 16u, e = at + 20u;
        vec4 k = mix(mix(uintBitsToFloat(uvec4(pieces_1._m0[a], pieces_1._m0[a + 1u], pieces_1._m0[a + 2u], pieces_1._m0[a + 3u])),
                         uintBitsToFloat(uvec4(pieces_1._m0[b], pieces_1._m0[b + 1u], pieces_1._m0[b + 2u], pieces_1._m0[b + 3u])), vec4(fx)),
                     mix(uintBitsToFloat(uvec4(pieces_1._m0[d], pieces_1._m0[d + 1u], pieces_1._m0[d + 2u], pieces_1._m0[d + 3u])),
                         uintBitsToFloat(uvec4(pieces_1._m0[e], pieces_1._m0[e + 1u], pieces_1._m0[e + 2u], pieces_1._m0[e + 3u])), vec4(fx)),
                     vec4(fy));
        s = clamp(s * k, vec4(0.0), vec4(1.0));
        switch (pieces_1._m0[at + 24u])
        {
        case 1u: // KHDAYS_PIECE_ADD
            c = clamp(c + s.xyz * s.w, vec3(0.0), vec3(1.0));
            break;
        case 2u: // KHDAYS_PIECE_TAKE
            c = clamp(c - s.xyz * s.w, vec3(0.0), vec3(1.0));
            break;
        default:
            c = c * (1.0 - s.w) + s.xyz * s.w;
            break;
        }
    }
    return c;
}

// What is behind everything at the texel: the animated picture's ground (this pass draws no other)
uint backdrop_at(uvec2 id)
{
    float px = (float(id.x) + 0.5 - Params.backdrop_x) / Params.backdrop_scale;
    float py = (float(id.y) + 0.5 - Params.backdrop_y) / Params.backdrop_scale;
    vec3 c = animated_at(px, py);
    return (uint(c.x * 255.0 + 0.5) | (uint(c.y * 255.0 + 0.5) << 8u) | (uint(c.z * 255.0 + 0.5) << 16u)) & 0xffffffu;
}
// END pic_piece_walk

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
    uint from3d = ((x3d >> 24u) & 1u) != 0u ? 1u : 0u;
    nx_mark3d = from3d; /* the ground's 3D where it shows, the backdrop elsewhere */
    return ko_rule(from3d != 0u ? (x3d & 0xffffffu) : backdrop_at(id), -1, px, half_x);
}

uint ko_pixel_lean(float px, float py, uint i, float half_x, uvec2 id)
{
    uint flags = shape_word(i, 0u);
    float x1 = shape_float(i, 5u), y1 = shape_float(i, 6u);
    float x2 = shape_float(i, 7u), y2 = shape_float(i, 8u);
    uint lower = (flags & 1u) != 0u ? 1u : 0u;
    nx_mark3d = 0u; /* a shape shows here unless one of the ground returns below re-marks it */
    if (!(px >= x1 && px <= x2 && py >= y1 && py <= y2))
    {
        return ko_ground(px, half_x, id);
    }
    uint got = source_at(lower, shape_float(i, 1u) + (px - x1) / shape_float(i, 16u),
                         shape_float(i, 2u) + (py - y1) / shape_float(i, 17u));
    if ((got >> 24u) == 0u)
    {
        return ko_ground(px, half_x, id);
    }
    uint result;
    if ((lower != 0u) == (Params.a_upper == 0u) && (got >> 24u) > 1u)
    {
        result = ko_over3d(got, x3d_at(id));
    }
    else
    {
        result = got & 0xffffffu;
    }
    return ko_rule(result, lower != 0u ? 1 : 0, px, half_x);
}

void main()
{
    uint entry = shapes._m0[Params.split_lean + gl_WorkGroupID.z];
    uint tx = entry & 0xffffu, ty = entry >> 16u;
    uvec2 id = uvec2(tx * 8u * Params.scale + gl_WorkGroupID.x * 8u + gl_LocalInvocationID.x,
                     ty * 8u * Params.scale + gl_WorkGroupID.y * 8u + gl_LocalInvocationID.y);
    if (id.x >= Params.width || id.y >= Params.height)
    {
        return;
    }
    uint tile = ty * Params.list_tiles_x + tx;
    uint tiles = Params.list_tiles_x * 24u;
    piece_first = Params.lists + shapes._m0[Params.lists + tiles + 1u + tile];
    piece_count = Params.lists + shapes._m0[Params.lists + tiles + 2u + tile] - piece_first;
    uint first = Params.lists + shapes._m0[Params.lists + tile];
    uint count = Params.lists + shapes._m0[Params.lists + tile + 1u] - first;
    float px = (float(id.x) + 0.5) / float(Params.scale), py = (float(id.y) + 0.5) / float(Params.scale);
    float half_x = float(Params.width) / float(Params.scale) / 2.0;
    uint c = count == 0u ? ko_ground(px, half_x, id) : ko_pixel_lean(px, py, shapes._m0[first], half_x, id);
    imageStore(out_picture, ivec2(id), vec4(float(c & 255u) / 255.0, float((c >> 8u) & 255u) / 255.0,
                                             float((c >> 16u) & 255u) / 255.0, float(nx_mark3d)));
}
