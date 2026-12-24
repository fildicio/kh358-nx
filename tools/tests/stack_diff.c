/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* Step 4 of the SwitchGL migration (docs/SWITCHGL_MIGRATION.md): the DS effects as render
 * state, gated offline whole-frame. For every captured frame's every engine: render the
 * frame through the new backend (the per-thing draws of Steps 1-3 + the stack pass's
 * effect words), snapshot each draw's bindings as it is made, and diff the stack model's
 * whole pixel (gl2d/eval_stack.c -- the proven per-thing samples + compose.h's own
 * assembly over the emitted words) against the emulator's kd_pixel
 * (khdays_gfx_compose_host_pixel -- the reference), at EVERY dot x place. Zero mismatches
 * is Gate 4's offline verdict: the GL path's samples and effect state reproduce the
 * emulator's whole per-pixel compose, which is everything the hardware's scissor/blend/
 * brightness state has to reproduce.
 *
 * Build and run (the host's cc; no game data, no GPU):
 *   cc -std=c11 -O2 -ffp-contract=off -Wall -Wextra -Wno-unused-function \
 *      -Wno-unused-parameter -Wno-unused-variable -I port -I port/host/switch/gl2d \
 *      -o /tmp/stack_diff tools/tests/stack_diff.c \
 *      port/host/switch/gl2d/compose_host.c port/host/switch/gl2d/gl2d_state.c \
 *      port/host/switch/gl2d/render2d.c port/host/switch/gl2d/eval_text.c \
 *      port/host/switch/gl2d/eval_affine.c port/host/switch/gl2d/eval_sprite.c \
 *      port/host/switch/gl2d/eval_element.c port/host/switch/gl2d/eval_stack.c \
 *      && /tmp/stack_diff <a dump dir> [dumpNNN ...]
 *   /tmp/stack_diff --selftest         the synthetic effect frames, no data needed
 * Exit 0: every sweep exact; 1: any mismatch or refusal.
 */

#include "compose_host.h"
#include "eval_stack.h"
#include "gfx/elements.h"
#include "gfx/frame.h"
#include "render2d.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* the dump format's areas (compose2d_deko3d.c's own table, as the other gates have it) */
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

/* One frame's snapshots, taken as each draw is emitted (the shadow only holds the last
 * bindings -- the gate copies each out). */
static int snapshot_frame(gl2d_ctx *ctx, const gl2d_render2d_inputs *in, const uint32_t *params,
                          gl2d_stack_frame *f)
{
    const uint32_t *desc = in->desc;
    int b;

    memset(f, 0, sizeof(*f));
    f->scale = params[0];
    f->source3d = params[3];
    f->desc = desc; /* the stack pass binds the desc's own words; the gate's copy is them */
    f->layer3d = in->layer3d;
    f->vram = in->vram;

    for (b = 0; b < 4; ++b) {
        const uint32_t kind = desc[KD_LAYERS + (uint32_t)b * KD_LAYER_WORDS + KDL_KIND];
        const uint32_t k = kind & 0xffu;
        if ((desc[KD_FLAGS] & (1u << (KDF_BG_ON_SHIFT + (uint32_t)b))) == 0u) {
            continue; /* the frame shows it nowhere */
        }
        if (k == KDK_TEXT) {
            gl2d_render2d_text_layer(ctx, in, b);
            if (!gl2d_eval_text_bindings(ctx, &f->text[b])) {
                return 0; /* the draw made no bindings: the renderer's own failure */
            }
            f->kind_texts[b] = 1;
        } else if (k >= KDK_AFFINE && k <= KDK_LARGE_BITMAP) {
            gl2d_render2d_affine_layer(ctx, in, b);
            if (!gl2d_eval_affine_bindings(ctx, &f->affine[b])) {
                return 0;
            }
            f->kind_affines[b] = 1;
        } else if (k == KDK_3D) {
            f->kind_texts[b] = 0; /* the 3D layer's colour is the stack model's own read */
        }
    }
    if ((desc[KD_FLAGS] & KDF_OBJ_ON) != 0u) {
        const int drawn = gl2d_render2d_sprites(ctx, in);
        if (drawn > 0) {
            if (!gl2d_eval_sprite_bindings(ctx, &f->sprites)) {
                return 0; /* sprites drawn but no bindings: the renderer's own failure */
            }
            f->has_sprites = 1;
        }
        /* drawn == 0: no sprite is shown, the empty answer -- the emulator's walk of an
         * empty OAM gives the same, and no bindings are needed */
    }
    if (desc[KD_ELEMENTS] != 0u) {
        gl2d_render2d_elements(ctx, in);
        f->has_elements = 1;
        if (!gl2d_eval_element_bindings(ctx, &f->elements)) {
            return 0;
        }
    }
    gl2d_render2d_stack(ctx, in, params[3]);
    return 1;
}

static void sweep_engine(const gl2d_stack_frame *f, const khdays_compose_host_memory *memory,
                         const uint32_t *params, const uint32_t *desc, int e, const char *seq)
{
    const uint32_t scale = params[0];
    uint32_t x, row, fx, fy, bad = 0, shown = 0, worst = 0;

    for (row = 0; row < 192u; ++row) {
        for (x = 0; x < 256u; ++x) {
            for (fy = 0; fy < scale; ++fy) {
                for (fx = 0; fx < scale; ++fx) {
                    const uint32_t got = gl2d_eval_stack_pixel(f, (int)x, (int)row, fx, fy);
                    uint32_t want;
                    if (khdays_gfx_compose_host_pixel(desc, memory, params, (int)x, (int)row, fx,
                                                      fy, &want) != 0) {
                        printf("%s e%d: REFUSED -- the emulator refuses this capture's params\n",
                               seq, e);
                        ++failed;
                        return;
                    }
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
                                printf("%s e%d: first diffs (dot x,row, place fx,fy; got / want):\n",
                                       seq, e);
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
        printf("%s e%d: exact -- the whole pixel, every effect the frame uses, Gate 4 PASS\n",
               seq, e);
    } else {
        printf("%s e%d: FAIL -- %u of %u places differ, the values' widest differing bit %u\n",
               seq, e, bad, 256u * 192u * scale * scale, worst);
        ++failed;
    }
}

static void judge_dump(const char *dir, const char *seq)
{
    char path[512];
    uint8_t *params = NULL, *mem = NULL, *hd = NULL, *d3 = NULL;
    size_t params_bytes = 0, mem_bytes = 0, hd_bytes = 0, d3_bytes = 0;
    int e;

    snprintf(path, sizeof(path), "%s/%s-params.bin", dir, seq);
    params = read_file(path, &params_bytes);
    snprintf(path, sizeof(path), "%s/%s-mem.bin", dir, seq);
    mem = read_file(path, &mem_bytes);
    snprintf(path, sizeof(path), "%s/%s-hd.bin", dir, seq);
    hd = read_file(path, &hd_bytes);
    snprintf(path, sizeof(path), "%s/%s-3d.bin", dir, seq);
    d3 = read_file(path, &d3_bytes);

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
        gl2d_render2d_inputs in;
        gl2d_ctx ctx;
        gl2d_stack_frame frame;
        uint32_t flags;
        int refuse_3d = 0, refuse_hd = 0;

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
            continue;
        }
        flags = desc[KD_FLAGS];
        if ((flags & KDF_DISPLAY_MASK) != 1u || (flags & KDF_FORCED_BLANK)) {
            printf("%s e%d: skipped -- nothing composed (display off or blank)\n", seq, e);
            free(desc);
            continue;
        }
        /* the completeness the whole-frame sweep needs: the 3D the frame reads, the HD
         * buffer its things' images and tiles are in */
        if ((flags & KDF_BG0_IS_3D) && params_page[3] != 0u && d3 == NULL) {
            refuse_3d = 1; /* the frame reads a 3D layer the dump set has no image of */
        }
        {
            const uint32_t *words = (const uint32_t *)mem;
            uint32_t i, hd_words = 0;
            for (i = 0; i < 0x4000u && !hd_words; ++i) {
                hd_words |= words[0x20000u + i] != 0u;
            }
            for (i = 0; i < 0x2000u && !hd_words; ++i) {
                hd_words |= words[area_at(AOBJ) / 4u + 0x10000u + i] != 0u;
            }
            for (i = 0; i < 0x1000u && !hd_words; ++i) {
                hd_words |= words[area_at(BBG) / 4u + 0x8000u + i] != 0u;
            }
            for (i = 0; i < 0x1000u && !hd_words; ++i) {
                hd_words |= words[area_at(BOBJ) / 4u + 0x8000u + i] != 0u;
            }
            if (hd == NULL && (hd_words != 0u || desc[KD_ELEMENTS] != 0u)) {
                refuse_hd = 1; /* something names an HD tile or image without the buffer */
            }
        }
        if (refuse_3d || refuse_hd) {
            printf("%s e%d: REFUSED -- %s (the writer keeps one hd.bin and one 3d.bin a "
                   "session, with its first dump)\n",
                   seq, e,
                   refuse_3d ? "the frame reads the 3D and the dump set has no 3d.bin"
                             : "the frame names HD content and the dump set has no hd.bin");
            ++failed;
            free(desc);
            continue;
        }

        memset(&memory, 0, sizeof(memory));
        memory.bg = mem + area_at(e != 0 ? BBG : ABG);
        memory.obj = mem + area_at(e != 0 ? BOBJ : AOBJ);
        memory.bgext = mem + area_at(e != 0 ? BBGEXT : ABGEXT);
        memory.objext = mem + area_at(e != 0 ? BOBJEXT : AOBJEXT);
        memory.vram = mem + area_at(VRAM) + (size_t)(desc[KD_VRAM] & 3u) * 0x8000u;
        memory.hd = (const uint32_t *)hd;
        memory.layer3d = (const uint32_t *)d3; /* the frame's reads are refused above if absent */

        memset(&in, 0, sizeof(in));
        in.desc = desc;
        in.bg = memory.bg;
        in.bgext = memory.bgext;
        in.obj = memory.obj;
        in.objext = memory.objext;
        in.hd = memory.hd;
        in.hd_bytes = hd_bytes;
        in.layer3d = params_page[3] != 0u ? memory.layer3d : NULL;
        in.vram = memory.vram;
        in.scale = params_page[0];
        in.engine_b = e != 0;

        gl2d_init(&ctx, NULL);
        if (!snapshot_frame(&ctx, &in, params_page, &frame)) {
            printf("%s e%d: REFUSED -- a draw left no bindings (the renderer's own limit?)\n",
                   seq, e);
            ++failed;
            free(desc);
            continue;
        }
        sweep_engine(&frame, &memory, params_page, desc, e, seq);
        free(desc);
    }
done:
    free(params);
    free(mem);
    free(hd);
    free(d3);
}

/* ---- the self-test: the synthetic effect frames --------------------------------------------
 * Two frames: the plain form (windows over a two-layer stack + the BLDCNT blend + the
 * semi sprite + the see-through mix + the master brightness), and the split form (the
 * one-screen source with the 3D over a second target, a window, and the elements' fold).
 * Every effect the plan names for Step 4 is exercised; the layers'/sprites'/elements' own
 * algebra was the earlier gates' business -- here the effects and the assembly carry it. */

static void selftest(void)
{
    static uint32_t desc[0x40000 / 4];
    static uint8_t bg[0x90000], obj[0x48000], bgext[0x9000], objext[0x4800];
    static uint8_t vram[0x34000];
    static uint32_t hdbuf[1024];
    static uint32_t layer3d[256 * 192];
    khdays_compose_host_memory memory;
    gl2d_render2d_inputs in;
    gl2d_ctx ctx;
    gl2d_stack_frame frame;
    uint32_t params[32];
    int i, pass = 1;

    /* ---- frame A: the plain form -- windows, BLDCNT, the semi sprite, brightness ---- */
    memset(desc, 0, sizeof(desc));
    memset(bg, 0, sizeof(bg));
    memset(obj, 0, sizeof(obj));
    memset(bgext, 0, sizeof(bgext));
    memset(vram, 0, sizeof(vram));
    memset(hdbuf, 0, sizeof(hdbuf));
    memset(layer3d, 0, sizeof(layer3d));
    for (i = 0; i < 256; ++i) {
        desc[KHDAYS_DESC_WORDS + i / 2] |= (uint32_t)(0x03e0 ^ (i * 29)) << ((i & 1) * 16);
        desc[KHDAYS_DESC_WORDS + (256 + i) / 2] |=
            (uint32_t)(0x7c00 ^ (i * 17)) << (((256 + i) & 1) * 16);
    }
    /* two text layers, priority 1 and 2: the blend's first and second targets */
    desc[KD_FLAGS] = 1u | (0x6u << KDF_BG_ON_SHIFT); /* layers 1 and 2 shown */
    desc[KD_LAYERS + 1 * KD_LAYER_WORDS + KDL_KIND] = KDK_TEXT | (1u << 8); /* prio 1 */
    desc[KD_LAYERS + 2 * KD_LAYER_WORDS + KDL_KIND] = KDK_TEXT | (2u << 8); /* prio 2 */
    for (i = 0; i < 2; ++i) {
        const uint32_t base = KD_LAYERS + (1 + i) * KD_LAYER_WORDS;
        desc[base + KDL_WIDTH] = 256;
        desc[base + KDL_HEIGHT] = 256;
        desc[base + KDL_CHARS] = 0x2000 + (uint32_t)i * 0x1000;
        desc[base + KDL_MAP] = 0x1000 + (uint32_t)i * 0x800;
    }
    /* the tileset and maps: every dot of layer 1 opaque (index i%250+1), layer 2 likewise */
    for (i = 0; i < 64 * 32; ++i) {
        bg[0x2000 + i] = (uint8_t)(1u + (i % 250u));
        bg[0x3000 + i] = (uint8_t)(1u + ((i * 7) % 250u));
    }
    for (i = 0; i < 32 * 32; ++i) {
        bg[0x1000 + i] = (uint8_t)((i * 3) & 0x3fu); /* layer 1's map: 256-colour tiles */
        bg[0x1800 + i] = (uint8_t)((i * 5) & 0x3fu);
    }
    /* a window over the right half (win0): inside it the EFFECTS bit is on (bit 5), the
     * layers' bits all on; outside, the effects are off -- the blend shows only inside */
    desc[KD_FLAGS] |= (1u << KDF_WIN_ON_SHIFT); /* window 0 on */
    desc[KD_WIN0X] = 128u | (256u << 16);       /* x1 128, x2 256 */
    {
        for (i = 0; i < 6; ++i) {
            desc[KD_WINY + i] = 0xffffffffu; /* every line inside */
        }
    }
    desc[KD_WININ] = 0x3fu;  /* inside: everything, the effects too */
    desc[KD_WINOUT] = 0x1fu; /* outside: the things, no effects */
    /* the blend: layer 1 (the top one) the first target, layer 2 and the backdrop second */
    desc[KD_BLEND] = (1u << 16) | (1u << 1) | ((1u << 2) | (1u << 5)) << 8;
    desc[KD_COEF] = 8u | (10u << 8); /* EVA 8, EVB 10 */
    /* the master brightness: darker by 4/16 */
    desc[KD_MASTER] = (2u << 14) | 4u;
    /* a semi-transparent sprite over the left half, priority 0 (over both layers) */
    desc[KD_FLAGS] |= KDF_OBJ_ON;
    desc[KD_SPRITES + 0 * KD_SPRITE_WORDS + KDS_X] = 8;
    desc[KD_SPRITES + 0 * KD_SPRITE_WORDS + KDS_BOX] = 8u | (32u << 8) | (16u << 16);
    desc[KD_SPRITES + 0 * KD_SPRITE_WORDS + KDS_SIZE] =
        16u | (16u << 8) | KDS_SHOWN | KDS_256COLOURS | (1u << KDS_MODE_SHIFT);
    desc[KD_SPRITES + 0 * KD_SPRITE_WORDS + KDS_TILE] = 0x200u / 32u * 32u; /* 2D tile at 0x2000 */
    for (i = 0; i < 64 * 16; ++i) {
        obj[0x2000 + i] = (uint8_t)(1u + (i % 250u));
    }
    /* one element: a direct one in layer 1's slot, its own alpha showing the blend's
     * first target over it (the fold over the layer's colour) */
    desc[KD_ELEMENTS] = 1u;
    {
        uint32_t *rec = desc + KHDAYS_DESC_WORDS + 256;
        float f = 150.0f;
        rec[KE_SLOT] = 1u | KES_DIRECT;
        memcpy(&rec[KE_X], &f, 4u);
        f = 40.0f;
        memcpy(&rec[KE_Y], &f, 4u);
        f = 8.0f;
        memcpy(&rec[KE_W], &f, 4u);
        memcpy(&rec[KE_H], &f, 4u);
        rec[KE_IMAGE] = 0u;
        rec[KE_IW] = 8u;
        rec[KE_IH] = 8u;
    }
    hdbuf[0] = 64;
    hdbuf[1] = 8;
    hdbuf[2] = 8;
    for (i = 0; i < 64; ++i) {
        hdbuf[64 + i] = 0xc0000000u | (uint32_t)(i * 5) | ((i * 7) << 8) | ((i * 11) << 16);
    }

    memset(params, 0, sizeof(params));
    params[0] = 2;
    params[1] = 512;
    params[2] = 384;

    memset(&memory, 0, sizeof(memory));
    memory.bg = bg;
    memory.obj = obj;
    memory.bgext = bgext;
    memory.objext = objext;
    memory.vram = vram;
    memory.hd = hdbuf;
    memory.layer3d = NULL;

    memset(&in, 0, sizeof(in));
    in.desc = desc;
    in.bg = bg;
    in.bgext = bgext;
    in.obj = obj;
    in.objext = objext;
    in.hd = hdbuf;
    in.hd_bytes = sizeof(hdbuf);
    in.vram = vram;
    in.scale = 2;
    in.engine_b = 0;

    judged = 0;
    failed = 0;
    gl2d_init(&ctx, NULL);
    if (snapshot_frame(&ctx, &in, params, &frame)) {
        sweep_engine(&frame, &memory, params, desc, 0, "selftest-A");
    } else {
        printf("selftest-A: REFUSED -- a draw left no bindings\n");
        ++failed;
        pass = 0;
    }

    /* ---- frame B: the split form -- the 3D over a second target, the one-screen source */
    memset(desc, 0, sizeof(desc));
    for (i = 0; i < 256; ++i) {
        desc[KHDAYS_DESC_WORDS + i / 2] |= (uint32_t)(0x03e0 ^ (i * 29)) << ((i & 1) * 16);
    }
    desc[KD_FLAGS] = 1u | (0xfu << KDF_BG_ON_SHIFT) | KDF_BG0_IS_3D | KDF_SPLIT | KDF_FINE;
    /* layer 1: a text layer, the split form's second target under the 3D */
    desc[KD_LAYERS + 1 * KD_LAYER_WORDS + KDL_KIND] = KDK_TEXT;
    desc[KD_LAYERS + 1 * KD_LAYER_WORDS + KDL_WIDTH] = 256;
    desc[KD_LAYERS + 1 * KD_LAYER_WORDS + KDL_HEIGHT] = 256;
    desc[KD_LAYERS + 1 * KD_LAYER_WORDS + KDL_CHARS] = 0x2000;
    desc[KD_LAYERS + 1 * KD_LAYER_WORDS + KDL_MAP] = 0x1000;
    for (i = 0; i < 64 * 32; ++i) {
        bg[0x2000 + i] = (uint8_t)(1u + (i % 250u));
    }
    for (i = 0; i < 32 * 32; ++i) {
        bg[0x1000 + i] = (uint8_t)((i * 3) & 0x3fu);
    }
    /* the 3D image: a translucent dome over the top half (alpha 15) and an opaque core */
    for (i = 0; i < 256 * 192; ++i) {
        const int x3 = i % 256, y3 = i / 256;
        uint32_t a = x3 > 64 && x3 < 192 && y3 > 16 && y3 < 96 ? (y3 < 48 ? 15u : 31u) : 0u;
        layer3d[i] = (a << 24) | (uint32_t)((x3 * 3) & 0xff) | (((y3 * 5) & 0xff) << 8) |
                     (((x3 * 7) & 0xff) << 16);
    }
    /* the split form blends the 3D over the layer when the layer is a second target */
    desc[KD_BLEND] = (1u << 16) | (1u << 0) | ((1u << 1) | (1u << 5)) << 8;
    /* a window cutting the 3D out of the bottom quarter (win0): the split's factor F
     * comes from the 3D's alpha only where the window lets the effect show */
    desc[KD_FLAGS] |= (1u << KDF_WIN_ON_SHIFT);
    desc[KD_WIN0X] = 0u | (256u << 16);
    {
        for (i = 0; i < 6; ++i) {
            desc[KD_WINY + i] = i < 4 ? 0xffffffffu : 0u; /* the top 128 lines only */
        }
    }
    desc[KD_WININ] = 0x3fu;
    desc[KD_WINOUT] = 0x3fu;

    memset(&in, 0, sizeof(in));
    in.desc = desc;
    in.bg = bg;
    in.bgext = bgext;
    in.obj = obj;
    in.objext = objext;
    in.hd = hdbuf;
    in.hd_bytes = sizeof(hdbuf);
    in.layer3d = layer3d;
    in.vram = vram;
    in.scale = 2;
    in.engine_b = 0;

    memory.layer3d = layer3d;
    params[3] = 1; /* source3d: engine A's layer3d image */
    gl2d_init(&ctx, NULL);
    if (snapshot_frame(&ctx, &in, params, &frame)) {
        sweep_engine(&frame, &memory, params, desc, 0, "selftest-B");
    } else {
        printf("selftest-B: REFUSED -- a draw left no bindings\n");
        ++failed;
        pass = 0;
    }
    (void)pass;
    printf("selftest: %s\n",
           failed == 0 ? "PASS (frame A: windows + BLDCNT blend + the semi sprite + the "
                          "element fold + master brightness; frame B: the split form with the "
                          "3D's alpha over a second target, a window, F x 254)"
                       : "see above");
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "--selftest") == 0) {
        selftest();
        printf("stack_diff: %d engines judged, %d refused or failed\n", judged, failed);
        return failed != 0;
    }
    if (argc < 2) {
        printf("usage: stack_diff <dump dir> [dumpNNN ...]   (or --selftest)\n");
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
            printf("stack_diff: %s would not list\n", argv[1]);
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
            printf("stack_diff: no dump sets in %s\n", argv[1]);
            return 1;
        }
    }
    printf("stack_diff: %d dump sets judged, %d refused or failed\n", judged, failed);
    return failed != 0;
}
