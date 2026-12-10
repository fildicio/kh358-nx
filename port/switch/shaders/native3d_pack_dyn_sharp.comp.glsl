// native3d_pack_dyn.comp.glsl with DYN_SHARP (dyn_res_fsr = sharp): a copy (uam takes no defines); edit both alike.
// dyn_res's pack (native3d_deko3d.c, dynres.h): native3d_pack.hlsl's sum for draws that covered only the targets'
// upper-left Params.dyn.zw pixels (the 3D shrunk, never under 2.5x the DS), grown back into raster3d's two
// full-size targets. Hand-written; native3d_pack.comp.glsl (generated) is untouched and runs whenever dyn_res is
// off or the draws covered the whole target. Each target pixel takes the nearest drawn pixel's alpha, flags,
// depth, polygon ID and fog (never mixed: finish3d and raster3d's resume read them as numbers) and, where the
// four drawn pixels around it were all drawn, their colours mixed (bilinear; DYN_EASU: FSR 1's EASU). The clear
// image never comes here (its picture's draws cover the target), so an empty pixel is the clear colour.
// The place sums are dynres.c's khdays_dynres_map, proved by tools/tests/dynres_test.c: float only (uam's
// integer division is an estimate).
#version 460
#define DYN_SHARP 1
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;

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
    vec4 dyn; // drawn pixels per target pixel across, down; the drawn width, height
} Params;

layout(binding = 0, rgba8) uniform readonly image2D colour;
layout(binding = 1, rgba8) uniform readonly image2D first;
layout(binding = 2, rgba8) uniform readonly image2D fog;
layout(binding = 3, rgba8) uniform readonly image2D opaque;
layout(binding = 4, rgba8) uniform readonly image2D flags;
layout(binding = 5, r32f) uniform readonly image2D depth24;
layout(binding = 6, r32ui) uniform writeonly uimage2D out_color;
layout(binding = 7, r32ui) uniform writeonly uimage2D out_attr;

ivec2 last_px;

// a drawn pixel's colour before the truncation (native3d_pack.hlsl's), w: whether it was drawn (alpha > 0)
vec4 drawn_at(ivec2 at)
{
    at = clamp(at, ivec2(0), last_px);
    vec4 c = imageLoad(colour, at);
    vec4 f = (Params.outputs & 1u) != 0u ? imageLoad(first, at) : vec4(0.0);
    float a = imageLoad(flags, at).w;
    return vec4(c.xyz + f.xyz * c.w, a > 0.5 / 31.0 ? 1.0 : 0.0);
}

int expand(uint v, bool fine)
{
    int c = int(v & 31u);
    return fine ? ((c << 3) | (c >> 2)) : (c != 0 ? c * 2 + 1 : 0);
}

#if defined(DYN_EASU)
float luma(vec3 c)
{
    return c.z * 0.5 + (c.x * 0.5 + c.y);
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

// present_easu.frag.glsl's EASU (AMD FidelityFX FSR 1, MIT licence) over the drawn colours; a tap not drawn takes
// the nearest core tap's colour, so the clear colour never bleeds into the 3D's edges
vec3 easu(ivec2 p, vec2 pp, vec4 f4, vec4 g4, vec4 j4, vec4 k4)
{
    vec3 f = f4.xyz, g = g4.xyz, j = j4.xyz, k = k4.xyz;
    vec4 t;
    t = drawn_at(p + ivec2(0, -1)); vec3 b = t.w > 0.0 ? t.xyz : f;
    t = drawn_at(p + ivec2(1, -1)); vec3 c = t.w > 0.0 ? t.xyz : g;
    t = drawn_at(p + ivec2(-1, 0)); vec3 e = t.w > 0.0 ? t.xyz : f;
    t = drawn_at(p + ivec2(2, 0)); vec3 h = t.w > 0.0 ? t.xyz : g;
    t = drawn_at(p + ivec2(-1, 1)); vec3 i = t.w > 0.0 ? t.xyz : j;
    t = drawn_at(p + ivec2(2, 1)); vec3 l = t.w > 0.0 ? t.xyz : k;
    t = drawn_at(p + ivec2(0, 2)); vec3 n = t.w > 0.0 ? t.xyz : j;
    t = drawn_at(p + ivec2(1, 2)); vec3 o = t.w > 0.0 ? t.xyz : k;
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
    return min(hi, max(lo, ac / aw));
}
#endif

#if defined(DYN_SHARP)
// dyn_res_fsr = sharp: the block's bilinear sharpened by a 5-tap contrast-adaptive unsharp (RCAS's idea) -- the
// four drawn corners are the taps (the pack has them already: no more image loads, no extra pass) toward their
// centroid, less of it where the block's contrast is high (no halos on hard edges), clamped to the corners' own
// range (bounded). dynres.c's khdays_dynres_sharp is the same sum, proved by tools/tests/dyn_res_sharp_test.c;
// the colours alone in half precision where uam allows.
vec3 sharp(vec4 f4, vec4 g4, vec4 j4, vec4 k4, vec2 t)
{
    mediump vec3 f = f4.xyz, g = g4.xyz, j = j4.xyz, k = k4.xyz;
    mediump vec3 e = mix(mix(f, g, t.x), mix(j, k, t.x), t.y);
    mediump vec3 s = (f + g + j + k) * 0.25;
    mediump vec3 lo = min(min(f, g), min(j, k)), hi = max(max(f, g), max(j, k));
    mediump vec3 gain = 0.75 / (1.0 + 2.0 * (hi - lo));
    return clamp(e + (e - s) * gain, lo, hi);
}
#endif

void main()
{
    uvec2 id = gl_GlobalInvocationID.xy;
    if (id.x >= Params.width || id.y >= Params.height) {
        return;
    }
    last_px = ivec2(Params.dyn.zw) - ivec2(1);
    // dynres.c's khdays_dynres_map: the target pixel's centre in drawn pixels
    vec2 u = (vec2(id) + vec2(0.5)) * Params.dyn.xy;
    ivec2 near = min(ivec2(floor(u)), last_px);
    vec2 fpos = u - vec2(0.5);
    vec2 i0 = floor(fpos);
    vec2 t = fpos - i0;
    ivec2 lo = ivec2(i0);

    vec4 fl = imageLoad(flags, near);
    vec4 ids = (Params.outputs & 4u) != 0u ? imageLoad(opaque, near)
                                           : vec4(float((Params.clear_color >> 24u) & 63u) / 255.0, 0.0, 0.0, 0.0);
    uint fogged = (Params.outputs & 2u) != 0u ? uint(roundEven(imageLoad(fog, near).x)) : 0u;
    uint depth = (Params.outputs & 8u) != 0u ? (uint(imageLoad(depth24, near).x) & 16777215u) : 16777215u;
    int a = int(roundEven(fl.w * 31.0));
    bool fine = Params.fine != 0u;
    float cmax = fine ? 255.0 : 63.0;
    ivec3 rgb;
    if (a == 0) {
        rgb = ivec3(expand(Params.clear_color, fine), expand(Params.clear_color >> 5u, fine),
                    expand(Params.clear_color >> 10u, fine));
    } else {
        vec4 f = drawn_at(lo), g = drawn_at(lo + ivec2(1, 0));
        vec4 j = drawn_at(lo + ivec2(0, 1)), k = drawn_at(lo + ivec2(1, 1));
        vec3 v;
        if (f.w > 0.0 && g.w > 0.0 && j.w > 0.0 && k.w > 0.0) {
#if defined(DYN_EASU)
            v = easu(lo, t, f, g, j, k);
#elif defined(DYN_SHARP)
            v = sharp(f, g, j, k, t);
#else
            v = mix(mix(f.xyz, g.xyz, t.x), mix(j.xyz, k.xyz, t.x), t.y);
#endif
        } else {
            v = drawn_at(near).xyz; // the 3D's edge against the clear colour: the nearest, unmixed
        }
        rgb = ivec3(clamp(floor(v * cmax + vec3(0.13)), vec3(0.0), vec3(cmax)));
    }
    imageStore(out_color, ivec2(id),
               uvec4(uint(rgb.x) | (uint(rgb.y) << 8u) | (uint(rgb.z) << 16u) | (uint(a) << 24u) |
                     (uint(roundEven(fl.y)) << 29u) | (uint(roundEven(fl.x)) << 31u)));
    imageStore(out_attr, ivec2(id),
               uvec4(depth | (uint(roundEven(ids.x * 255.0)) << 24u) | (uint(roundEven(ids.y)) << 30u) |
                     (fogged << 31u)));
}
