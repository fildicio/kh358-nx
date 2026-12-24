/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* Step 1 of the SwitchGL migration (docs/SWITCHGL_MIGRATION.md): the BG text layer as a
 * textured quad, gated offline. For every captured frame's every shown TEXT layer:
 * render the layer through the new backend (gl2d/render2d.c -- the renderer's own encoding
 * of the DS's registers into textures and one uniform page), replay the draw through the
 * fragment's offline model (gl2d/eval_text.c) at EVERY output pixel of the N x N, and diff
 * against the per-pixel emulator's own kd_layer (gl2d/compose_host.c -- the reference
 * renderer). Zero mismatches is Gate 1's offline verdict for that layer.
 *
 * The gate needs no out.bmp and no 3d.bin: a layer's colour is a function of the desc, the
 * memory areas and the HD texels only, so every captured dump set with a mem.bin counts
 * (26 of them from the 04:07 session) -- the frames the full-frame harness could not judge
 * still judge the layers.
 *
 * Build and run (the host's cc; no game data, no GPU):
 *   cc -std=c11 -O2 -ffp-contract=off -Wall -Wextra -Wno-unused-function \
 *      -I port -I port/host/switch/gl2d -o /tmp/layer_diff \
 *      tools/tests/layer_diff.c port/host/switch/gl2d/compose_host.c \
 *      port/host/switch/gl2d/gl2d_state.c port/host/switch/gl2d/render2d.c \
 *      port/host/switch/gl2d/eval_text.c && /tmp/layer_diff <a dump dir> [dumpNNN ...]
 * Exit 0: every swept layer exact; 1: any layer mismatched or was refused.
 */

#include "compose_host.h"
#include "eval_affine.h"
#include "eval_text.h"
#include "gfx/elements.h"
#include "gfx/frame.h"
#include "render2d.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* the dump format's areas (compose2d_deko3d.c's own table, as frame_diff.c has it) */
#define PAGE 0x4000u
enum { ABG, AOBJ, BBG, BOBJ, ABGEXT, AOBJEXT, BBGEXT, BOBJEXT, VRAM, AREAS };
static const int area_pages[AREAS] = {32, 16, 8, 8, 2, 1, 2, 1, 8};
#define ALIGNUP(v, a) (((v) + (a) - 1u) & ~((a) - 1u))
static uint32_t area_bytes(int a)
{
    const uint32_t pages = (uint32_t)area_pages[a] * PAGE;
    return ALIGNUP(pages + pages / 8u + (a == VRAM ? 0x10000u : 0u), 0x100u);
}
static uint32_t area_at(int a)
{
    uint32_t at = 0;
    int i;
    for (i = 0; i < a; ++i) {
        at += area_bytes(i);
    }
    return at;
}

static uint8_t *read_file(const char *path, size_t *bytes_out)
{
    FILE *f = fopen(path, "rb");
    uint8_t *data;
    long size;
    if (f == NULL) {
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    data = (uint8_t *)malloc(size > 0 ? (size_t)size : 1u);
    if (data == NULL || (size > 0 && fread(data, 1, (size_t)size, f) != (size_t)size)) {
        fclose(f);
        free(data);
        return NULL;
    }
    fclose(f);
    *bytes_out = (size_t)size;
    return data;
}

static int judged, failed;

/* one layer's sweep: the renderer's bindings, the fragment's every output pixel, against
 * the emulator's kd_layer at the same dot and place */
/* the class the sweep drives: 0 the text program's layers, 1 the affine program's */
static uint32_t sweep_sample(int affine, const gl2d_text_bindings *text,
                             const gl2d_affine_bindings *aff, int x, int row, uint32_t fx,
                             uint32_t fy)
{
    return affine ? gl2d_eval_affine_sample(aff, x, row, fx, fy)
                  : gl2d_eval_text_sample(text, x, row, fx, fy);
}

static void sweep_layer(gl2d_ctx *ctx, const gl2d_render2d_inputs *in,
                        const khdays_compose_host_memory *memory, const uint32_t *params,
                        const uint32_t *desc, int e, int b, int affine, const char *seq)
{
    gl2d_text_bindings bind;
    gl2d_affine_bindings abind;
    uint32_t made_textures[GL2D_MAX_TEXTURES], made_buffers[GL2D_MAX_BUFFERS],
        made_vaos[GL2D_MAX_VAOS];
    uint32_t n_textures = 0, n_buffers = 0, n_vaos = 0, i;
    const uint32_t scale = params[0];
    uint32_t x, row, fx, fy, bad = 0, shown = 0;
    uint32_t worst = 0;
    int wret;

    /* the reference must accept this capture before its answers mean anything */
    wret = khdays_gfx_compose_host_layer(desc, memory, params, b, 0, 0, 0u, 0u);
    if (wret < 0 || wret == 1) {
        printf("%s e%d b%d: REFUSED -- the emulator refuses this capture's params\n", seq, e, b);
        ++failed;
        return;
    }
    {
        /* LAYER_DIFF_TRACE=x,y: the two sides' own reads at that dot, side by side */
        const char *trace = getenv("LAYER_DIFF_TRACE");
        if (trace != NULL) {
            int tx = 0, trow = 0;
            if (sscanf(trace, "%d,%d", &tx, &trow) == 2) {
                gl2d_text_bindings tbind;
                gl2d_affine_bindings tabind;
                if (affine) {
                    gl2d_render2d_affine_layer(ctx, in, b);
                    if (gl2d_eval_affine_bindings(ctx, &tabind)) {
                        printf("trace eval: papb %08x pcpd %08x refx %d refy %d w %u h %u "
                               "flags %08x mask %08x hdoff %x map %x chars %x bitmap %x scale %u\n",
                               tabind.u[GL2D_AU_PAPB], tabind.u[GL2D_AU_PCPD],
                               (int)tabind.u[GL2D_AU_REFX], (int)tabind.u[GL2D_AU_REFY],
                               tabind.u[GL2D_AU_WIDTH], tabind.u[GL2D_AU_HEIGHT],
                               tabind.u[GL2D_AU_FLAGS], tabind.u[GL2D_AU_BG_MASK],
                               tabind.u[GL2D_AU_HD_MAP_OFF], tabind.u[GL2D_AU_MAP],
                               tabind.u[GL2D_AU_CHARS], tabind.u[GL2D_AU_BITMAP],
                               tabind.u[GL2D_AU_SCALE]);
                    }
                } else {
                    gl2d_render2d_text_layer(ctx, in, b);
                    if (gl2d_eval_text_bindings(ctx, &tbind)) {
                        printf("trace eval: hofs %u vofs %u w %u h %u flags %08x mask %08x hdoff %x "
                               "map %x chars %x cells %u scale %u\n",
                               tbind.u[GL2D_TU_HOFS], tbind.u[GL2D_TU_VOFS], tbind.u[GL2D_TU_WIDTH],
                               tbind.u[GL2D_TU_HEIGHT], tbind.u[GL2D_TU_FLAGS],
                               tbind.u[GL2D_TU_BG_MASK], tbind.u[GL2D_TU_HD_MAP_OFF],
                               tbind.u[GL2D_TU_MAP], tbind.u[GL2D_TU_CHARS],
                               tbind.u[GL2D_TU_CELLS_BASE], tbind.u[GL2D_TU_SCALE]);
                    }
                }
                khdays_gfx_compose_host_text_trace(desc, memory, params, b, tx, trow, 0u, 0u);
                printf("trace sample: eval %08x / emulator %08x\n",
                       sweep_sample(affine, &tbind, &tabind, tx, trow, 0u, 0u),
                       (uint32_t)khdays_gfx_compose_host_layer(desc, memory, params, b, tx, trow, 0u,
                                                               0u));
            }
        }
    }

    if (affine) {
        gl2d_render2d_affine_layer(ctx, in, b);
        if (!gl2d_eval_affine_bindings(ctx, &abind)) {
            printf("%s e%d b%d: REFUSED -- the renderer left no affine bindings\n", seq, e, b);
            ++failed;
            goto done;
        }
    } else {
        gl2d_render2d_text_layer(ctx, in, b);
        if (!gl2d_eval_text_bindings(ctx, &bind)) {
            printf("%s e%d b%d: REFUSED -- the renderer left no text bindings\n", seq, e, b);
            ++failed;
            goto done;
        }
    }

    /* every output pixel of the N x N: the fragment's sample against the emulator's
     * kd_layer at the same dot and place */
    for (row = 0; row < 192u; ++row) {
        for (x = 0; x < 256u; ++x) {
            for (fy = 0; fy < scale; ++fy) {
                for (fx = 0; fx < scale; ++fx) {
                    const uint32_t got = sweep_sample(affine, &bind, &abind, (int)x, (int)row, fx, fy);
                    /* the params were validated once at the sweep's start: every per-dot
                     * value is a real colour, and the HD ones carry KD_HD (bit 31) -- an
                     * int's sign, never a refusal */
                    const uint32_t want =
                        (uint32_t)khdays_gfx_compose_host_layer(desc, memory, params, b, (int)x,
                                                                 (int)row, fx, fy);
                    if (got != want) {
                        uint32_t d = got ^ want;
                        uint32_t bit = 0;
                        while (d >>= 1) {
                            ++bit;
                        }
                        ++bad;
                        if (bit > worst) {
                            worst = bit;
                        }
                        if (shown < 6u) {
                            if (shown == 0u) {
                                printf("%s e%d b%d: first diffs (dot x,row, place fx,fy): got / want:\n",
                                       seq, e, b);
                            }
                            printf("  (%3u,%3u,%u,%u) %08x / %08x\n", x, row, fx, fy, got, want);
                            ++shown;
                        }
                    }
                }
            }
        }
    }
    if (bad == 0u) {
        printf("%s e%d b%d: exact -- the %s layer as a quad, %u dots x %ux%u places, Gate 1 "
               "PASS\n",
               seq, e, b, affine ? "affine/bitmap" : "text", 256u * 192u, scale, scale);
    } else {
        printf("%s e%d b%d: FAIL -- %u of %u places differ, the values' widest differing bit %u\n",
               seq, e, b, bad, 256u * 192u * scale * scale, worst);
        if (getenv("LAYER_DIFF_MAP") != NULL) {
            /* one char a 4x4-dot block: '.' same, 'x' a differing dot -- the shape names the
             * fault (8x8 cell clusters: the left-out; tile-shaped: the HD; a shift: scroll) */
            uint32_t bx, by, dots = 0;
            for (by = 0; by < 192u; by += 4u) {
                printf("  ");
                for (bx = 0; bx < 256u; bx += 4u) {
                    int any = 0;
                    for (fy = 0; fy < scale; ++fy) {
                        for (fx = 0; fx < scale; ++fx) {
                            if (gl2d_eval_text_sample(&bind, (int)bx, (int)by, fx, fy) !=
                                (uint32_t)khdays_gfx_compose_host_layer(desc, memory, params, b,
                                                                        (int)bx, (int)by, fx, fy)) {
                                any = 1;
                            }
                        }
                    }
                    if (any) {
                        ++dots;
                    }
                    putchar(any ? 'x' : '.');
                }
                putchar('\n');
            }
            printf("  differing 4x4 blocks: %u\n", dots);
        }
        ++failed;
    }
done:
    /* the shadow put back: this gate's ctx starts empty per engine, so everything used is
     * this layer's own -- deleted here, the next layer starts clean */
    for (i = 0; i < GL2D_MAX_TEXTURES; ++i) {
        if (ctx->state.textures[i].used) {
            made_textures[n_textures++] = i + 1u;
        }
    }
    for (i = 0; i < GL2D_MAX_BUFFERS; ++i) {
        if (ctx->state.buffers[i].used) {
            made_buffers[n_buffers++] = i + 1u;
        }
    }
    for (i = 0; i < GL2D_MAX_VAOS; ++i) {
        if (ctx->state.vaos[i].used) {
            made_vaos[n_vaos++] = i + 1u;
        }
    }
    for (i = 0; i < n_textures; ++i) {
        gl2d_delete_texture(ctx, made_textures[i]);
    }
    for (i = 0; i < n_buffers; ++i) {
        gl2d_delete_buffer(ctx, made_buffers[i]);
    }
    for (i = 0; i < n_vaos; ++i) {
        gl2d_delete_vao(ctx, made_vaos[i]);
    }
}

static void judge_dump(const char *dir, const char *seq)
{
    char path[512];
    uint8_t *params = NULL, *mem = NULL, *hd = NULL;
    size_t params_bytes = 0, mem_bytes = 0, hd_bytes = 0;
    int e;

    snprintf(path, sizeof(path), "%s/%s-params.bin", dir, seq);
    params = read_file(path, &params_bytes);
    snprintf(path, sizeof(path), "%s/%s-mem.bin", dir, seq);
    mem = read_file(path, &mem_bytes);
    snprintf(path, sizeof(path), "%s/%s-hd.bin", dir, seq);
    hd = read_file(path, &hd_bytes);

    ++judged;
    if (params == NULL || params_bytes < 0x400u || mem == NULL) {
        printf("%s: REFUSED -- no params or mem (not a Step 0+ dump set here)\n", seq);
        ++failed;
        goto done;
    }

    for (e = 0; e < 2; ++e) {
        uint32_t *desc = (uint32_t *)calloc(0x40000u, 1);
        size_t desc_bytes = 0;
        const uint32_t *params_page = (const uint32_t *)(params + (size_t)e * 0x100u);
        khdays_compose_host_memory memory;
        gl2d_ctx ctx;
        int b;

        snprintf(path, sizeof(path), "%s/%s-e%d-desc.bin", dir, seq, e);
        {
            uint8_t *raw = read_file(path, &desc_bytes);
            if (raw != NULL && desc != NULL && desc_bytes <= 0x40000u) {
                memcpy(desc, raw, desc_bytes);
            }
            free(raw);
        }
        if (desc == NULL || desc_bytes == 0u) {
            printf("%s e%d: REFUSED -- no desc\n", seq, e);
            ++failed;
            free(desc);
            continue;
        }

        if (hd == NULL) {
            /* without the session's hd.bin, a layer that names an HD tile would read past
             * nothing -- but only the engine's OWN bg map words can name one for its layers
             * (the obj maps are the sprites', not read here): the frame's other engine
             * naming HD does not bar this engine's layers. The maps are the areas' own: a
             * word per 32 bytes of pages, past them (A 0x4000 words at 0x20000, B 0x1000 at
             * its area's 0x8000). */
            const uint32_t *words = (const uint32_t *)mem;
            const uint32_t at = e != 0 ? area_at(BBG) / 4u + 0x8000u : 0x20000u;
            const uint32_t count = e != 0 ? 0x1000u : 0x4000u;
            uint32_t i, hd_words = 0;
            for (i = 0; i < count; ++i) {
                hd_words |= words[at + i] != 0u;
            }
            if (hd_words != 0u) {
                printf("%s e%d: skipped -- no hd.bin and this engine's layers name HD tiles "
                       "(the writer keeps one hd.bin a session, with its first dump)\n",
                       seq, e);
                free(desc);
                continue;
            }
        }
        memset(&memory, 0, sizeof(memory));
        memory.bg = mem + area_at(e != 0 ? BBG : ABG);
        memory.obj = mem + area_at(e != 0 ? BOBJ : AOBJ);
        memory.bgext = mem + area_at(e != 0 ? BBGEXT : ABGEXT);
        memory.objext = mem + area_at(e != 0 ? BOBJEXT : AOBJEXT);
        memory.vram = mem + area_at(VRAM) + (size_t)(desc[KD_VRAM] & 3u) * 0x8000u;
        memory.hd = (const uint32_t *)hd;
        memory.layer3d = NULL; /* the layers never ask: only kd_pixel's 3D paths do */

        gl2d_init(&ctx, NULL); /* host-test mode: the shadow alone, no emitter */
        for (b = 0; b < 4; ++b) {
            const uint32_t base = KD_LAYERS + (uint32_t)b * KD_LAYER_WORDS;
            const uint32_t kind = desc[base + KDL_KIND];
            gl2d_render2d_inputs in;

            {
                const uint32_t k = kind & 0xffu;
                if ((desc[KD_FLAGS] & (1u << (KDF_BG_ON_SHIFT + (uint32_t)b))) == 0u ||
                    (k != KDK_TEXT && (k < KDK_AFFINE || k > KDK_LARGE_BITMAP))) {
                    continue; /* not shown, or a kind this step does not cover (the 3D's own) */
                }
            }
            in.desc = desc;
            in.bg = memory.bg;
            in.bgext = memory.bgext;
            in.hd = memory.hd;
            in.hd_bytes = hd_bytes;
            in.scale = params_page[0];
            in.engine_b = e != 0;
            sweep_layer(&ctx, &in, &memory, params_page, desc, e, b,
                        (kind & 0xffu) != KDK_TEXT, seq);
        }
        free(desc);
    }
done:
    free(params);
    free(mem);
    free(hd);
}

/* ---- the self-test: the affine paths on synthetic frames -----------------------------
 * No captured frame shows an affine/bitmap layer (the 04:07 session's scenes are text + the
 * 3D), so the affine half-step is proven the way band_exactness proved the band algebra: a
 * synthetic engine A -- the affine transform with dots outside, the extended form's flips
 * and ext palette, the bitmap read straight, the wrap, the mosaic -- swept through the same
 * gate path a capture takes: the renderer's draw, the fragment's model, the emulator's own
 * kd_layer, every dot x place. */

static void selftest(void)
{
    static uint32_t desc[0x40000 / 4];
    static uint8_t bg[0x90000], bgext[0x9000], obj[0x48000], bgext_unused[0x9000];
    static uint8_t vram[0x34000];
    khdays_compose_host_memory memory;
    gl2d_render2d_inputs in;
    gl2d_ctx ctx;
    uint32_t params[32];
    int b;

    memset(desc, 0, sizeof(desc));
    memset(bg, 0, sizeof(bg));
    memset(bgext, 0, sizeof(bgext));
    memset(obj, 0, sizeof(obj));
    memset(vram, 0, sizeof(vram));

    /* the frame: engine A showing layers 1-3, display 1 */
    desc[KD_FLAGS] = 1u | (0xeu << KDF_BG_ON_SHIFT);
    desc[KD_MOSAIC] = 3u | (5u << 8);
    /* the palette, 16-bit: every index a colour, none 0 */
    {
        int i;
        for (i = 0; i < 256; ++i) {
            desc[KHDAYS_DESC_WORDS + i / 2] |= (uint32_t)(0x7c1f ^ (i * 37)) << ((i & 1) * 16);
        }
    }
    /* the extended palette, slot 0: bank 5 a distinct one */
    {
        int i;
        for (i = 0; i < 256; ++i) {
            bgext[0x2000 + 5 * 512 + 2 * i] = (uint8_t)(i * 3);
            bgext[0x2000 + 5 * 512 + 2 * i + 1] = (uint8_t)(0x40 | i);
        }
    }
    /* the affine map at 0x1000 (32x32 cells, 8-bit entries) and its tiles at 0x2000 */
    {
        int c;
        for (c = 0; c < 32 * 32; ++c) {
            bg[0x1000 + c] = (uint8_t)((c * 7) & 0x3f); /* tiles 0-63, the odd rows flipped */
        }
        for (c = 0; c < 64 * 64; ++c) {
            bg[0x2000 + c] = (uint8_t)((c / 64 * 13 + c) & 0xff); /* no index 0: a colour */
            if ((c / 64) % 2 == 0) {
                bg[0x2000 + c] = bg[0x2000 + c] == 0u ? 1u : bg[0x2000 + c];
            }
        }
    }
    /* the extended form's 16-bit map at 0x4000, flips in the entries; its tiles at 0x5000 */
    {
        int c;
        for (c = 0; c < 32 * 32; ++c) {
            const uint32_t entry = ((c * 11) & 0x3fu) | ((c % 3) == 0 ? 0x400u : 0u) |
                                   ((c % 5) == 0 ? 0x800u : 0u) | (5u << 12) /* bank 5 */;
            bg[0x4000 + 2 * c] = (uint8_t)entry;
            bg[0x4000 + 2 * c + 1] = (uint8_t)(entry >> 8);
        }
        for (c = 0; c < 64 * 64; ++c) {
            bg[0x5000 + c] = (uint8_t)((c / 64 * 29 + c * 3) & 0xff) + 1u;
        }
    }
    /* the bitmap at 0x3000 */
    {
        int i;
        for (i = 0; i < 256 * 256; ++i) {
            bg[0x3000 + i] = (uint8_t)((i * 11 + i / 256 * 7) & 0xff);
            if (bg[0x3000 + i] == 0u) {
                bg[0x3000 + i] = 9u; /* the emulator and the evaluator agree on 0 either way,
                                        but a colour exercises the palette read */
            }
        }
    }

    /* layer 1: the affine, its source past the map's edge on the left (dots outside) */
    desc[KD_LAYERS + 1 * KD_LAYER_WORDS + KDL_KIND] = KDK_AFFINE;
    desc[KD_LAYERS + 1 * KD_LAYER_WORDS + KDL_WIDTH] = 256;
    desc[KD_LAYERS + 1 * KD_LAYER_WORDS + KDL_HEIGHT] = 256;
    desc[KD_LAYERS + 1 * KD_LAYER_WORDS + KDL_CHARS] = 0x2000;
    desc[KD_LAYERS + 1 * KD_LAYER_WORDS + KDL_MAP] = 0x1000;
    desc[KD_LAYERS + 1 * KD_LAYER_WORDS + KDL_REFX] = (uint32_t)-600 << 8;
    desc[KD_LAYERS + 1 * KD_LAYER_WORDS + KDL_REFY] = 100 << 8;
    desc[KD_LAYERS + 1 * KD_LAYER_WORDS + KDL_PAPB] = 256; /* pa 1.0, pb 0 */
    desc[KD_LAYERS + 1 * KD_LAYER_WORDS + KDL_PCPD] = 256u << 16; /* pc 0, pd 1.0 */

    /* layer 2: the extended affine, a shear (pb), the ext palette's slot 1 */
    desc[KD_LAYERS + 2 * KD_LAYER_WORDS + KDL_KIND] = KDK_AFFINE_EXT | (1u << KDL_EXT_SLOT_SHIFT);
    desc[KD_LAYERS + 2 * KD_LAYER_WORDS + KDL_WIDTH] = 256;
    desc[KD_LAYERS + 2 * KD_LAYER_WORDS + KDL_HEIGHT] = 256;
    desc[KD_LAYERS + 2 * KD_LAYER_WORDS + KDL_CHARS] = 0x5000;
    desc[KD_LAYERS + 2 * KD_LAYER_WORDS + KDL_MAP] = 0x4000;
    desc[KD_LAYERS + 2 * KD_LAYER_WORDS + KDL_REFX] = 40 << 8;
    desc[KD_LAYERS + 2 * KD_LAYER_WORDS + KDL_REFY] = (uint32_t)-30 << 8;
    desc[KD_LAYERS + 2 * KD_LAYER_WORDS + KDL_PAPB] = 256 | (60u << 16); /* pa 1.0, pb 0.23 */
    desc[KD_LAYERS + 2 * KD_LAYER_WORDS + KDL_PCPD] = (uint32_t)-40 | (256u << 16); /* a skew */

    /* layer 3: the bitmap read straight, its mosaic on */
    desc[KD_LAYERS + 3 * KD_LAYER_WORDS + KDL_KIND] = KDK_BITMAP256 | KDL_MOSAIC;
    desc[KD_LAYERS + 3 * KD_LAYER_WORDS + KDL_WIDTH] = 256;
    desc[KD_LAYERS + 3 * KD_LAYER_WORDS + KDL_HEIGHT] = 256;
    desc[KD_LAYERS + 3 * KD_LAYER_WORDS + KDL_BITMAP] = 0x3000;
    desc[KD_LAYERS + 3 * KD_LAYER_WORDS + KDL_REFX] = 8 << 8;
    desc[KD_LAYERS + 3 * KD_LAYER_WORDS + KDL_REFY] = (uint32_t)-8 << 8;
    desc[KD_LAYERS + 3 * KD_LAYER_WORDS + KDL_PAPB] = 256;
    desc[KD_LAYERS + 3 * KD_LAYER_WORDS + KDL_PCPD] = 256u << 16;

    memset(&memory, 0, sizeof(memory));
    memory.bg = bg;
    memory.obj = obj;
    memory.bgext = bgext;
    memory.objext = bgext_unused;
    memory.vram = vram;
    memory.hd = NULL; /* no HD: the map words are 0, the plain paths everywhere */
    memory.layer3d = NULL;

    memset(params, 0, sizeof(params));
    params[0] = 2; /* scale 2x */
    params[1] = 512;
    params[2] = 384;

    memset(&in, 0, sizeof(in));
    in.desc = desc;
    in.bg = bg;
    in.bgext = bgext;
    in.hd = NULL;
    in.hd_bytes = 0;
    in.scale = 2;
    in.engine_b = 0;

    gl2d_init(&ctx, NULL);
    judged = 0;
    failed = 0;
    for (b = 1; b < 4; ++b) {
        ++judged;
        sweep_layer(&ctx, &in, &memory, params, desc, 0, b, 1, "selftest");
    }
    /* the wrap: the same affine layer, wrapped to its source's size */
    desc[KD_LAYERS + 1 * KD_LAYER_WORDS + KDL_KIND] = KDK_AFFINE | KDL_WRAP;
    gl2d_init(&ctx, NULL);
    ++judged;
    sweep_layer(&ctx, &in, &memory, params, desc, 0, 1, 1, "selftest-wrap");
    printf("selftest: %s\n", failed == 0 ? "PASS (affine outside, affine-ext shear + ext "
                                           "palette + flips, bitmap-256 with the mosaic, wrap)"
                                         : "see above");
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "--selftest") == 0) {
        selftest();
        printf("layer_diff: %d layers judged, %d refused or failed\n", judged, failed);
        return failed != 0;
    }
    if (argc < 2) {
        printf("usage: layer_diff <dump dir> [dumpNNN ...]\n");
        return 1;
    }
    if (argc > 2) {
        int i;
        for (i = 2; i < argc; ++i) {
            judge_dump(argv[1], argv[i]);
        }
    } else {
        char find[600];
        FILE *list;
        char seq[32];
        snprintf(find, sizeof(find),
                 "ls %s/*-params.bin 2>/dev/null | sed 's/.*\\///; s/-params\\.bin//'", argv[1]);
        list = popen(find, "r");
        if (list == NULL) {
            printf("layer_diff: %s would not list\n", argv[1]);
            return 1;
        }
        while (fgets(seq, sizeof(seq), list) != NULL) {
            size_t n = strlen(seq);
            while (n > 0u && (seq[n - 1] == '\n' || seq[n - 1] == '\r')) {
                seq[--n] = 0;
            }
            if (n > 0u) {
                judge_dump(argv[1], seq);
            }
        }
        pclose(list);
        if (judged == 0) {
            printf("layer_diff: no dump sets in %s\n", argv[1]);
            return 1;
        }
    }
    printf("layer_diff: %d dump sets judged, %d refused or failed\n", judged, failed);
    return failed != 0;
}
