// The GPU skinning kernel (docs/RENDERING.md "GPU skinning", roadmap job 2). One thread skins one triangle
// of a mod's model: up to four palette matrices blended by weight, projected to clip space, lit as the DS
// lights it -- exactly `skin_vertices` (port/runtime/mods/models.cpp) -- and then placed as
// `finish_mod_polygon` (port/gfx/g3d_geometry.c) places a polygon: the backface rule, the depth clamp and
// the viewport. The three output rows are what the native 3D draws (KhdaysG3dVertex, gfx/g3d.h), so the
// skinned draws need no vertex-shader change: the rows are ordinary list rows, except they live here in
// the skin output instead of the list's `verts`.
//
// `skin_vertices` stays on the CPU as the reference this kernel is checked against (`gpu_skinning =
// validate`) and as the fallback for the meshes that cannot take this path (translucent ones, the sky,
// clip volumes, shadows, [graphics] gpu3d off -- port/runtime/mods/models.cpp's eligibility).
//
// Per triangle, not per vertex: the backface rule (finish_mod_polygon's `det`) sees the triangle's three
// corners at once, and a triangle the CPU's finish would cull is written as three identical rows (no area:
// the rasterizer draws nothing) with its out_cull word 1 -- the draw's corners are the CPU's stream
// (native3d_deko3d.c), which cannot drop triangles the GPU has not looked at yet.
//
// Matrices are read as 16 floats and indexed exactly as the C's `point`/`vec` (column-major, translation
// in [12..14]) so there is no row/column-major drift -- the classic GPU-skinning bug. `gpu_skinning`
// (settings.ini, default off) gates the whole thing until it is proven on hardware.
//
// NO LOCAL COPIES OF THE BUFFERS: the palette, the lights and the shininess table are read straight from
// the storage buffers at each use. A value copy of the old Params struct (with its 128-byte shininess
// table) cost 84 KB of scratch a warp and 1.35 ms of GPU time a frame on hardware; only scalars and short
// vectors live in registers now. The math is unchanged.
//
// Data contract (mirrors skin_vertices' and finish_mod_polygon's inputs), all raw `ByteAddressBuffer`
// bytes at fixed offsets -- the one layout the HLSL -> SPIR-V -> spirv-cross GLSL -> uam chain carries
// unchanged (an HLSL StructuredBuffer/cbuffer with nested fixed arrays cannot be expressed in GLSL
// std430/std140). The C side packs the same bytes (`pack_params` in port/host/switch/skin_deko3d.c,
// static_assert'ed):
//
//   neutral    NeutralVertex[?]  68 B each (assets/include/khdays/assets/mesh.h, as laid out in C):
//                                position 0 (3f), texcoord 12 (2f), color 20 (4 u8), normal 24 (3f),
//                                joints 36 (4 u32), weights 52 (4f), then the mesh's triangles:
//                                uint[3 * triangles] at indices_at
//   stage      the dispatch's table at byte 0: uint mesh_count, then mesh_count entries of 32 B at
//                                32 + i*32: neutral_at 0, indices_at 4, palette_at 8, params_at 12,
//                                out_rows_at 16, out_cull_at 20, triangles 24, joints 28 (byte offsets
//                                within neutral/stage/out; palette joint j at palette_at + j*64)
//   params     one Params per mesh (552 B) at params_at: unskinned 0 (16f), proj 64 (16f), attr 128 (u32),
//                                color 132 (3i), diffuse 144 (3i), ambient 156 (3i), specular 168 (3i),
//                                emission 180 (3i), light_vec 192 (12i), half_vec 240 (12i),
//                                light_color 288 (12i), shininess 336 (128 u8), shininess_on 464 (u32),
//                                side 468 (2f, unused here), offset 476 (2f), tex_w 484 (f), tex_h 488 (f),
//                                lit 492 (u32), cull 496 (u32, unused here), sky 500 (u32),
//                                vertex_alpha_blended 504 (u32), unlit_rgb 508 (3f),
//                                vertex_count 520 (u32), joint_count 524 (u32),
//                                viewport 528 (4f: x1, y1, vw, vh), draw_attr 544 (u32),
//                                triangle_count 548 (u32)
//   out_rows   ClipVertex[3 * triangles] 40 B each at out_rows_at: x 0, y 4 (screen, y down, as the
//                                viewport puts them), z 8 (z/w), w 12 (clip w * 4096), r 16, g 20, b 24
//                                (6-bit light * colour/255), s 28, t 32 (16ths of a texel), a 36
//                                (alpha 0..1). Row 3*t + c is triangle t's corner c. A triangle the
//                                backface rule culls gets three identical rows (zero area).
//   out_cull   uint[triangles] at out_cull_at: 1 when finish_mod_polygon's det rule culls the triangle
//                                (the reference's own answer is compared against this in validate)
//
// Verified offline: glslang compiles it clean and spirv-val passes it as valid SPIR-V for the Switch's
// Vulkan 1.1 target -- the math is well-formed. Build: port/tools/build_shaders.py (dxc) or, where dxc is
// absent, glslangValidator -DSTAGE_CS -S comp -e cs_main --target-env vulkan1.1; then
// scripts/gen-switch-compute.py skin makes port/switch/shaders/skin.comp.glsl for uam.

#if defined(STAGE_CS)

// ---- raw buffers ----

// Bindings pinned with [[vk::binding]] (not register numbers): glslang numbers UAVs itself while dxc uses
// the register, and the C side binds these four storage buffers at slots 0..3 (skin_deko3d.c).
ByteAddressBuffer neutral : register(t0, space0);      // NeutralVertex[] and the index words
ByteAddressBuffer stage : register(t1, space0);        // the dispatch's table, the palettes, the Params
[[vk::binding(2, 1)]] RWByteAddressBuffer out_rows : register(u2, space1);   // ClipVertex[], 40 B each
[[vk::binding(3, 1)]] RWByteAddressBuffer out_cull : register(u3, space1);   // uint[], one a triangle

// ---- byte offsets: the layout's single source of truth (the C side packs the same bytes) ----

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
                  OFF_P_JOINT_COUNT = 524, OFF_P_VIEWPORT = 528, OFF_P_DRAW_ATTR = 544,
                  OFF_P_TRIANGLE_COUNT = 548;
static const uint TABLE_AT = 0, TABLE_ENTRY = 32, TABLE_FIRST = 32;
static const uint E_NEUTRAL = 0, E_INDICES = 4, E_PALETTE = 8, E_PARAMS = 12, E_OUT_ROWS = 16,
                  E_OUT_CULL = 20, E_TRIANGLES = 24, E_JOINTS = 28;

// The depth clamp of finish_mod_polygon (g3d_geometry.c's MOD_FAR): z past w * this is put at it.
static const float MOD_FAR = 0.9999f;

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

// KhdaysG3dVertex (port/gfx/g3d.h): the kernel's output, through the viewport as the list's rows are.
struct ClipVertex {
    float x, y, z, w;
    float r, g, b;   // 6-bit light * colour/255
    float s, t;      // texels, 4 fractional bits
    float a;         // alpha 0..1
};

// The per-mesh constants and addresses, scalars only (registers -- the arrays they replace were the
// scratch spill).
struct Const {
    uint params_at, palette_at;  // this mesh's place in `stage`
    float2 offset;               // texture offset
    float tex_w, tex_h;
    uint lit;                    // 1 when the mesh is lit
    uint sky;                    // 1 when the mesh is a sky (turned, not moved)
    uint vertex_alpha_blended;   // VertexAlpha::blended -> a = colour.a/255, else 1
    float3 unlit_rgb;            // the colour when unlit
    uint joint_count;            // palette length; jt >= this falls back to `unskinned`
    float4 viewport;             // x1, y1, vw, vh (finish_mod_polygon's map to the screen)
    uint draw_attr;              // POLYGON_ATTR's cull bits: 0x80 draws front, 0x40 draws back; 0x100 says
                                 // the CPU applies that rule itself (models.cpp's key pass) and no row
                                 // may be degenerated for it
};

// ---- readers: the raw bytes -> the values above ----

float3 read_f3(uint at)
{
    return float3(asfloat(stage.Load(at)), asfloat(stage.Load(at + 4)), asfloat(stage.Load(at + 8)));
}

// Vertex `i` of the mesh whose vertices start at byte `at` (its entry's neutral_at: the merged dispatch binds
// the whole neutral buffer, every mesh at its own place)
NeutralVertex read_neutral(uint at, uint i)
{
    const uint base = at + i * NEUTRAL_SIZE;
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

void write_row(uint at, ClipVertex o)
{
    out_rows.Store(at + 0, asuint(o.x));
    out_rows.Store(at + 4, asuint(o.y));
    out_rows.Store(at + 8, asuint(o.z));
    out_rows.Store(at + 12, asuint(o.w));
    out_rows.Store(at + 16, asuint(o.r));
    out_rows.Store(at + 20, asuint(o.g));
    out_rows.Store(at + 24, asuint(o.b));
    out_rows.Store(at + 28, asuint(o.s));
    out_rows.Store(at + 32, asuint(o.t));
    out_rows.Store(at + 36, asuint(o.a));
}

// ---- faithful ports of the CPU helpers (model_parts.h, models.cpp, g3d_geometry.c) ----

// One matrix component of the palette entry for joint `jt`, falling back to `unskinned` past the palette
// (skin_vertices: `jt < skin.size() ? skin[jt] : unskinned`, models.cpp:470). Straight buffer reads: `k` is
// a literal at every call.
float mat_at(uint jt, uint k, Const c)
{
    return jt < c.joint_count ? asfloat(stage.Load(c.palette_at + jt * 64u + k * 4u))
                              : asfloat(stage.Load(c.params_at + OFF_P_UNSKINNED + k * 4u));
}

// point(m, p): the matrix transforms the point, translation included (model_parts.h:1136).
float3 skin_point(uint jt, float3 p, Const c)
{
    return float3(mat_at(jt, 0, c) * p.x + mat_at(jt, 4, c) * p.y + mat_at(jt, 8, c) * p.z + mat_at(jt, 12, c),
                  mat_at(jt, 1, c) * p.x + mat_at(jt, 5, c) * p.y + mat_at(jt, 9, c) * p.z + mat_at(jt, 13, c),
                  mat_at(jt, 2, c) * p.x + mat_at(jt, 6, c) * p.y + mat_at(jt, 10, c) * p.z + mat_at(jt, 14, c));
}

// vec(m, v): the matrix turns the vector, no translation (model_parts.h:1142).
float3 skin_vec(uint jt, float3 v, Const c)
{
    return float3(mat_at(jt, 0, c) * v.x + mat_at(jt, 4, c) * v.y + mat_at(jt, 8, c) * v.z,
                  mat_at(jt, 1, c) * v.x + mat_at(jt, 5, c) * v.y + mat_at(jt, 9, c) * v.z,
                  mat_at(jt, 2, c) * v.x + mat_at(jt, 6, c) * v.y + mat_at(jt, 10, c) * v.z);
}

// khdays_g3d_light(m, n, rgb): the DS's lighting of a unit normal (g3d_geometry.c:921), 6 bits a channel.
// The material and the lights are read straight from the mesh's Params at each use -- no local tables.
void g3d_light(float3 n, Const c, out float3 rgb)
{
    const uint attr = stage.Load(c.params_at + OFF_P_ATTR);
    float3 color;
    if ((attr & 0xfu) == 0u) {
        rgb = float3((float)asint(stage.Load(c.params_at + OFF_P_COLOR)), (float)asint(stage.Load(c.params_at + OFF_P_COLOR + 4)),
                     (float)asint(stage.Load(c.params_at + OFF_P_COLOR + 8))) * 63.0f / 31.0f;
        return;
    }
    color = float3((float)asint(stage.Load(c.params_at + OFF_P_EMISSION)), (float)asint(stage.Load(c.params_at + OFF_P_EMISSION + 4)),
                   (float)asint(stage.Load(c.params_at + OFF_P_EMISSION + 8)));
    for (int i = 0; i < 4; ++i) {
        if ((attr & (1u << i)) == 0u)
            continue;
        float diffuse = -((float)asint(stage.Load(c.params_at + OFF_P_LIGHT_VEC + (uint)(i * 3 + 0) * 4)) * n.x +
                          (float)asint(stage.Load(c.params_at + OFF_P_LIGHT_VEC + (uint)(i * 3 + 1) * 4)) * n.y +
                          (float)asint(stage.Load(c.params_at + OFF_P_LIGHT_VEC + (uint)(i * 3 + 2) * 4)) * n.z) / 4096.0f;
        if (diffuse < 0.0f)
            diffuse = 0.0f;
        float shine = -((float)asint(stage.Load(c.params_at + OFF_P_HALF_VEC + (uint)(i * 3 + 0) * 4)) * n.x +
                        (float)asint(stage.Load(c.params_at + OFF_P_HALF_VEC + (uint)(i * 3 + 1) * 4)) * n.y +
                        (float)asint(stage.Load(c.params_at + OFF_P_HALF_VEC + (uint)(i * 3 + 2) * 4)) * n.z) / 4096.0f;
        if (shine < 0.0f)
            shine = 0.0f;
        shine *= shine;
        if (shine > 1.0f)
            shine = 1.0f;
        if (stage.Load(c.params_at + OFF_P_SHININESS_ON) != 0u) {
            const int k = (int)(shine * 4096.0f) >> 5;
            const int ki = k > 127 ? 127 : k;
            // the table is 128 bytes: one byte of the dword at ki >> 2 (byte loads read whole dwords)
            const uint word = stage.Load(c.params_at + OFF_P_SHININESS + ((uint)ki >> 2) * 4u);
            shine = (float)((word >> (((uint)ki & 3u) * 8u)) & 0xffu) / 256.0f;
        }
        for (int cc = 0; cc < 3; ++cc) {
            const float lc = (float)asint(stage.Load(c.params_at + OFF_P_LIGHT_COLOR + (uint)(i * 3 + cc) * 4));
            color[cc] += ((float)asint(stage.Load(c.params_at + OFF_P_SPECULAR + (uint)cc * 4)) * shine +
                          (float)asint(stage.Load(c.params_at + OFF_P_DIFFUSE + (uint)cc * 4)) * diffuse +
                          (float)asint(stage.Load(c.params_at + OFF_P_AMBIENT + (uint)cc * 4))) * lc / 32.0f;
        }
    }
    rgb = min(color, 31.0f) * 63.0f / 31.0f; // the CPU clamps only the upper bound (g3d_geometry.c:967)
}

// ---- the kernel: one vertex, exactly skin_vertices' loop body (models.cpp:457-517) ----

void skin_vertex(NeutralVertex v, Const c, out ClipVertex o)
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
        float3 q = c.sky != 0 ? skin_vec(jt, v.position, c) : skin_point(jt, v.position, c);
        p += weight * q;
        if (c.lit != 0) {
            float3 n = skin_vec(jt, v.normal, c);
            nrm += weight * n;
        }
        total += weight;
    }

    if (total <= 0.0f) {
        uint none = c.joint_count; // >= joint_count -> mat_at falls back to `unskinned`
        p = c.sky != 0 ? skin_vec(none, v.position, c) : skin_point(none, v.position, c);
        if (c.lit != 0)
            nrm = skin_vec(none, v.normal, c);
    } else if (abs(total - 1.0f) > 1e-4f) {
        p /= total;
    }

    // project to clip space (models.cpp:489-492), Mat proj column-major, read at each use
    o.x = asfloat(stage.Load(c.params_at + OFF_P_PROJ + 0)) * p.x + asfloat(stage.Load(c.params_at + OFF_P_PROJ + 16)) * p.y + asfloat(stage.Load(c.params_at + OFF_P_PROJ + 32)) * p.z + asfloat(stage.Load(c.params_at + OFF_P_PROJ + 48));
    o.y = asfloat(stage.Load(c.params_at + OFF_P_PROJ + 4)) * p.x + asfloat(stage.Load(c.params_at + OFF_P_PROJ + 20)) * p.y + asfloat(stage.Load(c.params_at + OFF_P_PROJ + 36)) * p.z + asfloat(stage.Load(c.params_at + OFF_P_PROJ + 52));
    o.z = asfloat(stage.Load(c.params_at + OFF_P_PROJ + 8)) * p.x + asfloat(stage.Load(c.params_at + OFF_P_PROJ + 24)) * p.y + asfloat(stage.Load(c.params_at + OFF_P_PROJ + 40)) * p.z + asfloat(stage.Load(c.params_at + OFF_P_PROJ + 56));
    o.w = asfloat(stage.Load(c.params_at + OFF_P_PROJ + 12)) * p.x + asfloat(stage.Load(c.params_at + OFF_P_PROJ + 28)) * p.y + asfloat(stage.Load(c.params_at + OFF_P_PROJ + 44)) * p.z + asfloat(stage.Load(c.params_at + OFF_P_PROJ + 60));

    // light (models.cpp:496-506)
    float3 rgb = c.unlit_rgb;
    if (c.lit != 0) {
        float ln = length(nrm);
        if (ln > 1e-6f) {
            float3 unit = nrm / ln;
            g3d_light(unit, c, rgb);
        } else {
            g3d_light(float3(0, 0, 0), c, rgb);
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

// finish_mod_polygon's placement of a polygon's row (g3d_geometry.c:1090-1107): the depth clamp, then the
// viewport's map to the screen (x and y down from the top, z as z/w, w the DS's own, 12 fractional bits).
ClipVertex place_row(ClipVertex v, Const c)
{
    const float w = v.w != 0.0f ? v.w : 1.0f / 4096.0f;
    ClipVertex o = v;
    // near_clip: a corner behind the camera (w < 0) keeps its own z (the hardware clips at the near plane)
    if (v.w > 0.0f && v.z > v.w * MOD_FAR)
        o.z = v.w * MOD_FAR;
    o.x = (v.x + w) * c.viewport.z / (2.0f * w) + c.viewport.x;
    o.y = 192.0f - ((v.y + w) * c.viewport.w / (2.0f * w) + c.viewport.y);
    o.z = o.z / w;
    o.w = w * 4096.0f;
    return o;
}

// finish_mod_polygon's backface rule (g3d_geometry.c:1027-1031), its `det` of the three clip rows in the
// rows' own order. 1 when the CPU's finish would leave the triangle out. With the trust bit (0x100) the
// CPU applies the rule at record time (its double det is the authority, khdays_g3d_mod_skinned_keys):
// never cull here, so every triangle's rows are real and a borderline sliver cannot disagree with it.
uint backface_culled(ClipVertex v0, ClipVertex v1, ClipVertex v2, uint draw_attr)
{
    if ((draw_attr & 0x100u) != 0u)
        return 0u;
    const float det = v0.x * (v1.y * v2.w - v2.y * v1.w) - v1.x * (v0.y * v2.w - v2.y * v0.w) +
                      v2.x * (v0.y * v1.w - v1.y * v0.w);
    const uint front = det > 0.0f ? 1u : 0u;
    return det != 0.0f && ((front != 0u && (draw_attr & 0x80u) == 0u) ||
                           (front == 0u && (draw_attr & 0x40u) == 0u)) ? 1u : 0u;
}

[numthreads(64, 1, 1)]
void cs_main(uint3 tid : SV_DispatchThreadID)
{
    const uint entry = TABLE_FIRST + tid.y * TABLE_ENTRY;
    if (tid.y >= stage.Load(TABLE_AT))
        return;
    const uint triangles = stage.Load(entry + E_TRIANGLES);
    const uint tri = tid.x;
    if (tri >= triangles)
        return;

    Const c;
    c.params_at = stage.Load(entry + E_PARAMS);
    c.palette_at = stage.Load(entry + E_PALETTE);
    c.offset = float2(asfloat(stage.Load(c.params_at + OFF_P_OFFSET)), asfloat(stage.Load(c.params_at + OFF_P_OFFSET + 4)));
    c.tex_w = asfloat(stage.Load(c.params_at + OFF_P_TEX_W));
    c.tex_h = asfloat(stage.Load(c.params_at + OFF_P_TEX_H));
    c.lit = stage.Load(c.params_at + OFF_P_LIT);
    c.sky = stage.Load(c.params_at + OFF_P_SKY);
    c.vertex_alpha_blended = stage.Load(c.params_at + OFF_P_VERTEX_ALPHA_BLENDED);
    c.unlit_rgb = read_f3(c.params_at + OFF_P_UNLIT_RGB);
    c.joint_count = stage.Load(entry + E_JOINTS);
    c.viewport = float4(asfloat(stage.Load(c.params_at + OFF_P_VIEWPORT)), asfloat(stage.Load(c.params_at + OFF_P_VIEWPORT + 4)),
                        asfloat(stage.Load(c.params_at + OFF_P_VIEWPORT + 8)), asfloat(stage.Load(c.params_at + OFF_P_VIEWPORT + 12)));
    c.draw_attr = stage.Load(c.params_at + OFF_P_DRAW_ATTR);

    // the triangle's three neutral vertices (the mesh's index words at indices_at)
    const uint index_at = stage.Load(entry + E_INDICES) + tri * 12u;
    const uint neutral_at = stage.Load(entry + E_NEUTRAL);
    NeutralVertex v[3];
    v[0] = read_neutral(neutral_at, neutral.Load(index_at));
    v[1] = read_neutral(neutral_at, neutral.Load(index_at + 4));
    v[2] = read_neutral(neutral_at, neutral.Load(index_at + 8));

    // exactly skin_vertices' clip rows first (the reference validate compares against), then the rule and
    // the placement of the finish
    ClipVertex clip[3];
    skin_vertex(v[0], c, clip[0]);
    skin_vertex(v[1], c, clip[1]);
    skin_vertex(v[2], c, clip[2]);
    const uint culled = backface_culled(clip[0], clip[1], clip[2], c.draw_attr);
    out_cull.Store(stage.Load(entry + E_OUT_CULL) + tri * 4u, culled);

    const uint rows_at = stage.Load(entry + E_OUT_ROWS) + tri * 120u;
    if (culled != 0u) {
        // what the CPU's finish would leave out: three identical rows (no area, nothing drawn)
        const ClipVertex gone = place_row(clip[0], c);
        write_row(rows_at, gone);
        write_row(rows_at + CLIP_SIZE, gone);
        write_row(rows_at + 2u * CLIP_SIZE, gone);
        return;
    }
    write_row(rows_at, place_row(clip[0], c));
    write_row(rows_at + CLIP_SIZE, place_row(clip[1], c));
    write_row(rows_at + 2u * CLIP_SIZE, place_row(clip[2], c));
}

#endif // STAGE_CS
