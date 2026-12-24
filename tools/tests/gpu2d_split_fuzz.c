/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gpu2d_split's adversarial fuzz proof: the merged elements' fold (compose.h's KD_GPU2D_SPLIT)
 * against today's five walks on fixtures no captured frame covers -- random element slot flags
 * (sprites' slots at every priority, direct vs indexed, semi-transparent), random texel values
 * (zero, alpha 0-255, opaque-first, KET_EXTENDED), random layer extended-palette slots, the B2
 * band branch (KD_ELEMENT_BAND: a synthetic kd_element_band_at stands in for the shader's, both
 * sides calling it identically), and hd_2d_bilinear / hd_2d_fast / rows / bands bits per seed.
 *
 * The same source is built four ways -- off / split / rows / both (KD_GPU2D_SPLIT and
 * KD_GPU2D_SCREEN_ROWS in every combination) -- and every output compared byte for byte against
 * the off build (as gpu2d_split_proof.c does on the real captures):
 *
 *     cc -O2 -ffp-contract=off [-DKD_GPU2D_SPLIT] [-DKD_GPU2D_SCREEN_ROWS] \
 *        -I port -I port/host/switch/gl2d -o fuzz tools/tests/gpu2d_split_fuzz.c
 *     ./fuzz <dump-dir> <seq> <engine> <seeds> > out.bin   # once a build, then cmp the four
 *
 * The fixture is a real capture's (its layers, images and geometry kept: what feeds addresses),
 * mutated where the values only colour the outcome: the elements' KE_SLOT words, the image
 * texels, the palettes, the extended-palette slots and KD_ELEMENTS' count. Each seed composes a
 * set of random dots' every place, one 8-byte record per placed output pixel as the proof tool
 * writes. Only the element-value fields are fuzzed: KE_IMAGE / KE_IW / KE_IH and the geometry
 * stay real, so every texel lookup stays inside its image (kd_element_texel clamps u and v).
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t marks;
static void mark_site(int line)
{
    (void)line;
    marks |= 1u;
}
#define KD_PLACE_USED() mark_site(__LINE__)

/* the shader's B2 band branch (compose2d.hlsl 182-185) with a stand-in for kd_element_band_at:
 * the fold's band path and kd_element_layer's must route it identically */
static uint32_t ch_band_at(uint32_t slot, uint32_t block, int x, int row, uint32_t color);
#define KD_NO_BAND 0xfu
#define KD_BANDS_ON (((ch_part >> 28) & 1u) != 0u)
#define KD_ELEMENT_BAND(b) ((ch_desc[0x3f000u] >> (4u * (uint)(b))) & 0xfu)
#define KD_ELEMENT_BAND_AT(slot, block, x, row, color) ch_band_at(slot, block, x, row, color)

#include "compose_host.c"

static uint32_t ch_band_at(uint32_t slot, uint32_t block, int x, int row, uint32_t color)
{
    (void)slot;
    (void)color;
    return ch_hd[0x3f0000u + (block & 15u) * 4096u + (uint)(row & 255) * 16u + (uint)(x & 15)];
}

static uint32_t rnd_state;
static uint32_t rnd(void)
{
    uint32_t x = rnd_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return rnd_state = x;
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
 * so a mask miss is exactly what the shader's test gives at the place. Called per seed: the
 * fuzzed KD_ELEMENTS count moves the masks' own place in the description. */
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
    const uint32_t seeds = argc > 4 ? (uint32_t)atoi(argv[4]) : 40u;
    char path[512];
    uint8_t *hd_global, *params, *mem, *d3, *memg, *d3g;
    size_t hd_global_bytes = 0, params_bytes, mem_bytes, d3_bytes = 0, hd_words;
    uint32_t *desc, *desc_base, *hd_base, *hd_live;
    size_t desc_bytes = 0;
    uint32_t mem_bytes_g, d3_bytes_g;
    khdays_compose_host_memory m;
    uint32_t scale, wide, seed, count_base, b, i;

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
    desc = (uint32_t *)calloc(0x40000u, 4);
    desc_base = (uint32_t *)calloc(0x40000u, 4);
    snprintf(path, sizeof(path), "%s/%s-e%d-desc.bin", dir, seq, engine);
    {
        uint8_t *raw = read_file(path, &desc_bytes);
        if (raw != NULL && desc_bytes <= 0x40000u * 4u)
            memcpy(desc_base, raw, desc_bytes);
        free(raw);
    }
    /* the memories live in guarded copies: the fuzzed band stand-in and safe OOB arithmetic
     * read past a dump's own bytes, and the areas' packing must keep the dump's own layout */
    mem_bytes_g = area_at(VRAM) + area_bytes(VRAM) + 0x400000u;
    memg = (uint8_t *)calloc(mem_bytes_g, 1);
    memcpy(memg, mem, mem_bytes < mem_bytes_g ? mem_bytes : mem_bytes_g);
    d3_bytes_g = 192u * 256u * 4u + 0x10000u;
    d3g = (uint8_t *)calloc(d3_bytes_g, 1);
    if (d3 != NULL) /* a capture without a 3d.bin keeps the zeroed guard (as before its read) */
        memcpy(d3g, d3, d3_bytes < d3_bytes_g ? d3_bytes : d3_bytes_g);
    /* the HD buffers as a pristine base and the live copy the seeds fuzz */
    hd_words = hd_global_bytes / 4u;
    if (hd_words < 0x400000u)
        hd_words = 0x400000u;
    hd_base = (uint32_t *)calloc(hd_words * 4u + 0x400000u, 1);
    hd_live = (uint32_t *)calloc(hd_words * 4u + 0x400000u, 1);
    if (hd_global != NULL)
        memcpy(hd_base, hd_global, hd_global_bytes);
    memset(&m, 0, sizeof(m));
    {
        const uint32_t bank = desc_base[KD_VRAM] & 3u;
        m.bg = memg + area_at(ABG);
        m.obj = memg + area_at(AOBJ);
        m.bgext = memg + area_at(ABGEXT);
        m.objext = memg + area_at(AOBJEXT);
        m.vram = memg + area_at(VRAM) + (size_t)bank * 0x8000u;
        m.hd = hd_live;
        m.layer3d = (const uint32_t *)d3g;
    }
    if (ch_bind(desc_base, &m, (const uint32_t *)params) != 0) {
        fprintf(stderr, "%s e%d: params not the compose's own\n", seq, engine);
        return 1;
    }
    scale = ((const uint32_t *)params)[0];
    wide = desc_base[KD_WIDE];
    count_base = desc_base[KD_ELEMENTS];

    for (seed = 0u; seed < seeds; ++seed) {
        uint32_t texel_lo = 0x4000u, dots, d;
        uint32_t count, p31;
        memcpy(desc, desc_base, 0x40000u * 4u);
        memcpy(hd_live, hd_base, hd_words * 4u);
        rnd_state = seed * 2654435761u + 12345u;
        /* the elements: a count the base allows, every slot word random (flags only) */
        count = rnd() % (count_base + 1u);
        desc[KD_ELEMENTS] = count;
        for (i = 0u; i < count_base; ++i) {
            desc[KHDAYS_DESC_WORDS + 256u + i * KE_WORDS + KE_SLOT] = rnd();
        }
        fill_screen_rows(desc, scale); /* the masks at the count's own place (KD_SCREEN_ROW) */
        /* the palettes, the layers' extended-palette slots */
        for (i = 0u; i < 256u; ++i) {
            desc[KHDAYS_DESC_WORDS + i] = rnd();
        }
        for (b = 0u; b < 4u; ++b) {
            uint32_t *kind = &desc[KD_LAYERS + b * KD_LAYER_WORDS + KDL_KIND];
            *kind = (*kind & ~(7u << KDL_EXT_SLOT_SHIFT)) | ((rnd() & 7u) << KDL_EXT_SLOT_SHIFT);
        }
        /* the shown layers and the sprite layer's, the split/fine forms */
        {
            uint32_t f = desc[KD_FLAGS];
            f ^= (rnd() & 15u) << KDF_BG_ON_SHIFT;
            if (rnd() & 1u)
                f ^= KDF_OBJ_ON;
            if (rnd() & 1u)
                f ^= KDF_SPLIT;
            if (rnd() & 1u)
                f ^= KDF_FINE;
            desc[KD_FLAGS] = f;
        }
        /* the B2 band word, the rows / bands / bilinear / fast bits of part */
        desc[0x3f000u] = rnd();
        p31 = ((const uint32_t *)params)[31] & ~((1u << 26) | (1u << 28) | (1u << 30) | (1u << 31));
        if (rnd() & 1u)
            p31 |= 1u << 26;
        if (rnd() & 1u)
            p31 |= 1u << 28;
        if (rnd() & 1u)
            p31 |= 1u << 30;
        if (rnd() & 1u)
            p31 |= 1u << 31;
        ((uint32_t *)params)[31] = p31;
        ((uint32_t *)params)[3] = rnd() & 1u;
        /* the image texels' values (never addresses: KE_IMAGE and the geometry stay real).
         * The tables' words are the images' offsets -- past the highest all is texels. */
        for (i = 0u; i < 2048u * 4u && i < hd_words; i += 4u) {
            const uint32_t base = hd_base[i];
            if (base >= texel_lo && base < hd_words)
                texel_lo = base + 65536u;
        }
        if (texel_lo > hd_words)
            texel_lo = hd_words;
        for (i = texel_lo; i < hd_words; ++i) {
            const uint32_t r = rnd();
            uint32_t t = r;
            if ((r & 3u) == 0u)
                t = 0u; /* transparent */
            else if ((r & 3u) == 1u)
                t = (r & 0xffffu) | 0xff000000u | KET_OPAQUE; /* opaque direct / indexed opaque */
            hd_live[i] = t;
        }
        /* every place of a set of random dots: the composed colour and the marks */
        ch_bind(desc, &m, (const uint32_t *)params);
        dots = 4096u;
        for (d = 0u; d < dots; ++d) {
            const uint32_t x = rnd() & 255u, row = rnd() % 192u;
            uint32_t fy, fx;
            for (fy = 0u; fy < scale; ++fy) {
                for (fx = 0u; fx < scale; ++fx) {
                    uint64_t out;
                    ch_fx = fx;
                    ch_fy = fy;
                    marks = 0u;
                    ch_read3d_once((int)x, (int)row);
                    out = (uint64_t)kd_pixel((int)x, (int)row);
                    if (marks & 1u)
                        out |= 0x100000000ull;
                    out |= (uint64_t)fx << 40 | (uint64_t)fy << 48 | (uint64_t)wide << 56;
                    fwrite(&out, sizeof(out), 1, stdout);
                }
            }
        }
        fprintf(stderr, "seed %u\n", seed);
    }
    return 0;
}
