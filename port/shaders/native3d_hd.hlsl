// native3d.hlsl's vs_main() and ps_main() for its commonest polygon alone (the Switch's hd_3d_slim, native3d_deko3d.c
// KEY_HD): a replacement texture (HD) modulated by the vertex colour, alpha 1-31 (a mod's model's times its vertex
// alpha), no KH2 effect, no edge marking, the Z buffer's depth (native3d_z.hlsl), smoothing off. The vertex shader reads the polygon and its
// replacement's entry once a corner and hands them over flat, so a pixel reads one texel and none of the list; the same
// targets as native3d.hlsl's, the same values for these polygons.

#define NATIVE3D_RASTER_DEPTH
#if defined(STAGE_VS)
ByteAddressBuffer polys : register(t0, space0);
ByteAddressBuffer verts : register(t1, space0);
ByteAddressBuffer vram : register(t2, space0);
ByteAddressBuffer hd : register(t3, space0);
#else
ByteAddressBuffer polys : register(t0, space2);
ByteAddressBuffer verts : register(t1, space2);
ByteAddressBuffer vram : register(t2, space2);
Buffer<uint> hd_texels : register(t3, space2);
#define HD_WORD(byte) hd_texels[(byte) >> 2]
#endif

#include "native3d_params.hlsli"
#include "g3d_vram.hlsli"
#include "g3d_polygon.hlsli"

struct Corner {
    float4 position : SV_Position;
    float4 shade : COLOR0;                       // the vertex colour (0-63 a channel), a mod's vertex alpha
    float2 st : TEXCOORD0;                       // the texture coordinates, 16ths of a texel
    noperspective float z : TEXCOORD1;           // z over w, linear over the screen
    nointerpolation uint3 entry : TEXCOORD2;     // the replacement's first texel, width, height (hd_level's)
    nointerpolation float4 size : TEXCOORD3;     // the texture's width and height (ss, ts), the replacement's texels
                                                 // a texel of it, its last smaller copy (hd_levels)
    nointerpolation uint info : TEXCOORD4;       // bits 0-1 the draw's pixels, 2-5 repeat s, t and flip s, t, 6 fog,
                                                 // 7 over the 2D, 8-13 the polygon ID, 14 a mod's model, 16-20 its alpha
};

#if defined(STAGE_VS)
Corner vs_main(uint2 c : TEXCOORD0)
{
    const Vertex v = vertex_at((int)c.x);
    const Polygon p = polygon_at(c.y & 0x3fffffffu);
    const uint4 e = HD_WORD4((uint)p.replacement * 16u);
    const float ss = (float)(8 << ((p.tex >> 20) & 7u)), ts = (float)(8 << ((p.tex >> 23) & 7u));
    Corner o;
    const float depth = clamp(v.z * 0.5f + 8388096.0f / 16777216.0f, 0.0f, 1.0f);
    o.position = float4((v.x * to_clip.x + to_clip.y) * v.w, (v.y * to_clip.z + to_clip.w) * v.w, depth * v.w, v.w);
    o.shade = float4(v.r, v.g, v.b, v.a);
    o.st = float2(v.s, v.t);
    o.z = v.z;
    o.entry = e.xyz;
    o.size = float4(ss, ts, max((float)e.y / ss, (float)e.z / ts), (float)hd_levels(e));
    o.info = (c.y >> 30) | ((p.tex >> 16) & 15u) << 2 | ((p.attr >> 15) & 1u) << 6 | (((uint)p.flags >> 3) & 1u) << 7 |
             ((p.attr >> 24) & 63u) << 8 | ((uint)p.flags & G3D_MOD) << 12 | ((p.attr >> 16) & 31u) << 16;
    return o;
}
#endif

struct Targets {
    float4 colour : SV_Target0;
    float4 first : SV_Target1;
    float4 fog : SV_Target2;
    float4 opaque : SV_Target3;
    float4 flags : SV_Target4;
    float depth24 : SV_Target5;
};

#if defined(NATIVE3D_EARLY)
[earlydepthstencil] // hd_3d_early's (native3d_early_z.hlsl)
#endif
Targets ps_main(Corner i)
{
    const float2 st = i.st / 16.0f;
    const float footprint = max(length(ddx(st)), length(ddy(st)));
    const uint pixels = i.info & 3u, id = (i.info >> 8) & 63u, fog = (i.info >> 6) & 1u;
    Targets o = (Targets)0;
    // polygon_alpha's
    const int alpha = (i.info & 0x4000u) != 0u ? (int)((float)((i.info >> 16) & 31u) * saturate(i.shade.w) + 0.5f)
                                               : (int)((i.info >> 16) & 31u);
    const int av6 = expand_alpha(alpha);
    if (alpha == 0) {
        discard;
    }
    o.depth24 = (float)depth_of(i.z, 0.0f, 0u);
    {
        const float ss = i.size.x, ts = i.size.y;
#if defined(NATIVE3D_HD_NOMATH) || defined(NATIVE3D_HD_CACHED)
        // hd_3d_texprobe's: the texel without the wrap, level and loop maths a GPU texture does in hardware (level 0,
        // a plain repeat); _CACHED also reads only its first 8x8 texels (always in the cache)
        const uint4 l = uint4(i.entry, 0u);
        int ux = min((int)(frac(st.x / ss) * (float)l.y), (int)l.y - 1), vy = min((int)(frac(st.y / ts) * (float)l.z), (int)l.z - 1);
#if defined(NATIVE3D_HD_CACHED)
        ux = min(ux & 7, (int)l.y - 1);
        vy = min(vy & 7, (int)l.z - 1);
#endif
        const int4 t = hd_at(l, ux, vy);
#else
        // hd_texel's nearest texel
        const float ws = wrapf(st.x, ss, (i.info >> 2) & 1u, (i.info >> 4) & 1u);
        const float wt = wrapf(st.y, ts, (i.info >> 3) & 1u, (i.info >> 5) & 1u);
        const float last = i.size.w, texels = footprint * i.size.z;
        const float lod = last > 0.0f && texels > 1.0f ? min(log2(texels), last) : 0.0f;
        const uint4 l = hd_level(uint4(i.entry, 0u), (int)round(lod));
        const float u = ws * (float)l.y / ss, v = wt * (float)l.z / ts;
        const int4 t = hd_at(l, clamp((int)floor(u), 0, (int)l.y - 1), clamp((int)floor(v), 0, (int)l.z - 1));
#endif
        // polygon_color's modulation, its divisions by powers of two as shifts (all of it at or above 0)
        const int cmax = fine != 0u ? 255 : 63, shift = fine != 0u ? 8 : 6;
        const float vscale = fine != 0u ? 255.0f / 63.0f : 1.0f;
        precise float rf = i.shade.x * vscale + 0.5f;
        precise float gf = i.shade.y * vscale + 0.5f;
        precise float bf = i.shade.z * vscale + 0.5f;
        const int rv = clamp((int)rf, 0, cmax), gv = clamp((int)gf, 0, cmax), bv = clamp((int)bf, 0, cmax);
        const int3 c = ((t.xyz + 1) * (int3(rv, gv, bv) + 1) - 1) >> shift;
        const int a = (((expand_alpha(t.w) + 1) * (av6 + 1) - 1) >> 6) >> 1;
        const bool opaque = a == 31;
        const float3 rgb = (float3)c / (float)cmax;
        const float s = opaque || (disp3dcnt & 8u) == 0u ? 1.0f : (float)(a + 1) / 32.0f;
        if ((disp3dcnt & 4u) != 0u ? a <= (int)(alpha_ref & 31u) : a == 0) {
            discard; // the alpha test
        }
        if ((pixels == 1u && !opaque) || (pixels == 2u && opaque)) {
            discard; // the other draw's
        }
        o.colour = float4(rgb * s, s);
        o.first = float4(rgb, 1.0f);
        o.fog = float4((float)fog, 0.0f, 0.0f, opaque || fog == 0u ? 1.0f : 0.0f);
        o.opaque = float4((float)id / 255.0f, 0.0f, 0.0f, opaque ? 1.0f : 0.0f);
        o.flags = float4(opaque ? 0.0f : 1.0f, (float)((i.info >> 7) & 1u), 0.0f, (float)a / 31.0f);
    }
    return o;
}
