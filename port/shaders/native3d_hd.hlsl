// native3d.hlsl's vs_main() and ps_main() for its commonest polygons alone (the Switch's hd_3d_slim, native3d_deko3d.c
// KEY_HD; with NATIVE3D_SLIM_DS hd_3d_slim_ds's KEY_DS, the DS's own texture or none): a replacement texture (HD)
// modulated by the vertex colour, alpha 1-31 (a mod's model's times its vertex
// alpha), no KH2 effect, no edge marking, the Z buffer's depth (native3d_z.hlsl), smoothing off. The vertex shader reads the polygon and its
// replacement's entry once a corner and hands them over flat, so a pixel reads one texel and none of the list; the same
// targets as native3d.hlsl's, the same values for these polygons.

#define NATIVE3D_RASTER_DEPTH
#if defined(STAGE_VS)
ByteAddressBuffer polys : register(t0, space0);
ByteAddressBuffer verts : register(t1, space0);
ByteAddressBuffer vram : register(t2, space0);
ByteAddressBuffer hd : register(t3, space0);
// hd_3d_ds_decode: a word a polygon, its texture's first word in ds_texels (native3d_ds_decode.hlsl), or none
ByteAddressBuffer ds_slots : register(t4, space0);
#define NO_SLOT 0xffffffffu
#else
ByteAddressBuffer polys : register(t0, space2);
ByteAddressBuffer verts : register(t1, space2);
ByteAddressBuffer vram : register(t2, space2);
Buffer<uint> hd_texels : register(t3, space2);
#define HD_WORD(byte) hd_texels[(byte) >> 2]
#if defined(NATIVE3D_SLIM_DS)
// the DS's texture memory through the texture cache, as native3d_fast.hlsl's
Buffer<uint> vram_texels : register(t4, space2);
#define VRAM_WORD(byte) vram_texels[(byte) >> 2]
// hd_3d_ds_decode's: the picture's DS textures decoded, a word a texel (native3d_ds_decode.hlsl: R, G, B at the
// pass's precision, the 5-bit alpha); NATIVE3D_DS_LEAN reads them as RGBA8 unorm, the texture unit's conversion
#if defined(NATIVE3D_DS_LEAN)
Buffer<float4> ds_rgba : register(t5, space2);
#else
Buffer<uint> ds_texels : register(t5, space2);
#endif
#endif
#endif

#include "native3d_params.hlsli"
#include "g3d_vram.hlsli"
#include "g3d_polygon.hlsli"

struct Corner {
    float4 position : SV_Position;
    float4 shade : COLOR0;                       // the vertex colour (0-63 a channel), a mod's vertex alpha
    float2 st : TEXCOORD0;                       // the texture coordinates, 16ths of a texel
    noperspective float z : TEXCOORD1;           // z over w, linear over the screen
    nointerpolation uint3 entry : TEXCOORD2;     // the replacement's first texel, width, height (hd_level's); KEY_DS:
                                                 // the polygon's TEXIMAGE_PARAM, PLTT_BASE, 1 textured (0 not), or its
                                                 // texture's first word in ds_texels, TEXIMAGE_PARAM, 2 (decoded)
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
    // KEY_HD's polygons have a replacement, KEY_DS's none (polygon_color's two kinds of texel)
    const bool textured = ((p.tex >> 26) & 7u) != 0u && (disp3dcnt & 1u) != 0u;
    const uint slot = p.replacement < 0 && textured ? ds_slots.Load((c.y & 0x3fffffffu) * 4u) : NO_SLOT;
    const uint4 e = p.replacement >= 0 ? HD_WORD4((uint)p.replacement * 16u)
                    : slot != NO_SLOT  ? uint4(slot, p.tex, 2u, 0u)
                                       : uint4(p.tex, p.pltt, textured ? 1u : 0u, 0u);
    const float ss = (float)(8 << ((p.tex >> 20) & 7u)), ts = (float)(8 << ((p.tex >> 23) & 7u));
    Corner o;
    // near_clip: a corner past the near plane (z / w under -1) or behind the camera (w < 0) keeps its depth
    // unclamped, so the hardware clips the triangle there (a GPU-skinned room floor under the camera; the CPU's
    // polygons are clipped already and lie within, their corners on the plane clamped as before)
    const float raw = v.z * 0.5f + 8388096.0f / 16777216.0f;
    const float depth = v.w > 0.0f && v.z >= -1.0001f ? clamp(raw, 0.0f, 1.0f) : v.w > 0.0f ? min(raw, 1.0f) : raw;
    o.position = float4((v.x * to_clip.x + to_clip.y) * v.w, (v.y * to_clip.z + to_clip.w) * v.w, depth * v.w, v.w);
    o.shade = float4(v.r, v.g, v.b, v.a);
    o.st = float2(v.s, v.t);
    o.z = v.w > 0.0f ? v.z : -1.0f; // near_clip: behind the camera the near plane's (a clipped corner's fog and depth)
    o.entry = e.xyz;
    o.size = p.replacement >= 0 ? float4(ss, ts, max((float)e.y / ss, (float)e.z / ts), (float)hd_levels(e))
                                : float4(ss, ts, 1.0f, 0.0f);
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
#if defined(NATIVE3D_HD_PLAIN)
    // hd_3d_split's: the same draws and targets, each pixel only its vertex colour (as native3d_floor.hlsl)
    o.colour = float4(saturate(i.shade.xyz / 63.0f), 1.0f);
    o.first = float4(o.colour.rgb, 1.0f);
    o.fog = float4(0.0f, 0.0f, 0.0f, 1.0f);
    o.opaque = float4((float)id / 255.0f, 0.0f, 0.0f, 1.0f);
    o.flags = float4(0.0f, 0.0f, 0.0f, 1.0f);
    if (pixels == 2u) {
        discard; // the opaque draw's pixels only
    }
    return o;
#endif
    {
#if defined(NATIVE3D_DS_LEAN)
        // hd_3d_ds_lean: the polygon_color below for decoded DS texels alone, in floats (every value a small whole
        // number, so exact): the texture unit makes the texel's bytes floats, no integer multiplies or conversions
        const float cmaxf = fine != 0u ? 255.0f : 63.0f, inv = fine != 0u ? 1.0f / 256.0f : 1.0f / 64.0f;
        float4 t = float4(cmaxf, cmaxf, cmaxf, 31.0f); // untextured: white, solid
        if (i.entry.z != 0u) {
            const uint param = i.entry.y, log2s = 3u + ((param >> 20) & 7u);
            const int ss = 1 << log2s, ts = 8 << ((param >> 23) & 7u);
#if defined(NATIVE3D_DS_WRAP_REPEAT)
            // hd_3d_ds_wrap: a draw of polygons that repeat both ways and flip neither (the C side's key says so)
            const int s = (int)floor(st.x) & (ss - 1);
            const int t_ = (int)floor(st.y) & (ts - 1);
#elif defined(NATIVE3D_DS_WRAP_CLAMP)
            // hd_3d_ds_wrap: a draw of polygons that repeat neither way (clamped)
            const int s = clamp((int)floor(st.x), 0, ss - 1);
            const int t_ = clamp((int)floor(st.y), 0, ts - 1);
#else
            const int s = wrap((int)floor(st.x), ss, (param >> 16) & 1u, (param >> 18) & 1u);
            const int t_ = wrap((int)floor(st.y), ts, (param >> 17) & 1u, (param >> 19) & 1u);
#endif
            t = floor(ds_rgba[i.entry.x + ((uint)t_ << log2s) + (uint)s] * 255.0f + 0.5f);
        }
        const float vscale = fine != 0u ? 255.0f / 63.0f : 1.0f;
        precise float3 vf = i.shade.xyz * vscale + 0.5f;
        const float3 v = clamp(floor(vf), 0.0f, cmaxf);
        /* the DS's (t+1)(v+1)-1 as tv+t+v and (ea+1)(av6+1)-1 as ea*av6p+(av6p-1): the same small whole
         * numbers, a couple of instructions fewer a pixel */
        const float3 c = floor((t.xyz * v + t.xyz + v) * inv);
        const float ea = t.w != 0.0f ? t.w * 2.0f + 1.0f : 0.0f;
        const float av6p = (float)(av6 + 1);
        const float af = floor((ea * av6p + (av6p - 1.0f)) * (1.0f / 128.0f));
        const int a = (int)af;
        const bool opaque = af == 31.0f;
        const float3 rgb = c / cmaxf;
        const float s = opaque || (disp3dcnt & 8u) == 0u ? 1.0f : (af + 1.0f) / 32.0f;
#else
#if defined(NATIVE3D_SLIM_DS)
        // polygon_color's texel of the DS's own texture (texel(): the nearest, wrapped by the polygon's TEXIMAGE_PARAM),
        // decoded this picture (one read) or here; untextured, white and solid
        int4 t;
        if (i.entry.z == 2u) {
            const uint param = i.entry.y;
            const int ss = 8 << ((param >> 20) & 7u), ts = 8 << ((param >> 23) & 7u);
            const int s = wrap((int)floor(st.x), ss, (param >> 16) & 1u, (param >> 18) & 1u);
            const int t_ = wrap((int)floor(st.y), ts, (param >> 17) & 1u, (param >> 19) & 1u);
            // hd_3d_ds_probe (smooth's bits 8-9): 1 the texture's first texel alone, 2 none (white, opaque), 3 opaque
            const uint probe = (smooth >> 8) & 3u;
            uint w = 0xffffffffu;
            if (probe != 2u) {
                w = ds_texels[i.entry.x + (probe == 1u ? 0u : (uint)(t_ * ss + s))];
            }
            t = int4(w & 255u, (w >> 8) & 255u, (w >> 16) & 255u, probe == 3u || probe == 2u ? 31u : w >> 24);
            if (probe == 2u) {
                t.xyz = channel5(31);
            }
        } else {
            const uint tx = i.entry.z != 0u ? texel(i.entry.x, i.entry.y, (int)floor(st.x), (int)floor(st.y)) : 0x1f7fffu;
            t = int4(channel5((int)(tx & 31u)), channel5((int)((tx >> 5) & 31u)), channel5((int)((tx >> 10) & 31u)),
                     (int)((tx >> 16) & 31u));
        }
#else
        // hd_texel's nearest texel
        const float ss = i.size.x, ts = i.size.y;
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
        const int3 c = (t.xyz * int3(rv, gv, bv) + t.xyz + int3(rv, gv, bv)) >> shift; /* (t+1)(v+1)-1 = tv+t+v */
        const int ea = expand_alpha(t.w);
        const int a = ((ea * av6 + ea + av6) >> 6) >> 1; /* (ea+1)(av6+1)-1 = ea*av6+ea+av6 */
        const bool opaque = a == 31;
        const float3 rgb = (float3)c / (float)cmax;
        const float s = opaque || (disp3dcnt & 8u) == 0u ? 1.0f : (float)(a + 1) / 32.0f;
#endif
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
