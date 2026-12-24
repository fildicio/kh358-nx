/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gl2d — the native 2D backend's GL-subset wrapper (docs/SWITCHGL_MIGRATION.md, Step 0).
 *
 * The model is jak-project-nx's dkgl (ISC licence, see THIRD_PARTY_NOTICES.md), re-implemented
 * as plain C at the size this migration needs: every entry point updates a SHADOW state and
 * forwards to an optional EMITTER; with no emitter bound (the host tests, the offline gates)
 * every call only updates the shadow, so the GL renderer's logic is testable with no GPU at
 * all. deko3d types appear in no gl2d header -- the Emitter is a plain-C vtable, and the
 * Switch backend (Step 5) implements it over deko3d.h 0.5.0, its symbols verified against
 * the header first (the deko3d rules). The GL enums are raw u32 (gl2d's own, below), as in
 * jak's dkgl_gl_enums.h.
 *
 * The subset is the DS's 2D as textured quads (the migration's target model): textures,
 * buffers/VAOs, indexed and array draws, programs with uniforms, blend state, scissor, FBOs
 * (the split form's two-target draw), per-frame batching. No depth (the 2D is a painter's
 * stack), no mipmaps (the HD tiles are uploaded once at their own size).
 *
 * Build on the host (the tests) without any GPU header:
 *   cc -std=c11 -O2 -Wall -Wextra -I port/host/switch/gl2d ...
 */

#ifndef KHDAYS_GL2D_H
#define KHDAYS_GL2D_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- constants ------------------------------------------------------------- */

enum {
    GL2D_MAX_TEXTURES = 64, /* the frame's tilesets, bitmaps and the 3D's picture */
    GL2D_MAX_BUFFERS = 16,  /* the frame's vertex/index rings */
    GL2D_MAX_VAOS = 8,
    GL2D_MAX_PROGRAMS = 8,  /* one per layer kind's shader pair */
    GL2D_MAX_FBOS = 8,      /* the out screens, the split form's two targets */
    GL2D_MAX_ATTRIBS = 8,   /* fixed locations 0..7 */
};

/* GL enums, gl2d's own (raw u32, never a system header's) */
enum {
    GL2D_UNSIGNED_BYTE = 0x1401,
    GL2D_UNSIGNED_SHORT = 0x1403,
    GL2D_UNSIGNED_INT = 0x1405,
    GL2D_FLOAT = 0x1406,
    GL2D_TRIANGLES = 0x0004,
    GL2D_TRIANGLE_STRIP = 0x0005,
};

/* A raw 8-bit-a-texel format, one byte a texel: the DS's own data (the tilemaps, tilesets,
 * palettes, the HD maps' words read two bytes at a time) bound as a texture for the tile
 * lookups the 2D's fragment shaders do themselves -- on deko3d an R8 image, w * h bytes. */
enum { GL2D_RAW8 = 0x1101 };

/* Blend factors, the subset BLDCNT needs (src-over, the master-brightness multiply, the
 * blend's EVA/EVB -- mapped at Step 4; GL values so the state reads like the DS registers). */
enum {
    GL2D_ZERO = 0,
    GL2D_ONE = 1,
    GL2D_SRC_ALPHA = 0x0302,
    GL2D_ONE_MINUS_SRC_ALPHA = 0x0303,
    GL2D_DST_ALPHA = 0x0304,
    GL2D_ONE_MINUS_DST_ALPHA = 0x0305,
};
enum { GL2D_BLEND_ADD = 0x8006, GL2D_BLEND_MIN = 0x8007, GL2D_BLEND_MAX = 0x8008 };

/* ---- the state (the shadow) ------------------------------------------------
 * What a frame's draws are made of: the bound objects and the raster state, all of it
 * diffable by an emitter (jak's own verdict: emit only what changed). */

typedef struct gl2d_texture {
    int used;
    uint32_t width, height;
    uint32_t format; /* GL2D_UNSIGNED_BYTE: RGBA8, rows top-down */
    uint32_t *pixels; /* the shadow's own copy while no emitter owns it (tests rasterize
                         from here; an emitter uploads and may drop it) */
} gl2d_texture;

typedef struct gl2d_buffer {
    int used;
    uint32_t bytes;
    uint8_t *data; /* as gl2d_texture.pixels: the shadow's own copy */
} gl2d_buffer;

typedef struct gl2d_attrib {
    int enabled;
    int size;       /* 1..4 components */
    uint32_t type;  /* GL2D_FLOAT or GL2D_UNSIGNED_BYTE / _SHORT */
    uint32_t stride, offset;
    uint32_t divisor; /* >0: one per instance (the sprites' Step 2) */
} gl2d_attrib;

typedef struct gl2d_vao {
    int used;
    uint32_t vertex_buffer; /* a GL2D name, 0 none */
    uint32_t index_buffer;  /* a GL2D name, 0 none (array draws without it) */
    gl2d_attrib attribs[GL2D_MAX_ATTRIBS];
} gl2d_vao;

typedef struct gl2d_program {
    int used;
    /* the 2D's own uniform block, one 0x100 page (DK_UNIFORM_BUF_ALIGNMENT; the band-uniform
     * lesson of 29 Nov: never pack two into one page). The layout is the program's own --
     * the caller writes it before the frame's first draw; the shadow keeps the bytes. */
    uint8_t uniforms[0x100];
    uint32_t uniforms_bytes;
} gl2d_program;

typedef struct gl2d_fbo {
    int used;
    uint32_t texture; /* the colour target, a GL2D texture name */
    uint32_t width, height;
} gl2d_fbo;

typedef struct gl2d_state {
    /* the objects, GL-style names from small tables (jak's model) */
    gl2d_texture textures[GL2D_MAX_TEXTURES];
    gl2d_buffer buffers[GL2D_MAX_BUFFERS];
    gl2d_vao vaos[GL2D_MAX_VAOS];
    gl2d_program programs[GL2D_MAX_PROGRAMS];
    gl2d_fbo fbos[GL2D_MAX_FBOS];

    /* the bindings */
    uint32_t texture_units[8]; /* GL2D names, 0 none */
    uint32_t vao, program, fbo;

    /* the raster state, reset by gl2d_begin_frame (GL's defaults: no blend, no scissor) */
    int blend_enable;
    uint32_t blend_src_rgb, blend_dst_rgb, blend_src_alpha, blend_dst_alpha, blend_equation;
    int scissor_enable;
    int scissor_x, scissor_y, scissor_w, scissor_h; /* pixels, the bound FBO's own */
    int viewport_x, viewport_y, viewport_w, viewport_h;
    uint32_t clear_rgba;
} gl2d_state;

/* ---- the emitter ------------------------------------------------------------
 * What turns the shadow's changes into work. Every entry point updates the shadow first and
 * then calls the matching hook when one is bound -- and only for what changed (the shadow
 * against the last emission, jak's diff-to-emit model). A NULL emitter is simply "record
 * nothing": the host tests' mode. The Step 5 backend hooks deko3d here; the offline gates
 * hook the recorder (and, from Step 1, a software rasterizer that replays the draws into
 * pixels). */

typedef struct gl2d_emitter {
    void *user;
    /* object lifetime: the shadow's copy is the emitter's to keep or drop. texture_new's
     * `bytes': RGBA8 w*h*4, or GL2D_RAW8's w*h (see the formats above). */
    void (*texture_new)(void *user, uint32_t name, uint32_t w, uint32_t h, size_t bytes,
                        const void *pixels);
    void (*texture_free)(void *user, uint32_t name);
    void (*buffer_new)(void *user, uint32_t name, uint32_t bytes, const void *data);
    void (*buffer_free)(void *user, uint32_t name);
    void (*fbo_new)(void *user, uint32_t name, uint32_t texture, uint32_t w, uint32_t h);

    /* the frame: begin/end bracket a frame's calls; between them, a state change
     * (only the ones that changed) and each draw, the whole state it runs under */
    void (*frame_begin)(void *user);
    void (*blend)(void *user, const gl2d_state *s);
    void (*scissor)(void *user, const gl2d_state *s);
    void (*viewport)(void *user, const gl2d_state *s);
    void (*bind_program)(void *user, uint32_t name, const uint8_t *uniforms, uint32_t bytes);
    void (*bind_texture)(void *user, uint32_t unit, uint32_t name);
    void (*bind_fbo)(void *user, uint32_t name);
    void (*bind_vao)(void *user, uint32_t name, const gl2d_vao *vao);
    void (*clear)(void *user, uint32_t rgba);
    void (*draw)(void *user, uint32_t mode, uint32_t first, uint32_t count, const gl2d_state *s);
    void (*frame_end)(void *user);
} gl2d_emitter;

/* ---- the API ---------------------------------------------------------------- */

typedef struct gl2d_ctx {
    gl2d_state state;
    gl2d_emitter emitter; /* NULL hooks: the host-test mode, the shadow only */
    int in_frame;
    gl2d_state last; /* the shadow the last emission ran under, so only changes emit */
    int layer;       /* the BG (0-3) the next layer draw is for: its target is the stack's layer_tex[b] */
} gl2d_ctx;

void gl2d_init(gl2d_ctx *ctx, const gl2d_emitter *emitter /* NULL: host-test mode */);

/* the frame: every draw between begin and end; begin resets the raster state (GL's own
 * defaults: no blend, no scissor, the whole bound target the viewport) */
void gl2d_begin_frame(gl2d_ctx *ctx);
void gl2d_end_frame(gl2d_ctx *ctx);

/* objects (GL-style names, 0 never a valid one) */
uint32_t gl2d_gen_texture(gl2d_ctx *ctx, uint32_t w, uint32_t h, const uint32_t *pixels);
uint32_t gl2d_gen_texture_format(gl2d_ctx *ctx, uint32_t w, uint32_t h, uint32_t format,
                                 const void *pixels); /* GL2D_RAW8: w * h bytes */
void gl2d_delete_texture(gl2d_ctx *ctx, uint32_t name);
uint32_t gl2d_gen_buffer(gl2d_ctx *ctx, uint32_t bytes, const void *data);
void gl2d_delete_buffer(gl2d_ctx *ctx, uint32_t name);
uint32_t gl2d_gen_vao(gl2d_ctx *ctx, uint32_t vertex_buffer, uint32_t index_buffer);
void gl2d_delete_vao(gl2d_ctx *ctx, uint32_t name);
void gl2d_vao_attrib(gl2d_ctx *ctx, uint32_t vao, uint32_t index, int size, uint32_t type,
                     uint32_t stride, uint32_t offset, uint32_t divisor);
uint32_t gl2d_gen_program(gl2d_ctx *ctx);
void gl2d_program_uniform(gl2d_ctx *ctx, uint32_t program, uint32_t offset, const void *words,
                          uint32_t bytes);
uint32_t gl2d_gen_fbo(gl2d_ctx *ctx, uint32_t texture, uint32_t w, uint32_t h);

/* bindings and state (inside a frame) */
void gl2d_bind_texture(gl2d_ctx *ctx, uint32_t unit, uint32_t name);
void gl2d_bind_program(gl2d_ctx *ctx, uint32_t name);
void gl2d_bind_fbo(gl2d_ctx *ctx, uint32_t name); /* 0: the default target */
void gl2d_bind_vao(gl2d_ctx *ctx, uint32_t name);
void gl2d_blend(gl2d_ctx *ctx, int enable, uint32_t src_rgb, uint32_t dst_rgb, uint32_t src_alpha,
                uint32_t dst_alpha, uint32_t equation);
void gl2d_scissor(gl2d_ctx *ctx, int enable, int x, int y, int w, int h);
void gl2d_viewport(gl2d_ctx *ctx, int x, int y, int w, int h);
void gl2d_clear(gl2d_ctx *ctx, uint32_t rgba);

/* draws (inside a frame, with a program and a VAO bound) */
void gl2d_draw_arrays(gl2d_ctx *ctx, uint32_t mode, uint32_t first, uint32_t count);
void gl2d_draw_elements(gl2d_ctx *ctx, uint32_t mode, uint32_t first, uint32_t count /* u16s */);

/* the host tests' own look-in: the shadow as it stands (no GPU needed) */
const gl2d_state *gl2d_shadow(const gl2d_ctx *ctx);

#ifdef __cplusplus
}
#endif

#endif /* KHDAYS_GL2D_H */
