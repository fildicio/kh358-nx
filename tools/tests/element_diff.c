/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* Step 3 of the SwitchGL migration (docs/SWITCHGL_MIGRATION.md): the elements as quads,
 * gated offline. For every captured frame's every engine: render the elements through the
 * new backend (gl2d/render2d.c's quad stream), replay the fold's offline model
 * (gl2d/eval_element.c), and diff kd_element_layer's and kd_element_sprites' own answers
 * (gl2d/compose_host.c -- the reference). The BASE colour both sides fold over is the
 * emulator's own layer/sprite answer -- the same base fed to both, so the diff isolates
 * the fold alone, whatever the layer kind (the 3D's included).
 *
 * The sweep also judges the port's element-rows optimization (the emulator walks the rows
 * words, `part` bit 26; the evaluator walks every quad the stream holds).
 *
 * Build and run (the host's cc; no game data, no GPU):
 *   cc -std=c11 -O2 -ffp-contract=off -Wall -Wextra -Wno-unused-function \
 *      -Wno-unused-parameter -Wno-unused-variable -I port -I port/host/switch/gl2d \
 *      -o /tmp/element_diff tools/tests/element_diff.c \
 *      port/host/switch/gl2d/compose_host.c port/host/switch/gl2d/gl2d_state.c \
 *      port/host/switch/gl2d/render2d.c port/host/switch/gl2d/eval_element.c \
 *      && /tmp/element_diff <a dump dir> [dumpNNN ...]
 *   /tmp/element_diff --selftest         the synthetic cases, no data needed
 * Exit 0: every sweep exact; 1: any mismatch or refusal.
 */

#include "compose_host.h"
#include "eval_element.h"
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

static void sweep_engine(gl2d_ctx *ctx, const gl2d_render2d_inputs *in,
                         const khdays_compose_host_memory *memory, const uint32_t *params,
                         const uint32_t *desc, int e, const char *seq)
{
    gl2d_element_bindings bind;
    const uint32_t scale = params[0];
    uint32_t x, row, fx, fy, bad = 0, shown = 0, worst = 0;
    uint32_t base4[4], want4[4], got4[4];
    int b, drawn;

    drawn = gl2d_render2d_elements(ctx, in);
    if (drawn == 0) {
        printf("%s e%d: skipped -- no elements\n", seq, e);
        return;
    }
    if (!gl2d_eval_element_bindings(ctx, &bind)) {
        printf("%s e%d: REFUSED -- the renderer left no element bindings\n", seq, e);
        ++failed;
        return;
    }

    /* the layer folds: every layer the frame shows, the base the emulator's own answer */
    for (b = 0; b < 4; ++b) {
        if ((desc[KD_FLAGS] & (1u << (KDF_BG_ON_SHIFT + (uint32_t)b))) == 0u) {
            continue; /* the emulator folds only the layers the frame shows */
        }
        for (row = 0; row < 192u; ++row) {
            for (x = 0; x < 256u; ++x) {
                for (fy = 0; fy < scale; ++fy) {
                    for (fx = 0; fx < scale; ++fx) {
                        uint32_t base = (uint32_t)khdays_gfx_compose_host_layer(
                            desc, memory, params, b, (int)x, (int)row, fx, fy);
                        uint32_t got = gl2d_eval_element_layer(&bind, b, (int)x, (int)row, fx, fy,
                                                               base);
                        uint32_t want;
                        if (khdays_gfx_compose_host_element_fold(desc, memory, params, b, (int)x,
                                                                 (int)row, fx, fy, base,
                                                                 &want) != 0) {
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
                                    printf("%s e%d b%d: first fold diffs (dot, place; got / want):\n",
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
    }

    /* the sprites fold, when the frame shows sprites */
    if ((desc[KD_FLAGS] & KDF_OBJ_ON) != 0u) {
        for (row = 0; row < 192u; ++row) {
            for (x = 0; x < 256u; ++x) {
                for (fy = 0; fy < scale; ++fy) {
                    for (fx = 0; fx < scale; ++fx) {
                        if (khdays_gfx_compose_host_sprites(desc, memory, params, (int)x, (int)row,
                                                             fx, fy, base4) != 0) {
                            printf("%s e%d: REFUSED -- the emulator refuses this capture's params\n",
                                   seq, e);
                            ++failed;
                            return;
                        }
                        gl2d_eval_element_sprites(&bind, (int)x, (int)row, fx, fy, base4, got4);
                        if (khdays_gfx_compose_host_element_sprites_fold(
                                desc, memory, params, (int)x, (int)row, fx, fy, base4, want4) != 0) {
                            printf("%s e%d: REFUSED -- the emulator refuses this capture's params\n",
                                   seq, e);
                            ++failed;
                            return;
                        }
                        {
                            uint32_t k;
                            for (k = 0; k < 4u; ++k) {
                                if (got4[k] != want4[k]) {
                                    uint32_t d = got4[k] ^ want4[k];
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
                                            printf("%s e%d spr: first fold diffs (dot, place; "
                                                   "colour/prio/mode/window):\n",
                                                   seq, e);
                                        }
                                        printf("  (%3u,%3u,%u,%u) %08x %u %u %u / %08x %u %u %u\n",
                                               x, row, fx, fy, got4[0], got4[1], got4[2], got4[3],
                                               want4[0], want4[1], want4[2], want4[3]);
                                        ++shown;
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    if (bad == 0u) {
        printf("%s e%d: exact -- %d elements' folds, every shown layer and the sprites' slot, "
               "Gate 3 PASS\n",
               seq, e, drawn);
    } else {
        printf("%s e%d: FAIL -- %u folds differ, the values' widest differing bit %u\n", seq, e,
               bad, worst);
        ++failed;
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
        gl2d_render2d_inputs in;
        gl2d_ctx ctx;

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
        if (desc[KD_ELEMENTS] == 0u) {
            printf("%s e%d: skipped -- no elements\n", seq, e);
            free(desc);
            continue;
        }
        if (desc[KD_ELEMENTS] > 128u) {
            /* the renderer's stream holds 128 quads: a frame beyond that is refused, not
             * silently truncated (the emulator walks every record) */
            printf("%s e%d: REFUSED -- %u elements, the stream holds 128 (the renderer's own "
                   "limit; raise the buffers' size if the game ever names so many)\n",
                   seq, e, desc[KD_ELEMENTS]);
            ++failed;
            free(desc);
            continue;
        }
        /* the elements' images live in the hd buffer: without the session's hd.bin the
         * fold would read past nothing (the emulator's the same), so the sweep is honest
         * only where the hd buffer is there */
        if (hd == NULL) {
            printf("%s e%d: REFUSED -- no hd.bin and the elements' images are in it "
                   "(the writer keeps one a session, with its first dump)\n",
                   seq, e);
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
        memory.layer3d = NULL; /* the folds' bases are fed by the caller; the 3D itself is
                                  the emulator's own layer answer, read only where a base
                                  asks for it */

        memset(&in, 0, sizeof(in));
        in.desc = desc;
        in.bg = memory.bg;
        in.bgext = memory.bgext;
        in.obj = memory.obj;
        in.objext = memory.objext;
        in.hd = memory.hd;
        in.hd_bytes = hd_bytes;
        in.scale = params_page[0];
        in.engine_b = e != 0;

        gl2d_init(&ctx, NULL);
        sweep_engine(&ctx, &in, &memory, params_page, desc, e, seq);
        free(desc);
    }
done:
    free(params);
    free(mem);
    free(hd);
}

/* ---- the self-test: the synthetic element frames ------------------------------------------
 * The fold's own cases: the direct form's alpha over a shown layer, the indexed form's
 * opaque cover, the extended indexed form through the layer's ext palette, two direct
 * elements over each other (the through-weighted accumulation), the indexed under the
 * directs, the see-through tail over an empty layer, the sprites' slot with its half-alpha
 * rule and the semi mode, the picture early-out, and the slot filter itself. */

static void selftest(void)
{
    static uint32_t desc[0x40000 / 4];
    static uint8_t bg[0x90000], obj[0x48000], bgext[0x9000], objext_unused[0x4800];
    static uint8_t vram[0x34000];
    static uint32_t hdbuf[1024];
    khdays_compose_host_memory memory;
    gl2d_render2d_inputs in;
    gl2d_ctx ctx;
    uint32_t params[32];
    uint32_t *rec;
    int i;

    memset(desc, 0, sizeof(desc));
    memset(bg, 0, sizeof(bg));
    memset(obj, 0, sizeof(obj));
    memset(bgext, 0, sizeof(bgext));
    memset(vram, 0, sizeof(vram));
    memset(hdbuf, 0, sizeof(hdbuf));

    /* the frame: engine A showing layers 1 and 2 (b1 with an ext palette slot), the
     * sprites on, display 1 */
    desc[KD_FLAGS] = 1u | KDF_OBJ_ON | (0x6u << KDF_BG_ON_SHIFT);
    desc[KD_LAYERS + 1 * KD_LAYER_WORDS + KDL_KIND] =
        KDK_TEXT | (2u << KDL_EXT_SLOT_SHIFT); /* an ext slot, for the extended form */
    desc[KD_LAYERS + 2 * KD_LAYER_WORDS + KDL_KIND] = KDK_TEXT;
    /* the palette: the elements' indexed bank (t & 0xff) and the sprites' (256 + index) */
    for (i = 0; i < 256; ++i) {
        desc[KHDAYS_DESC_WORDS + i / 2] |= (uint32_t)(0x03e0 ^ (i * 29)) << ((i & 1) * 16);
        desc[KHDAYS_DESC_WORDS + (256 + i) / 2] |=
            (uint32_t)(0x7c00 ^ (i * 17)) << (((256 + i) & 1) * 16);
    }
    /* the extended layer palette, slot 1, bank 7 */
    for (i = 0; i < 256; ++i) {
        bgext[0x2000 + 7 * 512 + 2 * i] = (uint8_t)(i * 3);
        bgext[0x2000 + 7 * 512 + 2 * i + 1] = (uint8_t)(0x20 | (i >> 3));
    }

    /* the hd buffer: image 0's texels at word 64 (a 8x8 direct RGBA image), image 1's at
     * word 256 (an 8x8 indexed one), image 2's at word 512 (indexed extended) */
    hdbuf[0] = 64;  /* image 0: first texel */
    hdbuf[1] = 8;   /* its width */
    hdbuf[2] = 8;   /* its height */
    hdbuf[4] = 256; /* image 1: first */
    hdbuf[5] = 8;
    hdbuf[6] = 8;
    hdbuf[8] = 512; /* image 2: first */
    hdbuf[9] = 8;
    hdbuf[10] = 8;
    for (i = 0; i < 64; ++i) {
        /* image 0: direct RGBA, a graded alpha so both the fold's paths walk */
        hdbuf[64 + i] = 0x80000000u | (uint32_t)((i * 5) & 0xff) | (((i * 7) & 0xff) << 8) |
                        (((i * 11) & 0xff) << 16);
        if ((i & 7) < 4) {
            hdbuf[64 + i] |= 0x7f000000u; /* half the texels nearly opaque */
        }
        /* image 1: indexed, all opaque */
        hdbuf[256 + i] = KET_OPAQUE | (uint32_t)((i * 3) & 0xff);
        /* image 2: indexed extended, bank 7 */
        hdbuf[512 + i] = KET_OPAQUE | KET_EXTENDED | (7u << KET_EXT_PAL_SHIFT) |
                         (uint32_t)((i * 13) & 0xff);
    }

    /* the elements, topmost of a slot first */
    desc[KD_ELEMENTS] = 6;
    rec = desc + KHDAYS_DESC_WORDS + 256;
    /* element 0: a direct RGBA one over layer 1's slot at (16,16), 8x8 DS, alpha-graded */
    rec[0 * KE_WORDS + KE_SLOT] = 1u | KES_DIRECT;
    {
        float f = 16.0f;
        memcpy(&rec[0 * KE_WORDS + KE_X], &f, 4u);
        f = 16.0f;
        memcpy(&rec[0 * KE_WORDS + KE_Y], &f, 4u);
        f = 8.0f;
        memcpy(&rec[0 * KE_WORDS + KE_W], &f, 4u);
        memcpy(&rec[0 * KE_WORDS + KE_H], &f, 4u);
    }
    rec[0 * KE_WORDS + KE_IMAGE] = 0u;
    rec[0 * KE_WORDS + KE_IW] = 8u;
    rec[0 * KE_WORDS + KE_IH] = 8u;
    /* element 1: another direct one OVER element 0's place (the accumulation), slot 1 */
    rec[1 * KE_WORDS + KE_SLOT] = 1u | KES_DIRECT;
    {
        float f = 18.0f;
        memcpy(&rec[1 * KE_WORDS + KE_X], &f, 4u);
        f = 18.0f;
        memcpy(&rec[1 * KE_WORDS + KE_Y], &f, 4u);
        f = 8.0f;
        memcpy(&rec[1 * KE_WORDS + KE_W], &f, 4u);
        memcpy(&rec[1 * KE_WORDS + KE_H], &f, 4u);
    }
    rec[1 * KE_WORDS + KE_IMAGE] = 0u;
    rec[1 * KE_WORDS + KE_IW] = 8u;
    rec[1 * KE_WORDS + KE_IH] = 8u;
    /* element 2: an indexed opaque one UNDER the directs' place, slot 1 (the `under` path) */
    rec[2 * KE_WORDS + KE_SLOT] = 1u;
    {
        float f = 17.0f;
        memcpy(&rec[2 * KE_WORDS + KE_X], &f, 4u);
        f = 17.0f;
        memcpy(&rec[2 * KE_WORDS + KE_Y], &f, 4u);
        f = 9.0f;
        memcpy(&rec[2 * KE_WORDS + KE_W], &f, 4u);
        memcpy(&rec[2 * KE_WORDS + KE_H], &f, 4u);
    }
    rec[2 * KE_WORDS + KE_IMAGE] = 1u;
    rec[2 * KE_WORDS + KE_IW] = 8u;
    rec[2 * KE_WORDS + KE_IH] = 8u;
    /* element 3: the extended indexed form, layer 2's slot (the ext palette read) */
    rec[3 * KE_WORDS + KE_SLOT] = 2u;
    {
        float f = 48.0f;
        memcpy(&rec[3 * KE_WORDS + KE_X], &f, 4u);
        f = 32.0f;
        memcpy(&rec[3 * KE_WORDS + KE_Y], &f, 4u);
        f = 8.0f;
        memcpy(&rec[3 * KE_WORDS + KE_W], &f, 4u);
        memcpy(&rec[3 * KE_WORDS + KE_H], &f, 4u);
    }
    rec[3 * KE_WORDS + KE_IMAGE] = 2u;
    rec[3 * KE_WORDS + KE_IW] = 8u;
    rec[3 * KE_WORDS + KE_IH] = 8u;
    /* element 4: a sprites-slot direct one at (96,64) with the semi bit -- the half-alpha
     * rule and the semi mode */
    rec[4 * KE_WORDS + KE_SLOT] = KES_SPRITES | 0u | KES_DIRECT | (1u << KES_SEMI_SHIFT);
    {
        float f = 96.0f;
        memcpy(&rec[4 * KE_WORDS + KE_X], &f, 4u);
        f = 64.0f;
        memcpy(&rec[4 * KE_WORDS + KE_Y], &f, 4u);
        f = 8.0f;
        memcpy(&rec[4 * KE_WORDS + KE_W], &f, 4u);
        memcpy(&rec[4 * KE_WORDS + KE_H], &f, 4u);
    }
    rec[4 * KE_WORDS + KE_IMAGE] = 0u;
    rec[4 * KE_WORDS + KE_IW] = 8u;
    rec[4 * KE_WORDS + KE_IH] = 8u;
    /* element 5: a picture, over the split form: the fold never sees it */
    rec[5 * KE_WORDS + KE_SLOT] = 1u | KES_PICTURE;
    {
        float f = 128.0f;
        memcpy(&rec[5 * KE_WORDS + KE_X], &f, 4u);
        f = 128.0f;
        memcpy(&rec[5 * KE_WORDS + KE_Y], &f, 4u);
        f = 8.0f;
        memcpy(&rec[5 * KE_WORDS + KE_W], &f, 4u);
        memcpy(&rec[5 * KE_WORDS + KE_H], &f, 4u);
    }
    rec[5 * KE_WORDS + KE_IMAGE] = 0u;
    rec[5 * KE_WORDS + KE_IW] = 8u;
    rec[5 * KE_WORDS + KE_IH] = 8u;
    /* and the split flag on, so element 5's early-out is exercised */
    desc[KD_FLAGS] |= KDF_SPLIT;

    memset(&memory, 0, sizeof(memory));
    memory.bg = bg;
    memory.obj = obj;
    memory.bgext = bgext;
    memory.objext = objext_unused;
    memory.vram = vram;
    memory.hd = hdbuf;
    memory.layer3d = NULL;

    memset(params, 0, sizeof(params));
    params[0] = 2; /* scale 2x */
    params[1] = 512;
    params[2] = 384;

    memset(&in, 0, sizeof(in));
    in.desc = desc;
    in.bg = bg;
    in.bgext = bgext;
    in.obj = obj;
    in.objext = objext_unused;
    in.hd = hdbuf;
    in.hd_bytes = sizeof(hdbuf);
    in.scale = 2;
    in.engine_b = 0;

    judged = 0;
    failed = 0;
    gl2d_init(&ctx, NULL);
    sweep_engine(&ctx, &in, &memory, params, desc, 0, "selftest");
    printf("selftest: %s\n",
           failed == 0 ? "PASS (the direct alpha accumulation, the indexed opaque cover, the "
                          "extended form's ext palette, the under and see-through tails, the "
                          "sprites' half-alpha and semi mode, the picture early-out, the slot "
                          "filter)"
                       : "see above");
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "--selftest") == 0) {
        selftest();
        printf("element_diff: %d engines judged, %d refused or failed\n", judged, failed);
        return failed != 0;
    }
    if (argc < 2) {
        printf("usage: element_diff <dump dir> [dumpNNN ...]   (or --selftest)\n");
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
            printf("element_diff: %s would not list\n", argv[1]);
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
            printf("element_diff: no dump sets in %s\n", argv[1]);
            return 1;
        }
    }
    printf("element_diff: %d dump sets judged, %d refused or failed\n", judged, failed);
    return failed != 0;
}
