/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* capture_copy.c: random DS states and polygon lists captured the direct way (display.c's capture_source_a, over the
 * live memory) and from a copy on the thread, while this thread overwrites everything the copy was taken from and
 * draws other captures. The same pixels, bit for bit. Prints the copy's size and time against the drawing's. */
#include "../../port/runtime/display/capture_copy.h"
#include "../../port/runtime/display/dual_copy.h"

#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static uint32_t word = 2463534242u;
static uint32_t rnd(void)
{
    word ^= word << 13, word ^= word >> 17, word ^= word << 5;
    return word;
}
static float unit(void) { return (float)(rnd() & 0xffffffu) / 16777216.0f; }
static double ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

static uint8_t banks[KHDAYS_VRAM_TOTAL], io[0x2000], palette[0x800], oam[0x800], left_out[2048];
static KhdaysVramPages pages;
static KhdaysG3dList list;
static KhdaysGpu3d *gpu;
static uint32_t layer[KHDAYS_CAPTURE_PIXELS];

static void fill(void *to, size_t n)
{
    uint32_t *w = (uint32_t *)to;
    for (size_t i = 0; i < n / 4; ++i) w[i] = rnd();
}
static void set32(uint32_t at, uint32_t v) { memcpy(io + at, &v, 4); }
static void set16(uint32_t at, uint16_t v) { memcpy(io + at, &v, 2); }

static void state(int polys)
{
    /* A, B textures; E texture palettes; G BG 0x06000000; F OBJ; H, I none: the field's usual kind of map */
    static const uint8_t cnt[KHDAYS_VRAM_BANKS] = {0x83, 0x8b, 0x80, 0x80, 0x83, 0x82, 0x81, 0x81, 0x82};
    uint8_t *memory[KHDAYS_VRAM_BANKS];
    fill(banks, sizeof(banks)), fill(io, sizeof(io)), fill(palette, sizeof(palette)), fill(oam, sizeof(oam));
    fill(left_out, sizeof(left_out));
    for (int b = 0; b < KHDAYS_VRAM_BANKS; ++b) memory[b] = banks + khdays_vram_bank_offset[b];
    khdays_vram_build_pages(cnt, memory, &pages);
    set32(0x000, 0x00010000u | (rnd() & 0x70u) | 0x1f08u | (rnd() & 0xe000u)); /* BG0 the 3D, every layer and OBJ */
    set16(0x060, (uint16_t)(rnd() & 0xffffu));
    set32(0x350, rnd() & 0x3f1fffffu);
    if (!khdays_g3d_list_reserve(&list, polys, polys * 5)) abort();
    list.npolys = polys, list.nverts = 0;
    list.swap_params = rnd() & 3u, list.widen = 1.0f;
    for (int i = 0; i < polys; ++i) {
        KhdaysG3dPolygon *p = &list.polys[i];
        const float cx = unit() * 256.0f, cy = unit() * 192.0f, size = 4.0f + unit() * 50.0f;
        memset(p, 0, sizeof(*p));
        p->attr = rnd() & 0x3f1fc8f0u;
        p->tex = rnd() & 0x3fffffffu;
        p->pltt = rnd() & 0x1fffu;
        p->first = list.nverts, p->count = 3 + (int)(rnd() % 3u);
        p->ymin = 1e9f, p->ymax = -1e9f;
        p->flags = rnd() % 8u == 0u ? KHDAYS_G3D_MOD : rnd() % 16u == 0u ? KHDAYS_G3D_BEYOND_DS
                   : rnd() % 16u == 0u ? KHDAYS_G3D_CAPTURE_ONLY : 0;
        for (int k = 0; k < p->count; ++k) {
            KhdaysG3dVertex *v = &list.verts[list.nverts++];
            v->x = cx + (unit() - .5f) * size, v->y = cy + (unit() - .5f) * size;
            v->z = unit() * 2.0f - 1.0f, v->w = 4096.0f * (1.0f + unit() * 9.0f);
            v->r = unit() * 63.0f, v->g = unit() * 63.0f, v->b = unit() * 63.0f;
            v->s = unit() * 2048.0f, v->t = unit() * 2048.0f, v->a = 1.0f;
            if (v->y < p->ymin) p->ymin = v->y;
            if (v->y > p->ymax) p->ymax = v->y;
        }
    }
}

static KhdaysGpuInput input(void)
{
    KhdaysGpuInput in;
    memset(&in, 0, sizeof(in));
    in.io = io, in.palette = palette, in.oam = oam, in.vram = &pages;
    in.left_out_cells = rnd() & 1u ? left_out : NULL;
    return in;
}

/* display.c's capture_source_a, over the live memory */
static void direct(uint32_t cnt, const KhdaysGpuInput *in, const KhdaysGpu2dState *window, uint16_t *out)
{
    khdays_gpu3d_draw(gpu, &list, io, &pages, layer);
    if (cnt & (1u << 24)) {
        for (int i = 0; i < KHDAYS_CAPTURE_PIXELS; ++i) {
            const uint32_t p = layer[i];
            out[i] = (uint16_t)(((p >> 24) & 31 ? 0x8000u : 0u) | ((p >> 1) & 31) | ((p >> 9) & 31) << 5 |
                                ((p >> 17) & 31) << 10);
        }
    } else {
        KhdaysGpuInput with3d = *in;
        with3d.layer3d = layer;
        khdays_gpu2d_graphics(&with3d, window, out);
        for (int i = 0; i < KHDAYS_CAPTURE_PIXELS; ++i) out[i] |= 0x8000u;
    }
}

int main(int argc, char **argv)
{
    static uint16_t want[KHDAYS_CAPTURE_PIXELS], other[KHDAYS_CAPTURE_PIXELS];
    static KhdaysCaptureCopy kept; /* the upper screen's way: drawn later, on this thread */
    const int rounds = argc > 1 ? atoi(argv[1]) : 40;
    double took = 0.0, longest = 0.0, drew = 0.0;
    uint32_t bytes = 0, lit = 0;
    int bad = 0;
    gpu = khdays_gpu3d_open(KHDAYS_SCREEN_W);
    if (gpu == NULL || !khdays_copy_thread_ready()) return 1;
    for (int n = 0; n < rounds; ++n) {
        const uint32_t cnt = n % 4 == 3 ? 0x81360010u : 0xc0320010u;
        KhdaysGpu2dState window = {{(uint8_t)(rnd() & 1u), (uint8_t)(rnd() & 1u)}};
        KhdaysGpuInput in;
        uint32_t got_cnt, got_sequence;
        double draw_ms, at;
        const uint16_t *got;
        state(600 + (int)(rnd() % 900u));
        in = input();
        direct(cnt, &in, &window, want);
        at = ms();
        if (khdays_copy_thread_state() != KHDAYS_COPY_IDLE ||
            !khdays_capture_copy_take(khdays_copy_thread_job(), cnt, &in, &list, &window)) return 1;
        at = ms() - at;
        took += at, longest = at > longest ? at : longest, bytes = khdays_copy_thread_job()->bytes;
        if (!khdays_capture_copy_take(&kept, cnt, &in, &list, &window)) return 1;
        khdays_copy_thread_begin((uint32_t)n);
        /* the game goes on: another frame over all of it, another capture drawn */
        state(200);
        in = input();
        direct(0xc0330010u, &in, &window, other);
        while (khdays_copy_thread_state() != KHDAYS_COPY_DONE) sched_yield();
        got = khdays_copy_thread_result(&got_cnt, &got_sequence, &draw_ms);
        drew += draw_ms;
        for (int i = 0; i < KHDAYS_CAPTURE_PIXELS; ++i) lit += want[i] != want[0];
        if (got_cnt != cnt || got_sequence != (uint32_t)n || memcmp(got, want, sizeof(want)) != 0) {
            printf("round %d: the thread's picture differs\n", n), ++bad;
        }
        khdays_copy_thread_done_with();
        khdays_capture_copy_draw(&kept, gpu, layer, other);
        if (memcmp(other, want, sizeof(want)) != 0) printf("round %d: the kept copy's picture differs\n", n), ++bad;
        if (bad > 3) break;
    }
    if (bad || lit == 0) return 1;
    printf("ok: %d captures the same; the copy %u KB, mean %.3f ms, longest %.3f; drawn in %.1f ms\n", rounds, bytes / 1024u,
           took / rounds, longest, drew / rounds);
    khdays_capture_copy_free(&kept);
    khdays_gpu3d_close(gpu);
    return 0;
}
