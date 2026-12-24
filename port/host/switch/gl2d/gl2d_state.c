/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gl2d_state.c — the shadow (docs/SWITCHGL_MIGRATION.md, Step 0). Every entry point updates
 * the shadow first, then calls the emitter hook for what changed since the last emission
 * (jak's diff-to-emit). With no emitter, only the shadow moves: host-testable, no GPU. */

#include "gl2d.h"

#include <stdlib.h>
#include <string.h>

static void shadow_reset_raster(gl2d_state *s)
{
    memset(s->texture_units, 0, sizeof(s->texture_units));
    s->vao = s->program = s->fbo = 0;
    s->blend_enable = 0;
    s->blend_src_rgb = s->blend_src_alpha = GL2D_ONE;
    s->blend_dst_rgb = s->blend_dst_alpha = GL2D_ZERO;
    s->blend_equation = GL2D_BLEND_ADD;
    s->scissor_enable = 0;
    s->scissor_x = s->scissor_y = 0;
    s->scissor_w = s->scissor_h = 0;
    s->viewport_x = s->viewport_y = 0;
    s->viewport_w = s->viewport_h = 0;
    s->clear_rgba = 0;
}

void gl2d_init(gl2d_ctx *ctx, const gl2d_emitter *emitter)
{
    memset(ctx, 0, sizeof(*ctx));
    if (emitter != NULL) {
        ctx->emitter = *emitter;
    }
    shadow_reset_raster(&ctx->state);
    ctx->last = ctx->state;
}

const gl2d_state *gl2d_shadow(const gl2d_ctx *ctx)
{
    return &ctx->state;
}

/* ---- the frame -------------------------------------------------------------- */

void gl2d_begin_frame(gl2d_ctx *ctx)
{
    shadow_reset_raster(&ctx->state);
    ctx->in_frame = 1;
    ctx->last = ctx->state;
    if (ctx->emitter.frame_begin != NULL) {
        ctx->emitter.frame_begin(ctx->emitter.user);
    }
}

void gl2d_end_frame(gl2d_ctx *ctx)
{
    ctx->in_frame = 0;
    if (ctx->emitter.frame_end != NULL) {
        ctx->emitter.frame_end(ctx->emitter.user);
    }
}

/* ---- objects ---------------------------------------------------------------- */

static gl2d_texture *texture_of(gl2d_ctx *ctx, uint32_t name)
{
    return name >= 1 && name <= GL2D_MAX_TEXTURES && ctx->state.textures[name - 1].used
               ? &ctx->state.textures[name - 1]
               : NULL;
}

static gl2d_buffer *buffer_of(gl2d_ctx *ctx, uint32_t name)
{
    return name >= 1 && name <= GL2D_MAX_BUFFERS && ctx->state.buffers[name - 1].used
               ? &ctx->state.buffers[name - 1]
               : NULL;
}

static gl2d_vao *vao_of(gl2d_ctx *ctx, uint32_t name)
{
    return name >= 1 && name <= GL2D_MAX_VAOS && ctx->state.vaos[name - 1].used
               ? &ctx->state.vaos[name - 1]
               : NULL;
}

static gl2d_program *program_of(gl2d_ctx *ctx, uint32_t name)
{
    return name >= 1 && name <= GL2D_MAX_PROGRAMS && ctx->state.programs[name - 1].used
               ? &ctx->state.programs[name - 1]
               : NULL;
}

uint32_t gl2d_gen_texture(gl2d_ctx *ctx, uint32_t w, uint32_t h, const uint32_t *pixels)
{
    return gl2d_gen_texture_format(ctx, w, h, GL2D_UNSIGNED_BYTE, pixels);
}

/* GL2D_RAW8: `pixels' is w * h BYTES (one a texel), not an RGBA image -- the DS's own data. */
uint32_t gl2d_gen_texture_format(gl2d_ctx *ctx, uint32_t w, uint32_t h, uint32_t format,
                                 const void *pixels)
{
    uint32_t name;
    const size_t bytes = (size_t)w * h * (format == GL2D_RAW8 ? 1u : 4u);
    for (name = 1; name <= GL2D_MAX_TEXTURES; ++name) {
        gl2d_texture *t = &ctx->state.textures[name - 1];
        if (!t->used) {
            t->used = 1;
            t->width = w;
            t->height = h;
            t->format = format;
            t->pixels = (uint32_t *)malloc(bytes);
            if (t->pixels != NULL && pixels != NULL) {
                memcpy(t->pixels, pixels, bytes);
            }
            if (ctx->emitter.texture_new != NULL) {
                ctx->emitter.texture_new(ctx->emitter.user, name, w, h, bytes, pixels);
            }
            return name;
        }
    }
    return 0; /* jak's model: running out is the caller's bug, its user logs it */
}

void gl2d_delete_texture(gl2d_ctx *ctx, uint32_t name)
{
    gl2d_texture *t = texture_of(ctx, name);
    if (t == NULL) {
        return;
    }
    if (ctx->emitter.texture_free != NULL) {
        ctx->emitter.texture_free(ctx->emitter.user, name);
    }
    free(t->pixels);
    memset(t, 0, sizeof(*t));
}

uint32_t gl2d_gen_buffer(gl2d_ctx *ctx, uint32_t bytes, const void *data)
{
    uint32_t name;
    for (name = 1; name <= GL2D_MAX_BUFFERS; ++name) {
        gl2d_buffer *b = &ctx->state.buffers[name - 1];
        if (!b->used) {
            b->used = 1;
            b->bytes = bytes;
            b->data = (uint8_t *)malloc(bytes);
            if (b->data != NULL && data != NULL) {
                memcpy(b->data, data, bytes);
            }
            if (ctx->emitter.buffer_new != NULL) {
                ctx->emitter.buffer_new(ctx->emitter.user, name, bytes, data);
            }
            return name;
        }
    }
    return 0;
}

void gl2d_delete_buffer(gl2d_ctx *ctx, uint32_t name)
{
    gl2d_buffer *b = buffer_of(ctx, name);
    if (b == NULL) {
        return;
    }
    if (ctx->emitter.buffer_free != NULL) {
        ctx->emitter.buffer_free(ctx->emitter.user, name);
    }
    free(b->data);
    memset(b, 0, sizeof(*b));
}

uint32_t gl2d_gen_vao(gl2d_ctx *ctx, uint32_t vertex_buffer, uint32_t index_buffer)
{
    uint32_t name;
    for (name = 1; name <= GL2D_MAX_VAOS; ++name) {
        gl2d_vao *v = &ctx->state.vaos[name - 1];
        if (!v->used) {
            v->used = 1;
            v->vertex_buffer = vertex_buffer;
            v->index_buffer = index_buffer;
            if (ctx->emitter.bind_vao != NULL && ctx->state.vao == name) {
                ctx->emitter.bind_vao(ctx->emitter.user, name, v);
            }
            return name;
        }
    }
    return 0;
}

void gl2d_delete_vao(gl2d_ctx *ctx, uint32_t name)
{
    gl2d_vao *v = vao_of(ctx, name);
    if (v == NULL) {
        return;
    }
    memset(v, 0, sizeof(*v));
}

void gl2d_vao_attrib(gl2d_ctx *ctx, uint32_t vao, uint32_t index, int size, uint32_t type,
                     uint32_t stride, uint32_t offset, uint32_t divisor)
{
    gl2d_vao *v = vao_of(ctx, vao);
    if (v == NULL || index >= GL2D_MAX_ATTRIBS || size < 1 || size > 4) {
        return;
    }
    v->attribs[index].enabled = 1;
    v->attribs[index].size = size;
    v->attribs[index].type = type;
    v->attribs[index].stride = stride;
    v->attribs[index].offset = offset;
    v->attribs[index].divisor = divisor;
    if (ctx->emitter.bind_vao != NULL && ctx->state.vao == vao) {
        ctx->emitter.bind_vao(ctx->emitter.user, vao, v);
    }
}

uint32_t gl2d_gen_program(gl2d_ctx *ctx)
{
    uint32_t name;
    for (name = 1; name <= GL2D_MAX_PROGRAMS; ++name) {
        gl2d_program *p = &ctx->state.programs[name - 1];
        if (!p->used) {
            p->used = 1;
            p->uniforms_bytes = 0;
            return name;
        }
    }
    return 0;
}

void gl2d_program_uniform(gl2d_ctx *ctx, uint32_t program, uint32_t offset, const void *words,
                          uint32_t bytes)
{
    gl2d_program *p = program_of(ctx, program);
    if (p == NULL || offset + bytes > sizeof(p->uniforms)) {
        return;
    }
    memcpy(p->uniforms + offset, words, bytes);
    if (offset + bytes > p->uniforms_bytes) {
        p->uniforms_bytes = offset + bytes;
    }
}

uint32_t gl2d_gen_fbo(gl2d_ctx *ctx, uint32_t texture, uint32_t w, uint32_t h)
{
    uint32_t name;
    for (name = 1; name <= GL2D_MAX_FBOS; ++name) {
        gl2d_fbo *f = &ctx->state.fbos[name - 1];
        if (!f->used) {
            f->used = 1;
            f->texture = texture;
            f->width = w;
            f->height = h;
            if (ctx->emitter.fbo_new != NULL) {
                ctx->emitter.fbo_new(ctx->emitter.user, name, texture, w, h);
            }
            return name;
        }
    }
    return 0;
}

/* ---- bindings and state (inside a frame) ------------------------------------- */

static void emit_blend_if_changed(gl2d_ctx *ctx)
{
    const gl2d_state *s = &ctx->state;
    gl2d_state *l = &ctx->last;
    if (ctx->emitter.blend != NULL &&
        (s->blend_enable != l->blend_enable || s->blend_src_rgb != l->blend_src_rgb ||
         s->blend_dst_rgb != l->blend_dst_rgb || s->blend_src_alpha != l->blend_src_alpha ||
         s->blend_dst_alpha != l->blend_dst_alpha || s->blend_equation != l->blend_equation)) {
        ctx->emitter.blend(ctx->emitter.user, s);
        l->blend_enable = s->blend_enable;
        l->blend_src_rgb = s->blend_src_rgb;
        l->blend_dst_rgb = s->blend_dst_rgb;
        l->blend_src_alpha = s->blend_src_alpha;
        l->blend_dst_alpha = s->blend_dst_alpha;
        l->blend_equation = s->blend_equation;
    }
}

static void emit_scissor_if_changed(gl2d_ctx *ctx)
{
    const gl2d_state *s = &ctx->state;
    gl2d_state *l = &ctx->last;
    if (ctx->emitter.scissor != NULL &&
        (s->scissor_enable != l->scissor_enable || s->scissor_x != l->scissor_x ||
         s->scissor_y != l->scissor_y || s->scissor_w != l->scissor_w ||
         s->scissor_h != l->scissor_h)) {
        ctx->emitter.scissor(ctx->emitter.user, s);
        l->scissor_enable = s->scissor_enable;
        l->scissor_x = s->scissor_x;
        l->scissor_y = s->scissor_y;
        l->scissor_w = s->scissor_w;
        l->scissor_h = s->scissor_h;
    }
}

static void emit_viewport_if_changed(gl2d_ctx *ctx)
{
    const gl2d_state *s = &ctx->state;
    gl2d_state *l = &ctx->last;
    if (ctx->emitter.viewport != NULL &&
        (s->viewport_x != l->viewport_x || s->viewport_y != l->viewport_y ||
         s->viewport_w != l->viewport_w || s->viewport_h != l->viewport_h)) {
        ctx->emitter.viewport(ctx->emitter.user, s);
        l->viewport_x = s->viewport_x;
        l->viewport_y = s->viewport_y;
        l->viewport_w = s->viewport_w;
        l->viewport_h = s->viewport_h;
    }
}

void gl2d_bind_texture(gl2d_ctx *ctx, uint32_t unit, uint32_t name)
{
    if (unit >= sizeof(ctx->state.texture_units) / sizeof(ctx->state.texture_units[0])) {
        return;
    }
    ctx->state.texture_units[unit] = name;
    if (ctx->emitter.bind_texture != NULL && ctx->last.texture_units[unit] != name) {
        ctx->emitter.bind_texture(ctx->emitter.user, unit, name);
        ctx->last.texture_units[unit] = name;
    }
}

void gl2d_bind_program(gl2d_ctx *ctx, uint32_t name)
{
    gl2d_program *p = program_of(ctx, name);
    if (p == NULL && name != 0) {
        return;
    }
    ctx->state.program = name;
    if (ctx->emitter.bind_program != NULL && ctx->last.program != name) {
        ctx->emitter.bind_program(ctx->emitter.user, name, p != NULL ? p->uniforms : NULL,
                                  p != NULL ? p->uniforms_bytes : 0u);
        ctx->last.program = name;
    }
}

void gl2d_bind_fbo(gl2d_ctx *ctx, uint32_t name)
{
    if (name != 0 && (name > GL2D_MAX_FBOS || !ctx->state.fbos[name - 1].used)) {
        return;
    }
    ctx->state.fbo = name;
    if (ctx->emitter.bind_fbo != NULL && ctx->last.fbo != name) {
        ctx->emitter.bind_fbo(ctx->emitter.user, name);
        ctx->last.fbo = name;
    }
}

void gl2d_bind_vao(gl2d_ctx *ctx, uint32_t name)
{
    gl2d_vao *v = vao_of(ctx, name);
    if (v == NULL && name != 0) {
        return;
    }
    ctx->state.vao = name;
    if (ctx->emitter.bind_vao != NULL && ctx->last.vao != name) {
        ctx->emitter.bind_vao(ctx->emitter.user, name, v);
        ctx->last.vao = name;
    }
}

void gl2d_blend(gl2d_ctx *ctx, int enable, uint32_t src_rgb, uint32_t dst_rgb, uint32_t src_alpha,
                uint32_t dst_alpha, uint32_t equation)
{
    ctx->state.blend_enable = enable != 0;
    ctx->state.blend_src_rgb = src_rgb;
    ctx->state.blend_dst_rgb = dst_rgb;
    ctx->state.blend_src_alpha = src_alpha;
    ctx->state.blend_dst_alpha = dst_alpha;
    ctx->state.blend_equation = equation;
    emit_blend_if_changed(ctx);
}

void gl2d_scissor(gl2d_ctx *ctx, int enable, int x, int y, int w, int h)
{
    ctx->state.scissor_enable = enable != 0;
    ctx->state.scissor_x = x;
    ctx->state.scissor_y = y;
    ctx->state.scissor_w = w;
    ctx->state.scissor_h = h;
    emit_scissor_if_changed(ctx);
}

void gl2d_viewport(gl2d_ctx *ctx, int x, int y, int w, int h)
{
    ctx->state.viewport_x = x;
    ctx->state.viewport_y = y;
    ctx->state.viewport_w = w;
    ctx->state.viewport_h = h;
    emit_viewport_if_changed(ctx);
}

void gl2d_clear(gl2d_ctx *ctx, uint32_t rgba)
{
    ctx->state.clear_rgba = rgba;
    if (ctx->emitter.clear != NULL) {
        ctx->emitter.clear(ctx->emitter.user, rgba);
    }
}

/* ---- draws -------------------------------------------------------------------
 * The whole state the draw runs under goes with it (the emitter replays the frame's draws
 * against the target as the shadow says it looks -- no hidden state of its own). */

static void emit_pending_state(gl2d_ctx *ctx)
{
    emit_blend_if_changed(ctx);
    emit_scissor_if_changed(ctx);
    emit_viewport_if_changed(ctx);
}

void gl2d_draw_arrays(gl2d_ctx *ctx, uint32_t mode, uint32_t first, uint32_t count)
{
    if (!ctx->in_frame || count == 0u) {
        return;
    }
    emit_pending_state(ctx);
    if (ctx->emitter.draw != NULL) {
        ctx->emitter.draw(ctx->emitter.user, mode, first, count, &ctx->state);
    }
}

void gl2d_draw_elements(gl2d_ctx *ctx, uint32_t mode, uint32_t first, uint32_t count)
{
    const gl2d_vao *v = vao_of(ctx, ctx->state.vao);
    if (!ctx->in_frame || count == 0u || v == NULL || v->index_buffer == 0u) {
        return;
    }
    emit_pending_state(ctx);
    if (ctx->emitter.draw != NULL) {
        /* the indices are the shadow's own buffer, first/count u16s into it -- the emitter
         * (or the gates' software rasterizer) reads them from the bound VAO's index buffer;
         * the elements mark in the mode's high bit tells the two draw kinds apart */
        ctx->emitter.draw(ctx->emitter.user, mode | 0x10000000u, first, count, &ctx->state);
    }
}
