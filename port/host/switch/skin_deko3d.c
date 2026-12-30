/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* GPU skinning for the mod models (port/shaders/skin.comp.hlsl): skin_vertices (models.cpp) runs as a
 * compute dispatch over the mesh's neutral vertices instead of on the CPU. The vertices (and the mesh's
 * triangles) are uploaded once at its model's load; each draw sends the pose's palette and the kernel's
 * constants (the kernel's header is the byte-for-byte contract) and gets the finished rows back -- the
 * viewport placed, the backface rule applied -- exactly what skin_vertices + finish_mod_polygon write
 * (gfx/g3d.h's KhdaysG3dVertex), which the native 3D then draws (KHDAYS_G3D_SKINNED records).
 *
 * Threading: the game thread registers meshes and sends requests (khdays_skin_nx_request), which are
 * sealed to the list3d serial shown next (khdays_skin_nx_shown, display.c's show_list). The window
 * thread dispatches the batch that matches the frame package's serial (khdays_skin_nx_record, before
 * the native 3D's draws) and, after the fence, validates and counts it (khdays_skin_nx_collect).
 * [graphics] gpu_skinning: 0 off (nothing here runs), 1 on, 2 validate (the CPU draws its own rows as
 * always and the kernel runs beside them; validate compares the two).
 *
 * The rows' place is given out at request time (the draw's KHDAYS_G3D_SKINNED records name it), from
 * the batch's own slot of the output arena: a batch never writes another's rows, and a request that is
 * never dispatched leaves its rows as three identical corners a triangle -- nothing drawn -- where the
 * last batch's rows would otherwise show (khdays_skin_nx_shown's cleanup, the record's stage overflow).
 * One dispatch runs every mesh of the batch (the kernel's stage table), not one a mesh. */

#include "skin_keep.h"
#include "skin_pages.h"
#include "skin_deko3d.h"

#include "switch_sys.h"
#include "../../app/host.h" /* khdays_host_gpu_skin's KHDAYS_HOST_SKIN_REFUSED_* (the request's answers) */
#include "../../gfx/g3d.h"
#include "../../runtime/core/waits.h" /* a halt's `skin lock' piece (events.c's waits_by line) */

#include <math.h> /* room_static's key: fabs, sqrt, llround */
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h> /* armDCacheFlush (libnx): the rows' cache, as compose2d/raster3d flush theirs */

void log_present(const char *format, ...); /* present_deko3d.cpp's */
DkDevice khdays_present_device(void);      /* present_deko3d.cpp's */
DkMemBlock khdays_nx_make_block(DkDevice device, uint32_t size, uint32_t flags); /* raster3d_deko3d.c's */
DkMemBlock khdays_nx_make_code_block(DkDevice device, uint32_t bytes, uint32_t shaders, uint32_t flags);
void khdays_nx_shader_publish(DkCmdBuf cmd, DkMemBlock code);
int khdays_nx_load_shader_stage(DkMemBlock code, const unsigned char *dksh, unsigned size, DkShader *shader,
                                uint32_t *code_at, int stage);
int khdays_nx_load_shader(DkMemBlock code, const unsigned char *dksh, unsigned size, DkShader *shader,
                          uint32_t *code_at); /* raster3d_deko3d.c's */
uint32_t khdays_display_3d_serial(void);    /* runtime/display/display.c's */

#include "skin_comp_dksh.h"
#include "skin_lean_comp_dksh.h"
#include "skin_needed.h"
#include "skin_fast_comp_dksh.h"
#include "skin_clip.h"
#include "skin_list.h"

/* ---- the kernel's byte contract (skin.comp.hlsl's header), the one source of truth ---- */

#define SKIN_PARAMS_BYTES 560u /* 552: room_static's mode, 556: its light cache's byte (skin_lean.comp) */
/* room_static: a room piece's (no joints) lit colour, texture coordinate and alpha a vertex, kept on the GPU and
 * reused while its lighting's inputs stay (lit_key) -- skin_lean then only places its corners */
#define LIT_BYTES (24u * 1024u * 1024u)
#define LIT_VERTEX 24u
#define LIT_NONE 0xffffffffu
#define LIT_NORMAL 0u /* computed, as before */
#define LIT_FILL 1u   /* computed and kept: every triangle's corners, the culled ones' too */
#define LIT_USE 2u    /* the kept ones read */
#define SKIN_NEUTRAL_BYTES 68u
#define SKIN_CLIP_BYTES 40u
#define SKIN_PALETTE_JOINT 64u /* 16 floats a joint */
#define SKIN_CULL_BYTES 4u     /* one cull word a triangle */

#define ALIGN256(v) (((v) + 255u) & ~255u) /* storage buffer views start 256-aligned */

#define MAX_REG 4096u             /* registered meshes; past that the mesh skins on the CPU */
#define NEUTRAL_BYTES (96u * 1024u * 1024u) /* the meshes' vertices and indices, uploaded at load */
#define STAGE_BYTES (4u * 1024u * 1024u)    /* a dispatch's table, palettes and constants, CPU-written */
#define OUT_BYTES (144u * 1024u * 1024u)    /* the kernel's rows and cull words: the rows the native 3D draws
                                             * (64 MB: a KH2 room's pieces overflowed a batch's 4 MB slice, 709 sent back to the CPU) */
#define SKIN_BATCHES 8                      /* frames of requests sealed and not yet well behind */
/* skin_list: the kept triangles' indices, each batch its own slice, after the meshes' in the same block (the kernel reads
 * both through one binding). A slice lives as long as its batch's rows. 87,381 triangles; past it a piece asks whole */
#define LIST_SLICE (1024u * 1024u)
#define LIST_BYTES (SKIN_BATCHES * LIST_SLICE)
#define LIST_AT(slot) (NEUTRAL_BYTES + (uint32_t)(slot) * LIST_SLICE)
#define SKIN_WINDOW 300                     /* the gpu_skinning: line every this many collected frames */

/* The output arena's room is the batches' in pages (skin_pages.h; a batch never writes another's rows): 40 bytes a row, a
 * triangle taking three rows and a cull word. The arena's row 0 is never given out (the row base a request returns is 0 only
 * when it is not taken). */

/* the kernel's stage table (skin.comp.hlsl): mesh_count at byte 0, then an entry a mesh */
#define TABLE_AT 0u
#define TABLE_FIRST 32u
#define TABLE_ENTRY 32u
#define E_NEUTRAL 0u
#define E_INDICES 4u
#define E_PALETTE 8u
#define E_PARAMS 12u
#define E_OUT_ROWS 16u
#define E_OUT_CULL 20u
#define E_TRIANGLES 24u
#define E_JOINTS 28u

/* ---- state ---- */

typedef struct SkinMesh {
    const void *mesh; /* the Mesh* key (models.cpp); models are kept for the session */
    uint32_t neutral_at, indices_at;
    int32_t vertices, triangles;
    uint32_t lit_at;  /* room_static: its light cache's byte (LIT_NONE: none) */
    uint64_t lit_key; /* the lighting's inputs the cache was (or is being) filled for */
    int lit_valid;    /* a fill of lit_key was dispatched alone: the cache holds it */
    int32_t one_joint; /* skin_fast: the joint every vertex hangs on whole (skin_clip.h) */
    uint32_t lit_misses, lit_skipped; /* its key's changes in a row (a moving mesh), its requests skipped since */
} SkinMesh;

/* One mesh's skinning (skin.comp): the kernel's Params at data[0], the palette after it, then
 * (validate) the CPU's own answer -- KhdaysG3dClipVertex[vertices]. Its rows' place in the output
 * arena is given out at request time: `clip_at` byte, the same as a row index (the draw's
 * KHDAYS_G3D_SKINNED `first`), `out_cull_at` the cull words' byte after the rows. */
typedef struct SkinRequest {
    uint32_t neutral_at, indices_at;
    int32_t vertices, joints;
    int32_t triangles;   /* the mesh's triangles (3 vertices each: rows, cull words) */
    int32_t ref_at;      /* 0: no reference */
    uint32_t clip_at, out_cull_at;
    int dispatched;
    const void *mesh_key; /* room_static: its mesh (reg_find), its key and its mode (LIT_*) */
    uint64_t lit_key;
    uint32_t lit_mode;
    int32_t one_joint; /* skin_fast: its mesh's */
    uint8_t data[]; /* SKIN_PARAMS_BYTES + joints*64 + [ref: vertices*40] */
} SkinRequest;

typedef struct SkinBatch {
    uint32_t serial; /* 0: free */
    int diffed, counted;
    uint32_t count, room;
    uint32_t vertices; /* the vertices skinned (the log's V) */
    uint32_t list_at;  /* skin_list: its slice's next free byte */
    SkinRoom out;      /* its pages' next free bytes (the rows are given out at request time) */
    float place[3];    /* the one-screen placement it was dispatched with (khdays_skin_nx_place: k, dx, dy) */
    int lean;          /* dispatched by skin_lean.comp (gpu_skin_needed) */
    int fast;          /* by skin_fast.comp, the same rows (skin_fast) */
    SkinRequest **req;
    /* the requests' memory: 256 KB chunks the requests are cut from in turn (a room asks for hundreds a frame:
     * one malloc each was a lock and a search each); freed whole with the batch. A chunk never moves */
    uint8_t **chunks;
    uint32_t nchunks, chunks_room, chunk_used;
} SkinBatch;

static struct {
    int on; /* opened: the setting asked for it and the GPU took it */
    DkMemBlock code, neutral, stage, out;
    DkShader shader;
    DkShader lean;  /* gpu_skin_needed: skin_lean.comp (the work only the drawn triangles need) */
    int lean_ready; /* it loaded */
    DkShader fast;  /* skin_fast: skin_fast.comp (a corner placed by one matrix) */
    int fast_ready;
    double kernel_ms[2];                         /* the window's GPU ms and vertices by kernel: [0] skin_lean, [1] skin_fast */
    uint64_t kernel_vertices[2];
    uint32_t kernel_frames[2];
    uint64_t clip_made, clip_shared, one_joints; /* the window's clip palettes made and shared, its one-joint meshes */
    uint32_t window_lean;           /* the window's frames dispatched by skin_lean.comp */
    DkGpuAddr neutral_gpu, stage_gpu, out_gpu;
    DkMemBlock lit;       /* room_static's light cache (GPU-only) */
    DkGpuAddr lit_gpu;
    uint32_t lit_used;
    uint64_t lit_fills, lit_uses, lit_rooms; /* the window's room requests filled, reusing, all */
    uint8_t *neutral_cpu, *stage_cpu, *out_cpu;
    uint32_t neutral_at;
    SkinMesh reg[MAX_REG];
    uint32_t nreg;
    SkinBatch batches[SKIN_BATCHES];
    SkinPages pages;     /* the output arena's, by batch */
    uint32_t most_pages; /* the window's largest batch */
    SkinBatch *building;  /* the game thread's pile */
    SkinBatch *submitted; /* the window thread's, between record and collect */
    uint32_t held;        /* the picture the window has: its rows stay (skin_keep.h) */
    int reg_overflow, request_overflow, dispatch_dropped;
    uint32_t carried_pictures, carried_requests; /* skin_carry: pictures that ran an earlier batch's requests */
    /* the window's totals (khdays_skin_nx_collect's) */
    uint32_t window_frames, window_meshes, window_vertices;
    double window_gpu_ms;
    uint32_t window_differing, window_compared; /* validate */
    uint64_t flat_launched, grid_would; /* skin_flat: the groups launched, and what the old grid would have */
    float window_worst;
    /* skin_list: the next request's list (the game thread's: set and taken there), whether the last one took it, and the
     * window's triangles asked, of those its meshes have */
    const uint32_t *list_indices;
    const unsigned char *list_out;
    uint32_t list_kept;
    int listed;
    uint64_t list_asked, list_whole;
    /* the CPU skin+clip the samples timed (khdays_skin_nx_cpu_sample): its cost a vertex, times the
     * vertices the kernel skinned, is the log's "CPU saved" */
    double saved_ms;
    uint32_t saved_vertices;
} skin;

static atomic_flag skin_lock = ATOMIC_FLAG_INIT;

static void lock(void)
{
    if (!atomic_flag_test_and_set_explicit(&skin_lock, memory_order_acquire)) {
        return;
    }
    {
        /* Contended (the window's thread holds it): only then is there a wait to measure. */
        const unsigned long long wait_at = khdays_waits_begin(); /* waits.h: `skin lock' */
        while (atomic_flag_test_and_set_explicit(&skin_lock, memory_order_acquire)) {
        }
        khdays_waits_end(KHDAYS_WAITS_SKIN, wait_at);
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
                        int vertex_alpha_blended, const float unlit_rgb[3], int32_t vertices, int32_t triangles,
                        const float viewport[4], uint32_t draw_attr)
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
    put_f32(data + 528, viewport[0]); /* finish_mod_polygon's placement of the rows */
    put_f32(data + 532, viewport[1]);
    put_f32(data + 536, viewport[2]);
    put_f32(data + 540, viewport[3]);
    put_u32(data + 544, draw_attr); /* the cull bits the backface rule reads (0x80 front, 0x40 back; 0x100:
                                     * the CPU applies the rule itself, skin.comp must not cull) */
    put_u32(data + 548, (uint32_t)triangles);
    if (joints > 0)
        memcpy(data + SKIN_PARAMS_BYTES, palette, (size_t)joints * SKIN_PALETTE_JOINT);
}

uint32_t khdays_skin_nx_scratch(void)
{
    const uint32_t *header = (const uint32_t *)skin_comp_dksh;
    const uint32_t *lean = (const uint32_t *)skin_lean_comp_dksh;
    const uint32_t *fast = (const uint32_t *)skin_fast_comp_dksh;
    uint32_t need, lean_need, fast_need;
    if (khdays_switch_settings()->gpu_skinning == 0)
        return 0;
    need = ((const uint32_t *)(skin_comp_dksh + header[4]))[5]; /* the program entry's 6th word */
    lean_need = ((const uint32_t *)(skin_lean_comp_dksh + lean[4]))[5];
    fast_need = ((const uint32_t *)(skin_fast_comp_dksh + fast[4]))[5];
    if (!khdays_switch_settings()->gpu_skin_needed)
        return need;
    need = lean_need > need ? lean_need : need;
    return khdays_switch_settings()->skin_fast && fast_need > need ? fast_need : need;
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
    skin.code = khdays_nx_make_code_block(device, skin_comp_dksh_size + skin_lean_comp_dksh_size + skin_fast_comp_dksh_size +
                                         3u * DK_SHADER_CODE_ALIGNMENT, 3,
                                     DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code);
    skin.neutral = khdays_nx_make_block(device, NEUTRAL_BYTES + LIST_BYTES, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    skin.stage = khdays_nx_make_block(device, STAGE_BYTES, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    skin.out = khdays_nx_make_block(device, OUT_BYTES, DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuUncached);
    if (skin.code == NULL || skin.neutral == NULL || skin.stage == NULL || skin.out == NULL ||
        !khdays_nx_load_shader(skin.code, skin_comp_dksh, skin_comp_dksh_size, &skin.shader, &code_at)) {
        log_present("gpu_skinning: the kernel or its buffers would not set up; the CPU skins as before");
        skin.neutral = skin.stage = skin.out = skin.code = NULL;
        return 0;
    }
    if (khdays_switch_settings()->gpu_skin_needed) {
        skin.lean_ready =
            khdays_nx_load_shader(skin.code, skin_lean_comp_dksh, skin_lean_comp_dksh_size, &skin.lean, &code_at);
        log_present("gpu_skin_needed: the lean kernel (skin_lean.comp, %u bytes, skin.comp %u) %s",
                    skin_lean_comp_dksh_size, skin_comp_dksh_size,
                    skin.lean_ready ? "loaded: only drawn triangles lit" : "would not load; skin.comp as before");
        if (skin.lean_ready && khdays_switch_settings()->skin_fast) {
            skin.fast_ready =
                khdays_nx_load_shader(skin.code, skin_fast_comp_dksh, skin_fast_comp_dksh_size, &skin.fast, &code_at);
            log_present("skin_fast: skin_fast.comp (%u bytes) %s", skin_fast_comp_dksh_size,
                        skin.fast_ready ? "loaded: a corner placed by one matrix" : "would not load; skin_lean.comp as before");
        }
    }
    skin.neutral_gpu = dkMemBlockGetGpuAddr(skin.neutral);
    /* room_static: the light cache (none: every room piece computed as before) */
    skin.lit = khdays_switch_settings()->room_static && skin.lean_ready
                   ? khdays_nx_make_block(device, LIT_BYTES, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached)
                   : NULL;
    skin.lit_gpu = skin.lit != NULL ? dkMemBlockGetGpuAddr(skin.lit) : 0;
    skin.lit_used = 0;
    log_present("room_static: the rooms' light cache %s", skin.lit != NULL ? "on (24 MB)" : "off");
    skin.stage_gpu = dkMemBlockGetGpuAddr(skin.stage);
    skin.out_gpu = dkMemBlockGetGpuAddr(skin.out);
    skin.neutral_cpu = (uint8_t *)dkMemBlockGetCpuAddr(skin.neutral);
    skin.stage_cpu = (uint8_t *)dkMemBlockGetCpuAddr(skin.stage);
    skin.out_cpu = (uint8_t *)dkMemBlockGetCpuAddr(skin.out);
    skin.on = 1;
    log_present("gpu_skinning: %s (one dispatch a frame; the finished rows the native 3D draws)",
                khdays_switch_settings()->gpu_skinning == 2 ? "validate" : "on");
    return 1;
}

/* ---- registration: a mesh's neutral vertices and indices, uploaded once (the game thread) ---- */

/* reg_hash: the registered meshes by their address (open addressing, the entry's index + 1, 0 empty), so a request
 * finds its mesh at once -- a KH2 world's rooms register thousands of pieces, each asked for every frame it is
 * drawn (the walk over every entry was most of a room's request cost). Rebuilt when an entry is removed. */
#define REG_HASH 8192u /* a power of two, twice MAX_REG */
static uint16_t reg_hash[REG_HASH];

static uint32_t reg_slot(const void *mesh)
{
    uint64_t k = (uint64_t)(uintptr_t)mesh;
    k ^= k >> 33;
    k *= 0xff51afd7ed558ccdull;
    k ^= k >> 33;
    return (uint32_t)k & (REG_HASH - 1u);
}

static void reg_hash_put(uint32_t index)
{
    uint32_t h = reg_slot(skin.reg[index].mesh);
    while (reg_hash[h] != 0)
        h = (h + 1u) & (REG_HASH - 1u);
    reg_hash[h] = (uint16_t)(index + 1u);
}

static void reg_hash_rebuild(void)
{
    uint32_t i;
    memset(reg_hash, 0, sizeof(reg_hash));
    for (i = 0; i < skin.nreg; ++i)
        reg_hash_put(i);
}

static SkinMesh *reg_find(const void *mesh)
{
    uint32_t h = reg_slot(mesh);
    while (reg_hash[h] != 0) {
        SkinMesh *m = &skin.reg[reg_hash[h] - 1u];
        if (m->mesh == mesh)
            return m;
        h = (h + 1u) & (REG_HASH - 1u);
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
        reg_hash_put(skin.nreg - 1u);
        m->neutral_at = skin.neutral_at;
        m->indices_at = skin.neutral_at + neutral_bytes;
        skin.neutral_at += neutral_bytes + index_bytes;
        {
            const uint32_t lit_bytes = ALIGN256((uint32_t)vertices * LIT_VERTEX);
            m->lit_at = LIT_NONE;
            if (skin.lit != NULL && skin.lit_used + lit_bytes <= LIT_BYTES) {
                m->lit_at = skin.lit_used;
                skin.lit_used += lit_bytes;
            }
        }
    }
    m->lit_valid = 0; /* (re)written: the cache is filled again before it is read */
    m->lit_key = 0;
    m->lit_misses = m->lit_skipped = 0;
    memcpy(skin.neutral_cpu + m->neutral_at, neutral, (size_t)vertices * SKIN_NEUTRAL_BYTES);
    if (triangles > 0)
        memcpy(skin.neutral_cpu + m->indices_at, indices, (size_t)triangles * 3u * 4u);
    m->one_joint = skin.fast_ready ? khdays_skin_one_joint(neutral, vertices) : KHDAYS_SKIN_MANY;
    m->vertices = vertices;
    m->triangles = triangles;
    unlock();
    return 1;
}

void khdays_skin_nx_forget(const void *mesh)
{
    uint32_t i;
    /* room_preload.cpp's dropped models: the entry is only a key (the arena's bytes stay, a
     * re-registered mesh takes a fresh place), removed under the lock every reader of it holds */
    lock();
    for (i = 0; i < skin.nreg; ++i) {
        if (skin.reg[i].mesh == mesh) {
            skin.reg[i] = skin.reg[--skin.nreg];
            reg_hash_rebuild(); /* the moved entry's index changed */
            break;
        }
    }
    unlock();
}

uint32_t khdays_skin_nx_room(void)
{
    uint32_t left;
    lock();
    left = NEUTRAL_BYTES - skin.neutral_at;
    unlock();
    return left;
}

/* ---- rows written as nothing (a request never dispatched: the draw's corners are identical) ---- */

static void degenerate_rows(uint32_t clip_at, uint32_t rows)
{
    static const float row[10] = {0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    uint8_t *at = skin.out_cpu + clip_at;
    for (uint32_t i = 0; i < rows; ++i) {
        memcpy(at + i * SKIN_CLIP_BYTES, row, sizeof(row));
    }
}

#define REQ_CHUNK (256u * 1024u)

/* `bytes` of batch b's request memory (16-aligned), or NULL: a chunk's rest, else a new chunk (a request bigger
 * than a chunk takes one of its own) */
static void *batch_alloc(SkinBatch *b, size_t bytes)
{
    const size_t need = (bytes + 15u) & ~(size_t)15u;
    if (b->nchunks == 0 || b->chunk_used + need > REQ_CHUNK) {
        const size_t size = need > REQ_CHUNK ? need : REQ_CHUNK;
        uint8_t *chunk;
        if (b->nchunks == b->chunks_room) {
            const uint32_t room = b->chunks_room ? b->chunks_room * 2u : 8u;
            uint8_t **grown = (uint8_t **)realloc(b->chunks, room * sizeof(uint8_t *));
            if (grown == NULL)
                return NULL;
            b->chunks = grown;
            b->chunks_room = room;
        }
        if ((chunk = (uint8_t *)malloc(size)) == NULL)
            return NULL;
        b->chunks[b->nchunks++] = chunk;
        b->chunk_used = need > REQ_CHUNK ? REQ_CHUNK : 0u; /* an oversized one leaves its chunk full */
        if (need > REQ_CHUNK)
            return chunk;
    }
    {
        void *at = b->chunks[b->nchunks - 1u] + b->chunk_used;
        b->chunk_used += (uint32_t)need;
        return at;
    }
}

/* ---- room_static's key: what a room piece's lit colours depend on, the same while the camera only moves ----
 *
 * skin_lean lights a vertex with n = normalize(U * normal) (U: `unskinned`'s 3x3, the model-view) against the
 * lights' vectors in the view's space. With U a similarity (s * Q, Q a rotation: no shear, one scale)
 * n . l = normal' . (Q^T l), so the lights' vectors taken into the model's space (U^T l / s) are what count; a
 * turn of the camera turns U and l together and leaves them. The rest is the material, the light colours, the
 * texture's offset and size (a scrolling texture changes it every frame: computed every frame, as before).
 * Returns 0 when U is not a similarity (no cache: computed as before). */
static uint64_t fnv(uint64_t h, const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

static int lit_key(const uint8_t *data, int32_t joints, uint64_t *key)
{
    float u[16];
    int32_t vec[3];
    uint32_t attr, lit;
    int32_t spec[3];
    uint64_t h = 1469598103934665603ull;
    double len[3], s2;
    memcpy(u, data, sizeof(u));
    for (int c = 0; c < 3; ++c)
        len[c] = (double)u[c * 4] * u[c * 4] + (double)u[c * 4 + 1] * u[c * 4 + 1] + (double)u[c * 4 + 2] * u[c * 4 + 2];
    s2 = len[0];
    if (!(s2 > 1e-12))
        return 0;
    for (int c = 0; c < 3; ++c) {
        if (fabs(len[c] / s2 - 1.0) > 1e-3)
            return 0; /* a scale differing by axis */
        for (int d = c + 1; d < 3; ++d) {
            const double dot = (double)u[c * 4] * u[d * 4] + (double)u[c * 4 + 1] * u[d * 4 + 1] +
                               (double)u[c * 4 + 2] * u[d * 4 + 2];
            if (fabs(dot) / s2 > 1e-3)
                return 0; /* a shear */
        }
    }
    /* a room's pieces hang on its bones (KH2 rooms have a skeleton): each bone's turn against U (U^T J / s^2,
     * the same while the camera only moves and the bone stays) -- a moving bone gives a new key */
    for (int32_t j = 0; j < joints; ++j) {
        float jm[16];
        int32_t q[9];
        memcpy(jm, data + SKIN_PARAMS_BYTES + (size_t)j * SKIN_PALETTE_JOINT, sizeof(jm));
        for (int a = 0; a < 3; ++a)
            for (int b = 0; b < 3; ++b) {
                const double r = ((double)u[a * 4] * jm[b * 4] + (double)u[a * 4 + 1] * jm[b * 4 + 1] +
                                  (double)u[a * 4 + 2] * jm[b * 4 + 2]) / s2;
                q[a * 3 + b] = (int32_t)lrint(r * 4096.0);
            }
        h = fnv(h, (const uint8_t *)q, sizeof(q));
    }
    memcpy(&attr, data + 128, 4);
    memcpy(&lit, data + 492, 4);
    memcpy(spec, data + 168, sizeof(spec));
    h = fnv(h, data + 128, 192 - 128); /* attr, colour, diffuse, ambient, specular, emission */
    h = fnv(h, data + 288, 468 - 288); /* the light colours, the shininess table and its switch */
    h = fnv(h, data + 476, 520 - 476); /* offset, texture size, lit, cull, sky, vertex alpha, unlit colour */
    if (lit != 0u && (attr & 0xfu) != 0u) {
        const double s = sqrt(s2);
        const int specular = spec[0] != 0 || spec[1] != 0 || spec[2] != 0;
        for (int i = 0; i < 4; ++i) {
            if ((attr & (1u << i)) == 0u)
                continue;
            for (int which = 0; which < (specular ? 2 : 1); ++which) {
                int64_t q[3];
                memcpy(vec, data + (which ? 240 : 192) + i * 12, sizeof(vec));
                for (int c = 0; c < 3; ++c) {
                    const double v = ((double)u[c * 4] * vec[0] + (double)u[c * 4 + 1] * vec[1] +
                                      (double)u[c * 4 + 2] * vec[2]) / s;
                    q[c] = (int64_t)llround(v * 256.0); /* 1/256 of a light unit: far below a colour step */
                }
                h = fnv(h, (const uint8_t *)q, sizeof(q));
            }
        }
    }
    *key = h != 0 ? h : 1u;
    return 1;
}

/* ---- requests: one mesh's skinning for this frame (the game thread, during the list's building) ---- */

void khdays_switch_skin_list(const uint32_t *indices, const unsigned char *out, uint32_t kept)
{
    skin.list_indices = indices;
    skin.list_out = out;
    skin.list_kept = kept;
}

int khdays_switch_skin_listed(void)
{
    return skin.listed;
}

int32_t khdays_skin_nx_request(const void *mesh, const void *palette, int32_t joints, const void *unskinned,
                               const void *proj, const void *material, const void *lights, float side_x, float side_y,
                               float offset_x, float offset_y, float tex_w, float tex_h, int lit, int cull, int sky,
                               int vertex_alpha_blended, const float unlit_rgb[3], const void *reference,
                               int32_t vertices, int32_t triangles, const float viewport[4], uint32_t draw_attr)
{
    const int validate = khdays_switch_settings()->gpu_skinning == 2;
    size_t ref_bytes = validate ? (size_t)vertices * SKIN_CLIP_BYTES : 0u;
    size_t bytes = SKIN_PARAMS_BYTES + (size_t)joints * SKIN_PALETTE_JOINT + ref_bytes;
    /* skin_list: this request's (taken whatever becomes of it: its arrays are the caller's for this call alone) */
    const uint32_t *const list_indices = skin.list_indices;
    const unsigned char *const list_out = skin.list_out;
    const uint32_t list_kept = skin.list_kept;
    uint32_t drawn = (uint32_t)triangles; /* the triangles skinned: the mesh's, or its list's */
    int listed = 0;
    uint32_t rows_bytes, clip_at, slot;
    SkinRequest *r;
    SkinBatch *b;
    SkinMesh *m;
    uint32_t i;
    skin.list_indices = NULL;
    skin.list_out = NULL;
    skin.list_kept = 0;
    skin.listed = 0;
    /* no joints (a room's mesh): every vertex takes `unskinned` (skin.comp mat_at), only with gpu_skin_static */
    if (vertices <= 0 || triangles <= 0 || joints < 0 || (joints == 0 && !khdays_switch_settings()->gpu_skin_static))
        return KHDAYS_HOST_SKIN_REFUSED_ARGS;
    lock();
    if (!skin.on) {
        unlock();
        return KHDAYS_HOST_SKIN_REFUSED_CLOSED;
    }
    if ((m = reg_find(mesh)) == NULL || m->vertices != vertices || m->triangles != triangles) {
        unlock();
        return KHDAYS_HOST_SKIN_REFUSED_UNREGISTERED;
    }
    if (skin.building == NULL) {
        for (i = 0; i < SKIN_BATCHES; ++i) {
            if (skin.batches[i].serial == 0) {
                skin.building = &skin.batches[i];
                skin.building->count = 0;
                skin.building->vertices = 0;
                skin.building->diffed = skin.building->counted = 0;
                memset(&skin.building->out, 0, sizeof(skin.building->out));
                skin.building->list_at = LIST_AT(i);
                break;
            }
        }
    }
    b = skin.building;
    if (b == NULL) {
        skin.request_overflow = 1;
        unlock();
        return KHDAYS_HOST_SKIN_REFUSED_NO_BATCH;
    }
    slot = (uint32_t)(b - skin.batches);
    if ((r = (SkinRequest *)batch_alloc(b, sizeof(SkinRequest) + bytes)) == NULL) {
        unlock();
        return KHDAYS_HOST_SKIN_REFUSED_MEMORY;
    }
    r->neutral_at = m->neutral_at;
    r->indices_at = m->indices_at;
    r->vertices = vertices;
    r->joints = joints;
    r->ref_at = validate ? (int32_t)(SKIN_PARAMS_BYTES + (size_t)joints * SKIN_PALETTE_JOINT) : 0;
    r->dispatched = 0;
    pack_params(r->data, palette, joints, unskinned, proj, material, lights, side_x, side_y, offset_x, offset_y,
                tex_w, tex_h, lit, cull, sky, vertex_alpha_blended, unlit_rgb, vertices, triangles, viewport,
                draw_attr);
    if (validate) {
        memcpy(r->data + r->ref_at, reference, (size_t)vertices * SKIN_CLIP_BYTES);
    }
    /* room_static: a room piece reads its kept colours when the cache holds this key (a dispatched fill), else
     * fills it; never with validate (the CPU's own rows compared) nor for a sky */
    r->mesh_key = mesh;
    r->one_joint = m->one_joint;
    r->lit_key = 0;
    r->lit_mode = LIT_NORMAL;
    /* a mesh whose key changed at its last 4 fills (a walking character, a moving piece) is computed as before,
     * tried again every 64th request */
    if (skin.lit != NULL && joints <= 64 && !sky && !validate && m->lit_at != LIT_NONE &&
        khdays_switch_settings()->room_static && (m->lit_misses < 4 || (++m->lit_skipped & 63u) == 0u)) {
        uint64_t key;
        if (lit_key(r->data, joints, &key)) {
            r->lit_key = key;
            if (m->lit_valid && m->lit_key == key) {
                r->lit_mode = LIT_USE;
                m->lit_misses = 0;
            } else {
                r->lit_mode = LIT_FILL;
                if (m->lit_key != key) {
                    if (m->lit_key != 0 && m->lit_misses < 255u)
                        ++m->lit_misses;
                    m->lit_key = key;
                    m->lit_valid = 0; /* valid again once this fill is dispatched alone (record) */
                }
            }
        }
    }
    put_u32(r->data + 552, r->lit_mode);
    put_u32(r->data + 556, r->lit_mode != LIT_NORMAL ? m->lit_at : 0u);
    /* skin_list: the triangles in the view alone. Not a fill: it keeps every corner's light for the pictures that turn the
     * camera (the next one, the light kept, asks for its list) */
    if (list_indices != NULL && list_out != NULL && !validate && khdays_switch_settings()->skin_list &&
        r->lit_mode != LIT_FILL && list_kept > 0u && list_kept < (uint32_t)triangles &&
        list_kept <= (LIST_AT(slot) + LIST_SLICE - b->list_at) / 12u) {
        listed = 1;
        drawn = list_kept;
    }
    /* the rows this mesh's triangles take, now: the draw's KHDAYS_G3D_SKINNED records name them while
     * the list is built, before the window thread dispatches */
    rows_bytes = drawn * 3u * SKIN_CLIP_BYTES;
    /* the next request's rows start on a whole row: the draw names them by row (clip_at / SKIN_CLIP_BYTES),
     * and the cull words (4 bytes a triangle) would leave the next start between two rows */
    clip_at = khdays_skin_pages_take(&skin.pages, &b->out, slot, rows_bytes + drawn * SKIN_CULL_BYTES);
    if (clip_at == 0u) {
        skin.request_overflow = 1;
        unlock();
        return KHDAYS_HOST_SKIN_REFUSED_ARENA;
    }
    skin.most_pages = b->out.pages > skin.most_pages ? b->out.pages : skin.most_pages;
    /* the rows as nothing until the kernel writes them (three identical corners a triangle: nothing
     * drawn) -- a request whose dispatch is lost must not show the last batch's rows. skin_noblank (with
     * skin_carry): not written here -- every request a drawn picture names is dispatched (skin_carry runs a
     * skipped picture's), and the few never run are blanked when their batch is freed (khdays_skin_nx_shown).
     * The blank was every row written and flushed by the CPU: a KH2 room's biggest per-piece cost */
    if (!(khdays_switch_settings()->skin_carry && khdays_switch_settings()->skin_noblank))
        degenerate_rows(clip_at, drawn * 3u);
    r->triangles = (int32_t)drawn;
    r->clip_at = clip_at;
    r->out_cull_at = clip_at + rows_bytes;
    if (listed) {
        const uint32_t made =
            khdays_skin_list((uint32_t *)(void *)(skin.neutral_cpu + b->list_at), drawn, list_indices, list_out,
                             (uint32_t)triangles);
        r->indices_at = b->list_at;
        b->list_at += drawn * 12u;
        put_u32(r->data + 548, drawn);
        if (made < drawn) { /* fewer than said: the rest corners of one point, nothing drawn */
            memset(skin.neutral_cpu + r->indices_at + made * 12u, 0, (size_t)(drawn - made) * 12u);
        }
    }
    if (b->count == b->room) {
        uint32_t room = b->room ? b->room * 2u : 32u;
        SkinRequest **grown = (SkinRequest **)realloc(b->req, room * sizeof(SkinRequest *));
        if (grown == NULL) {
            /* (r stays in the batch's chunk, freed with it) */
            unlock();
            return KHDAYS_HOST_SKIN_REFUSED_MEMORY;
        }
        b->req = grown;
        b->room = room;
    }
    b->req[b->count++] = r;
    b->vertices += (uint32_t)vertices;
    skin.listed = listed;
    skin.list_asked += drawn;
    skin.list_whole += (uint32_t)triangles;
    unlock();
    return (int32_t)(clip_at / SKIN_CLIP_BYTES);
}

/* the rows of batch `b` written by the CPU, seen by the GPU: its pages */
static void flush_batch(const SkinBatch *b)
{
    const uint8_t mine = (uint8_t)(b - skin.batches + 1);
    uint32_t i;
    for (i = 0; i < SKIN_PAGES; ++i) {
        if (skin.pages.owner[i] == mine) {
            const uint32_t from = i * SKIN_PAGE_BYTES;
            const int last = b->out.at > from && b->out.at <= from + SKIN_PAGE_BYTES; /* the run being filled: up to there */
            armDCacheFlush(skin.out_cpu + from, last ? b->out.at - from : SKIN_PAGE_BYTES);
        }
    }
}

/* the requests' rows and the requests themselves, gone (the batch's pages of the arena are free again:
 * the fence has passed, the GPU is done with them) */
static void free_batch(SkinBatch *b)
{
    uint32_t j;
    khdays_skin_pages_free(&skin.pages, (uint32_t)(b - skin.batches));
    for (j = 0; j < b->nchunks; ++j) {
        free(b->chunks[j]); /* the requests were cut from these (batch_alloc) */
    }
    free(b->chunks);
    free(b->req);
    memset(b, 0, sizeof(*b));
}

void khdays_skin_nx_hold(uint32_t serial)
{
    lock();
    skin.held = serial;
    unlock();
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
            free_batch(skin.building); /* empty: give the slot back */
            skin.building = NULL;
        }
    }
    /* batches five frames behind are never dispatched again (the early 3D may re-record one): their
     * rows become nothing, so a draw of one of them shows no ghost of the slot's last batch */
    for (i = 0; i < SKIN_BATCHES; ++i) {
        SkinBatch *b = &skin.batches[i];
        if (b->serial != 0 && b != skin.submitted && b != skin.building &&
            khdays_skin_batch_done(b->serial, khdays_display_3d_serial(), skin.held)) {
            uint32_t j;
            /* skin_noblank: only the requests never dispatched (their rows were never the kernel's; a dispatched
             * one's rows are its own triangles, already drawn) -- the slot's next batch claims its rows anew */
            const int noblank = khdays_switch_settings()->skin_carry && khdays_switch_settings()->skin_noblank;
            int wrote = 0;
            for (j = 0; j < b->count; ++j) {
                if (noblank && b->req[j]->dispatched)
                    continue;
                degenerate_rows(b->req[j]->clip_at, (uint32_t)b->req[j]->triangles * 3u);
                wrote = 1;
            }
            if (wrote)
                flush_batch(b);
            free_batch(b);
        }
    }
    unlock();
}

/* ---- the window thread: one dispatch of the batch this frame's package names ---- */

/* the one-screen picture's placement of the 3D (onescreen_switch.c's place_all: x' = k x + dx, y' = k y + dy
 * in the DS's dots), set before each picture's 3D is recorded */
static float skin_place[3] = {1.0f, 0.0f, 0.0f};

void khdays_skin_nx_place(float k, float dx, float dy)
{
    skin_place[0] = k;
    skin_place[1] = dx;
    skin_place[2] = dy;
}

/* finish_mod_polygon's viewport (x1, y1, vw, vh) with the placement folded in: the rows come out where
 * place_all would have moved the CPU's (y is 192 - ..., hence y1's own form) */
static void placed_viewport(const float in[4], float out[4], const float place[3])
{
    const float k = place[0];
    out[0] = k * in[0] + place[1];
    out[1] = k * in[1] + 192.0f - 192.0f * k - place[2];
    out[2] = k * in[2];
    out[3] = k * in[3];
}

/* CUT3D (gpu3d_trim's exact-equality guard): the bytes khdays_skin_nx_record would dispatch for
 * `serial` -- each request's own fields and data (its params, palette and reference) in order, the
 * placement last -- copied into out (room bytes), and the bytes they need returned (a size call
 * when out is NULL). 0: there is no batch to dispatch. Field by field, never the struct as it
 * lies: its padding holds whatever the allocator left (the memcmp lesson). */
uint32_t khdays_skin_nx_batch_bytes(uint32_t serial, void *out, uint32_t room)
{
    SkinBatch *b = NULL;
    uint32_t need = 0, i;
    if (!skin.on) {
        return 0;
    }
    lock();
    for (i = 0; i < SKIN_BATCHES; ++i) {
        if (skin.batches[i].serial == serial && skin.batches[i].count > 0) {
            b = &skin.batches[i];
            break;
        }
    }
    if (b == NULL) {
        unlock();
        return 0;
    }
    for (i = 0; i < b->count; ++i) {
        const SkinRequest *r = b->req[i];
        const uint32_t data_bytes = SKIN_PARAMS_BYTES + (uint32_t)r->joints * SKIN_PALETTE_JOINT +
                                    (r->ref_at != 0 ? (uint32_t)r->vertices * SKIN_CLIP_BYTES : 0u);
        const uint32_t row_bytes = 9u * 4u + data_bytes;
        if (out != NULL && need + row_bytes <= room) {
            uint8_t *at = (uint8_t *)out + need;
            uint32_t fields[9];
            fields[0] = r->neutral_at;
            fields[1] = r->indices_at;
            fields[2] = (uint32_t)r->vertices;
            fields[3] = (uint32_t)r->joints;
            fields[4] = (uint32_t)r->triangles;
            fields[5] = (uint32_t)r->ref_at;
            fields[6] = r->clip_at;
            fields[7] = r->out_cull_at;
            fields[8] = (uint32_t)r->dispatched;
            memcpy(at, fields, sizeof fields);
            memcpy(at + sizeof fields, r->data, data_bytes);
        }
        need += row_bytes;
    }
    if (out != NULL && need + 3u * 4u <= room) {
        memcpy((uint8_t *)out + need, skin_place, 3u * 4u);
    }
    need += 3u * 4u;
    unlock();
    return need;
}

void khdays_skin_nx_record(DkCmdBuf cmd, uint32_t serial, DkGpuAddr stamp)
{
    const DkShader *shaders[1];
    SkinBatch *b = NULL;
    /* skin_carry: the batches before this picture's whose requests never ran. The game draws the next picture's
     * first models between a SwapBuffers and the VBlank that seals the batch (gfx/g3d_geometry.c swap_buffers: the
     * next list starts at once), so those requests are sealed with the picture before; when the window skips that
     * picture (a merge, a hitch: a cutscene's start) they were never dispatched and the next picture drew them
     * blank -- the room gone for a frame, the CPU's sky alone left: the green flash. Their rows are their own
     * (each batch its own slot of the arena), so they run in this dispatch with this picture's. */
    SkinBatch *batches[SKIN_BATCHES];
    uint32_t nbatches = 0, carried = 0;
    uint32_t i, k, at, count, max_triangles = 0, flat_groups = 0;
    DkBufExtents bufs[5];
    /* skin_flat: each table entry's triangles, for the group map (the stage is uncached: not read back) */
    static uint32_t *entry_triangles;
    static uint32_t entry_room;
    /* room_static: each table entry's request and its params' byte in the stage (the same room as above) */
    static SkinRequest **entry_reqs;
    static uint32_t *entry_params;
    if (!skin.on)
        return;
    lock();
    for (i = 0; i < SKIN_BATCHES; ++i) {
        if (skin.batches[i].serial == serial && skin.batches[i].count > 0) {
            b = &skin.batches[i];
            break;
        }
    }
    if (khdays_switch_settings()->skin_carry) {
        /* the older sealed batches with a request not yet run, oldest first (serials only grow) */
        for (;;) {
            SkinBatch *oldest = NULL;
            for (i = 0; i < SKIN_BATCHES; ++i) {
                SkinBatch *c = &skin.batches[i];
                uint32_t j;
                int waiting = 0;
                /* (within 3 pictures: khdays_skin_nx_shown frees a batch 5 behind, never one the GPU may still run) */
                if (c == b || c->serial == 0 || c->count == 0 || (int32_t)(c->serial - serial) >= 0 ||
                    serial - c->serial > 3u)
                    continue;
                for (k = 0; k < nbatches; ++k)
                    waiting |= batches[k] == c ? 2 : 0;
                if (waiting)
                    continue;
                for (j = 0; j < c->count && !waiting; ++j)
                    waiting = !c->req[j]->dispatched;
                if (waiting && (oldest == NULL || (int32_t)(c->serial - oldest->serial) < 0))
                    oldest = c;
            }
            if (oldest == NULL)
                break;
            batches[nbatches++] = oldest;
        }
    }
    if (b == NULL && nbatches == 0) {
        /* greendiag: a picture whose requests' batch is not here (its skinned rows stay blank: only the CPU's
         * polygons, a room's sky among them, are seen) */
        static unsigned said;
        int any = 0;
        for (i = 0; i < SKIN_BATCHES; ++i) {
            any |= skin.batches[i].count > 0;
        }
        if (any && said < 200u) {
            ++said;
            log_present("greendiag: picture serial %u found no skin batch (batches: %u/%u %u/%u %u/%u %u/%u %u/%u "
                        "%u/%u %u/%u %u/%u serial/count, building %d)",
                        serial, skin.batches[0].serial, skin.batches[0].count, skin.batches[1].serial,
                        skin.batches[1].count, skin.batches[2].serial, skin.batches[2].count, skin.batches[3].serial,
                        skin.batches[3].count, skin.batches[4].serial, skin.batches[4].count, skin.batches[5].serial,
                        skin.batches[5].count, skin.batches[6].serial, skin.batches[6].count, skin.batches[7].serial,
                        skin.batches[7].count, skin.building != NULL ? (int)(skin.building - skin.batches) : -1);
        }
        unlock();
        return;
    }
    if (b != NULL)
        batches[nbatches++] = b; /* this picture's own, last: every one of its requests (a re-record runs them again) */
    /* the dispatch's table at the stage's byte 0, then each mesh's palette and constants (the stage is
     * CPU-uncached: written here, the GPU reads it at once) */
    count = 0;
    for (k = 0; k < nbatches; ++k) {
        SkinBatch *c = batches[k];
        uint32_t j;
        for (j = 0; j < c->count; ++j)
            count += (c == b || !c->req[j]->dispatched) ? 1u : 0u;
    }
    int dropped_blank = 0;
    const int fast = skin.fast_ready;
    {
        const uint32_t wanted = count;
        uint32_t made = 0;
        /* skin_fast: the last request's palette and clip palette in the stage, taken by the next one when they are
         * the same (a model's meshes share its pose) */
        const SkinRequest *before = NULL;
        uint32_t palette_was = 0, clip_was = 0;
        at = TABLE_FIRST + wanted * TABLE_ENTRY;
        for (k = 0; k < nbatches && made < wanted; ++k) {
            SkinBatch *c = batches[k];
            uint32_t j;
            memcpy(c->place, skin_place, sizeof(c->place));
            for (j = 0; j < c->count; ++j) {
                SkinRequest *r = c->req[j];
                uint32_t palette_bytes = (uint32_t)r->joints * SKIN_PALETTE_JOINT;
                uint8_t *entry = skin.stage_cpu + TABLE_FIRST + made * TABLE_ENTRY;
                if (c != b && r->dispatched)
                    continue;
                const uint32_t clip_bytes = fast ? palette_bytes + SKIN_PALETTE_JOINT : 0u;
                if (at + palette_bytes + clip_bytes + SKIN_PARAMS_BYTES > STAGE_BYTES) {
                    /* no room in the stage: the requests left over draw nothing (their rows stay degenerate;
                     * skin_noblank's were never blanked: blanked now, flushed below) */
                    skin.dispatch_dropped += (int)(wanted - made);
                    if (khdays_switch_settings()->skin_carry && khdays_switch_settings()->skin_noblank) {
                        uint32_t kk, jj;
                        for (kk = k; kk < nbatches; ++kk) {
                            SkinBatch *d = batches[kk];
                            for (jj = kk == k ? j : 0u; jj < d->count; ++jj) {
                                if (d == b || !d->req[jj]->dispatched)
                                    degenerate_rows(d->req[jj]->clip_at, (uint32_t)d->req[jj]->triangles * 3u);
                            }
                        }
                        dropped_blank = 1;
                    }
                    k = nbatches;
                    break;
                }
                put_u32(entry + E_NEUTRAL, r->neutral_at);
                put_u32(entry + E_INDICES, r->indices_at);
                if (!fast) {
                    put_u32(entry + E_PALETTE, at);
                    memcpy(skin.stage_cpu + at, r->data + SKIN_PARAMS_BYTES, palette_bytes);
                    at += palette_bytes;
                } else {
                    const int same = before != NULL && before->joints == r->joints &&
                                     memcmp(before->data + SKIN_PARAMS_BYTES, r->data + SKIN_PARAMS_BYTES, palette_bytes) == 0;
                    if (!same) {
                        palette_was = at;
                        memcpy(skin.stage_cpu + at, r->data + SKIN_PARAMS_BYTES, palette_bytes);
                        at += palette_bytes;
                    }
                    put_u32(entry + E_PALETTE, palette_was);
                    /* `unskinned` and the projection (bytes 0-127), and whether it is a sky */
                    if (!same || memcmp(before->data, r->data, 128) != 0 || memcmp(before->data + 500, r->data + 500, 4) != 0) {
                        float proj[16], joint[16], clip[16];
                        uint32_t sky;
                        memcpy(proj, r->data + 64, sizeof(proj));
                        memcpy(&sky, r->data + 500, 4);
                        clip_was = at;
                        for (int32_t jt = 0; jt <= r->joints; ++jt) {
                            memcpy(joint, jt < r->joints ? r->data + SKIN_PARAMS_BYTES + (size_t)jt * SKIN_PALETTE_JOINT : r->data,
                                   sizeof(joint));
                            khdays_skin_clip_matrix(proj, joint, sky != 0u, clip);
                            memcpy(skin.stage_cpu + at, clip, sizeof(clip));
                            at += SKIN_PALETTE_JOINT;
                        }
                        ++skin.clip_made;
                    } else {
                        ++skin.clip_shared;
                    }
                    before = r;
                }
                put_u32(entry + E_PARAMS, at);
                memcpy(skin.stage_cpu + at, r->data, SKIN_PARAMS_BYTES);
                {
                    float vp[4], placed[4];
                    memcpy(vp, r->data + 528, sizeof(vp));
                    placed_viewport(vp, placed, c->place);
                    memcpy(skin.stage_cpu + at + 528, placed, sizeof(placed));
                }
                if (fast) {
                    /* two words of the stage's copy skin_lean and skin_fast never read as they were (cull, the vertex count) */
                    uint32_t one = 0u;
                    if (r->one_joint != KHDAYS_SKIN_MANY) {
                        one = clip_was + (uint32_t)(r->one_joint < r->joints ? r->one_joint : r->joints) * SKIN_PALETTE_JOINT;
                        ++skin.one_joints;
                    }
                    put_u32(skin.stage_cpu + at + 496u, clip_was);
                    put_u32(skin.stage_cpu + at + 520u, one);
                }
                at += SKIN_PARAMS_BYTES;
                put_u32(entry + E_OUT_ROWS, r->clip_at);
                put_u32(entry + E_OUT_CULL, r->out_cull_at);
                put_u32(entry + E_TRIANGLES, (uint32_t)r->triangles);
                put_u32(entry + E_JOINTS, (uint32_t)r->joints);
                if (made >= entry_room) {
                    const uint32_t room = entry_room ? entry_room * 2u : 1024u;
                    uint32_t *grown = (uint32_t *)realloc(entry_triangles, room * sizeof(uint32_t));
                    SkinRequest **grown_reqs = (SkinRequest **)realloc(entry_reqs, room * sizeof(SkinRequest *));
                    uint32_t *grown_params = (uint32_t *)realloc(entry_params, room * sizeof(uint32_t));
                    if (grown != NULL)
                        entry_triangles = grown;
                    if (grown_reqs != NULL)
                        entry_reqs = grown_reqs;
                    if (grown_params != NULL)
                        entry_params = grown_params;
                    if (grown != NULL && grown_reqs != NULL && grown_params != NULL)
                        entry_room = room;
                }
                if (made < entry_room) {
                    entry_triangles[made] = (uint32_t)r->triangles;
                    entry_reqs[made] = r;
                    entry_params[made] = at - SKIN_PARAMS_BYTES; /* the params were just copied there */
                }
                r->dispatched = 1;
                carried += c != b ? 1u : 0u;
                ++made;
                if ((uint32_t)r->triangles > max_triangles)
                    max_triangles = (uint32_t)r->triangles;
            }
        }
        count = made;
    }
    if (carried != 0u) {
        static unsigned carry_lines;
        ++skin.carried_pictures;
        skin.carried_requests += carried;
        if (carry_lines < 40u) {
            ++carry_lines;
            log_present("skin_carry: picture serial %u ran %u requests an earlier batch never ran (%u batches)", serial,
                        carried, nbatches - (b != NULL ? 1u : 0u));
        }
    }
    if (count == 0 && dropped_blank) {
        for (k = 0; k < nbatches; ++k) {
            flush_batch(batches[k]);
        }
    }
    if (count > 0) {
        /* the request-time rows written on the game thread's core, made visible before the dispatch (each batch's
         * own slot) */
        for (k = 0; k < nbatches; ++k) {
            flush_batch(batches[k]);
            batches[k]->lean = skin.lean_ready;
            batches[k]->fast = fast;
        }
        put_u32(skin.stage_cpu + TABLE_AT, count);
        /* room_static: a mesh filled in this dispatch is filled by every request of it here (a reuse beside a
         * fill would read what the fill is writing: a carried picture's fill with this one's reuse) -- and its
         * cache is valid from now on only when all those fills were for the key it now holds */
        if (skin.lit != NULL) {
            uint32_t e, f;
            if (entry_room < count) {
                /* no list (out of memory for it): no cache trusted from here, every piece fills again */
                for (e = 0; e < skin.nreg; ++e)
                    skin.reg[e].lit_valid = 0;
            } else {
                for (e = 0; e < count; ++e) {
                    SkinRequest *r = entry_reqs[e];
                    if (r->lit_mode != LIT_NORMAL)
                        ++skin.lit_rooms;
                    if (r->lit_mode != LIT_FILL)
                        continue;
                    ++skin.lit_fills;
                    for (f = 0; f < count; ++f) {
                        SkinRequest *o = entry_reqs[f];
                        if (o->mesh_key == r->mesh_key && o->lit_mode == LIT_USE)
                            put_u32(skin.stage_cpu + entry_params[f] + 552u, LIT_FILL);
                    }
                }
                for (e = 0; e < count; ++e) {
                    SkinRequest *r = entry_reqs[e];
                    SkinMesh *m;
                    int alone = 1;
                    if (r->lit_mode == LIT_USE)
                        ++skin.lit_uses;
                    if (r->lit_mode != LIT_FILL || (m = reg_find(r->mesh_key)) == NULL)
                        continue;
                    for (f = 0; f < count && alone; ++f) {
                        const SkinRequest *o = entry_reqs[f];
                        if (o->mesh_key == r->mesh_key && o->lit_mode == LIT_FILL && o->lit_key != m->lit_key)
                            alone = 0; /* another key's fill beside it: the cache holds a mix */
                    }
                    m->lit_valid = alone && r->lit_key == m->lit_key;
                }
            }
        }
        /* skin_flat: skin_lean's grid one group per 64 of a request's triangles (a map at the stage's end: the
         * request and its first triangle, two words a group), not the largest request's groups times the requests
         * -- a room's 140 pieces of 2 to 5000 triangles launched mostly empty groups (22 Dec: 4-5.5 ms of the GPU
         * a frame in Twilight Town). The header's words 4 and 8: the map's byte and its groups (0: the old grid) */
        put_u32(skin.stage_cpu + TABLE_AT + 4u, 0u);
        put_u32(skin.stage_cpu + TABLE_AT + 8u, 0u);
        if (skin.lean_ready && khdays_switch_settings()->skin_flat && entry_room >= count) {
            uint32_t groups = 0, map_at = (at + 15u) & ~15u, e;
            for (e = 0; e < count; ++e)
                groups += (entry_triangles[e] + 63u) >> 6;
            if (groups > 0u && map_at + groups * 8u <= STAGE_BYTES) {
                uint8_t *w = skin.stage_cpu + map_at;
                for (e = 0; e < count; ++e) {
                    uint32_t first;
                    for (first = 0; first < entry_triangles[e]; first += 64u) {
                        put_u32(w, e);
                        put_u32(w + 4u, first);
                        w += 8u;
                    }
                }
                put_u32(skin.stage_cpu + TABLE_AT + 4u, map_at);
                put_u32(skin.stage_cpu + TABLE_AT + 8u, groups);
                flat_groups = groups;
            }
        }
        shaders[0] = fast ? &skin.fast : skin.lean_ready ? &skin.lean : &skin.shader;
        dkCmdBufBindShaders(cmd, DkStageFlag_Compute, shaders, 1);
        dkCmdBufReportCounter(cmd, DkCounter_Timestamp, stamp);
        bufs[0].addr = skin.neutral_gpu;
        bufs[0].size = NEUTRAL_BYTES + LIST_BYTES;
        bufs[1].addr = skin.stage_gpu;
        bufs[1].size = STAGE_BYTES;
        bufs[2].addr = skin.out_gpu; /* the rows, whole arena: the entries' row bytes index it */
        bufs[2].size = OUT_BYTES;
        bufs[3].addr = skin.out_gpu; /* the cull words, the same arena at their own bytes */
        bufs[3].size = OUT_BYTES;
        /* room_static's light cache (none: the rows' arena, never read -- every mode there is LIT_NORMAL) */
        bufs[4].addr = skin.lit != NULL ? skin.lit_gpu : skin.out_gpu;
        bufs[4].size = skin.lit != NULL ? LIT_BYTES : OUT_BYTES;
        dkCmdBufBindStorageBuffers(cmd, DkStage_Compute, 0, bufs, 5);
        skin.grid_would += (uint64_t)((max_triangles + 63u) / 64u) * count;
        if (flat_groups != 0u) {
            dkCmdBufDispatchCompute(cmd, flat_groups, 1, 1); /* skin_flat */
            skin.flat_launched += flat_groups;
        } else {
            dkCmdBufDispatchCompute(cmd, (max_triangles + 63u) / 64u, count, 1);
            skin.flat_launched += (uint64_t)((max_triangles + 63u) / 64u) * count;
        }
        /* the rows the native 3D's draws read after this (and validate reads back) */
        dkCmdBufBarrier(cmd, DkBarrier_Full, DkInvalidateFlags_Image);
        dkCmdBufReportCounter(cmd, DkCounter_Timestamp, stamp + 16u);
        skin.submitted = b != NULL ? b : batches[nbatches - 1];
    } else {
        skin.submitted = NULL;
    }
    unlock();
}

int khdays_skin_nx_arena(DkGpuAddr *addr, uint32_t *size)
{
    if (!skin.on)
        return 0;
    *addr = skin.out_gpu;
    *size = OUT_BYTES;
    return 1;
}

/* ---- the window thread, after the fence: validate, count, and every window's line ---- */

/* finish_mod_polygon's placement of one row (g3d_geometry.c), the reference's own answer brought to
 * the space the kernel writes: screen x and y, z / w, w the DS's own, the rest as they came. */
static void place_ref(const float *in, float *out, const float *vp)
{
    const float w = in[3] != 0.0f ? in[3] : 1.0f / 4096.0f;
    out[0] = (in[0] + w) * vp[2] / (2.0f * w) + vp[0];
    out[1] = 192.0f - ((in[1] + w) * vp[3] / (2.0f * w) + vp[1]);
    out[2] = (in[2] > w * 0.9999f ? w * 0.9999f : in[2]) / w; /* MOD_FAR */
    out[3] = w * 4096.0f;
    out[4] = in[4];
    out[5] = in[5];
    out[6] = in[6];
    out[7] = in[7];
    out[8] = in[8];
    out[9] = in[9];
}

/* finish_mod_polygon's backface rule (g3d_geometry.c's det of the three clip rows): 1 when the CPU's
 * finish would leave the triangle out. The trust bit (0x100: the CPU applies the rule at record time,
 * models.cpp's key pass) leaves every triangle in -- the record set, not the rows, carries the rule. */
static int ref_culled(const float *v0, const float *v1, const float *v2, uint32_t draw_attr)
{
    double det;
    int front;
    if (draw_attr & 0x100u)
        return 0;
    det = (double)v0[0] * ((double)v1[1] * v2[3] - (double)v2[1] * v1[3]) -
          (double)v1[0] * ((double)v0[1] * v2[3] - (double)v2[1] * v0[3]) +
          (double)v2[0] * ((double)v0[1] * v1[3] - (double)v1[1] * v0[3]);
    front = det > 0;
    return det != 0 && ((front && !(draw_attr & 0x80u)) || (!front && !(draw_attr & 0x40u)));
}

static void validate_batch(SkinBatch *b)
{
    uint32_t i, t, c;
    flush_batch(b);
    for (i = 0; i < b->count; ++i) {
        SkinRequest *r = b->req[i];
        const float *ref;
        const uint32_t *indices = (const uint32_t *)(skin.neutral_cpu + r->indices_at);
        float vp[4], raw_vp[4];
        uint32_t draw_attr;
        float sides[2];
        if (r->ref_at == 0 || !r->dispatched)
            continue;
        ref = (const float *)(r->data + r->ref_at);
        memcpy(raw_vp, r->data + 528, sizeof(raw_vp));
        placed_viewport(raw_vp, vp, b->place); /* as the dispatch placed them */
        memcpy(&draw_attr, r->data + 544, 4);
        memcpy(sides, r->data + 468, sizeof(sides)); /* the request's side_x, side_y (pack_params) */
        for (t = 0; t < (uint32_t)r->triangles; ++t) {
            const uint32_t *idx = indices + t * 3u;
            const uint32_t *out_cull = (const uint32_t *)(skin.out_cpu + r->out_cull_at);
            int culled, differs;
            if (idx[0] >= (uint32_t)r->vertices || idx[1] >= (uint32_t)r->vertices ||
                idx[2] >= (uint32_t)r->vertices) {
                continue;
            }
            culled = ref_culled(ref + idx[0] * 10u, ref + idx[1] * 10u, ref + idx[2] * 10u, draw_attr);
            differs = (out_cull[t] != 0u) != (culled != 0);
            /* skin_lean.comp writes a triangle wholly past a view side as nothing (skin_needed.h): no rows to
             * compare, the hardware clipped it to nothing before too */
            if (!culled && !(b->lean && khdays_skin_outside(ref + idx[0] * 10u, ref + idx[1] * 10u,
                                                            ref + idx[2] * 10u, sides[0], sides[1]))) {
                for (c = 0; c < 3; ++c) {
                    float want[10];
                    /* read where the draw reads: the row the request handed out, not its byte */
                    const float *got = (const float *)(skin.out_cpu + (r->clip_at / SKIN_CLIP_BYTES) * SKIN_CLIP_BYTES +
                                                       (t * 3u + c) * SKIN_CLIP_BYTES);
                    place_ref(ref + idx[c] * 10u, want, vp);
                    for (int f = 0; f < 10; ++f) {
                        const float d = got[f] > want[f] ? got[f] - want[f] : want[f] - got[f];
                        const float scaled = d / (1e-3f + 1e-4f * (want[f] < 0.0f ? -want[f] : want[f]));
                        if (scaled > skin.window_worst)
                            skin.window_worst = scaled;
                        if (scaled > 1.0f)
                            differs = 1;
                    }
                }
            }
            if (differs)
                skin.window_differing += 3u;
            skin.window_compared += 3u;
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
    /* the batch stays (khdays_skin_nx_shown frees it five lists on): a picture recorded again -- the early
     * 3D dropped for the shapes it guessed wrong -- dispatches it again, with its own placement; freed here,
     * the next list's requests took its slot and blanked the same rows before that draw */
    if (b->counted) {
        unlock();
        return;
    }
    b->counted = 1;
    skin.window_meshes += b->count;
    skin.window_vertices += b->vertices;
    skin.window_gpu_ms += gpu_ms;
    skin.window_lean += b->lean ? 1u : 0u;
    skin.kernel_ms[b->fast != 0] += gpu_ms;
    skin.kernel_vertices[b->fast != 0] += b->vertices;
    ++skin.kernel_frames[b->fast != 0];
    ++skin.window_frames;
    if (skin.window_frames >= SKIN_WINDOW) {
        const double per_vertex = skin.saved_vertices > 0 ? skin.saved_ms / (double)skin.saved_vertices : 0.0;
        log_present("gpu_skinning: %d meshes, %d vertices, GPU %.2f ms, CPU saved %.2f ms (gpu_skin_needed: %u of %u"
                    " frames by the lean kernel)",
                    (int)(skin.window_meshes / skin.window_frames),
                    (int)(skin.window_vertices / skin.window_frames),
                    skin.window_gpu_ms / (double)skin.window_frames,
                    per_vertex * (double)skin.window_vertices / (double)skin.window_frames, skin.window_lean,
                    skin.window_frames);
        log_present("gpu_skinning: skin_flat %s: %llu groups launched, the old grid %llu (in this window)",
                    khdays_switch_settings()->skin_flat ? "on" : "off", (unsigned long long)skin.flat_launched,
                    (unsigned long long)skin.grid_would);
        skin.flat_launched = skin.grid_would = 0;
        log_present("skin_list: %s: %llu triangles asked of the %llu its meshes have (in this window)",
                    khdays_switch_settings()->skin_list ? "on" : "off", (unsigned long long)skin.list_asked,
                    (unsigned long long)skin.list_whole);
        skin.list_asked = skin.list_whole = 0;
        if (skin.fast_ready) {
            double per[2];
            for (int i = 0; i < 2; ++i) /* ms per 10000 vertices: the pictures differ, the work a vertex does not */
                per[i] = skin.kernel_vertices[i] ? skin.kernel_ms[i] * 1e4 / (double)skin.kernel_vertices[i] : 0.0;
            log_present("skin_fast: new kernel %.2f ms a picture (%.3f per 10000 vertices, %u pictures), old one %.2f ms (%.3f, %u); "
                        "%llu one-joint meshes, palettes %llu made %llu shared",
                        skin.kernel_frames[1] ? skin.kernel_ms[1] / skin.kernel_frames[1] : 0.0, per[1], skin.kernel_frames[1],
                        skin.kernel_frames[0] ? skin.kernel_ms[0] / skin.kernel_frames[0] : 0.0, per[0], skin.kernel_frames[0],
                        (unsigned long long)skin.one_joints, (unsigned long long)skin.clip_made,
                        (unsigned long long)skin.clip_shared);
        }
        memset(skin.kernel_ms, 0, sizeof(skin.kernel_ms));
        memset(skin.kernel_vertices, 0, sizeof(skin.kernel_vertices));
        memset(skin.kernel_frames, 0, sizeof(skin.kernel_frames));
        skin.clip_made = skin.clip_shared = skin.one_joints = 0;
        log_present("room_static: %llu room piece draws, %llu reused their kept light, %llu filled it (in this window)",
                    (unsigned long long)skin.lit_rooms, (unsigned long long)skin.lit_uses,
                    (unsigned long long)skin.lit_fills);
        skin.lit_rooms = skin.lit_uses = skin.lit_fills = 0;
        if (skin.window_compared > 0) { /* "0 of N" is the pass: silent would read as "not run" */
            log_present("gpu_skinning: validate: %u of %u vertices differed from the CPU (worst %.4f x tolerance)",
                        skin.window_differing, skin.window_compared, (double)skin.window_worst);
        }
        if (skin.dispatch_dropped > 0 || skin.request_overflow) {
            log_present("gpu_skinning: %d requests dropped (the output arena or a batch slot full)",
                        skin.dispatch_dropped);
        }
        if (skin.most_pages > SKIN_PAGES_FEW) {
            log_present("skin_pages: a picture took %u of %u pages of 2 MB", skin.most_pages, SKIN_PAGES);
        }
        skin.most_pages = 0;
        skin.window_frames = skin.window_meshes = skin.window_vertices = 0;
        skin.window_lean = 0;
        skin.window_gpu_ms = 0.0;
        skin.window_differing = skin.window_compared = 0;
        skin.window_worst = 0.0f;
        skin.dispatch_dropped = 0;
        skin.request_overflow = 0;
    }
    unlock();
}

void khdays_skin_nx_cpu_sample(double cpu_ms, int32_t vertices)
{
    lock();
    skin.saved_ms += cpu_ms;
    skin.saved_vertices += (uint32_t)vertices;
    unlock();
}
