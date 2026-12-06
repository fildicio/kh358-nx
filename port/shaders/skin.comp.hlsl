// The GPU skinning kernel (docs/RENDERING.md "GPU skinning", roadmap job 2). One thread skins one neutral
// vertex: up to four palette matrices blended by weight, projected to clip space, lit as the DS lights it --
// exactly `skin_vertices` (port/runtime/mods/models.cpp), which stays on the CPU as the reference this kernel is
// checked against (`gpu_skinning = validate`) and as the fallback (shadows, clip volumes, [graphics] gpu3d off).
//
// This is the kernel-first increment: the math, faithful line-for-line to `skin_vertices`, before the fragile
// sort/interp/shadow pipeline is rewired (job 3). Matrices are read as 16 floats and indexed exactly as the C's
// `point`/`vec` (column-major, translation in [12..14]) so there is no row/column-major drift -- the classic
// GPU-skinning bug. `gpu_skinning` (settings.ini, default off) gates the whole thing until it is proven on
// hardware.
//
// NO LOCAL COPIES OF THE BUFFERS: the palette, the lights and the shininess table are read straight from the
// storage buffers at each use. A value copy of the old Params struct (with its 128-byte shininess table) cost
// 84 KB of scratch a warp and 1.35 ms of GPU time a frame on hardware; only scalars and short vectors live in
// registers now. The math is unchanged.
//
// Data contract (mirrors skin_vertices' inputs), all raw `ByteAddressBuffer` bytes at fixed offsets -- the
// one layout the HLSL -> SPIR-V -> spirv-cross GLSL -> uam chain carries unchanged (an HLSL
// StructuredBuffer/cbuffer with nested fixed arrays cannot be expressed in GLSL std430/std140). The C side
// packs the same bytes (`pack_params` in port/host/switch/skin_deko3d.c, static_assert'ed):
//
//   neutral    NeutralVertex[?]  68 B each (assets/include/khdays/assets/mesh.h, as laid out in C):
//                                position 0 (3f), texcoord 12 (2f), color 20 (4 u8), normal 24 (3f),
//                                joints 36 (4 u32), weights 52 (4f)
//   palette    float[?]          the pose's skin matrices, 16 floats each, joint j at byte j*64
//   params     one Params        byte 0: unskinned 0 (16f), proj 64 (16f), attr 128 (u32),
//                                color 132 (3i), diffuse 144 (3i), ambient 156 (3i), specular 168 (3i),
//                                emission 180 (3i), light_vec 192 (12i), half_vec 240 (12i),
//                                light_color 288 (12i), shininess 336 (128 u8), shininess_on 464 (u32),
//                                side 468 (2f), offset 476 (2f), tex_w 484 (f), tex_h 488 (f),
//                                lit 492 (u32), cull 496 (u32), sky 500 (u32), vertex_alpha_blended 504 (u32),
//                                unlit_rgb 508 (3f), vertex_count 520 (u32), joint_count 524 (u32)
//   out_clip   ClipVertex[?]     40 B each: x 0, y 4, z 8, w 12 (clip), r 16, g 20, b 24 (6-bit light),
//                                s 28, t 32 (16ths of a texel), a 36 (alpha 0..1)
//   out_past   uint[?]           past_sides() bits, one per vertex (0 when `cull` is off)
//
// Verified offline: glslang compiles it clean and spirv-val passes it as valid SPIR-V for the Switch's
// Vulkan 1.1 target -- the math is well-formed. Build: port/tools/build_shaders.py (dxc) or, where dxc is
// absent, glslangValidator -DSTAGE_CS -S comp -e cs_main --target-env vulkan1.1; then
// scripts/gen-switch-compute.py skin makes port/switch/shaders/skin.comp.glsl for uam. The C++ dispatch,
// buffer upload and the `gpu_skinning=validate` readback/diff against `skin_vertices` are the next increment.

#if defined(STAGE_CS)

// ---- raw buffers ----

// Bindings pinned with [[vk::binding]] (not register numbers): glslang numbers UAVs itself while dxc uses
// the register, and the C side binds these five storage buffers at slots 0..4 (skin_deko3d.c).
ByteAddressBuffer neutral : register(t0, space0);      // NeutralVertex[], 68 B each
ByteAddressBuffer palette : register(t1, space0);      // Mat[joint], 16 floats each at joint*64
ByteAddressBuffer params : register(t2, space0);       // one Params at byte 0
[[vk::binding(3, 1)]] RWByteAddressBuffer out_clip : register(u3, space1);   // ClipVertex[], 40 B each
[[vk::binding(4, 1)]] RWByteAddressBuffer out_past : register(u4, space1);   // uint[], one per vertex

// ---- byte offsets: the layout's single source of truth (the C side static_asserts these) ----

static const uint NEUTRAL_SIZE = 68;
static const uint OFF_N_POSITION = 0, OFF_N_TEXCOORD = 12, OFF_N_COLOR = 20, OFF_N_NORMAL = 24,
                  OFF_N_JOINTS = 36, OFF_N_WEIGHTS = 52;
static const uint CLIP_SIZE = 40;
static const uint OFF_P_UNSKINNED = 0, OFF_P_PROJ = 64, OFF_P_ATTR = 128, OFF_P_COLOR = 132,
                  OFF_P_DIFFUSE = 144, OFF_P_AMBIENT = 156, OFF_P_SPECULAR = 168, OFF_P_EMISSION = 180,
                  OFF_P_LIGHT_VEC = 192, OFF_P_HALF_VEC = 240, OFF_P_LIGHT_COLOR = 288,
                  OFF_P_SHININESS = 336, OFF_P_SHININESS_ON = 464, OFF_P_SIDE = 468, OFF_P_OFFSET = 476,
                  OFF_P_TEX_W = 484, OFF_P_TEX_H = 488, OFF_P_LIT = 492, OFF_P_CULL = 496, OFF_P_SKY = 500,
                  OFF_P_VERTEX_ALPHA_BLENDED = 504, OFF_P_UNLIT_RGB = 508, OFF_P_VERTEX_COUNT = 520,
                  OFF_P_JOINT_COUNT = 524;

// ---- input/output layouts (value copies of the raw bytes: vectors and scalars only, registers) ----

// NeutralVertex (assets/include/khdays/assets/mesh.h).
struct NeutralVertex {
    float3 position;
    float2 texcoord;
    float4 color;      // 0..255 per channel (the CPU's uint8s)
    float3 normal;
    uint4 joints;      // up to four palette indices
    float4 weights;    // up to four weights (a DS vertex: joints[0], weight 1)
};

// KhdaysG3dClipVertex (port/gfx/g3d.h): the kernel's output.
struct ClipVertex {
    float x, y, z, w;
    float r, g, b;   // 6-bit light * colour/255
    float s, t;      // texels, 4 fractional bits
    float a;         // alpha 0..1
};

// The per-mesh constants, scalars only (registers -- the arrays they replace were the scratch spill).
struct Const {
    float2 side;               // side_x, side_y (the clip factor)
    float2 offset;             // texture offset
    float tex_w, tex_h;
    uint lit;                  // 1 when the mesh is lit
    uint cull;                 // 1 when clip_past is written
    uint sky;                  // 1 when the mesh is a sky (turned, not moved)
    uint vertex_alpha_blended; // VertexAlpha::blended -> a = colour.a/255, else 1
    float3 unlit_rgb;          // the colour when unlit
    uint joint_count;          // palette length; jt >= this falls back to `unskinned`
};

// ---- readers: the raw bytes -> the values above ----

float3 read_f3(uint base, uint off)
{
    return float3(asfloat(params.Load(base + off)), asfloat(params.Load(base + off + 4)),
                  asfloat(params.Load(base + off + 8)));
}

NeutralVertex read_neutral(uint i)
{
    const uint base = i * NEUTRAL_SIZE;
    NeutralVertex v;
    v.position = float3(asfloat(neutral.Load(base + OFF_N_POSITION)), asfloat(neutral.Load(base + OFF_N_POSITION + 4)),
                        asfloat(neutral.Load(base + OFF_N_POSITION + 8)));
    v.texcoord = float2(asfloat(neutral.Load(base + OFF_N_TEXCOORD)), asfloat(neutral.Load(base + OFF_N_TEXCOORD + 4)));
    v.color = float4((float)(neutral.Load(base + OFF_N_COLOR) & 0xffu), (float)((neutral.Load(base + OFF_N_COLOR) >> 8) & 0xffu),
                     (float)((neutral.Load(base + OFF_N_COLOR) >> 16) & 0xffu), (float)((neutral.Load(base + OFF_N_COLOR) >> 24) & 0xffu));
    v.normal = float3(asfloat(neutral.Load(base + OFF_N_NORMAL)), asfloat(neutral.Load(base + OFF_N_NORMAL + 4)),
                      asfloat(neutral.Load(base + OFF_N_NORMAL + 8)));
    v.joints = uint4(neutral.Load(base + OFF_N_JOINTS), neutral.Load(base + OFF_N_JOINTS + 4),
                     neutral.Load(base + OFF_N_JOINTS + 8), neutral.Load(base + OFF_N_JOINTS + 12));
    v.weights = float4(asfloat(neutral.Load(base + OFF_N_WEIGHTS)), asfloat(neutral.Load(base + OFF_N_WEIGHTS + 4)),
                       asfloat(neutral.Load(base + OFF_N_WEIGHTS + 8)), asfloat(neutral.Load(base + OFF_N_WEIGHTS + 12)));
    return v;
}

void write_clip(uint i, ClipVertex o)
{
    const uint base = i * CLIP_SIZE;
    out_clip.Store(base + 0, asuint(o.x));
    out_clip.Store(base + 4, asuint(o.y));
    out_clip.Store(base + 8, asuint(o.z));
    out_clip.Store(base + 12, asuint(o.w));
    out_clip.Store(base + 16, asuint(o.r));
    out_clip.Store(base + 20, asuint(o.g));
    out_clip.Store(base + 24, asuint(o.b));
    out_clip.Store(base + 28, asuint(o.s));
    out_clip.Store(base + 32, asuint(o.t));
    out_clip.Store(base + 36, asuint(o.a));
}

// ---- faithful ports of the CPU helpers (model_parts.h, models.cpp, g3d_geometry.c) ----

// One matrix component of the palette entry for joint `jt`, falling back to `unskinned` past the palette
// (skin_vertices: `jt < skin.size() ? skin[jt] : unskinned`, models.cpp:470). Straight buffer reads: `k` is
// a literal at every call.
float mat_at(uint jt, uint k, uint joint_count)
{
    return jt < joint_count ? asfloat(palette.Load(jt * 64u + k * 4u)) : asfloat(params.Load(OFF_P_UNSKINNED + k * 4u));
}

// point(m, p): the matrix transforms the point, translation included (model_parts.h:1136).
float3 skin_point(uint jt, float3 p, uint joint_count)
{
    return float3(mat_at(jt, 0, joint_count) * p.x + mat_at(jt, 4, joint_count) * p.y + mat_at(jt, 8, joint_count) * p.z + mat_at(jt, 12, joint_count),
                  mat_at(jt, 1, joint_count) * p.x + mat_at(jt, 5, joint_count) * p.y + mat_at(jt, 9, joint_count) * p.z + mat_at(jt, 13, joint_count),
                  mat_at(jt, 2, joint_count) * p.x + mat_at(jt, 6, joint_count) * p.y + mat_at(jt, 10, joint_count) * p.z + mat_at(jt, 14, joint_count));
}

// vec(m, v): the matrix turns the vector, no translation (model_parts.h:1142).
float3 skin_vec(uint jt, float3 v, uint joint_count)
{
    return float3(mat_at(jt, 0, joint_count) * v.x + mat_at(jt, 4, joint_count) * v.y + mat_at(jt, 8, joint_count) * v.z,
                  mat_at(jt, 1, joint_count) * v.x + mat_at(jt, 5, joint_count) * v.y + mat_at(jt, 9, joint_count) * v.z,
                  mat_at(jt, 2, joint_count) * v.x + mat_at(jt, 6, joint_count) * v.y + mat_at(jt, 10, joint_count) * v.z);
}

// past_sides(x, y, w, kx, ky): which clip sides the vertex lies past (models.cpp:212).
uint past_sides(float x, float y, float w, float kx, float ky)
{
    return (x > kx * w ? 1u : 0u) | (x < -kx * w ? 2u : 0u) | (y > ky * w ? 4u : 0u) | (y < -ky * w ? 8u : 0u);
}

// khdays_g3d_light(m, n, rgb): the DS's lighting of a unit normal (g3d_geometry.c:921), 6 bits a channel.
// The material and the lights are read straight from `params` at each use -- no local tables.
void g3d_light(float3 n, out float3 rgb)
{
    const uint attr = params.Load(OFF_P_ATTR);
    float3 color;
    if ((attr & 0xfu) == 0u) {
        rgb = float3((float)asint(params.Load(OFF_P_COLOR)), (float)asint(params.Load(OFF_P_COLOR + 4)),
                     (float)asint(params.Load(OFF_P_COLOR + 8))) * 63.0f / 31.0f;
        return;
    }
    color = float3((float)asint(params.Load(OFF_P_EMISSION)), (float)asint(params.Load(OFF_P_EMISSION + 4)),
                   (float)asint(params.Load(OFF_P_EMISSION + 8)));
    for (int i = 0; i < 4; ++i) {
        if ((attr & (1u << i)) == 0u)
            continue;
        float diffuse = -((float)asint(params.Load(OFF_P_LIGHT_VEC + (uint)(i * 3 + 0) * 4)) * n.x +
                          (float)asint(params.Load(OFF_P_LIGHT_VEC + (uint)(i * 3 + 1) * 4)) * n.y +
                          (float)asint(params.Load(OFF_P_LIGHT_VEC + (uint)(i * 3 + 2) * 4)) * n.z) / 4096.0f;
        if (diffuse < 0.0f)
            diffuse = 0.0f;
        float shine = -((float)asint(params.Load(OFF_P_HALF_VEC + (uint)(i * 3 + 0) * 4)) * n.x +
                        (float)asint(params.Load(OFF_P_HALF_VEC + (uint)(i * 3 + 1) * 4)) * n.y +
                        (float)asint(params.Load(OFF_P_HALF_VEC + (uint)(i * 3 + 2) * 4)) * n.z) / 4096.0f;
        if (shine < 0.0f)
            shine = 0.0f;
        shine *= shine;
        if (shine > 1.0f)
            shine = 1.0f;
        if (params.Load(OFF_P_SHININESS_ON) != 0u) {
            const int k = (int)(shine * 4096.0f) >> 5;
            const int ki = k > 127 ? 127 : k;
            // the table is 128 bytes: one byte of the dword at ki >> 2 (byte loads read whole dwords)
            const uint word = params.Load(OFF_P_SHININESS + ((uint)ki >> 2) * 4u);
            shine = (float)((word >> (((uint)ki & 3u) * 8u)) & 0xffu) / 256.0f;
        }
        for (int c = 0; c < 3; ++c) {
            const float lc = (float)asint(params.Load(OFF_P_LIGHT_COLOR + (uint)(i * 3 + c) * 4));
            color[c] += ((float)asint(params.Load(OFF_P_SPECULAR + (uint)c * 4)) * shine +
                         (float)asint(params.Load(OFF_P_DIFFUSE + (uint)c * 4)) * diffuse +
                         (float)asint(params.Load(OFF_P_AMBIENT + (uint)c * 4))) * lc / 32.0f;
        }
    }
    rgb = min(color, 31.0f) * 63.0f / 31.0f; // the CPU clamps only the upper bound (g3d_geometry.c:967)
}

// ---- the kernel: one vertex, exactly skin_vertices' loop body (models.cpp:457-517) ----

void skin_vertex(NeutralVertex v, Const c, out ClipVertex o, out uint clip_past_out)
{
    float3 p = float3(0, 0, 0), nrm = float3(0, 0, 0);
    float total = 0.0f;

    // blend up to four palette matrices, skipping zero weights (models.cpp:464-480)
    for (int w = 0; w < 4; ++w) {
        float weight = v.weights[w];
        if (weight <= 0.0f)
            continue;
        uint jt = v.joints[w];
        // a sky stays around the camera: turned with the room, not moved (models.cpp:472)
        float3 q = c.sky != 0 ? skin_vec(jt, v.position, c.joint_count) : skin_point(jt, v.position, c.joint_count);
        p += weight * q;
        if (c.lit != 0) {
            float3 n = skin_vec(jt, v.normal, c.joint_count);
            nrm += weight * n;
        }
        total += weight;
    }

    if (total <= 0.0f) {
        uint none = c.joint_count; // >= joint_count -> mat_at falls back to `unskinned`
        p = c.sky != 0 ? skin_vec(none, v.position, c.joint_count) : skin_point(none, v.position, c.joint_count);
        if (c.lit != 0)
            nrm = skin_vec(none, v.normal, c.joint_count);
    } else if (abs(total - 1.0f) > 1e-4f) {
        p /= total;
    }

    // project to clip space (models.cpp:489-492), Mat proj column-major, read at each use
    o.x = asfloat(params.Load(OFF_P_PROJ + 0)) * p.x + asfloat(params.Load(OFF_P_PROJ + 16)) * p.y + asfloat(params.Load(OFF_P_PROJ + 32)) * p.z + asfloat(params.Load(OFF_P_PROJ + 48));
    o.y = asfloat(params.Load(OFF_P_PROJ + 4)) * p.x + asfloat(params.Load(OFF_P_PROJ + 20)) * p.y + asfloat(params.Load(OFF_P_PROJ + 36)) * p.z + asfloat(params.Load(OFF_P_PROJ + 52));
    o.z = asfloat(params.Load(OFF_P_PROJ + 8)) * p.x + asfloat(params.Load(OFF_P_PROJ + 24)) * p.y + asfloat(params.Load(OFF_P_PROJ + 40)) * p.z + asfloat(params.Load(OFF_P_PROJ + 56));
    o.w = asfloat(params.Load(OFF_P_PROJ + 12)) * p.x + asfloat(params.Load(OFF_P_PROJ + 28)) * p.y + asfloat(params.Load(OFF_P_PROJ + 44)) * p.z + asfloat(params.Load(OFF_P_PROJ + 60));

    clip_past_out = c.cull != 0 ? past_sides(o.x, o.y, o.w, c.side.x, c.side.y) : 0u;

    // light (models.cpp:496-506)
    float3 rgb = c.unlit_rgb;
    if (c.lit != 0) {
        float ln = length(nrm);
        if (ln > 1e-6f) {
            float3 unit = nrm / ln;
            g3d_light(unit, rgb);
        } else {
            g3d_light(float3(0, 0, 0), rgb);
        }
    }
    o.r = rgb.x * v.color.x / 255.0f;
    o.g = rgb.y * v.color.y / 255.0f;
    o.b = rgb.z * v.color.z / 255.0f;

    // texture coordinates (models.cpp:507-508)
    o.s = (v.texcoord.x + c.offset.x) / c.tex_w * 1024.0f * 16.0f;
    o.t = (v.texcoord.y + c.offset.y) / c.tex_h * 1024.0f * 16.0f;

    // alpha (models.cpp:509)
    o.a = c.vertex_alpha_blended != 0 ? v.color.w / 255.0f : 1.0f;
}

[numthreads(64, 1, 1)]
void cs_main(uint3 tid : SV_DispatchThreadID)
{
    const uint i = tid.x;

    // the one Params at byte 0: scalars into registers, the rest read at its uses above
    Const c;
    c.side = float2(asfloat(params.Load(OFF_P_SIDE)), asfloat(params.Load(OFF_P_SIDE + 4)));
    c.offset = float2(asfloat(params.Load(OFF_P_OFFSET)), asfloat(params.Load(OFF_P_OFFSET + 4)));
    c.tex_w = asfloat(params.Load(OFF_P_TEX_W));
    c.tex_h = asfloat(params.Load(OFF_P_TEX_H));
    c.lit = params.Load(OFF_P_LIT);
    c.cull = params.Load(OFF_P_CULL);
    c.sky = params.Load(OFF_P_SKY);
    c.vertex_alpha_blended = params.Load(OFF_P_VERTEX_ALPHA_BLENDED);
    c.unlit_rgb = read_f3(0, OFF_P_UNLIT_RGB);
    c.joint_count = params.Load(OFF_P_JOINT_COUNT);
    if (i >= params.Load(OFF_P_VERTEX_COUNT))
        return;

    ClipVertex o;
    uint cp;
    skin_vertex(read_neutral(i), c, o, cp);
    write_clip(i, o);
    out_past.Store(i * 4, cp);
}

#endif // STAGE_CS
