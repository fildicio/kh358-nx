/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* Step 2 of the SwitchGL migration (docs/SWITCHGL_MIGRATION.md): the sprites as instanced
 * quads, gated offline. For every captured frame's every engine: render the shown sprites
 * through the new backend (gl2d/render2d.c's quad stream -- the per-sprite records the
 * draw carries), replay the fragment's offline model (gl2d/eval_sprite.c) at EVERY output
 * pixel of the N x N, and diff kd_sprites' own answer (gl2d/compose_host.c -- the
 * reference) in all four of its words: the colour, the priority, the mode, the window bit.
 * Zero mismatches is Gate 2's offline verdict.
 *
 * The sweep also judges the port's own rows optimization: the emulator walks the sprites
 * the desc's rows words name (part bit 26), the evaluator walks every quad the renderer
 * emitted -- a rows mask that misses a covering sprite shows here as a diff.
 *
 * Build and run (the host's cc; no game data, no GPU):
 *   cc -std=c11 -O2 -ffp-contract=off -Wall -Wextra -Wno-unused-function \
 *      -Wno-unused-parameter -Wno-unused-variable -I port -I port/host/switch/gl2d \
 *      -o /tmp/sprite_diff tools/tests/sprite_diff.c \
 *      port/host/switch/gl2d/compose_host.c port/host/switch/gl2d/gl2d_state.c \
 *      port/host/switch/gl2d/render2d.c port/host/switch/gl2d/eval_sprite.c \
 *      && /tmp/sprite_diff <a dump dir> [dumpNNN ...]
 *   /tmp/sprite_diff --selftest         the synthetic cases, no data needed
 * Exit 0: every sweep exact; 1: any mismatch or refusal.
 */

#include "compose_host.h"
#include "eval_sprite.h"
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
    gl2d_sprite_bindings bind;
    const uint32_t scale = params[0];
    uint32_t x, row, fx, fy, bad = 0, shown = 0, worst = 0, raster_bad = 0, unshown = 0, raster_shown = 0;
    uint32_t got[4], want[4], rast[4];
    int drawn;

    drawn = gl2d_render2d_sprites(ctx, in);
    if (drawn == 0) {
        /* nothing shown: the emulator's answer must be the empty one everywhere */
        memset(bind.u, 0, sizeof(bind.u));
        bind.obj = bind.objext = bind.palette = NULL;
        bind.hd = NULL;
        bind.verts = NULL;
        bind.sprites = 0;
    } else if (!gl2d_eval_sprite_bindings(ctx, &bind)) {
        printf("%s e%d: REFUSED -- the renderer left no sprite bindings\n", seq, e);
        ++failed;
        return;
    }

    for (row = 0; row < 192u; ++row) {
        for (x = 0; x < 256u; ++x) {
            for (fy = 0; fy < scale; ++fy) {
                for (fx = 0; fx < scale; ++fx) {
                    uint32_t k;
                    gl2d_eval_sprite_sample(&bind, (int)x, (int)row, fx, fy, got);
                    if (khdays_gfx_compose_host_sprites(desc, memory, params, (int)x, (int)row, fx,
                                                        fy, want) != 0) {
                        printf("%s e%d: REFUSED -- the emulator refuses this capture's params\n",
                               seq, e);
                        ++failed;
                        return;
                    }
                    /* Gate 4b: the raster's draw/depth state replayed, against the same answer */
                    gl2d_eval_sprite_raster(&bind, (int)x, (int)row, fx, fy, rast, &unshown);
                    if (memcmp(rast, want, sizeof(rast)) != 0) {
                        ++raster_bad;
                        if (raster_shown < 4u) {
                            printf("  raster (%3u,%3u,%u,%u) %08x %u %u %u / %08x %u %u %u\n", x, row, fx, fy,
                                   rast[0], rast[1], rast[2], rast[3], want[0], want[1], want[2], want[3]);
                            ++raster_shown;
                        }
                    }
                    for (k = 0; k < 4u; ++k) {
                        if (got[k] != want[k]) {
                            uint32_t d = got[k] ^ want[k];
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
                                    printf("%s e%d: first diffs (dot x,row, place fx,fy; "
                                           "colour/prio/mode/window):\n",
                                           seq, e);
                                }
                                printf("  (%3u,%3u,%u,%u) %08x %u %u %u / %08x %u %u %u\n", x, row,
                                       fx, fy, got[0], got[1], got[2], got[3], want[0], want[1],
                                       want[2], want[3]);
                                ++shown;
                            }
                        }
                    }
                }
            }
        }
    }
    if (bad == 0u) {
        printf("%s e%d: exact -- %d sprites as quads, %u dots x %ux%u places, Gate 2 PASS\n", seq,
               e, drawn, 256u * 192u, scale, scale);
    } else {
        printf("%s e%d: FAIL -- %u of %u words differ (a place counts per word), the values' "
               "widest differing bit %u\n",
               seq, e, bad, 256u * 192u * scale * scale * 4u, worst);
        ++failed;
    }
    if (raster_bad == 0u) {
        printf("%s e%d: raster exact -- the depth rule (LESS, prio x 128 + OAM) takes kd_sprites' pick at every "
               "place (%u unshown colours), Gate 4b PASS\n", seq, e, unshown);
    } else {
        printf("%s e%d: raster FAIL -- %u places differ (%u unshown colours), Gate 4b\n", seq, e, raster_bad,
               unshown);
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
        uint32_t shown_sprites = 0, i;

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
        if ((desc[KD_FLAGS] & KDF_OBJ_ON) == 0u) {
            printf("%s e%d: skipped -- the engine shows no sprites\n", seq, e);
            free(desc);
            continue;
        }
        for (i = 0; i < 128u; ++i) {
            shown_sprites += (desc[KD_SPRITES + i * KD_SPRITE_WORDS + KDS_SIZE] & KDS_SHOWN) != 0u;
        }
        if (shown_sprites == 0u) {
            printf("%s e%d: skipped -- no sprite is shown\n", seq, e);
            free(desc);
            continue;
        }
        if (hd == NULL) {
            /* without the session's hd.bin, a sprite naming an HD tile would read past
             * nothing: the engine's own obj map words decide (the layer gates read none
             * of them, so their per-engine check is the bg's; here it is the obj's) */
            const uint32_t *words = (const uint32_t *)mem;
            const uint32_t at = e != 0 ? area_at(BOBJ) / 4u + 0x8000u
                                       : area_at(AOBJ) / 4u + 0x10000u;
            const uint32_t count = e != 0 ? 0x1000u : 0x2000u;
            uint32_t k, hd_words = 0;
            for (k = 0; k < count; ++k) {
                hd_words |= words[at + k] != 0u;
            }
            if (hd_words != 0u) {
                printf("%s e%d: skipped -- no hd.bin and this engine's sprites name HD tiles "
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
        memory.layer3d = NULL; /* kd_sprites never asks: only kd_pixel's paths do */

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

/* ---- the self-test: the synthetic sprite frames ------------------------------------------
 * The cases kd_sprites' algebra has: the plain flips, the 8-bit tiles, the affine rotation
 * with its double-size box and its rejected outside, the bitmap mode's addresses, the
 * semi-transparent and window sprites, the priority rule with its OAM ties, the left-out
 * bit, a negative-x sprite, and an HD-replaced tile through the shared kernel. All swept
 * through the same gate path a capture takes. */

static void selftest(void)
{
    static uint32_t desc[0x40000 / 4];
    static uint8_t bg[0x90000], obj[0x48000], bgext[0x9000], objext[0x4800];
    static uint8_t bgext_unused[0x9000], vram[0x34000];
    static uint32_t hdbuf[512]; /* id 0's header, then its 16x16 texels at word 64 up */
    khdays_compose_host_memory memory;
    gl2d_render2d_inputs in;
    gl2d_ctx ctx;
    uint32_t params[32];
    uint32_t pal[256];
    int i;

    memset(desc, 0, sizeof(desc));
    memset(obj, 0, sizeof(obj));
    memset(objext, 0, sizeof(objext));
    memset(hdbuf, 0, sizeof(hdbuf));
    memset(bg, 0, sizeof(bg));
    memset(vram, 0, sizeof(vram));
    for (i = 0; i < 256; ++i) {
        pal[i] = (uint32_t)(0x03e0 ^ (i * 29)) << ((i & 1) * 16);
    }

    /* the frame: engine A, the sprites on, display 1; 2D tile mapping (no KDO_TILE_1D) */
    desc[KD_FLAGS] = 1u | KDF_OBJ_ON;
    desc[KD_OBJ] = 0u;
    memcpy(desc + KHDAYS_DESC_WORDS, pal, sizeof(pal));

    /* the tileset: 16-colour tiles at 0, every tile a different pattern, no index 0 */
    for (i = 0; i < 64 * 32; ++i) {
        obj[i] = (uint8_t)((i / 32 * 7 + (i & 15)) & 0xff);
        if ((i & 31) < 16) {
            obj[i] = obj[i] & 0x77u; /* the low nibble the pair's low, the high the high */
        }
        if (obj[i] == 0u) {
            obj[i] = 0x12u;
        }
    }
    /* an 8-bit (256-colour) tile at 0x2000 */
    for (i = 0; i < 64 * 16; ++i) {
        obj[0x2000 + i] = (uint8_t)(1u + (i * 5) % 250u);
    }

    /* the extended sprite palette, bank 3: distinct colours */
    for (i = 0; i < 256; ++i) {
        objext[3 * 512 + 2 * i] = (uint8_t)(i * 7);
        objext[3 * 512 + 2 * i + 1] = (uint8_t)(0x20 | (i >> 3));
    }

    /* the HD tiles: id 1 replaces tile-unit 0x400 (the obj memory's word at (0x400>>5)),
     * a 16x16 sheet (info: scale 2 in bits 8-15, one column in 16-23, the colour form) */
    hdbuf[4 * 0 + 0] = 64;   /* first texel */
    hdbuf[4 * 0 + 1] = 16;   /* width */
    hdbuf[4 * 0 + 2] = 16;   /* height */
    hdbuf[4 * 0 + 3] = (1u << 8) | (1u << 16); /* scale 1x2? no: the texels are 2x a DS dot's,
                                                  so the map word's info scale bit is the
                                                  texels per dot -- 2 texels a DS pixel here */
    for (i = 0; i < 16 * 16; ++i) {
        hdbuf[64 + i] = 0xff000000u | (uint32_t)((i * 3) & 0xff) | (((i * 7) & 0xff) << 8) |
                        (((i * 11) & 0xff) << 16);
    }
    ((uint32_t *)obj)[(0x400 >> 5) + 0x10000u] = (1u + 0u) << 20 | 0u; /* the map word: id 1's
                                                              entry 0, the unit (0x400>>5) */

    /* sprite 0: plain 16x16 at (8,16), both flips, 16-colour, tile 2, bank 1, prio 1 */
    desc[KD_SPRITES + 0 * KD_SPRITE_WORDS + KDS_X] = (uint32_t)(int32_t)8;
    desc[KD_SPRITES + 0 * KD_SPRITE_WORDS + KDS_BOX] = 16u | (16u << 8) | (16u << 16);
    desc[KD_SPRITES + 0 * KD_SPRITE_WORDS + KDS_SIZE] =
        16u | (16u << 8) | KDS_SHOWN | KDS_HFLIP | KDS_VFLIP | (1u << KDS_PRIO_SHIFT);
    desc[KD_SPRITES + 0 * KD_SPRITE_WORDS + KDS_TILE] = 2u | (1u << 12);

    /* sprite 1: 8-bit 16x16 at (-8, 32): half of it off the left edge */
    desc[KD_SPRITES + 1 * KD_SPRITE_WORDS + KDS_X] = (uint32_t)(int32_t)-8;
    desc[KD_SPRITES + 1 * KD_SPRITE_WORDS + KDS_BOX] = 32u | (16u << 8) | (16u << 16);
    desc[KD_SPRITES + 1 * KD_SPRITE_WORDS + KDS_SIZE] =
        16u | (16u << 8) | KDS_SHOWN | KDS_256COLOURS | (2u << KDS_PRIO_SHIFT);
    desc[KD_SPRITES + 1 * KD_SPRITE_WORDS + KDS_TILE] = 0x100u; /* 1D-2D: the 8-bit tile at
                                                                   0x2000 is tile 0x100 by the
                                                                   2D addressing */
    /* sprite 2: a rotated affine 16x16 in a double-size 32x32 box at (64, 8), prio 0 */
    desc[KD_SPRITES + 2 * KD_SPRITE_WORDS + KDS_X] = (uint32_t)(int32_t)64;
    desc[KD_SPRITES + 2 * KD_SPRITE_WORDS + KDS_BOX] = 8u | (32u << 8) | (32u << 16);
    desc[KD_SPRITES + 2 * KD_SPRITE_WORDS + KDS_SIZE] = 16u | (16u << 8) | KDS_SHOWN | KDS_AFFINE;
    desc[KD_SPRITES + 2 * KD_SPRITE_WORDS + KDS_TILE] = 5u;
    desc[KD_SPRITES + 2 * KD_SPRITE_WORDS + KDS_PAPB] = 0x00b5u | ((uint32_t)(int16_t)-0x5a << 16);
    desc[KD_SPRITES + 2 * KD_SPRITE_WORDS + KDS_PCPD] =
        ((uint32_t)(int16_t)0x5a) | ((uint32_t)(int16_t)-0xb5 << 16);

    /* sprite 3: a bitmap-mode (direct colour) 16x16 at (120, 40), the bitmap tile 8 */
    desc[KD_SPRITES + 3 * KD_SPRITE_WORDS + KDS_X] = (uint32_t)(int32_t)120;
    desc[KD_SPRITES + 3 * KD_SPRITE_WORDS + KDS_BOX] = 40u | (16u << 8) | (16u << 16);
    desc[KD_SPRITES + 3 * KD_SPRITE_WORDS + KDS_SIZE] =
        16u | (16u << 8) | KDS_SHOWN | (3u << KDS_MODE_SHIFT) | (3u << KDS_PRIO_SHIFT);
    desc[KD_SPRITES + 3 * KD_SPRITE_WORDS + KDS_TILE] = 8u;
    for (i = 0; i < 16 * 16; ++i) {
        const uint16_t c = (uint16_t)(0x8000u | ((i * 3) & 0x1fu) | (((i * 5) & 0x1fu) << 5) |
                                      (((i * 7) & 0x1fu) << 10));
        obj[8 * 0x80u + i * 2u] = (uint8_t)c;       /* 2D bitmap: tile 8 at 8*0x80 */
        obj[8 * 0x80u + i * 2u + 1] = (uint8_t)(c >> 8);
    }

    /* sprite 4: a window sprite over (150..170, 60..76) -- it marks, it never shows */
    desc[KD_SPRITES + 4 * KD_SPRITE_WORDS + KDS_X] = (uint32_t)(int32_t)150;
    desc[KD_SPRITES + 4 * KD_SPRITE_WORDS + KDS_BOX] = 60u | (20u << 8) | (16u << 16);
    desc[KD_SPRITES + 4 * KD_SPRITE_WORDS + KDS_SIZE] =
        16u | (16u << 8) | KDS_SHOWN | (2u << KDS_MODE_SHIFT) | (0u << KDS_PRIO_SHIFT);
    desc[KD_SPRITES + 4 * KD_SPRITE_WORDS + KDS_TILE] = 3u;

    /* sprite 5: a semi-transparent one over sprite 0's place, prio 1 (a tie: OAM 0 wins) */
    desc[KD_SPRITES + 5 * KD_SPRITE_WORDS + KDS_X] = (uint32_t)(int32_t)8;
    desc[KD_SPRITES + 5 * KD_SPRITE_WORDS + KDS_BOX] = 16u | (16u << 8) | (16u << 16);
    desc[KD_SPRITES + 5 * KD_SPRITE_WORDS + KDS_SIZE] =
        16u | (16u << 8) | KDS_SHOWN | (1u << KDS_MODE_SHIFT) | (1u << KDS_PRIO_SHIFT);
    desc[KD_SPRITES + 5 * KD_SPRITE_WORDS + KDS_TILE] = 9u | (2u << 12);

    /* sprite 6: an HD-replaced tile (unit 0x400) at (200, 100) */
    desc[KD_SPRITES + 6 * KD_SPRITE_WORDS + KDS_X] = (uint32_t)(int32_t)200;
    desc[KD_SPRITES + 6 * KD_SPRITE_WORDS + KDS_BOX] = 100u | (16u << 8) | (16u << 16);
    desc[KD_SPRITES + 6 * KD_SPRITE_WORDS + KDS_SIZE] = 16u | (16u << 8) | KDS_SHOWN;
    desc[KD_SPRITES + 6 * KD_SPRITE_WORDS + KDS_TILE] = 0x400u / 32u; /* the 2D tile that maps
                                                                         to unit 0x400 */
    /* sprite 7: an element stands for it -- the left-out bit set, the stream must skip it */
    desc[KD_SPRITES + 7 * KD_SPRITE_WORDS + KDS_X] = (uint32_t)(int32_t)230;
    desc[KD_SPRITES + 7 * KD_SPRITE_WORDS + KDS_BOX] = 130u | (16u << 8) | (16u << 16);
    desc[KD_SPRITES + 7 * KD_SPRITE_WORDS + KDS_SIZE] = 16u | (16u << 8) | KDS_SHOWN;
    desc[KD_SPRITES + 7 * KD_SPRITE_WORDS + KDS_TILE] = 12u;
    desc[KD_ELEMENTS] = 1u; /* one element record, so the left-out words exist */
    desc[KD_LEFT_OUT] = 1u;
    {
        const uint32_t at = KHDAYS_DESC_WORDS + 256u + 1u * KE_WORDS + KE_LEFT_CELL_WORDS;
        desc[at + (7u >> 5)] |= 1u << (7u & 31u); /* sprite 7 left out */
    }

    memset(&memory, 0, sizeof(memory));
    memory.bg = bg;
    memory.obj = obj;
    memory.bgext = bgext;
    memory.objext = objext;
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
    in.objext = objext;
    in.hd = hdbuf;
    in.hd_bytes = sizeof(hdbuf);
    in.scale = 2;
    in.engine_b = 0;

    judged = 0;
    failed = 0;
    gl2d_init(&ctx, NULL);
    sweep_engine(&ctx, &in, &memory, params, desc, 0, "selftest");
    printf("selftest: %s\n",
           failed == 0 ? "PASS (plain flips, 8-bit, negative x, affine double-size, the "
                          "bitmap mode, the window sprite, the OAM tie, the left-out bit, "
                          "the HD-replaced tile)"
                      : "see above");
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "--selftest") == 0) {
        selftest();
        printf("sprite_diff: %d engines judged, %d refused or failed\n", judged, failed);
        return failed != 0;
    }
    if (argc < 2) {
        printf("usage: sprite_diff <dump dir> [dumpNNN ...]   (or --selftest)\n");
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
            printf("sprite_diff: %s would not list\n", argv[1]);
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
            printf("sprite_diff: no dump sets in %s\n", argv[1]);
            return 1;
        }
    }
    printf("sprite_diff: %d dump sets judged, %d refused or failed\n", judged, failed);
    return failed != 0;
}
