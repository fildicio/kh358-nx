/* render2d.c — see render2d.h. The frame's layers as gl2d draws: the renderer's own
 * encoding of the DS's registers into textures and one uniform page a quad, the lookup
 * itself in the fragment (eval_text.c / eval_affine.c model them offline; the .dksh pair
 * for Step 5 will be their port). */

#include "render2d.h"

#include "../quads2d_plan.h"
#include "gfx/frame.h"
#include "gfx/elements.h"

#include <stdlib.h>
#include <string.h>

/* the bg area's own bytes: A's 32 pages (512 KB) + its HD map words, B's 8 + theirs
 * (compose2d_deko3d.c's area_bytes, without the map words' slack) */
#define BG_A_BYTES 0x90000u
#define BG_B_BYTES 0x24000u

/* the programs, by name: 1 the text layer's, 2 the affine/bitmap layers' -- made in order,
 * so a program's table slot is always filled before it is bound */
static uint32_t ensure_programs(gl2d_ctx *ctx, uint32_t count)
{
    while (count > 0u) {
        uint32_t used = 0, i;
        for (i = 0; i < GL2D_MAX_PROGRAMS; ++i) {
            used += ctx->state.programs[i].used != 0;
        }
        if (used >= count) {
            break;
        }
        if (gl2d_gen_program(ctx) == 0u) {
            break;
        }
    }
    return count; /* the caller binds by name: programs[count - 1] holds it */
}

/* the per-frame bindings both programs share: the engine's memory as raw textures and the
 * full-screen quad, its uv in DS pixels -- the fragment's interpolated uv at an output
 * pixel's centre is its place in DS pixels, the compose's own (x + sub). Returns the quad's
 * VAO name, 0 if the tables ran out. */
static uint32_t bind_common(gl2d_ctx *ctx, const gl2d_render2d_inputs *in)
{
    const uint32_t bg_bytes = in->engine_b ? BG_B_BYTES : BG_A_BYTES;
    static const uint16_t indices[6] = {0, 1, 2, 0, 2, 3};
    static const uint32_t zero[1] = {0};
    float verts[4 * 4];
    uint32_t quad_vbo, quad_ibo, quad_vao;

    gl2d_bind_texture(ctx, GL2D_TT_BG,
                      gl2d_gen_texture_format(ctx, bg_bytes, 1u, GL2D_RAW8, in->bg));
    gl2d_bind_texture(ctx, GL2D_TT_BGEXT,
                      gl2d_gen_texture_format(ctx, 0x9000u, 1u, GL2D_RAW8, in->bgext));
    gl2d_bind_texture(ctx, GL2D_TT_PALETTE,
                      gl2d_gen_texture_format(ctx, 0x400u, 1u, GL2D_RAW8,
                                              (const uint8_t *)in->desc + KHDAYS_DESC_WORDS * 4u));
    /* the HD tiles: the whole buffer as raw bytes; none, a 4-byte zero stand-in the
     * fragment never reads (the map word would be 0) */
    if (in->hd != NULL && in->hd_bytes != 0u) {
        gl2d_bind_texture(ctx, GL2D_TT_HD,
                          gl2d_gen_texture_format(ctx, (uint32_t)in->hd_bytes, 1u, GL2D_RAW8, in->hd));
    } else {
        gl2d_bind_texture(ctx, GL2D_TT_HD, gl2d_gen_texture_format(ctx, 4u, 1u, GL2D_RAW8, zero));
    }

    {
        const float wn = 256.0f * (float)in->scale, hn = 192.0f * (float)in->scale;
        verts[0] = 0.0f;
        verts[1] = 0.0f;
        verts[2] = 0.0f;
        verts[3] = 0.0f;
        verts[4] = wn;
        verts[5] = 0.0f;
        verts[6] = 256.0f;
        verts[7] = 0.0f;
        verts[8] = wn;
        verts[9] = hn;
        verts[10] = 256.0f;
        verts[11] = 192.0f;
        verts[12] = 0.0f;
        verts[13] = hn;
        verts[14] = 0.0f;
        verts[15] = 192.0f;
    }
    quad_vbo = gl2d_gen_buffer(ctx, sizeof(verts), verts);
    quad_ibo = gl2d_gen_buffer(ctx, sizeof(indices), indices);
    quad_vao = gl2d_gen_vao(ctx, quad_vbo, quad_ibo);
    if (quad_vao == 0u) {
        return 0u;
    }
    gl2d_vao_attrib(ctx, quad_vao, 0, 2, GL2D_FLOAT, 16u, 0u, 0u); /* the place, target pixels */
    gl2d_vao_attrib(ctx, quad_vao, 1, 2, GL2D_FLOAT, 16u, 8u, 0u); /* the uv, DS pixels */
    return quad_vao;
}

/* the cells and sprites left out, unit 4: the desc's own words past the elements' records
 * (KD_LEFT_AT), zero-filled when the frame has none -- the text fragment reads it either way */
static void bind_left_out(gl2d_ctx *ctx, const gl2d_render2d_inputs *in)
{
    uint32_t left_tex;
    if (in->desc[KD_LEFT_OUT] != 0u) {
        const uint8_t *left_words =
            (const uint8_t *)in->desc +
            (KHDAYS_DESC_WORDS + 256u + in->desc[KD_ELEMENTS] * KE_WORDS) * 4u;
        left_tex = gl2d_gen_texture_format(
            ctx, (KE_LEFT_CELL_WORDS + KE_LEFT_OBJ_WORDS) * 4u, 1u, GL2D_RAW8, left_words);
    } else {
        left_tex = gl2d_gen_texture_format(
            ctx, (KE_LEFT_CELL_WORDS + KE_LEFT_OBJ_WORDS) * 4u, 1u, GL2D_RAW8, NULL);
        if (left_tex != 0u && ctx->state.textures[left_tex - 1].pixels != NULL) {
            memset(ctx->state.textures[left_tex - 1].pixels, 0,
                   (KE_LEFT_CELL_WORDS + KE_LEFT_OBJ_WORDS) * 4u);
        }
    }
    gl2d_bind_texture(ctx, GL2D_TT_LEFT, left_tex);
}

/* the two layers' own uniform pages, bound and drawn: the program's name, the page, the
 * quad -- what the frame and the gates both reduce to */
static void draw_layer(gl2d_ctx *ctx, uint32_t program, const void *page, uint32_t page_bytes,
                       uint32_t quad_vao, const gl2d_render2d_inputs *in)
{
    gl2d_bind_program(ctx, program);
    gl2d_program_uniform(ctx, program, 0u, page, page_bytes);
    gl2d_bind_vao(ctx, quad_vao);
    gl2d_viewport(ctx, 0, 0, 256 * (int)in->scale, 192 * (int)in->scale);
    gl2d_draw_elements(ctx, GL2D_TRIANGLES, 0u, 6u);
}

int gl2d_render2d_text_layer(gl2d_ctx *ctx, const gl2d_render2d_inputs *in, int b)
{
    const uint32_t base = KD_LAYERS + (uint32_t)b * KD_LAYER_WORDS;
    const uint32_t kind = in->desc[base + KDL_KIND];
    const uint32_t flags = in->desc[KD_FLAGS];
    uint32_t u[GL2D_TU_WORDS];
    uint32_t quad_vao;

    if ((kind & 0xffu) != KDK_TEXT || (flags & (1u << (KDF_BG_ON_SHIFT + (uint32_t)b))) == 0u) {
        return 0; /* not this step's layer, or not shown */
    }
    memset(u, 0, sizeof(u));
    u[GL2D_TU_HOFS] = in->desc[base + KDL_HOFS];
    u[GL2D_TU_VOFS] = in->desc[base + KDL_VOFS];
    u[GL2D_TU_WIDTH] = in->desc[base + KDL_WIDTH];
    u[GL2D_TU_HEIGHT] = in->desc[base + KDL_HEIGHT];
    {
        const uint32_t slot = (kind >> KDL_EXT_SLOT_SHIFT) & 7u;
        const uint32_t mosaic = in->desc[KD_MOSAIC];
        u[GL2D_TU_FLAGS] = (kind & KDL_256COLOURS ? 1u : 0u) | (slot << 8) |
                           ((mosaic & 31u) << 16) | (((mosaic >> 8) & 31u) << 24) |
                           ((kind & KDL_MOSAIC) != 0u ? 0x80000000u : 0u);
    }
    u[GL2D_TU_BG_MASK] = in->engine_b ? 0x1ffffu : 0x7ffffu;
    u[GL2D_TU_HD_MAP_OFF] = in->engine_b ? 0x8000u : 0x20000u;
    u[GL2D_TU_MAP] = in->desc[base + KDL_MAP];
    u[GL2D_TU_CHARS] = in->desc[base + KDL_CHARS];
    u[GL2D_TU_CELLS_BASE] = (uint32_t)b * KE_CELLS;
    u[GL2D_TU_SCALE] = in->scale;

    quad_vao = bind_common(ctx, in);
    bind_left_out(ctx, in);
    if (quad_vao == 0u) {
        return 0;
    }
    ensure_programs(ctx, 1u); /* program 1: the text layer's own */
    ctx->layer = b;
    draw_layer(ctx, 1u, u, sizeof(u), quad_vao, in);
    return 1;
}

int gl2d_render2d_affine_layer(gl2d_ctx *ctx, const gl2d_render2d_inputs *in, int b)
{
    const uint32_t base = KD_LAYERS + (uint32_t)b * KD_LAYER_WORDS;
    const uint32_t kind = in->desc[base + KDL_KIND];
    const uint32_t k = kind & 0xffu;
    const uint32_t flags = in->desc[KD_FLAGS];
    uint32_t u[GL2D_AU_WORDS];
    uint32_t quad_vao;

    if (k < KDK_AFFINE || k > KDK_LARGE_BITMAP ||
        (flags & (1u << (KDF_BG_ON_SHIFT + (uint32_t)b))) == 0u) {
        return 0; /* not an affine/bitmap layer, or not shown */
    }
    memset(u, 0, sizeof(u));
    u[GL2D_AU_PAPB] = in->desc[base + KDL_PAPB];
    u[GL2D_AU_PCPD] = in->desc[base + KDL_PCPD];
    u[GL2D_AU_REFX] = in->desc[base + KDL_REFX];
    u[GL2D_AU_REFY] = in->desc[base + KDL_REFY];
    u[GL2D_AU_WIDTH] = in->desc[base + KDL_WIDTH];
    u[GL2D_AU_HEIGHT] = in->desc[base + KDL_HEIGHT];
    {
        const uint32_t slot = (kind >> KDL_EXT_SLOT_SHIFT) & 7u;
        const uint32_t mosaic = in->desc[KD_MOSAIC];
        u[GL2D_AU_FLAGS] = k | ((kind & KDL_WRAP) != 0u ? 0x100u : 0u) | (slot << 12) |
                           ((mosaic & 31u) << 16) | (((mosaic >> 8) & 31u) << 24) |
                           ((kind & KDL_MOSAIC) != 0u ? 0x80000000u : 0u);
    }
    u[GL2D_AU_BG_MASK] = in->engine_b ? 0x1ffffu : 0x7ffffu;
    u[GL2D_AU_HD_MAP_OFF] = in->engine_b ? 0x8000u : 0x20000u;
    u[GL2D_AU_MAP] = in->desc[base + KDL_MAP];
    u[GL2D_AU_CHARS] = in->desc[base + KDL_CHARS];
    u[GL2D_AU_BITMAP] = in->desc[base + KDL_BITMAP];
    u[GL2D_AU_SCALE] = in->scale;

    quad_vao = bind_common(ctx, in);
    if (quad_vao == 0u) {
        return 0;
    }
    ensure_programs(ctx, 2u); /* programs 1 and 2: the affine layer's own is the second */
    ctx->layer = b;
    draw_layer(ctx, 2u, u, sizeof(u), quad_vao, in);
    return 1;
}

int gl2d_render2d_sprites(gl2d_ctx *ctx, const gl2d_render2d_inputs *in)
{
    const uint32_t obj_bytes = in->engine_b ? 0x24000u : 0x48000u;
    uint32_t u[GL2D_SU_WORDS];
    uint32_t verts_vbo, ibo, vao;
    uint32_t kept = 0, windows = 0, i;
    /* the frame's own stream buffers: 31 KB -- too big for a thread's stack, so static (the
     * renderer is one thread's: the window's on the Switch, the gate's on the host) */
    static uint32_t verts[128 * 4 * GL2D_SV_WORDS];
    static uint16_t indices[128 * 6];
    static const uint32_t zero[1] = {0};

    /* the per-sprite quads, OAM order: the shown sprites an element does not stand for */
    for (i = 0; i < 128u; ++i) {
        const uint32_t base = KD_SPRITES + i * KD_SPRITE_WORDS;
        const uint32_t size = in->desc[base + KDS_SIZE];
        const uint32_t box = in->desc[base + KDS_BOX];
        const int x = (int)in->desc[base + KDS_X];
        const uint32_t y = box & 0xffu, bw = (box >> 8) & 0xffu, bh = (box >> 16) & 0xffu;
        const uint32_t w = size & 0xffu, h = (size >> 8) & 0xffu;
        const float n = (float)in->scale;
        uint32_t *v;
        uint32_t k;

        if (!(size & KDS_SHOWN)) {
            continue;
        }
        windows |= ((size >> KDS_MODE_SHIFT) & 3u) == 2u; /* a mode-2 sprite: the window draw */
        if (in->desc[KD_LEFT_OUT] != 0u) {
            const uint32_t at = KHDAYS_DESC_WORDS + 256u + in->desc[KD_ELEMENTS] * KE_WORDS +
                                KE_LEFT_CELL_WORDS;
            if ((in->desc[at + (i >> 5)] >> (i & 31u)) & 1u) {
                continue; /* an element stands for it: not the sprite stream's */
            }
        }
        v = verts + (size_t)kept * 4u * GL2D_SV_WORDS;
        for (k = 0; k < 4u; ++k) {
            /* the corners: 0 (0,0), 1 (bw,0), 2 (bw,bh), 3 (0,bh) of the box, in output
             * pixels; the uv the corner's place in the sprite's source -- a plain sprite's
             * flip is the corner uv itself (the interpolated uv at a pixel's centre is the
             * compose's own tx + fu), an affine sprite's is its box place unflipped (the
             * fragment applies the rotation) */
            const uint32_t cx = (k == 1u || k == 2u) ? bw : 0u;
            const uint32_t cy = (k >= 2u) ? bh : 0u;
            float pos_x, pos_y, uv_x, uv_y;
            pos_x = ((float)x + (float)cx) * n;
            pos_y = ((float)y + (float)cy) * n;
            if (size & KDS_AFFINE) {
                uv_x = (float)cx;
                uv_y = (float)cy;
            } else {
                uv_x = (size & KDS_HFLIP) != 0u ? (float)(w - cx) : (float)cx;
                uv_y = (size & KDS_VFLIP) != 0u ? (float)(h - cy) : (float)cy;
            }
            memcpy(&v[k * GL2D_SV_WORDS + GL2D_SV_POS_X], &pos_x, 4u);
            memcpy(&v[k * GL2D_SV_WORDS + GL2D_SV_POS_Y], &pos_y, 4u);
            memcpy(&v[k * GL2D_SV_WORDS + GL2D_SV_U], &uv_x, 4u);
            memcpy(&v[k * GL2D_SV_WORDS + GL2D_SV_V], &uv_y, 4u);
            v[k * GL2D_SV_WORDS + GL2D_SV_X] = (uint32_t)(int32_t)x;
            v[k * GL2D_SV_WORDS + GL2D_SV_Y] = y;
            v[k * GL2D_SV_WORDS + GL2D_SV_BW] = bw;
            v[k * GL2D_SV_WORDS + GL2D_SV_BH] = bh;
            v[k * GL2D_SV_WORDS + GL2D_SV_W] = w;
            v[k * GL2D_SV_WORDS + GL2D_SV_H] = h;
            v[k * GL2D_SV_WORDS + GL2D_SV_FLAGS] = size;
            v[k * GL2D_SV_WORDS + GL2D_SV_TILE] = in->desc[base + KDS_TILE];
            v[k * GL2D_SV_WORDS + GL2D_SV_PAPB] = in->desc[base + KDS_PAPB];
            v[k * GL2D_SV_WORDS + GL2D_SV_PCPD] = in->desc[base + KDS_PCPD];
            v[k * GL2D_SV_WORDS + GL2D_SV_OAM] = i;
        }
        {
            uint16_t *ix = indices + kept * 6u;
            const uint16_t b = (uint16_t)(kept * 4u);
            ix[0] = b;
            ix[1] = (uint16_t)(b + 1u);
            ix[2] = (uint16_t)(b + 2u);
            ix[3] = b;
            ix[4] = (uint16_t)(b + 2u);
            ix[5] = (uint16_t)(b + 3u);
        }
        ++kept;
    }
    if (kept == 0u) {
        return 0; /* nothing shown: no draw, and the emulator's answer is the empty one */
    }

    memset(u, 0, sizeof(u));
    u[GL2D_SU_OBJ] = in->desc[KD_OBJ];
    u[GL2D_SU_OBJ_MASK] = in->engine_b ? 0x1ffffu : 0x3ffffu;
    u[GL2D_SU_HD_MAP_OFF] = in->engine_b ? 0x8000u : 0x10000u;
    u[GL2D_SU_SCALE] = in->scale;

    gl2d_bind_texture(ctx, GL2D_SO_OBJ,
                      gl2d_gen_texture_format(ctx, obj_bytes, 1u, GL2D_RAW8, in->obj));
    gl2d_bind_texture(ctx, GL2D_SO_OBJEXT,
                      gl2d_gen_texture_format(ctx, 0x4800u, 1u, GL2D_RAW8, in->objext));
    gl2d_bind_texture(ctx, GL2D_SO_PALETTE,
                      gl2d_gen_texture_format(ctx, 0x400u, 1u, GL2D_RAW8,
                                              (const uint8_t *)in->desc + KHDAYS_DESC_WORDS * 4u));
    if (in->hd != NULL && in->hd_bytes != 0u) {
        gl2d_bind_texture(ctx, GL2D_SO_HD,
                          gl2d_gen_texture_format(ctx, (uint32_t)in->hd_bytes, 1u, GL2D_RAW8, in->hd));
    } else {
        gl2d_bind_texture(ctx, GL2D_SO_HD, gl2d_gen_texture_format(ctx, 4u, 1u, GL2D_RAW8, zero));
    }

    verts_vbo = gl2d_gen_buffer(ctx, kept * 4u * GL2D_SV_WORDS * 4u, verts);
    ibo = gl2d_gen_buffer(ctx, kept * 6u * 2u, indices);
    vao = gl2d_gen_vao(ctx, verts_vbo, ibo);
    if (vao == 0u) {
        return 0;
    }
    gl2d_vao_attrib(ctx, vao, 0, 4, GL2D_FLOAT, GL2D_SV_WORDS * 4u, 0u, 0u);   /* pos, uv */
    gl2d_vao_attrib(ctx, vao, 1, 4, GL2D_UNSIGNED_INT, GL2D_SV_WORDS * 4u, 16u, 0u); /* the record */
    gl2d_vao_attrib(ctx, vao, 2, 4, GL2D_UNSIGNED_INT, GL2D_SV_WORDS * 4u, 32u, 0u);
    gl2d_vao_attrib(ctx, vao, 3, 3, GL2D_UNSIGNED_INT, GL2D_SV_WORDS * 4u, 48u, 0u);
    ensure_programs(ctx, 3u); /* the sprite program: name 3 */
    gl2d_bind_program(ctx, 3u);
    gl2d_program_uniform(ctx, 3u, 0u, u, sizeof(u));
    gl2d_bind_vao(ctx, vao);
    gl2d_viewport(ctx, 0, 0, 256 * (int)in->scale, 192 * (int)in->scale);
    gl2d_draw_elements(ctx, GL2D_TRIANGLES, 0u, kept * 6u);
    /* Gate 4b's window draw: the same stream again when a mode-2 sprite shows, no depth, the
     * window target alone written (pass 1; the colour draw's quads discard their mode-2 ones) */
    if (windows != 0u) {
        u[GL2D_SU_PASS] = 1u;
        gl2d_program_uniform(ctx, 3u, 0u, u, sizeof(u));
        gl2d_draw_elements(ctx, GL2D_TRIANGLES, 0u, kept * 6u);
    }
    return (int)kept;
}

void gl2d_render2d_frame(gl2d_ctx *ctx, const gl2d_render2d_inputs *in)
{
    int b;
    gl2d_begin_frame(ctx);
    /* the per-thing draws: the layers by their kind, then the sprites, then the elements
     * (the stack pass reads their own bindings; the draw ORDER for the raster is the
     * emitter's business -- the evaluator assembles from the samples + the stack words) */
    for (b = 0; b < 4; ++b) {
        if (!gl2d_render2d_text_layer(ctx, in, b)) {
            gl2d_render2d_affine_layer(ctx, in, b);
        }
    }
    gl2d_render2d_sprites(ctx, in);
    gl2d_render2d_elements(ctx, in);
    gl2d_end_frame(ctx);
}


int gl2d_render2d_elements(gl2d_ctx *ctx, const gl2d_render2d_inputs *in)
{
    uint32_t u[GL2D_EU_WORDS];
    uint32_t verts_vbo, ibo, vao;
    uint32_t kept = 0, e, k;
    const uint32_t count = in->desc[KD_ELEMENTS];
    /* the elements' records, as compose.h's KD_ELEMENT reads them: element e's field f at
     * desc word KHDAYS_DESC_WORDS + 256 + e * KE_WORDS + f, the topmost of a slot first */
    const uint32_t *records = in->desc + KHDAYS_DESC_WORDS + 256u;
    /* the stream buffers: 128 elements' worth is 24 KB -- static, as the sprites' are */
    static uint32_t verts[128 * 4 * GL2D_EV_WORDS];
    static uint16_t indices[128 * 6];
    static const uint32_t zero[1] = {0};

    if (count == 0u) {
        return 0; /* no elements: no draw, the folds answer with their bases alone */
    }
    for (e = 0; e < count && kept < 128u; ++e) {
        const uint32_t *ke = records + (size_t)e * KE_WORDS;
        const uint32_t slot = ke[KE_SLOT];
        float ex, ey, ew, eh;
        const uint32_t image = ke[KE_IMAGE], iw = ke[KE_IW], ih = ke[KE_IH];
        uint32_t *v;

        memcpy(&ex, &ke[KE_X], 4u);
        memcpy(&ey, &ke[KE_Y], 4u);
        memcpy(&ew, &ke[KE_W], 4u);
        memcpy(&eh, &ke[KE_H], 4u);
        if (!khdays_quads2d_element_shown(iw, ih, ew, eh)) {
            continue; /* never shown: a place with no size (its corner uv would divide by zero),
                       * or an element whose image is not in the HD buffer (write_desc zeroes its
                       * iw/ih) -- transparent in the per-pixel walk too, never another's texels */
        }

        v = verts + (size_t)kept * 4u * GL2D_EV_WORDS;
        for (k = 0; k < 4u; ++k) {
            /* the corners: 0 (0,0), 1 (ew,0), 2 (ew,eh), 3 (0,eh) of the element's place in
             * DS pixels scaled by N; the uv the corner in the image's texels -- the
             * interpolated uv at a pixel's centre is the compose's own (fx - ex) * iw / ew */
            const float cx = (k == 1u || k == 2u) ? ew : 0.0f;
            const float cy = (k >= 2u) ? eh : 0.0f;
            float pos_x = (ex + cx) * (float)in->scale;
            float pos_y = (ey + cy) * (float)in->scale;
            float uv_x = cx * (float)iw / ew;
            float uv_y = cy * (float)ih / eh;
#ifdef QUADS2D_SABOTAGE
            /* the test's sabotage (tools/tests/quads2d_test.c's part 4 must catch it): the
             * corners' x and y places transposed -- the placement/shear bug class (the folds
             * read the flat words and would not see it: the corner words are their own check) */
            {
                const float swap = pos_x;
                pos_x = pos_y;
                pos_y = swap;
            }
#endif
            memcpy(&v[k * GL2D_EV_WORDS + GL2D_EV_POS_X], &pos_x, 4u);
            memcpy(&v[k * GL2D_EV_WORDS + GL2D_EV_POS_Y], &pos_y, 4u);
            memcpy(&v[k * GL2D_EV_WORDS + GL2D_EV_U], &uv_x, 4u);
            memcpy(&v[k * GL2D_EV_WORDS + GL2D_EV_V], &uv_y, 4u);
            v[k * GL2D_EV_WORDS + GL2D_EV_SLOT] = slot;
            memcpy(&v[k * GL2D_EV_WORDS + GL2D_EV_X], &ex, 4u);
            memcpy(&v[k * GL2D_EV_WORDS + GL2D_EV_Y], &ey, 4u);
            memcpy(&v[k * GL2D_EV_WORDS + GL2D_EV_W], &ew, 4u);
            memcpy(&v[k * GL2D_EV_WORDS + GL2D_EV_H], &eh, 4u);
            v[k * GL2D_EV_WORDS + GL2D_EV_IMAGE] = image;
            v[k * GL2D_EV_WORDS + GL2D_EV_IW] = iw;
            v[k * GL2D_EV_WORDS + GL2D_EV_IH] = ih;
#ifdef QUADS2D_SABOTAGE
            /* the test's sabotage (tools/tests/quads2d_test.c's part 4 must catch it): the image
             * and its width words swapped -- the encoding bug class the plan names (box vs image).
             * The pair chosen keeps every index in the HD buffer's stand-in: a corrupted image
             * index would fault the offline model outright, not fail its diff */
            {
                uint32_t swap = v[k * GL2D_EV_WORDS + GL2D_EV_IMAGE];
                v[k * GL2D_EV_WORDS + GL2D_EV_IMAGE] = v[k * GL2D_EV_WORDS + GL2D_EV_IW];
                v[k * GL2D_EV_WORDS + GL2D_EV_IW] = swap;
            }
#endif
        }
        {
            uint16_t *ix = indices + kept * 6u;
            const uint16_t b = (uint16_t)(kept * 4u);
            ix[0] = b;
            ix[1] = (uint16_t)(b + 1u);
            ix[2] = (uint16_t)(b + 2u);
            ix[3] = b;
            ix[4] = (uint16_t)(b + 2u);
            ix[5] = (uint16_t)(b + 3u);
        }
        ++kept;
    }
    if (kept == 0u) {
        return 0;
    }

    memset(u, 0, sizeof(u));
    u[GL2D_EU_SCALE] = in->scale;
    u[GL2D_EU_FLAGS] = in->desc[KD_FLAGS];
    {
        int b;
        for (b = 0; b < 4; ++b) {
            u[GL2D_EU_KIND + b] = in->desc[KD_LAYERS + (uint32_t)b * KD_LAYER_WORDS + KDL_KIND];
        }
    }

    gl2d_bind_texture(ctx, GL2D_EO_HD,
                      in->hd != NULL && in->hd_bytes != 0u
                          ? gl2d_gen_texture_format(ctx, (uint32_t)in->hd_bytes, 1u, GL2D_RAW8, in->hd)
                          : gl2d_gen_texture_format(ctx, 4u, 1u, GL2D_RAW8, zero));
    gl2d_bind_texture(ctx, GL2D_EO_PALETTE,
                      gl2d_gen_texture_format(ctx, 0x400u, 1u, GL2D_RAW8,
                                              (const uint8_t *)in->desc + KHDAYS_DESC_WORDS * 4u));
    gl2d_bind_texture(ctx, GL2D_EO_BGEXT,
                      gl2d_gen_texture_format(ctx, 0x9000u, 1u, GL2D_RAW8, in->bgext));

    verts_vbo = gl2d_gen_buffer(ctx, kept * 4u * GL2D_EV_WORDS * 4u, verts);
    ibo = gl2d_gen_buffer(ctx, kept * 6u * 2u, indices);
    vao = gl2d_gen_vao(ctx, verts_vbo, ibo);
    if (vao == 0u) {
        return 0;
    }
    gl2d_vao_attrib(ctx, vao, 0, 4, GL2D_FLOAT, GL2D_EV_WORDS * 4u, 0u, 0u);   /* pos, uv */
    gl2d_vao_attrib(ctx, vao, 1, 4, GL2D_UNSIGNED_INT, GL2D_EV_WORDS * 4u, 16u, 0u); /* the record */
    gl2d_vao_attrib(ctx, vao, 2, 4, GL2D_UNSIGNED_INT, GL2D_EV_WORDS * 4u, 32u, 0u);
    ensure_programs(ctx, 4u); /* the element program: name 4 */
    gl2d_bind_program(ctx, 4u);
    gl2d_program_uniform(ctx, 4u, 0u, u, sizeof(u));
    gl2d_bind_vao(ctx, vao);
    gl2d_viewport(ctx, 0, 0, 256 * (int)in->scale, 192 * (int)in->scale);
    gl2d_draw_elements(ctx, GL2D_TRIANGLES, 0u, kept * 6u);
    return (int)kept;
}


int gl2d_render2d_stack(gl2d_ctx *ctx, const gl2d_render2d_inputs *in, uint32_t source3d)
{
    uint32_t u[GL2D_XU_WORDS];
    static const uint32_t zero[64];

    memset(u, 0, sizeof(u));
    u[GL2D_XU_SCALE] = in->scale;
    u[GL2D_XU_SOURCE3D] = source3d;

    gl2d_bind_texture(ctx, GL2D_XO_DESC,
                      gl2d_gen_texture_format(ctx, 0x40000u, 1u, GL2D_RAW8, in->desc));
    gl2d_bind_texture(
        ctx, GL2D_XO_LAYER3D,
        in->layer3d != NULL
            ? gl2d_gen_texture_format(ctx, 256u * 192u * 4u, 1u, GL2D_RAW8, in->layer3d)
            : gl2d_gen_texture_format(ctx, 64u * 4u, 1u, GL2D_RAW8, zero));
    gl2d_bind_texture(ctx, GL2D_XO_VRAM,
                      in->vram != NULL
                          ? gl2d_gen_texture_format(ctx, 0x18000u, 1u, GL2D_RAW8, in->vram)
                          : gl2d_gen_texture_format(ctx, 64u * 4u, 1u, GL2D_RAW8, zero));
    ensure_programs(ctx, 5u); /* the stack program: name 5 */
    gl2d_bind_program(ctx, 5u);
    gl2d_program_uniform(ctx, 5u, 0u, u, sizeof(u));
    return 1;
}
