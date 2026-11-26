// The present's fragment stage for the GPU's HD picture grown to the display (settings.ini upscale = fsr):
// AMD FidelityFX Super Resolution 1's EASU (edge-adaptive spatial upsampling), its scalar path.
// Copyright (c) 2021 Advanced Micro Devices, Inc. MIT licence (github.com/GPUOpen-Effects/FidelityFX-FSR).
// The input position comes from the interpolated uv (the quad maps the picture's used part onto its rect),
// so only the used part's size in texels is needed: taps past it are clamped to its edge.
#version 460

layout(binding = 0) uniform sampler2D u_screen;
layout(std140, binding = 0) uniform Easu {
    vec4 u_size; // the picture's used texels: w, h
};

layout(location = 0) in vec2 in_uv;
layout(location = 0) out vec4 out_color;

vec3 tap(ivec2 at)
{
    return texelFetch(u_screen, clamp(at, ivec2(0), ivec2(u_size.xy) - 1), 0).rgb;
}

float luma(vec3 c)
{
    return c.b * 0.5 + (c.r * 0.5 + c.g);
}

void easu_set(inout vec2 dir, inout float len, float w, float la, float lb, float lc, float ld, float le)
{
    float dc = ld - lc, cb = lc - lb;
    float len_x = 1.0 / max(max(abs(dc), abs(cb)), 1.0 / 32768.0);
    float dir_x = ld - lb;
    dir.x += dir_x * w;
    len_x = clamp(abs(dir_x) * len_x, 0.0, 1.0);
    len += len_x * len_x * w;
    float ec = le - lc, ca = lc - la;
    float len_y = 1.0 / max(max(abs(ec), abs(ca)), 1.0 / 32768.0);
    float dir_y = le - la;
    dir.y += dir_y * w;
    len_y = clamp(abs(dir_y) * len_y, 0.0, 1.0);
    len += len_y * len_y * w;
}

void easu_tap(inout vec3 ac, inout float aw, vec2 off, vec2 dir, vec2 len, float lob, float clp, vec3 c)
{
    vec2 v = vec2(off.x * dir.x + off.y * dir.y, off.x * -dir.y + off.y * dir.x) * len;
    float d2 = min(v.x * v.x + v.y * v.y, clp);
    float wb = 2.0 / 5.0 * d2 - 1.0;
    float wa = lob * d2 - 1.0;
    wb *= wb;
    wa *= wa;
    wb = 25.0 / 16.0 * wb - (25.0 / 16.0 - 1.0);
    float w = wb * wa;
    ac += c * w;
    aw += w;
}

void main()
{
    vec2 pp = in_uv * vec2(textureSize(u_screen, 0)) - 0.5;
    vec2 fp = floor(pp);
    pp -= fp;
    ivec2 p = ivec2(fp);
    //    b c
    //  e f g h
    //  i j k l
    //    n o
    vec3 b = tap(p + ivec2(0, -1)), c = tap(p + ivec2(1, -1));
    vec3 e = tap(p + ivec2(-1, 0)), f = tap(p), g = tap(p + ivec2(1, 0)), h = tap(p + ivec2(2, 0));
    vec3 i = tap(p + ivec2(-1, 1)), j = tap(p + ivec2(0, 1)), k = tap(p + ivec2(1, 1)), l = tap(p + ivec2(2, 1));
    vec3 n = tap(p + ivec2(0, 2)), o = tap(p + ivec2(1, 2));
    float bl = luma(b), cl = luma(c), el = luma(e), fl = luma(f), gl = luma(g), hl = luma(h);
    float il = luma(i), jl = luma(j), kl = luma(k), ll = luma(l), nl = luma(n), ol = luma(o);

    vec2 dir = vec2(0.0);
    float len = 0.0;
    easu_set(dir, len, (1.0 - pp.x) * (1.0 - pp.y), bl, el, fl, gl, jl);
    easu_set(dir, len, pp.x * (1.0 - pp.y), cl, fl, gl, hl, kl);
    easu_set(dir, len, (1.0 - pp.x) * pp.y, fl, il, jl, kl, nl);
    easu_set(dir, len, pp.x * pp.y, gl, jl, kl, ll, ol);

    float dir_r = dir.x * dir.x + dir.y * dir.y;
    bool zero = dir_r < 1.0 / 32768.0;
    dir_r = zero ? 1.0 : inversesqrt(dir_r);
    dir.x = zero ? 1.0 : dir.x;
    dir *= dir_r;
    len = len * 0.5;
    len *= len;
    float stretch = (dir.x * dir.x + dir.y * dir.y) / max(abs(dir.x), abs(dir.y));
    vec2 len2 = vec2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);
    float lob = 0.5 + ((1.0 / 4.0 - 0.04) - 0.5) * len;
    float clp = 1.0 / lob;

    vec3 lo = min(min(f, g), min(j, k));
    vec3 hi = max(max(f, g), max(j, k));
    vec3 ac = vec3(0.0);
    float aw = 0.0;
    easu_tap(ac, aw, vec2(0.0, -1.0) - pp, dir, len2, lob, clp, b);
    easu_tap(ac, aw, vec2(1.0, -1.0) - pp, dir, len2, lob, clp, c);
    easu_tap(ac, aw, vec2(-1.0, 1.0) - pp, dir, len2, lob, clp, i);
    easu_tap(ac, aw, vec2(0.0, 1.0) - pp, dir, len2, lob, clp, j);
    easu_tap(ac, aw, vec2(0.0, 0.0) - pp, dir, len2, lob, clp, f);
    easu_tap(ac, aw, vec2(-1.0, 0.0) - pp, dir, len2, lob, clp, e);
    easu_tap(ac, aw, vec2(1.0, 1.0) - pp, dir, len2, lob, clp, k);
    easu_tap(ac, aw, vec2(2.0, 1.0) - pp, dir, len2, lob, clp, l);
    easu_tap(ac, aw, vec2(2.0, 0.0) - pp, dir, len2, lob, clp, h);
    easu_tap(ac, aw, vec2(1.0, 0.0) - pp, dir, len2, lob, clp, g);
    easu_tap(ac, aw, vec2(1.0, 2.0) - pp, dir, len2, lob, clp, o);
    easu_tap(ac, aw, vec2(0.0, 2.0) - pp, dir, len2, lob, clp, n);
    out_color = vec4(min(hi, max(lo, ac / aw)), 1.0);
}
