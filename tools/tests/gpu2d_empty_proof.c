/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gpu2d_empty's offline proof: compose.h's KD_EMPTY_MAP (compose2d_split_empty.hlsl) changes which dots
 * the dots pass calls PRE_EACH, never a pixel the pixels pass writes.
 *
 * The same source is built twice, with and without the map, and the outputs compared byte for byte:
 *
 *     cc -O2 -ffp-contract=off -DKD_GPU2D_SPLIT [-DKD_EMPTY_MAP] [-DKHDAYS_EMPTY_SABOTAGE=1|2] \
 *        -I port -I port/host/switch -I port/host/switch/gl2d -o proof tools/tests/gpu2d_empty_proof.c
 *     ./proof <dump-dir> <seq> <engine> <trial> > out.bin    # then cmp the two builds' outputs
 *
 * Each run writes, for every place of every DS dot, what the pixels pass leaves there: the place's own
 * colour for a PRE_EACH dot, the dot's colour (its place 0) for PRE_SAME, 0 for PRE_NOTHING (cs_main's
 * three forms, the verdict as gpu2d_split_proof.c's verdict_at). On stderr: the PRE_EACH dots.
 *
 * Trial 0 is the capture as it is; trials 1.. are synthetic scenes made from it, the same in both builds:
 * every element moved by a random fraction of a DS pixel and drawn a little larger or smaller, the
 * compose at another scale (2 or 3), and in every picture random texels made visible (base and smaller
 * copies), so the summaries' edges -- a lone texel just past a dot's footprint, a tile clear but for one
 * texel of a smaller copy -- are crossed many times. The summaries are hd_empty.h's, built from this
 * process's own copy of the HD buffer (the shader's very words).
 *
 * The sabotages must make cmp FAIL: =1 reads only the left half of a DS pixel's element footprint
 * (compose.h), =2 leaves a sheet's smaller copies out of its tiles' bits (hd_empty.h).
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t marks;
static int used3d;
static int only3d;
#define KD_PLACE_USED() (marks |= 1u)
#define KD_3D_USED_MARK() (used3d = 1)
#define KD_STACK_SEEN(color, spr)                                                                    \
    (only3d = ((color)[1] == 0u && (color)[2] == 0u && (color)[3] == 0u && (spr).color == 0u &&      \
               (spr).window == 0u))

#include "hd_empty.h"

/* the summaries: per picture id, its summary's first word in sums (0: none), built when first asked */
#define IDS 65536u
static uint32_t *sums, sums_used, sums_room;
static uint32_t sum_at[IDS];
static uint8_t sum_made[IDS];
static const uint32_t *hd_words;
static size_t hd_count;

static uint32_t empty_sum(uint32_t id)
{
    uint32_t first, w, h, info, n;
    size_t level, mips;
    if (id >= IDS || hd_words == NULL || (size_t)id * 4u + 3u >= hd_count) {
        return 0u;
    }
    if (sum_made[id]) {
        return sum_at[id];
    }
    sum_made[id] = 1;
    first = hd_words[id * 4u];
    w = hd_words[id * 4u + 1u];
    h = hd_words[id * 4u + 2u];
    info = hd_words[id * 4u + 3u];
    n = khdays_empty_words(w, h, info);
    level = (size_t)w * h;
    mips = 0u;
    if ((info & 8u) != 0u) { /* the smaller copies' texels (khdays_mips_words) */
        uint32_t lw = w, lh = h;
        while (lw > 1u || lh > 1u) {
            lw = lw > 1u ? lw >> 1 : 1u;
            lh = lh > 1u ? lh >> 1 : 1u;
            mips += (size_t)lw * lh;
        }
    }
    if (n == 0u || first >= hd_count || hd_count - first < level + mips) {
        return 0u;
    }
    if (sums_used + n > sums_room) {
        sums_room = (sums_used + n) * 2u;
        sums = (uint32_t *)realloc(sums, (size_t)sums_room * 4u);
    }
    khdays_empty_build(sums + sums_used, hd_words + first, (info & 8u) != 0u ? hd_words + first + level : NULL, w, h,
                       info);
    sum_at[id] = sums_used;
    sums_used += n;
    return sum_at[id];
}
#define KD_EMPTY_SUM(id) empty_sum((id))
#define KD_EMPTY_WORD(i) (sums[(i)])

#include "compose_host.c"

static uint32_t verdict_at(int place_used, int used3d_, int only3d_)
{
    const uint32_t flags = ch_desc[KD_FLAGS];
    const int nothing = only3d_ && !place_used && (flags & KDF_SPLIT) != 0u &&
                        (flags & KDF_DISPLAY_MASK) == 1u && (flags & KDF_FORCED_BLANK) == 0u &&
                        (flags & KDF_BG0_IS_3D) != 0u && (flags & (1u << KDF_BG_ON_SHIFT)) != 0u &&
                        ch_desc[KD_WIDE] == 0u &&
                        ((ch_desc[KD_BLEND] >> 8) & (1u << KD_LAYER_BACKDROP)) == 0u;
    if (!place_used && !used3d_)
        return 1u;
    if (nothing)
        return 2u;
    if (!place_used && ch_source3d == 1u)
        return 1u;
    return 0u;
}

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
    for (int i = 0; i < a; ++i)
        at += area_bytes(i);
    return at;
}
static uint8_t *read_file(const char *path, size_t *bytes_out)
{
    FILE *f = fopen(path, "rb");
    uint8_t *data;
    long size;
    if (f == NULL)
        return NULL;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    data = (uint8_t *)malloc(size > 0 ? (size_t)size : 1);
    if (data == NULL || fread(data, 1, (size_t)size, f) != (size_t)size) {
        free(data);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *bytes_out = (size_t)size;
    return data;
}

static uint32_t rng;
static uint32_t next(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return rng;
}

/* trial > 0: the synthetic scene (the same in both builds: it reads nothing compose.h computes) */
static void make_scene(uint32_t *hd, size_t count, uint32_t *desc, uint32_t *params, uint32_t trial)
{
    const uint32_t *records = desc + KHDAYS_DESC_WORDS + 256u;
    uint32_t pictures = 0, sprinkled = 0;
    rng = 0x9e3779b9u * trial + 1u;
    params[0] = trial & 1u ? 2u : 3u;
    params[1] = 256u * params[0];
    params[2] = 192u * params[0];
    for (uint32_t k = 0; k < desc[KD_ELEMENTS]; ++k) {
        uint32_t *r = (uint32_t *)records + k * KE_WORDS;
        float v[4];
        memcpy(v, &r[KE_X], sizeof(v));
        v[0] += (float)(int)(next() % 1024u - 512u) / 1024.0f;
        v[1] += (float)(int)(next() % 1024u - 512u) / 1024.0f;
        v[2] *= 0.9f + (float)(next() % 1024u) / 5120.0f;
        v[3] *= 0.9f + (float)(next() % 1024u) / 5120.0f;
        memcpy(&r[KE_X], v, sizeof(v));
    }
    /* random texels made visible in every picture on the table: a few in the base level, many more in the
     * smaller copies (a tile clear at its full size but not in a copy kd_hd_colour reads) */
    for (uint32_t id = 0; (size_t)id * 4u + 3u < count && id < IDS; ++id) {
        const uint32_t first = hd[id * 4u], w = hd[id * 4u + 1u], h = hd[id * 4u + 2u];
        size_t at = first, n;
        uint32_t lw = w, lh = h, level = 0;
        if (w == 0u || h == 0u || w > 8192u || h > 8192u || first <= id * 4u + 3u || first >= count ||
            (size_t)w * h < 2u) {
            continue;
        }
        ++pictures;
        for (;;) {
            const size_t texels = (size_t)lw * lh;
            if (count - at < texels) {
                break;
            }
            n = level == 0u ? (texels / 8192u > 48u ? texels / 8192u : 48u) : texels / 256u + 4u;
            while (n-- > 0u) {
                hd[at + next() % texels] |= ((next() % 255u + 1u) << 24) | 0x100u | (next() % 255u + 1u);
                ++sprinkled;
            }
            if ((hd[id * 4u + 3u] & 8u) == 0u || (lw == 1u && lh == 1u)) {
                break;
            }
            at += texels;
            lw = lw > 1u ? lw >> 1 : 1u;
            lh = lh > 1u ? lh >> 1 : 1u;
            ++level;
        }
    }
    fprintf(stderr, "trial %u: scale %u, %u elements moved, %u texels made visible in %u pictures\n", trial,
            params[0], desc[KD_ELEMENTS], sprinkled, pictures);
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    const char *seq = argc > 2 ? argv[2] : "dump001";
    const int engine = argc > 3 ? atoi(argv[3]) : 0;
    const uint32_t trial = argc > 4 ? (uint32_t)atoi(argv[4]) : 0u;
    char path[512];
    uint8_t *hd_global, *params, *mem, *d3;
    size_t hd_bytes = 0, params_bytes, mem_bytes, d3_bytes, desc_bytes = 0;
    uint32_t *desc, *pp, scale, x, row, fx, fy, each = 0;
    khdays_compose_host_memory m;
    uint32_t *line;

    snprintf(path, sizeof(path), "%s/dump000-hd.bin", dir);
    hd_global = read_file(path, &hd_bytes);
    snprintf(path, sizeof(path), "%s/%s-params.bin", dir, seq);
    params = read_file(path, &params_bytes);
    snprintf(path, sizeof(path), "%s/%s-mem.bin", dir, seq);
    mem = read_file(path, &mem_bytes);
    snprintf(path, sizeof(path), "%s/%s-3d.bin", dir, seq);
    d3 = read_file(path, &d3_bytes);
    if (params == NULL || mem == NULL || params_bytes < 0x400u) {
        fprintf(stderr, "%s: missing files\n", seq);
        return 1;
    }
    desc = (uint32_t *)calloc(0x40000u, 1);
    snprintf(path, sizeof(path), "%s/%s-e%d-desc.bin", dir, seq, engine);
    {
        uint8_t *raw = read_file(path, &desc_bytes);
        if (raw != NULL && desc_bytes <= 0x40000u)
            memcpy(desc, raw, desc_bytes);
        free(raw);
    }
    pp = (uint32_t *)params;
    hd_words = (const uint32_t *)hd_global;
    hd_count = hd_bytes / 4u;
    if (trial != 0u)
        make_scene((uint32_t *)hd_global, hd_count, desc, pp, trial);
    sums_room = 1u << 20;
    sums = (uint32_t *)malloc((size_t)sums_room * 4u);
    sums_used = 1u; /* 0: no summary */
    memset(&m, 0, sizeof(m));
    {
        const uint32_t bank = desc[KD_VRAM] & 3u;
        m.bg = mem + area_at(ABG);
        m.obj = mem + area_at(AOBJ);
        m.bgext = mem + area_at(ABGEXT);
        m.objext = mem + area_at(AOBJEXT);
        m.vram = mem + area_at(VRAM) + (size_t)bank * 0x8000u;
        m.hd = (const uint32_t *)hd_global;
        m.layer3d = (const uint32_t *)d3;
    }
    if (ch_bind(desc, &m, pp) != 0) {
        fprintf(stderr, "%s e%d: params not the compose's own\n", seq, engine);
        return 1;
    }
    if (desc[KD_WIDE] != 0u) {
        fprintf(stderr, "%s e%d: a wide target, not the split compose's\n", seq, engine);
        return 1;
    }
    scale = pp[0];
    line = (uint32_t *)malloc((size_t)scale * scale * 4u);
    for (row = 0; row < 192u; ++row) {
        for (x = 0; x < 256u; ++x) {
            uint32_t verdict = 0u;
            for (fy = 0; fy < scale; ++fy) {
                for (fx = 0; fx < scale; ++fx) {
                    ch_fx = fx;
                    ch_fy = fy;
                    marks = 0u;
                    used3d = 0;
                    only3d = 0;
                    ch_read3d_once((int)x, (int)row);
                    line[fy * scale + fx] = kd_pixel((int)x, (int)row);
                    if (fx == 0u && fy == 0u)
                        verdict = verdict_at(marks & 1u, used3d, only3d); /* the dots pass's, at place 0 */
                }
            }
            each += verdict == 0u;
            for (fx = 0; fx < scale * scale; ++fx) {
                const uint32_t out = verdict == 1u ? line[0] : verdict == 2u ? 0u : line[fx];
                fwrite(&out, sizeof(out), 1, stdout);
            }
        }
    }
    fprintf(stderr, "%s e%d trial %u: PRE_EACH dots %u of 49152\n", seq, engine, trial, each);
    return 0;
}
