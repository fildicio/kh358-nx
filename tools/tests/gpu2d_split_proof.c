/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gpu2d_split's offline proof (Phase 2 step 4): the merged elements' fold (compose.h's
 * KD_GPU2D_SPLIT) composes every placed output pixel bit-identically to today's five walks.
 *
 * The same source is built four ways -- off / split / rows / both (KD_GPU2D_SPLIT and
 * KD_GPU2D_SCREEN_ROWS in every combination) -- and every output compared byte for byte against
 * the off build:
 *
 *     cc -O2 -ffp-contract=off [-DKD_GPU2D_SPLIT] [-DKD_GPU2D_SCREEN_ROWS] \
 *        -I port -I port/host/switch/gl2d -o proof tools/tests/gpu2d_split_proof.c
 *     ./proof <dump-dir> <seq> <engine> > out.bin     # once a build and frame, then cmp the four
 *
 * Each run writes one 8-byte record per placed output pixel: the composed colour and the
 * KD_PLACE_USED marks (kd_hd / element samples -- the dots pass's verdicts read them, so they must
 * match too), the dot's own verdict as cs_main computes it (g_place_used, g_3d_used and g_only_3d
 * with verdict_at below -- the verdict is what decides whether the pixels pass draws the place,
 * smears the dot's colour over it or blacks it out), with the place's coordinates and the wide
 * flag in the high bytes. With cmp passing on every frame of
 * the captured dumps (the hd_2d_text brown-box scenes at hd_2d_scale 2 and 3 included) the fold
 * is bit-identical on all of them. What this cannot prove offline is listed in the report: the
 * shader's own place loop (compose2d.hlsl, reasoned -- it re-runs kd_pixel per place with the
 * place's g_fx/g_fy, the same the per-pixel thread does), the B2 band path (KD_ELEMENT_BAND is
 * shader-only, not modelled here), the dots-reuse fast path (compose2d.hlsl:455-477: bit 26's
 * kept dots, which needs frame-to-frame dumps), uam's compilation of the new GLSL and the GPU's
 * rounding of the masks' fy (the fill below uses kd_element_texel's own expression, reasoned).
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t marks;
static int used3d;  /* layer3d_at's g_3d_used side effect (compose2d.hlsl:121), cs_main's verdict reads it */
static int only3d;  /* KD_STACK_SEEN's g_only_3d (compose2d.hlsl:131-134), same */
static void mark_site(int line)
{
    (void)line;
    marks |= 1u;
}
#define KD_PLACE_USED() mark_site(__LINE__)
#define KD_3D_USED_MARK() (used3d = 1)
#define KD_STACK_SEEN(color, spr)                                                                    \
    (only3d = ((color)[1] == 0u && (color)[2] == 0u && (color)[3] == 0u && (spr).color == 0u &&      \
               (spr).window == 0u))
#include "compose_host.c"

/* cs_main's dot verdict (compose2d.hlsl:488-495 with nothing_shown() at 327-334): what the pixels
 * pass would do with every place of the dot -- PRE_EACH 0 (each place composed), PRE_SAME 1 (the
 * dot's colour everywhere), PRE_NOTHING 2 (transparent black everywhere). The proof's drive is
 * PASS_EACH (every place composed fresh), so without this the verdicts' inputs -- g_place_used,
 * g_3d_used and g_only_3d -- could differ between the builds unseen: a dot composed identically
 * here can still be blacked out or smeared there. */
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
    int i;
    for (i = 0; i < a; ++i)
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

/* write_desc's gpu2d_screen_rows masks (compose2d_deko3d.c): after the row lists, each output
 * row's first 64 elements, two words a row (KD_SCREEN_ROW). The test is kd_element_texel's own
 * place test on y -- fy = row + (row in the dot + 0.5) / scale, the same floats here and there --
 * so a mask miss is exactly what the shader's test gives at the place. */
static void fill_screen_rows(uint32_t *desc, uint32_t scale)
{
    const uint32_t at = KHDAYS_DESC_WORDS + 256u + desc[KD_ELEMENTS] * KE_WORDS +
                        (desc[KD_LEFT_OUT] != 0u ? KE_LEFT_CELL_WORDS + KE_LEFT_OBJ_WORDS : 0u) + 192u * 6u;
    const uint32_t listed = desc[KD_ELEMENTS] < 64u ? desc[KD_ELEMENTS] : 64u;
    const uint32_t *records = desc + KHDAYS_DESC_WORDS + 256u;
    uint32_t *const el = desc + at;
    uint32_t k, srow;
    memset(el, 0, 192u * 2u * scale * 4u);
    for (k = 0; k < listed; ++k) {
        const uint32_t *r = records + k * KE_WORDS;
        float ey, eh;
        memcpy(&ey, &r[KE_Y], 4);
        memcpy(&eh, &r[KE_H], 4);
        for (srow = 0; srow < 192u * scale; ++srow) {
            const float fy =
                (float)(srow / scale) + ((float)(srow % scale) + 0.5f) / (float)scale;
            if (!(fy < ey || fy >= ey + eh))
                el[srow * 2u + (k >> 5)] |= 1u << (k & 31u);
        }
    }
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : ".";
    const char *seq = argc > 2 ? argv[2] : "dump001";
    const int engine = argc > 3 ? atoi(argv[3]) : 0;
    char path[512];
    uint8_t *hd_global, *params, *mem, *d3;
    size_t hd_global_bytes = 0, params_bytes, mem_bytes, d3_bytes;
    uint32_t *desc;
    size_t desc_bytes = 0;
    const uint32_t *pp;
    khdays_compose_host_memory m;
    uint32_t scale, wide, x, row, fx, fy;

    snprintf(path, sizeof(path), "%s/dump000-hd.bin", dir);
    hd_global = read_file(path, &hd_global_bytes);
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
    pp = (const uint32_t *)params;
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
    scale = pp[0];
    wide = desc[KD_WIDE];
    fill_screen_rows(desc, scale); /* the dumps predate gpu2d_screen_rows: the masks as write_desc's */

    /* every DS dot, every place of it: the colour the pixels pass writes there, the marks, and the
     * dot's own verdict as cs_main computes it (verdict_at: place-used / 3d-used / only-3d + it) */
    for (row = 0; row < 192u; ++row) {
        for (x = 0; x < 256u; ++x) {
            uint32_t dot_verdict = 0u, dot_flags = 0u;
            for (fy = 0; fy < scale; ++fy) {
                for (fx = 0; fx < scale; ++fx) {
                    uint64_t out;
                    ch_fx = fx;
                    ch_fy = fy;
                    marks = 0u;
                    used3d = 0;
                    only3d = 0;
                    ch_read3d_once((int)x, (int)row);
                    out = (uint64_t)kd_pixel((int)x, (int)row);
                    if (fx == 0u && fy == 0u) {
                        /* PASS_DOTS (compose2d.hlsl:450-495) composes the dot at place 0 and keeps
                         * these three for its verdict -- reset and read just as cs_main does */
                        dot_flags = (marks & 1u) | (used3d ? 2u : 0u) | (only3d ? 4u : 0u);
                        dot_verdict = verdict_at(marks & 1u, used3d, only3d);
                    }
                    if (marks & 1u)
                        out |= 0x100000000ull;
                    out |= (uint64_t)dot_flags << 33 | (uint64_t)(dot_verdict & 3u) << 36;
                    out |= (uint64_t)fx << 40 | (uint64_t)fy << 48 | (uint64_t)wide << 56;
                    fwrite(&out, sizeof(out), 1, stdout);
                }
            }
        }
    }
#ifdef KD_PLAN_STATS
    /* the hoists' coverage: were the walks' per-dot seams actually exercised (not vacuously equal)?
     * [0] dot captures, [1..3] layers by mode (colour / HD text / today's walk), [4] OAM candidates,
     * [5] fold elements listed, [7] fold's >64 fallbacks */
    fprintf(stderr, "plan: captures=%u layers=%u/%u/%u oam=%u fold=%u plain=%u\n", kd_plan_stats[0],
            kd_plan_stats[1], kd_plan_stats[2], kd_plan_stats[3], kd_plan_stats[4], kd_plan_stats[5],
            kd_plan_stats[7]);
#endif
    return 0;
}
