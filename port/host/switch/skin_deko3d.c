/* GPU skinning for the mod models (port/shaders/skin.comp.hlsl): skin_vertices (models.cpp) runs as a
 * compute dispatch over the mesh's neutral vertices instead of on the CPU. The vertices (and the mesh's
 * indices) are uploaded once at its model's load; each draw sends the pose's palette and the kernel's
 * constants (the kernel's header is the byte-for-byte contract) and gets KhdaysG3dClipVertex rows and
 * their past_sides bytes back -- exactly what skin_vertices writes.
 *
 * Threading: the game thread registers meshes and sends requests (khdays_skin_nx_request), which are
 * sealed to the list3d serial shown next (khdays_skin_nx_shown, display.c show_list). The window
 * thread dispatches the batch that matches the frame package's serial (khdays_skin_nx_record, before
 * the native 3D's draws) and, after the fence, validates and counts it (khdays_skin_nx_collect).
 * [graphics] gpu_skinning: 0 off (nothing here runs), 1 on, 2 validate. Until the skinned draws land
 * (the next increment) the CPU still draws from its own skinning: the kernel runs beside it and
 * validate checks it vertex for vertex. */

#include "skin_deko3d.h"

#include "switch_sys.h"
#include "../../gfx/g3d.h"

#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

void log_present(const char *format, ...); /* present_deko3d.cpp's */
DkDevice khdays_present_device(void);      /* present_deko3d.cpp's */
DkMemBlock khdays_nx_make_block(DkDevice device, uint32_t size, uint32_t flags); /* raster3d_deko3d.c's */
int khdays_nx_load_shader(DkMemBlock code, const unsigned char *dksh, unsigned size, DkShader *shader,
                          uint32_t *code_at); /* raster3d_deko3d.c's */
uint32_t khdays_display_3d_serial(void);    /* runtime/display/display.c's */

#include "skin_comp_dksh.h"

/* ---- the kernel's byte contract (skin.comp.hlsl's header), the one source of truth ---- */

#define SKIN_PARAMS_BYTES 528u
#define SKIN_NEUTRAL_BYTES 68u
#define SKIN_CLIP_BYTES 40u
#define SKIN_PALETTE_JOINT 64u /* 16 floats a joint */

#define ALIGN256(v) (((v) + 255u) & ~255u) /* storage buffer views start 256-aligned */

#define MAX_REG 4096u     /* registered meshes; past that the mesh skins on the CPU */
#define NEUTRAL_BYTES (96u * 1024u * 1024u) /* the meshes' vertices and indices, uploaded at load */
#define STAGE_BYTES (4u * 1024u * 1024u)    /* a frame's params and palettes, CPU-written before each dispatch */
#define OUT_BYTES (24u * 1024u * 1024u)     /* the kernel's outputs, read back (validate) and, next, drawn */
#define SKIN_BATCHES 8                      /* frames of requests sealed and not yet well behind */
#define SKIN_WINDOW 300                     /* the gpu_skinning: line every this many collected frames */

/* ---- state ---- */

typedef struct SkinMesh {
    const void *mesh; /* the Mesh* key (models.cpp); models are kept for the session */
    uint32_t neutral_at, indices_at;
    int32_t vertices, triangles;
} SkinMesh;

/* One request: the kernel's Params at data[0], the palette after it, then (validate) the CPU's own
 * answers -- KhdaysG3dClipVertex[vertices] and a past_sides byte a vertex. */
typedef struct SkinRequest {
    uint32_t neutral_at;
    int32_t vertices, joints;
    int32_t ref_at; /* 0: no reference */
    /* written at dispatch, read at collect (the window thread owns a sealed request) */
    uint32_t clip_at, past_at;
    int dispatched;
    uint8_t data[]; /* SKIN_PARAMS_BYTES + joints*64 + [ref: vertices*40 + vertices] */
} SkinRequest;

typedef struct SkinBatch {
    uint32_t serial; /* 0: free */
    int diffed, counted;
    uint32_t count, room;
    uint32_t vertices; /* the vertices skinned (the log's V) */
    SkinRequest **req;
} SkinBatch;

static struct {
    int on; /* opened: the setting asked for it and the GPU took it */
    DkMemBlock code, neutral, stage, out;
    DkShader shader;
    DkGpuAddr neutral_gpu, stage_gpu, out_gpu;
    uint8_t *neutral_cpu, *stage_cpu, *out_cpu;
    uint32_t neutral_at, stage_at, out_at;
    SkinMesh reg[MAX_REG];
    uint32_t nreg;
    SkinBatch batches[SKIN_BATCHES];
    SkinBatch *building; /* the game thread's pile */
    SkinBatch *submitted; /* the window thread's, between record and collect */
    int reg_overflow, request_overflow, dispatch_dropped;
    /* the window's totals (khdays_skin_nx_collect's) */
    uint32_t window_frames, window_meshes, window_vertices;
    double window_gpu_ms;
    uint32_t window_differing, window_compared; /* validate */
    float window_worst;
} skin;

static atomic_flag skin_lock = ATOMIC_FLAG_INIT;

static void lock(void)
{
    while (atomic_flag_test_and_set_explicit(&skin_lock, memory_order_acquire)) {
    }
}

static void unlock(void)
{
    atomic_flag_clear_explicit(&skin_lock, memory_order_release);
}

/* ---- the kernel's Params bytes, packed from the C structs (g3d.h) ---- */

static void put_u32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static void put_i32(uint8_t *p, int32_t v) { memcpy(p, &v, 4); }
static void put_f32(uint8_t *p, float v) { memcpy(p, &v, 4); }

static void pack_params(uint8_t *data, const void *palette, int32_t joints, const void *unskinned,
                        const void *proj, const void *material_v, const void *lights_v, float side_x, float side_y,
                        float offset_x, float offset_y, float tex_w, float tex_h, int lit, int cull, int sky,
                        int vertex_alpha_blended, const float unlit_rgb[3], int32_t vertices)
{
    const KhdaysG3dMaterial *material = (const KhdaysG3dMaterial *)material_v;
    const KhdaysG3dLights *lights = (const KhdaysG3dLights *)lights_v;
    int i, c;
    memcpy(data + 0, unskinned, 64);
    memcpy(data + 64, proj, 64);
    put_u32(data + 128, material->attr);
    for (c = 0; c < 3; ++c) {
        put_i32(data + 132 + c * 4, material->color[c]);
        put_i32(data + 144 + c * 4, material->diffuse[c]);
        put_i32(data + 156 + c * 4, material->ambient[c]);
        put_i32(data + 168 + c * 4, material->specular[c]);
        put_i32(data + 180 + c * 4, material->emission[c]);
    }
    for (i = 0; i < 4; ++i) {
        for (c = 0; c < 3; ++c) {
            put_i32(data + 192 + (i * 3 + c) * 4, lights->light_vec[i][c]);
            put_i32(data + 240 + (i * 3 + c) * 4, lights->half_vec[i][c]);
            put_i32(data + 288 + (i * 3 + c) * 4, lights->light_color[i][c]);
        }
    }
    memcpy(data + 336, lights->shininess, 128);
    put_i32(data + 464, lights->shininess_on);
    put_f32(data + 468, side_x);
    put_f32(data + 472, side_y);
    put_f32(data + 476, offset_x);
    put_f32(data + 480, offset_y);
    put_f32(data + 484, tex_w);
    put_f32(data + 488, tex_h);
    put_u32(data + 492, (uint32_t)lit);
    put_u32(data + 496, (uint32_t)cull);
    put_u32(data + 500, (uint32_t)sky);
    put_u32(data + 504, (uint32_t)vertex_alpha_blended);
    put_f32(data + 508, unlit_rgb[0]);
    put_f32(data + 512, unlit_rgb[1]);
    put_f32(data + 516, unlit_rgb[2]);
    put_u32(data + 520, (uint32_t)vertices);
    put_u32(data + 524, (uint32_t)joints);
    memcpy(data + SKIN_PARAMS_BYTES, palette, (size_t)joints * SKIN_PALETTE_JOINT);
}

uint32_t khdays_skin_nx_scratch(void)
{
    const uint32_t *header = (const uint32_t *)skin_comp_dksh;
    if (khdays_switch_settings()->gpu_skinning == 0)
        return 0;
    return ((const uint32_t *)(skin_comp_dksh + header[4]))[5]; /* the program entry's 6th word */
}

/* ---- opening: the shader and the three arenas, once, the first mesh registered ---- */

static int open_locked(void)
{
    DkDevice device;
    uint32_t code_at = 0;
    if (skin.on)
        return 1;
    if (khdays_switch_settings()->gpu_skinning == 0)
        return 0;
    device = khdays_present_device();
    skin.code = khdays_nx_make_block(device, skin_comp_dksh_size + DK_SHADER_CODE_ALIGNMENT,
                                     DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code);
    skin.neutral = khdays_nx_make_block(device, NEUTRAL_BYTES, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    skin.stage = khdays_nx_make_block(device, STAGE_BYTES, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    skin.out = khdays_nx_make_block(device, OUT_BYTES, DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuUncached);
    if (skin.code == NULL || skin.neutral == NULL || skin.stage == NULL || skin.out == NULL ||
        !khdays_nx_load_shader(skin.code, skin_comp_dksh, skin_comp_dksh_size, &skin.shader, &code_at)) {
        log_present("gpu_skinning: the kernel or its buffers would not set up; the CPU skins as before");
        skin.neutral = skin.stage = skin.out = skin.code = NULL;
        return 0;
    }
    skin.neutral_gpu = dkMemBlockGetGpuAddr(skin.neutral);
    skin.stage_gpu = dkMemBlockGetGpuAddr(skin.stage);
    skin.out_gpu = dkMemBlockGetGpuAddr(skin.out);
    skin.neutral_cpu = (uint8_t *)dkMemBlockGetCpuAddr(skin.neutral);
    skin.stage_cpu = (uint8_t *)dkMemBlockGetCpuAddr(skin.stage);
    skin.out_cpu = (uint8_t *)dkMemBlockGetCpuAddr(skin.out);
    skin.on = 1;
    log_present("gpu_skinning: %s (the kernel beside the CPU's own skinning until the skinned draws land)",
                khdays_switch_settings()->gpu_skinning == 2 ? "validate" : "on");
    return 1;
}

/* ---- registration: a mesh's neutral vertices and indices, uploaded once (the game thread) ---- */

static SkinMesh *reg_find(const void *mesh)
{
    uint32_t i;
    for (i = 0; i < skin.nreg; ++i) {
        if (skin.reg[i].mesh == mesh)
            return &skin.reg[i];
    }
    return NULL;
}

int khdays_skin_nx_register(const void *mesh, const void *neutral, int32_t vertices, const void *indices,
                            int32_t triangles)
{
    uint32_t neutral_bytes = ALIGN256((uint32_t)vertices * SKIN_NEUTRAL_BYTES);
    uint32_t index_bytes = ALIGN256((uint32_t)triangles * 3u * 4u);
    SkinMesh *m;
    if (vertices <= 0 || triangles < 0)
        return 0;
    lock();
    if (!open_locked() || skin.nreg >= MAX_REG ||
        skin.neutral_at + neutral_bytes + index_bytes > NEUTRAL_BYTES) {
        if (skin.on && !skin.reg_overflow) {
            skin.reg_overflow = 1;
            log_present("gpu_skinning: no room for more meshes; they skin on the CPU as before");
        }
        unlock();
        return 0;
    }
    if ((m = reg_find(mesh)) == NULL) {
        m = &skin.reg[skin.nreg++];
        m->mesh = mesh;
        m->neutral_at = skin.neutral_at;
        m->indices_at = skin.neutral_at + neutral_bytes;
    }
    memcpy(skin.neutral_cpu + m->neutral_at, neutral, (size_t)vertices * SKIN_NEUTRAL_BYTES);
    if (triangles > 0)
        memcpy(skin.neutral_cpu + m->indices_at, indices, (size_t)triangles * 3u * 4u);
    m->vertices = vertices;
    m->triangles = triangles;
    skin.neutral_at += neutral_bytes + index_bytes;
    unlock();
    return 1;
}

/* ---- requests: one mesh's skinning for this frame (the game thread, during the list's building) ---- */

int khdays_skin_nx_request(const void *mesh, const void *palette, int32_t joints, const void *unskinned,
                           const void *proj, const void *material, const void *lights, float side_x, float side_y,
                           float offset_x, float offset_y, float tex_w, float tex_h, int lit, int cull, int sky,
                           int vertex_alpha_blended, const float unlit_rgb[3], const void *reference,
                           const void *reference_past, int32_t vertices)
{
    const int validate = khdays_switch_settings()->gpu_skinning == 2;
    size_t ref_bytes = validate ? (size_t)vertices * (SKIN_CLIP_BYTES + 1u) : 0u;
    size_t bytes = SKIN_PARAMS_BYTES + (size_t)joints * SKIN_PALETTE_JOINT + ref_bytes;
    SkinRequest *r;
    SkinBatch *b;
    SkinMesh *m;
    if (vertices <= 0 || joints <= 0)
        return 0;
    lock();
    if (!skin.on || (m = reg_find(mesh)) == NULL || m->vertices != vertices) {
        unlock();
        return 0;
    }
    if (skin.building == NULL) {
        uint32_t i;
        for (i = 0; i < SKIN_BATCHES; ++i) {
            if (skin.batches[i].serial == 0) {
                skin.building = &skin.batches[i];
                skin.building->count = 0;
                skin.building->vertices = 0;
                skin.building->diffed = skin.building->counted = 0;
                break;
            }
        }
    }
    b = skin.building;
    if (b == NULL) {
        skin.request_overflow = 1;
        unlock();
        return 0;
    }
    if ((r = (SkinRequest *)malloc(sizeof(SkinRequest) + bytes)) == NULL) {
        unlock();
        return 0;
    }
    r->neutral_at = m->neutral_at;
    r->vertices = vertices;
    r->joints = joints;
    r->ref_at = validate ? (int32_t)(SKIN_PARAMS_BYTES + (size_t)joints * SKIN_PALETTE_JOINT) : 0;
    r->clip_at = r->past_at = 0;
    r->dispatched = 0;
    pack_params(r->data, palette, joints, unskinned, proj, material, lights, side_x, side_y, offset_x, offset_y,
                tex_w, tex_h, lit, cull, sky, vertex_alpha_blended, unlit_rgb, vertices);
    if (validate) {
        memcpy(r->data + r->ref_at, reference, (size_t)vertices * SKIN_CLIP_BYTES);
        memcpy(r->data + r->ref_at + (size_t)vertices * SKIN_CLIP_BYTES, reference_past, (size_t)vertices);
    }
    if (b->count == b->room) {
        uint32_t room = b->room ? b->room * 2u : 32u;
        SkinRequest **grown = (SkinRequest **)realloc(b->req, room * sizeof(SkinRequest *));
        if (grown == NULL) {
            free(r);
            unlock();
            return 0;
        }
        b->req = grown;
        b->room = room;
    }
    b->req[b->count++] = r;
    b->vertices += (uint32_t)vertices;
    unlock();
    return 1;
}

void khdays_skin_nx_shown(void)
{
    uint32_t i;
    lock();
    if (skin.building != NULL) {
        if (skin.building->count > 0) {
            skin.building->serial = khdays_display_3d_serial();
            skin.building = NULL; /* the next request claims another */
        } else {
            skin.building->serial = 0; /* empty: give the slot back */
            skin.building = NULL;
        }
    }
    /* batches four frames behind are never dispatched again (the early 3D may re-record one) */
    for (i = 0; i < SKIN_BATCHES; ++i) {
        SkinBatch *b = &skin.batches[i];
        if (b->serial != 0 && b != skin.submitted && b != skin.building && b->serial + 4u < khdays_display_3d_serial()) {
            uint32_t j;
            for (j = 0; j < b->count; ++j)
                free(b->req[j]);
            free(b->req);
            memset(b, 0, sizeof(*b));
        }
    }
    unlock();
}

/* ---- the window thread: dispatch the batch this frame's package names ---- */

void khdays_skin_nx_record(DkCmdBuf cmd, uint32_t serial, DkGpuAddr stamp)
{
    const DkShader *shaders[1];
    SkinBatch *b = NULL;
    uint32_t i, dispatched = 0;
    if (!skin.on)
        return;
    lock();
    for (i = 0; i < SKIN_BATCHES; ++i) {
        if (skin.batches[i].serial == serial && skin.batches[i].count > 0) {
            b = &skin.batches[i];
            break;
        }
    }
    if (b == NULL) {
        unlock();
        return;
    }
    /* one 3D list runs at a time (raster3d_deko3d.c): the last frame's reads are done */
    skin.stage_at = skin.out_at = 0;
    shaders[0] = &skin.shader;
    dkCmdBufBindShaders(cmd, DkStageFlag_Compute, shaders, 1);
    dkCmdBufReportCounter(cmd, DkCounter_Timestamp, stamp);
    for (i = 0; i < b->count; ++i) {
        SkinRequest *r = b->req[i];
        uint32_t palette_bytes = (uint32_t)r->joints * SKIN_PALETTE_JOINT;
        uint32_t params_at = skin.stage_at;
        uint32_t palette_at = ALIGN256(params_at + SKIN_PARAMS_BYTES);
        uint32_t clip_at = ALIGN256(skin.out_at);
        uint32_t past_at = ALIGN256(clip_at + (uint32_t)r->vertices * SKIN_CLIP_BYTES);
        uint32_t stage_next = ALIGN256(palette_at + palette_bytes);
        uint32_t out_next = ALIGN256(past_at + (uint32_t)r->vertices * 4u);
        DkBufExtents bufs[5];
        if (stage_next > STAGE_BYTES || out_next > OUT_BYTES) {
            skin.dispatch_dropped += (int)(b->count - i);
            break;
        }
        memcpy(skin.stage_cpu + params_at, r->data, SKIN_PARAMS_BYTES);
        memcpy(skin.stage_cpu + palette_at, r->data + SKIN_PARAMS_BYTES, palette_bytes);
        r->clip_at = clip_at;
        r->past_at = past_at;
        r->dispatched = 1;
        bufs[0].addr = skin.neutral_gpu + r->neutral_at;
        bufs[0].size = (uint32_t)r->vertices * SKIN_NEUTRAL_BYTES;
        bufs[1].addr = skin.stage_gpu + palette_at;
        bufs[1].size = palette_bytes ? palette_bytes : 4u;
        bufs[2].addr = skin.stage_gpu + params_at;
        bufs[2].size = SKIN_PARAMS_BYTES;
        bufs[3].addr = skin.out_gpu + clip_at;
        bufs[3].size = (uint32_t)r->vertices * SKIN_CLIP_BYTES;
        bufs[4].addr = skin.out_gpu + past_at;
        bufs[4].size = (uint32_t)r->vertices * 4u;
        dkCmdBufBindStorageBuffers(cmd, DkStage_Compute, 0, bufs, 5);
        dkCmdBufDispatchCompute(cmd, ((uint32_t)r->vertices + 63u) / 64u, 1, 1);
        ++dispatched;
        skin.stage_at = stage_next;
        skin.out_at = out_next;
    }
    if (dispatched > 0) {
        /* the outputs read back (validate) and, next, drawn by the native 3D's draws */
        dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image);
        dkCmdBufReportCounter(cmd, DkCounter_Timestamp, stamp + 16u);
    }
    skin.submitted = dispatched > 0 ? b : NULL;
    unlock();
}

/* ---- the window thread, after the fence: validate, count, and every window's line ---- */

static void validate_batch(SkinBatch *b)
{
    uint32_t i, v, c;
    armDCacheFlush(skin.out_cpu, skin.out_at ? skin.out_at : 4u);
    for (i = 0; i < b->count; ++i) {
        SkinRequest *r = b->req[i];
        const float *out = (const float *)(skin.out_cpu + r->clip_at);
        const float *ref = (const float *)(r->data + r->ref_at);
        const uint8_t *ref_past = r->data + r->ref_at + (size_t)r->vertices * SKIN_CLIP_BYTES;
        const uint32_t *out_past = (const uint32_t *)(skin.out_cpu + r->past_at);
        if (r->ref_at == 0 || !r->dispatched)
            continue;
        for (v = 0; v < (uint32_t)r->vertices; ++v) {
            int differs = (out_past[v] & 0xffu) != ref_past[v];
            for (c = 0; c < 10; ++c) {
                const float o = out[v * 10u + c], rf = ref[v * 10u + c];
                const float d = o > rf ? o - rf : rf - o;
                const float scaled = d / (1e-3f + 1e-4f * (rf < 0.0f ? -rf : rf));
                if (scaled > skin.window_worst)
                    skin.window_worst = scaled;
                if (scaled > 1.0f)
                    differs = 1;
            }
            if (differs)
                ++skin.window_differing;
            ++skin.window_compared;
        }
    }
}

void khdays_skin_nx_collect(double gpu_ms)
{
    SkinBatch *b;
    if (!skin.on)
        return;
    lock();
    b = skin.submitted;
    skin.submitted = NULL;
    if (b == NULL) {
        unlock();
        return;
    }
    if (khdays_switch_settings()->gpu_skinning == 2 && !b->diffed) {
        validate_batch(b);
        b->diffed = 1;
    }
    if (!b->counted) {
        skin.window_meshes += b->count;
        skin.window_vertices += b->vertices;
        b->counted = 1;
    }
    skin.window_gpu_ms += gpu_ms;
    ++skin.window_frames;
    if (skin.window_frames >= SKIN_WINDOW) {
        log_present("gpu_skinning: %d meshes, %d vertices, GPU %.2f ms, CPU saved %.2f ms",
                    (int)(skin.window_meshes / skin.window_frames),
                    (int)(skin.window_vertices / skin.window_frames),
                    skin.window_gpu_ms / (double)skin.window_frames, 0.0);
        if (skin.window_compared > 0) { /* "0 of N" is the pass: silent would read as "not run" */
            log_present("gpu_skinning: validate: %u of %u vertices differed from the CPU (worst %.4f x tolerance)",
                        skin.window_differing, skin.window_compared, (double)skin.window_worst);
        }
        if (skin.dispatch_dropped > 0 || skin.request_overflow) {
            log_present("gpu_skinning: %d dispatches dropped (buffers or batch slots full)",
                        skin.dispatch_dropped);
        }
        skin.window_frames = skin.window_meshes = skin.window_vertices = 0;
        skin.window_gpu_ms = 0.0;
        skin.window_differing = skin.window_compared = 0;
        skin.window_worst = 0.0f;
        skin.dispatch_dropped = 0;
        skin.request_overflow = 0;
    }
    unlock();
}
