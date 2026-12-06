// The GPU skinning kernel (docs/RENDERING.md "GPU skinning", roadmap job 2). One thread skins one neutral
// vertex: up to four palette matrices blended by weight, projected to clip space, lit as the DS lights it --
// exactly `skin_vertices` (port/runtime/mods/models.cpp), which stays on the CPU as the reference this kernel is
// checked against (`hd_skin = validate`) and as the fallback (shadows, clip volumes, [graphics] gpu3d off).
//
// This is the kernel-first increment: the math, faithful line-for-line to `skin_vertices`, before the fragile
// sort/interp/shadow pipeline is rewired (job 3). Matrices are read as 16 floats and indexed exactly as the C's
// `point`/`vec` (column-major, translation in [12..14]) so there is no row/column-major drift -- the classic
// GPU-skinning bug. `hd_skin` gates the whole thing off until it is proven on hardware.
//
// Data contract (mirrors skin_vertices' inputs):
//   neutral   NeutralVertex[]  position, texcoord, colour, normal, joints[4], weights[4]
//   palette   float[]          the pose's skin matrices, 16 floats each, joint j at palette[j*16 .. j*16+15]
//   params    one Params       unskinned, proj, the material, the lights, side, offset, tex_w/h, flags
//   out_clip  ClipVertex[]     x,y,z,w (clip), r,g,b (6-bit light), s,t (16ths of a texel), a
//   out_past  uint[]           past_sides() bits, one per vertex (0 when `cull` is off)
//
// Verified offline: glslang compiles it clean and spirv-val passes it as valid SPIR-V for the Switch's Vulkan 1.1
// target -- the math is well-formed. The repo's GLSL step (gen-switch-compute.py / spirv-cross) needs the constant
// data moved to raw `ByteAddressBuffer` reads like native3d's `verts`/`vram`: an HLSL StructuredBuffer/cbuffer
// block with nested fixed arrays cannot be expressed in GLSL std430/std140. That data-layer change -- plus the C++
// dispatch, buffer upload and the `hd_skin=validate` readback/diff against `skin_vertices` -- is the next increment.
// The math below is the reviewed, faithful translation of `skin_vertices` (the part to check line by line).

#if defined(STAGE_CS)

// ---- input layouts, mirroring the CPU structs ----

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

// KhdaysG3dMaterial (port/gfx/g3d.h): 5 bits a channel. Scalar arrays (not int3) so the cbuffer's std140
// layout has no vec3-alignment surprises and spirv-cross can express the block.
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
// the CPU's Mat byte for byte (no HLSL cbuffer packing reinterpretation).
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

StructuredBuffer<NeutralVertex> neutral : register(t0);
StructuredBuffer<float> palette : register(t1);   // Mat[joint], 16 floats each
StructuredBuffer<Params> params : register(t2);
RWStructuredBuffer<ClipVertex> out_clip : register(u0);
RWStructuredBuffer<uint> out_past : register(u1);

// ---- faithful ports of the CPU helpers (model_parts.h, models.cpp, g3d_geometry.c) ----

// One matrix component of the palette entry for joint `jt`, falling back to `unskinned` past the palette
// (skin_vertices: `jt < skin.size() ? skin[jt] : unskinned`, models.cpp:470).
float mat_at(uint jt, int k, Params pr)
{
    return jt < pr.joint_count ? palette[jt * 16u + k] : pr.unskinned[k];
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
void main(uint3 tid : SV_DispatchThreadID)
{
    const uint i = tid.x;
    const Params pr = params[0];
    if (i >= pr.vertex_count)
        return;

    ClipVertex o;
    uint cp;
    skin_vertex(neutral[i], pr, o, cp);
    out_clip[i] = o;
    out_past[i] = cp;
}

#endif // STAGE_CS
