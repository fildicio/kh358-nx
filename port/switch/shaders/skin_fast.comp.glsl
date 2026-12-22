// skin_fast (skin_deko3d.c): skin_lean.comp's kernel with a corner's place found by one matrix. skin_lean reads, for
// every corner, its joints and weights, the joint's matrix and then the projection -- also for a room's walls, which
// hang on one joint each and never move. Here the CPU sends each request's joints already multiplied by the
// projection (skin_clip.h: once a pose, not once a corner), and a mesh hanging whole on one joint names that one
// matrix: a corner reads its position and nothing more. A triangle not drawn writes its place alone (its colours and
// texture coordinates are never read: it covers no pixel). The rest -- the rule, the view's sides, the lighting,
// room_static's kept light -- is skin_lean's, word for word. tools/tests/skin_fast_test.sh holds the two together.
// uam divides integers inexactly: every integer division here is a shift (powers of two only).
#version 460
layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;

layout(binding = 0, std430) readonly buffer neutral
{
    uint _data[];
} neutral_1;

layout(binding = 1, std430) readonly buffer stage
{
    uint _data[];
} stage_1;

layout(binding = 2, std430) buffer out_rows
{
    uint _data[];
} out_rows_1;

// room_static (skin_deko3d.c): a room piece's kept colour, texture coordinate and alpha a vertex (24 bytes)
layout(binding = 4, std430) buffer lit_cache
{
    uint _data[];
} lit_1;

layout(binding = 3, std430) buffer out_cull
{
    uint _data[];
} out_cull_1;

// byte offsets (skin.comp.hlsl's)
const uint NEUTRAL_SIZE = 68u;
const uint OFF_N_POSITION = 0u, OFF_N_TEXCOORD = 12u, OFF_N_COLOR = 20u, OFF_N_NORMAL = 24u, OFF_N_JOINTS = 36u,
           OFF_N_WEIGHTS = 52u;
const uint CLIP_SIZE = 40u;
const uint OFF_P_UNSKINNED = 0u, OFF_P_ATTR = 128u, OFF_P_COLOR = 132u, OFF_P_DIFFUSE = 144u,
           OFF_P_AMBIENT = 156u, OFF_P_SPECULAR = 168u, OFF_P_EMISSION = 180u, OFF_P_LIGHT_VEC = 192u,
           OFF_P_HALF_VEC = 240u, OFF_P_LIGHT_COLOR = 288u, OFF_P_SHININESS = 336u, OFF_P_SHININESS_ON = 464u,
           OFF_P_SIDE = 468u, OFF_P_OFFSET = 476u, OFF_P_TEX_W = 484u, OFF_P_TEX_H = 488u, OFF_P_LIT = 492u, OFF_P_SKY = 500u,
           OFF_P_VERTEX_ALPHA_BLENDED = 504u, OFF_P_UNLIT_RGB = 508u, OFF_P_VIEWPORT = 528u,
           OFF_P_DRAW_ATTR = 544u, OFF_P_LIT_MODE = 552u, OFF_P_LIT_AT = 556u;
// the stage's copy only (skin_lean reads neither): the request's joints times the projection, then `unskinned` times
// it; and a one-joint mesh's own of those (0: its vertices name their joints)
const uint OFF_P_CLIP_PALETTE = 496u, OFF_P_CLIP_ONE = 520u;
const uint LIT_NORMAL = 0u, LIT_FILL = 1u, LIT_USE = 2u, LIT_VERTEX = 24u;
const uint TABLE_AT = 0u, TABLE_ENTRY = 32u, TABLE_FIRST = 32u;
const uint E_NEUTRAL = 0u, E_INDICES = 4u, E_PALETTE = 8u, E_PARAMS = 12u, E_OUT_ROWS = 16u, E_OUT_CULL = 20u,
           E_TRIANGLES = 24u, E_JOINTS = 28u;
const float MOD_FAR = 0.9999;

uint st(uint at)
{
    return stage_1._data[at >> 2u];
}

float stf(uint at)
{
    return uintBitsToFloat(stage_1._data[at >> 2u]);
}

float sti(uint at)
{
    return float(int(stage_1._data[at >> 2u]));
}

uint nt(uint at)
{
    return neutral_1._data[at >> 2u];
}

float ntf(uint at)
{
    return uintBitsToFloat(neutral_1._data[at >> 2u]);
}

// the palette's joint jt (or `unskinned` past joint_count), word k: skin.comp.hlsl's mat_at
uint mat_base(uint jt, uint palette_at, uint params_at, uint joint_count)
{
    return jt < joint_count ? palette_at + jt * 64u : params_at + OFF_P_UNSKINNED;
}

vec3 skin_point(uint m, vec3 p)
{
    return vec3(stf(m + 0u) * p.x + stf(m + 16u) * p.y + stf(m + 32u) * p.z + stf(m + 48u),
                stf(m + 4u) * p.x + stf(m + 20u) * p.y + stf(m + 36u) * p.z + stf(m + 52u),
                stf(m + 8u) * p.x + stf(m + 24u) * p.y + stf(m + 40u) * p.z + stf(m + 56u));
}

vec3 skin_vec(uint m, vec3 v)
{
    return vec3(stf(m + 0u) * v.x + stf(m + 16u) * v.y + stf(m + 32u) * v.z,
                stf(m + 4u) * v.x + stf(m + 20u) * v.y + stf(m + 36u) * v.z,
                stf(m + 8u) * v.x + stf(m + 24u) * v.y + stf(m + 40u) * v.z);
}

// a point through one joint's clip matrix. fma: the same bits wherever it is inlined, so two meshes sharing a joint
// and a corner (a floor and what lies on it) meet exactly
vec4 clip_point(uint m, vec3 p)
{
    return vec4(fma(stf(m + 0u), p.x, fma(stf(m + 16u), p.y, fma(stf(m + 32u), p.z, stf(m + 48u)))),
                fma(stf(m + 4u), p.x, fma(stf(m + 20u), p.y, fma(stf(m + 36u), p.z, stf(m + 52u)))),
                fma(stf(m + 8u), p.x, fma(stf(m + 24u), p.y, fma(stf(m + 40u), p.z, stf(m + 56u)))),
                fma(stf(m + 12u), p.x, fma(stf(m + 28u), p.y, fma(stf(m + 44u), p.z, stf(m + 60u)))));
}

vec3 corner_point(uint base)
{
    return vec3(ntf(base + OFF_N_POSITION), ntf(base + OFF_N_POSITION + 4u), ntf(base + OFF_N_POSITION + 8u));
}

// a corner blended from its own joints
vec4 blend_point(uint base, uint clip_palette, uint joint_count)
{
    vec3 position = corner_point(base);
    vec4 c = vec4(0.0);
    float total = 0.0;
    for (uint w = 0u; w < 4u; ++w)
    {
        float weight = ntf(base + OFF_N_WEIGHTS + w * 4u);
        if (weight <= 0.0)
        {
            continue;
        }
        c += weight * clip_point(clip_palette + min(nt(base + OFF_N_JOINTS + w * 4u), joint_count) * 64u, position);
        total += weight;
    }
    if (total <= 0.0)
    {
        c = clip_point(clip_palette + joint_count * 64u, position);
    }
    else if (total != 1.0)
    {
        c /= total;
    }
    return c;
}

// skin_vertex's normal half: the blended normal (no division by the total, as skin_vertex)
vec3 skin_normal(uint base, uint palette_at, uint params_at, uint joint_count)
{
    vec3 normal = vec3(ntf(base + OFF_N_NORMAL), ntf(base + OFF_N_NORMAL + 4u), ntf(base + OFF_N_NORMAL + 8u));
    vec3 nrm = vec3(0.0);
    float total = 0.0;
    for (uint w = 0u; w < 4u; ++w)
    {
        float weight = ntf(base + OFF_N_WEIGHTS + w * 4u);
        if (weight <= 0.0)
        {
            continue;
        }
        uint m = mat_base(nt(base + OFF_N_JOINTS + w * 4u), palette_at, params_at, joint_count);
        nrm += weight * skin_vec(m, normal);
        total += weight;
    }
    if (total <= 0.0)
    {
        nrm = skin_vec(params_at + OFF_P_UNSKINNED, normal);
    }
    return nrm;
}

// skin.comp.hlsl's g3d_light. Its divisions by 31 and 255 are multiplies by the rounded reciprocals, as DXC
// made them in the generated skin.comp.glsl: a true division can differ by an ulp, and the lit rows should be
// the same bits whichever kernel ran
vec3 g3d_light(vec3 n, uint pa)
{
    uint attr = st(pa + OFF_P_ATTR);
    if ((attr & 0xfu) == 0u)
    {
        return vec3(sti(pa + OFF_P_COLOR), sti(pa + OFF_P_COLOR + 4u), sti(pa + OFF_P_COLOR + 8u)) * 63.0 * vec3(0.0322580635547637939453125);
    }
    vec3 color = vec3(sti(pa + OFF_P_EMISSION), sti(pa + OFF_P_EMISSION + 4u), sti(pa + OFF_P_EMISSION + 8u));
    for (uint i = 0u; i < 4u; ++i)
    {
        if ((attr & (1u << i)) == 0u)
        {
            continue;
        }
        uint lv = pa + OFF_P_LIGHT_VEC + i * 12u, hv = pa + OFF_P_HALF_VEC + i * 12u;
        float diffuse = -(sti(lv) * n.x + sti(lv + 4u) * n.y + sti(lv + 8u) * n.z) / 4096.0;
        if (diffuse < 0.0)
        {
            diffuse = 0.0;
        }
        float shine = -(sti(hv) * n.x + sti(hv + 4u) * n.y + sti(hv + 8u) * n.z) / 4096.0;
        if (shine < 0.0)
        {
            shine = 0.0;
        }
        shine *= shine;
        if (shine > 1.0)
        {
            shine = 1.0;
        }
        if (st(pa + OFF_P_SHININESS_ON) != 0u)
        {
            int k = int(shine * 4096.0) >> 5;
            int ki = k > 127 ? 127 : k;
            uint word = st(pa + OFF_P_SHININESS + (uint(ki) >> 2u) * 4u);
            shine = float((word >> ((uint(ki) & 3u) * 8u)) & 0xffu) / 256.0;
        }
        for (uint cc = 0u; cc < 3u; ++cc)
        {
            float lc = sti(pa + OFF_P_LIGHT_COLOR + (i * 3u + cc) * 4u);
            color[cc] += (sti(pa + OFF_P_SPECULAR + cc * 4u) * shine + sti(pa + OFF_P_DIFFUSE + cc * 4u) * diffuse +
                          sti(pa + OFF_P_AMBIENT + cc * 4u)) *
                         lc / 32.0;
        }
    }
    return min(color, vec3(31.0)) * 63.0 * vec3(0.0322580635547637939453125);
}

// place_row's x, y, z, w (finish_mod_polygon's viewport and depth clamp)
vec4 place(vec4 v, vec4 viewport)
{
    float w = v.w != 0.0 ? v.w : 1.0 / 4096.0;
    // near_clip: a corner behind the camera (w < 0) keeps its own z -- the hardware clips the triangle at the
    // near plane from z, w as the clip space has them (native3d*.vert's depth)
    float z = v.w > 0.0 && v.z > v.w * MOD_FAR ? v.w * MOD_FAR : v.z;
    return vec4((v.x + w) * viewport.z / (2.0 * w) + viewport.x,
                192.0 - ((v.y + w) * viewport.w / (2.0 * w) + viewport.y), z / w, w * 4096.0);
}

void write_place(uint at, vec4 xyzw)
{
    uint i = at >> 2u;
    out_rows_1._data[i + 0u] = floatBitsToUint(xyzw.x);
    out_rows_1._data[i + 1u] = floatBitsToUint(xyzw.y);
    out_rows_1._data[i + 2u] = floatBitsToUint(xyzw.z);
    out_rows_1._data[i + 3u] = floatBitsToUint(xyzw.w);
}

void write_light(uint at, vec3 rgb, vec2 st_, float a)
{
    uint i = at >> 2u;
    out_rows_1._data[i + 4u] = floatBitsToUint(rgb.x);
    out_rows_1._data[i + 5u] = floatBitsToUint(rgb.y);
    out_rows_1._data[i + 6u] = floatBitsToUint(rgb.z);
    out_rows_1._data[i + 7u] = floatBitsToUint(st_.x);
    out_rows_1._data[i + 8u] = floatBitsToUint(st_.y);
    out_rows_1._data[i + 9u] = floatBitsToUint(a);
}

// a kept corner's six words into a row, as they are
void copy_light(uint row, uint kept)
{
    uint i = (row >> 2u) + 4u, k = kept >> 2u;
    out_rows_1._data[i + 0u] = lit_1._data[k + 0u];
    out_rows_1._data[i + 1u] = lit_1._data[k + 1u];
    out_rows_1._data[i + 2u] = lit_1._data[k + 2u];
    out_rows_1._data[i + 3u] = lit_1._data[k + 3u];
    out_rows_1._data[i + 4u] = lit_1._data[k + 4u];
    out_rows_1._data[i + 5u] = lit_1._data[k + 5u];
}

// one corner's lit colour, texture coordinate and alpha: main's loop as it was (room_static's fill keeps them)
void corner_light(uint b, uint palette_at, uint pa, uint joint_count, out vec3 rgb_out, out vec2 st_, out float a)
{
    uint lit = st(pa + OFF_P_LIT);
    vec3 rgb = vec3(stf(pa + OFF_P_UNLIT_RGB), stf(pa + OFF_P_UNLIT_RGB + 4u), stf(pa + OFF_P_UNLIT_RGB + 8u));
    vec2 offset = vec2(stf(pa + OFF_P_OFFSET), stf(pa + OFF_P_OFFSET + 4u));
    float tex_w = stf(pa + OFF_P_TEX_W), tex_h = stf(pa + OFF_P_TEX_H);
    uint alpha_blended = st(pa + OFF_P_VERTEX_ALPHA_BLENDED);
    if (lit != 0u)
    {
        vec3 nrm = skin_normal(b, palette_at, pa, joint_count);
        float ln = length(nrm);
        rgb = g3d_light(ln > 1e-6 ? nrm / ln : vec3(0.0), pa);
    }
    uint color = nt(b + OFF_N_COLOR);
    rgb_out = vec3(rgb.x * float(color & 0xffu) * 0.0039215688593685626983642578125,
                   rgb.y * float((color >> 8u) & 0xffu) * 0.0039215688593685626983642578125,
                   rgb.z * float((color >> 16u) & 0xffu) * 0.0039215688593685626983642578125);
    st_ = vec2((ntf(b + OFF_N_TEXCOORD) + offset.x) / tex_w * 1024.0 * 16.0,
               (ntf(b + OFF_N_TEXCOORD + 4u) + offset.y) / tex_h * 1024.0 * 16.0);
    a = alpha_blended != 0u ? float(color >> 24u) * 0.0039215688593685626983642578125 : 1.0;
}

void keep_light(uint at, vec3 rgb_out, vec2 st_, float a)
{
    uint i = at >> 2u;
    lit_1._data[i + 0u] = floatBitsToUint(rgb_out.x);
    lit_1._data[i + 1u] = floatBitsToUint(rgb_out.y);
    lit_1._data[i + 2u] = floatBitsToUint(rgb_out.z);
    lit_1._data[i + 3u] = floatBitsToUint(st_.x);
    lit_1._data[i + 4u] = floatBitsToUint(st_.y);
    lit_1._data[i + 5u] = floatBitsToUint(a);
}

void main()
{
    // skin_flat (skin_deko3d.c): a 1-D grid, each group's request and first triangle from the stage's map (header
    // words 4: its byte, 8: its groups); 0 at word 4: the old grid, x the triangle and y the request
    uint flat_at = st(TABLE_AT + 4u);
    uint req, tri;
    if (flat_at != 0u)
    {
        uint g = gl_WorkGroupID.x;
        if (g >= st(TABLE_AT + 8u))
        {
            return;
        }
        req = st(flat_at + g * 8u);
        tri = st(flat_at + g * 8u + 4u) + gl_LocalInvocationID.x;
    }
    else
    {
        req = gl_GlobalInvocationID.y;
        tri = gl_GlobalInvocationID.x;
    }
    uint entry = TABLE_FIRST + req * TABLE_ENTRY;
    if (req >= st(TABLE_AT))
    {
        return;
    }
    if (tri >= st(entry + E_TRIANGLES))
    {
        return;
    }
    uint pa = st(entry + E_PARAMS), palette_at = st(entry + E_PALETTE), joint_count = st(entry + E_JOINTS);
    uint draw_attr = st(pa + OFF_P_DRAW_ATTR);
    uint index_at = st(entry + E_INDICES) + tri * 12u;
    uint neutral_at = st(entry + E_NEUTRAL);
    uint i0 = nt(index_at), i1 = nt(index_at + 4u), i2 = nt(index_at + 8u);
    uint b0 = neutral_at + i0 * NEUTRAL_SIZE, b1 = neutral_at + i1 * NEUTRAL_SIZE, b2 = neutral_at + i2 * NEUTRAL_SIZE;
    uint one = st(pa + OFF_P_CLIP_ONE);
    vec4 v0, v1, v2;
    if (one != 0u)
    {
        v0 = clip_point(one, corner_point(b0));
        v1 = clip_point(one, corner_point(b1));
        v2 = clip_point(one, corner_point(b2));
    }
    else
    {
        uint clip_palette = st(pa + OFF_P_CLIP_PALETTE);
        v0 = blend_point(b0, clip_palette, joint_count);
        v1 = blend_point(b1, clip_palette, joint_count);
        v2 = blend_point(b2, clip_palette, joint_count);
    }
    // skin.comp.hlsl's backface_culled
    uint culled = 0u;
    if ((draw_attr & 0x100u) == 0u)
    {
        float det = v0.x * (v1.y * v2.w - v2.y * v1.w) - v1.x * (v0.y * v2.w - v2.y * v0.w) +
                    v2.x * (v0.y * v1.w - v1.y * v0.w);
        uint front = det > 0.0 ? 1u : 0u;
        culled = det != 0.0 && ((front != 0u && (draw_attr & 0x80u) == 0u) || (front == 0u && (draw_attr & 0x40u) == 0u))
                     ? 1u
                     : 0u;
    }
    out_cull_1._data[(st(entry + E_OUT_CULL) + tri * 4u) >> 2u] = culled;
    vec4 viewport = vec4(stf(pa + OFF_P_VIEWPORT), stf(pa + OFF_P_VIEWPORT + 4u), stf(pa + OFF_P_VIEWPORT + 8u),
                         stf(pa + OFF_P_VIEWPORT + 12u));
    uint rows_at = st(entry + E_OUT_ROWS) + tri * 120u;
    // wholly past one side of the drawn view, in front of the camera (skin_needed.h, as skin_lean)
    float kx = stf(pa + OFF_P_SIDE) * 0.5, ky = stf(pa + OFF_P_SIDE + 4u) * 0.5;
    bool ahead = kx > 0.0 && ky > 0.0 && v0.w > 0.0 && v1.w > 0.0 && v2.w > 0.0;
    bool outside = ahead && ((v0.x < -kx * v0.w && v1.x < -kx * v1.w && v2.x < -kx * v2.w) ||
                             (v0.x > kx * v0.w && v1.x > kx * v1.w && v2.x > kx * v2.w) ||
                             (v0.y < -ky * v0.w && v1.y < -ky * v1.w && v2.y < -ky * v2.w) ||
                             (v0.y > ky * v0.w && v1.y > ky * v1.w && v2.y > ky * v2.w));
    bool gone = culled != 0u || outside;
    uint lit_mode = st(pa + OFF_P_LIT_MODE), lit_at = st(pa + OFF_P_LIT_AT);
    if (gone)
    {
        write_place(rows_at, place(v0, viewport));
        write_place(rows_at + CLIP_SIZE, place(v0, viewport));
        write_place(rows_at + 2u * CLIP_SIZE, place(v0, viewport));
        if (lit_mode != LIT_FILL)
        {
            return;
        }
    }
    else
    {
        write_place(rows_at, place(v0, viewport));
        write_place(rows_at + CLIP_SIZE, place(v1, viewport));
        write_place(rows_at + 2u * CLIP_SIZE, place(v2, viewport));
    }
    if (lit_mode == LIT_USE)
    {
        // room_static: the corners kept by an earlier dispatch's fill
        copy_light(rows_at, lit_at + i0 * LIT_VERTEX);
        copy_light(rows_at + CLIP_SIZE, lit_at + i1 * LIT_VERTEX);
        copy_light(rows_at + 2u * CLIP_SIZE, lit_at + i2 * LIT_VERTEX);
        return;
    }
    for (uint k = 0u; k < 3u; ++k)
    {
        vec3 rgb_out;
        vec2 st_;
        float a;
        uint vertex = k == 0u ? i0 : k == 1u ? i1 : i2;
        corner_light(neutral_at + vertex * NEUTRAL_SIZE, palette_at, pa, joint_count, rgb_out, st_, a);
        if (lit_mode == LIT_FILL)
        {
            // every corner kept, this triangle drawn or not: a later reuse may draw it
            keep_light(lit_at + vertex * LIT_VERTEX, rgb_out, st_, a);
        }
        if (!gone)
        {
            write_light(rows_at + k * CLIP_SIZE, rgb_out, st_, a);
        }
    }
}
