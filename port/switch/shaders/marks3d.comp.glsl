// SPDX-License-Identifier: MIT
// Copyright (c) 2026 fildicio and contributors
// seq_marks: one HUD sequence polygon of the 3D (the Talk/Examine mark, a reticle, the hearts, a prize) over what the
// native 3D left in the two targets, the pixels raster3d.comp gives it (raster3d.hlsl's cover, plot's order and
// plot_sequence, kh2_sequence_sample.hlsli). The corners and quads come worked out by the CPU (marks3d.h) in a uniform
// buffer. Hand-written, not generated: keep its arithmetic theirs (tools/tests/marks3d_metal_test.sh compares the two).
// No integer division by a variable here (uam gives it no dependency barrier).
#version 460
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

struct Quad
{
    vec4 p0;     // its first corner, the determinant
    vec4 ab;     // its two sides
    uvec4 how;   // flags (1 depth test, 2 depth write, 4 colour, 8 texture, 16 filtered), depth, blend
    vec4 c0, c1, c2, c3;
    vec4 uv;     // the first corner's, the first side's change
    vec4 uv2;    // the second side's
};

layout(binding = 0, std140) uniform Mark
{
    uvec4 size;   // the target's width and height, the quads, the corners
    uvec4 kind;   // the atlas's entry, w buffering, a marker (no depth test), 8-bit colours
    uvec4 writes; // its depth, its fog bit, over the 2D
    vec4 range;   // opacity, first and last row
    vec4 canvas;  // the program's size, the atlas's own
    vec4 at[10];  // x, y, 1/w, z
    vec4 with_w[10]; // s/w, t/w, a/w
    Quad quad[128];
} M;

layout(binding = 1, std140) uniform Box
{
    uvec4 first; // the box's first pixel
} B;

layout(binding = 0, std430) readonly buffer hd_words
{
    uint hd[];
};

layout(binding = 0, r32ui) uniform uimage2D out_color;
layout(binding = 1, r32ui) uniform uimage2D out_attr;

vec4 unpack(uint t)
{
    return vec4(float(t & 255u), float((t >> 8u) & 255u), float((t >> 16u) & 255u), float(t >> 24u));
}

// a replacement's texel: a word, or (hd_rgb16) half of one
uint nx_texel(uint slot)
{
    if ((slot >> 28u) == 0u)
    {
        return hd[slot];
    }
    uint h = (hd[(slot & 268435455u) >> 1u] >> ((slot & 1u) << 4u)) & 65535u;
    uint r = (h >> 11u) & 31u, g = (h >> 5u) & 63u, b = h & 31u;
    return ((r << 3u) | (r >> 2u)) | (((g << 2u) | (g >> 4u)) << 8u) | (((b << 3u) | (b >> 2u)) << 16u) | 4278190080u;
}

vec4 texel(uvec4 e, ivec2 p)
{
    p = clamp(p, ivec2(0), ivec2(e.yz) - ivec2(1));
    return unpack(nx_texel(e.x + uint(p.y) * e.y + uint(p.x)));
}

void main()
{
    uvec2 id = gl_GlobalInvocationID.xy + B.first.xy;
    if (id.x >= M.size.x || id.y >= M.size.y)
    {
        return;
    }
    int x = int(id.x), y = int(id.y);

    // raster3d.hlsl's cover: the row's two ends
    precise float ymin = M.range.y, ymax = M.range.z;
    int y0 = int(ceil(ymin - 0.5)), y1 = int(ceil(ymax - 0.5)) - 1;
    if (y1 < y0)
    {
        y0 = y1 = int(floor(ymin)); // flatter than a pixel row: one row
    }
    y0 = max(y0, 0);
    y1 = min(y1, int(M.size.y) - 1);
    if (y < y0 || y > y1)
    {
        return;
    }
    precise float cy = float(y) + 0.5;
    precise float xl = 1e9, xr = -1e9;
    precise vec4 al = vec4(0.0), ar = vec4(0.0); // 1/w, s/w, t/w, a/w
    precise float zl = 0.0, zr = 0.0;
    bool found = false;
    for (uint i = 0u; i < M.size.w; ++i)
    {
        uint j = i + 1u == M.size.w ? 0u : i + 1u;
        vec4 a = M.at[i], b = M.at[j];
        precise vec4 av = vec4(a.z, M.with_w[i].xyz), bv = vec4(b.z, M.with_w[j].xyz);
        float lo = min(a.y, b.y), hi = max(a.y, b.y);
        if (hi == lo)
        {
            if (y0 != y1 || int(floor(lo)) != y)
            {
                continue;
            }
            if (a.x < xl) { xl = a.x; al = av; zl = a.w; }
            if (a.x > xr) { xr = a.x; ar = av; zr = a.w; }
            if (b.x < xl) { xl = b.x; al = bv; zl = b.w; }
            if (b.x > xr) { xr = b.x; ar = bv; zr = b.w; }
            found = true;
            continue;
        }
        if (cy < lo || cy > hi)
        {
            continue;
        }
        precise float f = (cy - a.y) / (b.y - a.y);
        precise float ex = a.x + (b.x - a.x) * f;
        precise vec4 ev = av + (bv - av) * f;
        precise float ez = a.w + (b.w - a.w) * f;
        if (ex < xl) { xl = ex; al = ev; zl = ez; }
        if (ex > xr) { xr = ex; ar = ev; zr = ez; }
        found = true;
    }
    if (!found)
    {
        return;
    }
    int x0 = int(ceil(xl - 0.5)), x1 = int(ceil(xr - 0.5)) - 1;
    x1 = max(x1, x0); // at least a pixel
    if (x < x0 || x > x1)
    {
        return;
    }
    precise float span = xr - xl;
    precise float along = span > 0.0 ? clamp(((float(x) + 0.5) - xl) / span, 0.0, 1.0) : 0.0;
    precise vec4 v = al + (ar - al) * along;
    precise float z = zl + (zr - zl) * along;
    precise float w = 1.0 / v.x;

    // depth_of
    uint depth;
    if (M.kind.y != 0u)
    {
        depth = w < 0.0 ? 0u : (w > 16777215.0 ? 16777215u : uint(w));
    }
    else
    {
        float scaled = floor(z * 8388608.0);
        depth = scaled < -8388096.0 ? 0u : (scaled > 8389119.0 ? 16777215u : uint(int(scaled) + 8388096));
    }
    uint attr = imageLoad(out_attr, ivec2(id)).x;
    if (M.kind.z == 0u && depth >= (attr & 16777215u))
    {
        return;
    }

    // plot_sequence
    float opacity = M.range.x * clamp(v.w * w, 0.0, 1.0);
    precise vec2 st = v.yz * w;
    precise vec2 point = st / vec2(128.0) * M.canvas.xy;
    float to8 = M.kind.w != 0u ? 1.0 : 4.047618865966796875;
    uint cmask = M.kind.w != 0u ? 255u : 63u;
    uvec4 e = uvec4(0u);
    vec2 ratio = vec2(0.0);
    vec4 colour = vec4(0.0);
    uint was = 0u, mask = 0u;
    bool touched = false;
    for (uint q = 0u; q < M.size.z; ++q)
    {
        precise vec2 delta = point - M.quad[q].p0.xy;
        vec4 ab = M.quad[q].ab;
        float det = M.quad[q].p0.z;
        precise float sn = delta.x * ab.w - delta.y * ab.z, tn = ab.x * delta.y - ab.y * delta.x;
        if (det > 0.0 ? (sn < 0.0 || sn >= det || tn < 0.0 || tn >= det)
                      : (sn > 0.0 || sn <= det || tn > 0.0 || tn <= det))
        {
            continue;
        }
        uvec4 how = M.quad[q].how;
        if ((how.x & 1u) != 0u && how.y < mask)
        {
            continue;
        }
        if ((how.x & 2u) != 0u)
        {
            mask = how.y;
        }
        if ((how.x & 4u) == 0u)
        {
            continue;
        }
        precise float s = sn / det, t = tn / det;
        vec4 c1 = M.quad[q].c1, c2 = M.quad[q].c2, c0 = M.quad[q].c0, c3 = M.quad[q].c3;
        vec4 tint = s + t <= 1.0 ? c0 + (c1 - c0) * s + (c2 - c0) * t
                                 : c3 + (c2 - c3) * (1.0 - s) + (c1 - c3) * (1.0 - t);
        if (e.y == 0u)
        {
            uint at = M.kind.x * 4u;
            e = uvec4(hd[at], hd[at + 1u], hd[at + 2u], 0u);
            ratio = vec2(float(e.y), float(e.z)) / M.canvas.zw;
        }
        vec4 src = vec4(255.0);
        if ((how.x & 8u) != 0u)
        {
            vec4 uv0 = M.quad[q].uv;
            vec2 uv = clamp((uv0.xy + uv0.zw * s + M.quad[q].uv2.xy * t) * ratio, vec2(0.0), vec2(float(e.y), float(e.z)));
            if ((how.x & 16u) == 0u)
            {
                src = texel(e, ivec2(floor(uv)));
            }
            else
            {
                uv -= vec2(0.5);
                ivec2 p = ivec2(floor(uv));
                vec2 f = uv - vec2(p);
                src = mix(mix(texel(e, p), texel(e, p + ivec2(1, 0)), f.x),
                          mix(texel(e, p + ivec2(0, 1)), texel(e, p + ivec2(1)), f.x), f.y);
            }
        }
        src = clamp(src * tint * 0.0078125, vec4(0.0), vec4(255.0));
        src.w *= opacity;
        if (src.w <= 0.0 || (how.z != 0u && all(lessThanEqual(src.xyz, vec3(0.0)))))
        {
            continue;
        }
        if (!touched)
        {
            was = imageLoad(out_color, ivec2(id)).x;
            colour = vec4(vec3(float(was & cmask), float((was >> 8u) & cmask), float((was >> 16u) & cmask)) * to8,
                          float((was >> 24u) & 31u) * 8.22580623626708984375);
            touched = true;
        }
        // seq_blend: over, or the colour added or taken away
        float sa = src.w * 0.0039215688593685626983642578125;
        float da = (colour.w * 0.0039215688593685626983642578125) * (1.0 - sa);
        float total = sa + da;
        vec4 result = total == 0.0 ? vec4(0.0) : vec4((src.xyz * sa + colour.xyz * da) / total, total * 255.0);
        if (how.z == 1u)
        {
            result.xyz = colour.xyz + src.xyz * src.w * 0.0039215688593685626983642578125;
        }
        else if (how.z == 2u)
        {
            result.xyz = colour.xyz - src.xyz * src.w * 0.0039215688593685626983642578125;
        }
        colour = floor(clamp(result, vec4(0.0), vec4(255.0)) + vec4(0.5));
    }
    if (!touched)
    {
        return;
    }
    uvec3 rgb = uvec3(roundEven(colour.xyz / to8));
    uint alpha = uint(roundEven(colour.w * 31.0 / 255.0));
    imageStore(out_color, ivec2(id),
               uvec4(rgb.x | (rgb.y << 8u) | (rgb.z << 16u) | (alpha << 24u) | (M.writes.z << 29u) | (1u << 31u)));
    uint kept = M.writes.x != 0u ? ((attr & ~16777215u) | depth) : attr;
    kept = M.writes.y != 0u ? kept : (kept & 0x7fffffffu);
    if (kept != attr)
    {
        imageStore(out_attr, ivec2(id), uvec4(kept));
    }
}
