// frag_lean: native3d_hd_hw_early.frag.glsl for a picture that writes no first, fog, ID or depth target
// (native3d_deko3d.c's n3.outputs 0): only the colour and the flags are worked out, the texel's channels stay numbers
// instead of being packed and unpacked, and the wraps have no branches. The same picture. Hand-written: keep it in covers
// (tools/tests/native3d_frag_lean_test.sh runs both).
#version 460
#extension GL_ARB_bindless_texture : require
layout(early_fragment_tests) in;

layout(binding = 0, std140) uniform type_Params
{
    uint scale;
    uint width;
    uint height;
    uint disp3dcnt;
    uint swap_params;
    uint alpha_ref;
    uint clear_color;
    uint clear_depth;
    uint _smooth;
    int origin_x;
    uint fine;
    uint outputs;
    vec4 to_clip;
    uvec4 toon[4];
} Params;

layout(location = 0) in vec4 in_var_COLOR0;
layout(location = 1) in vec2 in_var_TEXCOORD0;
layout(location = 3) flat in uvec3 in_var_TEXCOORD2;
layout(location = 4) flat in vec4 in_var_TEXCOORD3;
layout(location = 5) flat in uint in_var_TEXCOORD4;
layout(location = 0) out vec4 out_var_SV_Target0;
layout(location = 4) out vec4 out_var_SV_Target4;

// a coordinate in texture widths, wrapped as the DS does; `top` the last place a clamped or mirrored one reaches.
// The widths are powers of two: dividing by them first changes no bit of the result
float wrapped(float u, float top, uint how)
{
    float r = u - floor(u);
    float m = u - 2.0 * floor(u * 0.5);
    m = min(m >= 1.0 ? 2.0 - m : m, top);
    float w = (how & 4u) != 0u ? m : r;
    return (how & 1u) != 0u ? w : clamp(u, 0.0, top);
}

void main()
{
    // the polygon's alpha (a mod's corner alpha with bit 14), 0-31
    int own = int((in_var_TEXCOORD4 >> 16u) & 31u);
    if ((in_var_TEXCOORD4 & 16384u) != 0u)
    {
        own = int(float(own) * clamp(in_var_COLOR0.w, 0.0, 1.0) + 0.5);
    }
    float at_x = in_var_TEXCOORD0.x * 0.0625;
    float at_y = in_var_TEXCOORD0.y * 0.0625;
    float dxx = dFdx(at_x), dxy = dFdx(at_y), dyx = dFdy(at_x), dyy = dFdy(at_y);
    // the level: 0 where a texel covers a pixel or the picture has no smaller ones (TEXCOORD3.w 0)
    float covers = sqrt(max(dxx * dxx + dxy * dxy, dyx * dyx + dyy * dyy)) * in_var_TEXCOORD3.z;
    int level = int(roundEven(min(log2(max(covers, 1.0)), in_var_TEXCOORD3.w)));
    uint wide = max(in_var_TEXCOORD2.y >> uint(level), 1u);
    uint high = max(in_var_TEXCOORD2.z >> uint(level), 1u);
    float per_x = 1.0 / in_var_TEXCOORD3.x, per_y = 1.0 / in_var_TEXCOORD3.y;
    float u = wrapped(at_x * per_x, 1.0 - 0.001000000047497451305389404296875 * per_x, in_var_TEXCOORD4 >> 2u);
    float v = wrapped(at_y * per_y, 1.0 - 0.001000000047497451305389404296875 * per_y, in_var_TEXCOORD4 >> 3u);
    int column = min(int(u * float(wide)), int(wide) - 1);
    int row = min(int(v * float(high)), int(high) - 1);
    vec4 t = vec4(1.0);
    if (in_var_TEXCOORD2.x != 0u)
    {
        t = texelFetch(sampler2D(uvec2(in_var_TEXCOORD2.x, 0u)), ivec2(column, row), level);
    }
    int clear = int(floor(t.w * 255.0 + 0.5)) >> 3;
    int own6 = own != 0 ? own * 2 + 1 : 0;
    int clear6 = clear != 0 ? clear * 2 + 1 : 0;
    int a = (clear6 * own6 + clear6 + own6) >> 7;
    int least = (Params.disp3dcnt & 4u) != 0u ? int(Params.alpha_ref & 31u) : 0;
    uint draw = in_var_TEXCOORD4 & 3u;
    // the alpha test, then the draw's half of the polygon: 1 its solid pixels, 2 the others, else all
    if (own == 0 || a <= least || (draw == 1u && a != 31) || (draw == 2u && a == 31))
    {
        discard;
    }
    // the DS's (t * c + t + c) >> 6 (8 in full colour) on whole numbers: exact in floats
    bool fine = Params.fine != 0u;
    float top = fine ? 255.0 : 63.0;
    float corner = fine ? 4.047618865966796875 : 1.0;
    float texel_scale = fine ? 1.0 : 0.25;
    float shift = fine ? 0.00390625 : 0.015625;
    float per_top = fine ? 0.0039215688593685626983642578125 : 0.01587301678955554962158203125;
    float tr = floor(floor(t.x * 255.0 + 0.5) * texel_scale);
    float tg = floor(floor(t.y * 255.0 + 0.5) * texel_scale);
    float tb = floor(floor(t.z * 255.0 + 0.5) * texel_scale);
    precise float lr = in_var_COLOR0.x * corner;
    precise float lg = in_var_COLOR0.y * corner;
    precise float lb = in_var_COLOR0.z * corner;
    precise float hr = lr + 0.5;
    precise float hg = lg + 0.5;
    precise float hb = lb + 0.5;
    float cr = clamp(floor(hr), 0.0, top);
    float cg = clamp(floor(hg), 0.0, top);
    float cb = clamp(floor(hb), 0.0, top);
    float r = floor((tr * cr + tr + cr) * shift) * per_top;
    float g = floor((tg * cg + tg + cg) * shift) * per_top;
    float b = floor((tb * cb + tb + cb) * shift) * per_top;
    float over = a == 31 || (Params.disp3dcnt & 8u) == 0u ? 1.0 : float(a + 1) * 0.03125;
    out_var_SV_Target0 = vec4(r * over, g * over, b * over, over);
    out_var_SV_Target4 = vec4(a == 31 ? 0.0 : 1.0, float((in_var_TEXCOORD4 >> 7u) & 1u), 0.0, float(a) * 0.0322580635547637939453125);
}
