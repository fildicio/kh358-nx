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
// Data contract (mirrors skin_vertices' inputs), all raw `ByteAddressBuffer` bytes at fixed offsets -- the
// one layout the HLSL -> SPIR-V -> spirv-cross GLSL -> uam chain carries unchanged (an HLSL
// StructuredBuffer/cbuffer with nested fixed arrays cannot be expressed in GLSL std430/std140). The C side
// packs the same bytes (`KhdaysSkinParams` in port/host/switch/skin_deko3d.c, static_assert'ed):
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

// ---- input layouts, mirroring the CPU structs (value copies made from the raw bytes) ----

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

// KhdaysG3dMaterial (port/gfx/g3d.h): 5 bits a channel. Scalar arrays (not int3) so nothing packs
// differently on the way through the bytes.
struct Material {
    uint attr;       // POLYGON_ATTR: bits 0-3 the lights it turns on
    int color[3];    // 5-bit vertex colour (used when it turns no light on)
    int diffuse[3], ambient[3], specular[3], emission[3]; // 5 bits each
};

// The lights now (g in g3d_geometry.c), flattened: light i, component c = light_vec[i*3 + c], etc.
struct Lights {
    int light_vec[12];
    int half_vec[12];
    int light_color[12];
    int shininess[128];
    int shininess_on;
};

// The per-mesh constants skin_vertices takes. Matrices are raw float[16] (column-major), not float4x4, to match
// the CPU's Mat byte for byte (no HLSL packing reinterpretation).
struct Params {
    float unskinned[16];
    float proj[16];
    Material material;
    Lights lights;
    float2 side;               // side_x, side_y (the clip factor)
    float2 offset;             // texture offset
    float tex_w, tex_h;
    uint lit;                  // 1 when the mesh is lit
    uint cull;                 // 1 when clip_past is written
    uint sky;                  // 1 when the mesh is a sky (turned, not moved)
    uint vertex_alpha_blended; // VertexAlpha::blended -> a = colour.a/255, else 1
    float3 unlit_rgb;          // the colour when unlit
    uint vertex_count;
    uint joint_count;          // palette length; jt >= this falls back to `unskinned`
};

// ---- readers: the raw bytes -> the value structs above ----

float3 read_f3(uint base, uint off)
{
    return float3(asfloat(params.Load(base + off)), asfloat(params.Load(base + off + 4)),
                  asfloat(params.Load(base + off + 8)));
}

Material read_material(uint base)
{
    Material m;
    m.attr = params.Load(base + OFF_P_ATTR);
    [unroll]
    for (int c = 0; c < 3; ++c) {
        m.color[c] = asint(params.Load(base + OFF_P_COLOR + c * 4));
        m.diffuse[c] = asint(params.Load(base + OFF_P_DIFFUSE + c * 4));
        m.ambient[c] = asint(params.Load(base + OFF_P_AMBIENT + c * 4));
        m.specular[c] = asint(params.Load(base + OFF_P_SPECULAR + c * 4));
        m.emission[c] = asint(params.Load(base + OFF_P_EMISSION + c * 4));
    }
    return m;
}

Lights read_lights(uint base)
{
    Lights g;
    [unroll]
    for (int i = 0; i < 12; ++i) {
        g.light_vec[i] = asint(params.Load(base + OFF_P_LIGHT_VEC + i * 4));
        g.half_vec[i] = asint(params.Load(base + OFF_P_HALF_VEC + i * 4));
        g.light_color[i] = asint(params.Load(base + OFF_P_LIGHT_COLOR + i * 4));
    }
    for (int i = 0; i < 32; ++i) { // 32 aligned dwords, not 128 byte loads: Load() reads a whole dword
        const uint word = params.Load(base + OFF_P_SHININESS + i * 4);
        g.shininess[i * 4 + 0] = (int)(word & 0xffu);
        g.shininess[i * 4 + 1] = (int)((word >> 8) & 0xffu);
        g.shininess[i * 4 + 2] = (int)((word >> 16) & 0xffu);
        g.shininess[i * 4 + 3] = (int)((word >> 24) & 0xffu);
    }
    g.shininess_on = asint(params.Load(base + OFF_P_SHININESS_ON));
    return g;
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
// (skin_vertices: `jt < skin.size() ? skin[jt] : unskinned`, models.cpp:470).
float mat_at(uint jt, int k, Params pr)
{
    return jt < (uint)pr.joint_count ? asfloat(palette.Load(jt * 64u + k * 4u)) : pr.unskinned[k];
}

// point(m, p): the matrix transforms the point, translation included (model_parts.h:1136).
float3 skin_point(uint jt, float3 p, Params pr)
{
    return float3(mat_at(jt, 0, pr) * p.x + mat_at(jt, 4, pr) * p.y + mat_at(jt, 8, pr) * p.z + mat_at(jt, 12, pr),
                  mat_at(jt, 1, pr) * p.x + mat_at(jt, 5, pr) * p.y + mat_at(jt, 9, pr) * p.z + mat_at(jt, 13, pr),
                  mat_at(jt, 2, pr) * p.x + mat_at(jt, 6, pr) * p.y + mat_at(jt, 10, pr) * p.z + mat_at(jt, 14, pr));
}

// vec(m, v): the matrix turns the vector, no translation (model_parts.h:1142).
float3 skin_vec(uint jt, float3 v, Params pr)
{
    return float3(mat_at(jt, 0, pr) * v.x + mat_at(jt, 4, pr) * v.y + mat_at(jt, 8, pr) * v.z,
                  mat_at(jt, 1, pr) * v.x + mat_at(jt, 5, pr) * v.y + mat_at(jt, 9, pr) * v.z,
                  mat_at(jt, 2, pr) * v.x + mat_at(jt, 6, pr) * v.y + mat_at(jt, 10, pr) * v.z);
}

// past_sides(x, y, w, kx, ky): which clip sides the vertex lies past (models.cpp:212).
uint past_sides(float x, float y, float w, float kx, float ky)
{
    return (x > kx * w ? 1u : 0u) | (x < -kx * w ? 2u : 0u) | (y > ky * w ? 4u : 0u) | (y < -ky * w ? 8u : 0u);
}

// khdays_g3d_light(m, n, rgb): the DS's lighting of a unit normal (g3d_geometry.c:921), 6 bits a channel.
void g3d_light(Material m, Lights g, float3 n, out float3 rgb)
{
    float3 color;
    if ((m.attr & 0xfu) == 0u) {
        rgb = float3(m.color[0], m.color[1], m.color[2]) * 63.0f / 31.0f;
        return;
    }
    color = float3(m.emission[0], m.emission[1], m.emission[2]);
    for (int i = 0; i < 4; ++i) {
        if ((m.attr & (1u << i)) == 0u)
            continue;
        float diffuse = -((float)g.light_vec[i * 3 + 0] * n.x + (float)g.light_vec[i * 3 + 1] * n.y + (float)g.light_vec[i * 3 + 2] * n.z) / 4096.0f;
        if (diffuse < 0.0f)
            diffuse = 0.0f;
        float shine = -((float)g.half_vec[i * 3 + 0] * n.x + (float)g.half_vec[i * 3 + 1] * n.y + (float)g.half_vec[i * 3 + 2] * n.z) / 4096.0f;
        if (shine < 0.0f)
            shine = 0.0f;
        shine *= shine;
        if (shine > 1.0f)
            shine = 1.0f;
        if (g.shininess_on != 0) {
            const int k = (int)(shine * 4096.0f) >> 5;
            shine = (float)g.shininess[k > 127 ? 127 : k] / 256.0f;
        }
        for (int c = 0; c < 3; ++c) {
            const float lc = (float)g.light_color[i * 3 + c];
            color[c] += ((float)m.specular[c] * shine + (float)m.diffuse[c] * diffuse + (float)m.ambient[c]) * lc / 32.0f;
        }
    }
    rgb = min(color, 31.0f) * 63.0f / 31.0f; // the CPU clamps only the upper bound (g3d_geometry.c:967)
}

// ---- the kernel: one vertex, exactly skin_vertices' loop body (models.cpp:457-517) ----

void skin_vertex(NeutralVertex v, Params pr, out ClipVertex o, out uint clip_past_out)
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
        float3 q = pr.sky != 0 ? skin_vec(jt, v.position, pr) : skin_point(jt, v.position, pr);
        p += weight * q;
        if (pr.lit != 0) {
            float3 n = skin_vec(jt, v.normal, pr);
            nrm += weight * n;
        }
        total += weight;
    }

    if (total <= 0.0f) {
        uint none = pr.joint_count; // >= joint_count -> mat_at falls back to `unskinned`
        p = pr.sky != 0 ? skin_vec(none, v.position, pr) : skin_point(none, v.position, pr);
        if (pr.lit != 0)
            nrm = skin_vec(none, v.normal, pr);
    } else if (abs(total - 1.0f) > 1e-4f) {
        p /= total;
    }

    // project to clip space (models.cpp:489-492), Mat proj column-major
    o.x = pr.proj[0] * p.x + pr.proj[4] * p.y + pr.proj[8] * p.z + pr.proj[12];
    o.y = pr.proj[1] * p.x + pr.proj[5] * p.y + pr.proj[9] * p.z + pr.proj[13];
    o.z = pr.proj[2] * p.x + pr.proj[6] * p.y + pr.proj[10] * p.z + pr.proj[14];
    o.w = pr.proj[3] * p.x + pr.proj[7] * p.y + pr.proj[11] * p.z + pr.proj[15];

    clip_past_out = pr.cull != 0 ? past_sides(o.x, o.y, o.w, pr.side.x, pr.side.y) : 0u;

    // light (models.cpp:496-506)
    float3 rgb = pr.unlit_rgb;
    if (pr.lit != 0) {
        float ln = length(nrm);
        if (ln > 1e-6f) {
            float3 unit = nrm / ln;
            g3d_light(pr.material, pr.lights, unit, rgb);
        } else {
            g3d_light(pr.material, pr.lights, float3(0, 0, 0), rgb);
        }
    }
    o.r = rgb.x * v.color.x / 255.0f;
    o.g = rgb.y * v.color.y / 255.0f;
    o.b = rgb.z * v.color.z / 255.0f;

    // texture coordinates (models.cpp:507-508)
    o.s = (v.texcoord.x + pr.offset.x) / pr.tex_w * 1024.0f * 16.0f;
    o.t = (v.texcoord.y + pr.offset.y) / pr.tex_h * 1024.0f * 16.0f;

    // alpha (models.cpp:509)
    o.a = pr.vertex_alpha_blended != 0 ? v.color.w / 255.0f : 1.0f;
}

[numthreads(64, 1, 1)]
void cs_main(uint3 tid : SV_DispatchThreadID)
{
    const uint i = tid.x;

    // the one Params at byte 0, read from the raw bytes
    Params pr;
    [unroll]
    for (int k = 0; k < 16; ++k) {
        pr.unskinned[k] = asfloat(params.Load(OFF_P_UNSKINNED + k * 4));
        pr.proj[k] = asfloat(params.Load(OFF_P_PROJ + k * 4));
    }
    pr.material = read_material(0);
    pr.lights = read_lights(0);
    pr.side = float2(asfloat(params.Load(OFF_P_SIDE)), asfloat(params.Load(OFF_P_SIDE + 4)));
    pr.offset = float2(asfloat(params.Load(OFF_P_OFFSET)), asfloat(params.Load(OFF_P_OFFSET + 4)));
    pr.tex_w = asfloat(params.Load(OFF_P_TEX_W));
    pr.tex_h = asfloat(params.Load(OFF_P_TEX_H));
    pr.lit = params.Load(OFF_P_LIT);
    pr.cull = params.Load(OFF_P_CULL);
    pr.sky = params.Load(OFF_P_SKY);
    pr.vertex_alpha_blended = params.Load(OFF_P_VERTEX_ALPHA_BLENDED);
    pr.unlit_rgb = read_f3(0, OFF_P_UNLIT_RGB);
    pr.vertex_count = params.Load(OFF_P_VERTEX_COUNT);
    pr.joint_count = params.Load(OFF_P_JOINT_COUNT);
    if (i >= pr.vertex_count)
        return;

    ClipVertex o;
    uint cp;
    skin_vertex(read_neutral(i), pr, o, cp);
    write_clip(i, o);
    out_past.Store(i * 4, cp);
}

#endif // STAGE_CS
