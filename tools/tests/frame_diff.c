/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* Step 0 of the SwitchGL migration (docs/SWITCHGL_MIGRATION.md): the offline frame-diff
 * harness, the gate every later step must pass. It loads a captured frame -- the dump
 * format compose2d_deko3d.c writes: desc (with its palettes, elements and parts), params,
 * pages, the HD texels, the composed out.bmp (the reference), and (the Step 0 extension)
 * mem.bin (the nine DS 2D memory areas, byte-exact as the GPU read them) and 3d.bin
 * (engine A's layer3d) -- composes each engine on the host exactly as the GPU's PASS_EACH
 * did (gl2d/compose_host.c: the current emulator), and diffs the two pixel-for-pixel.
 * That is Gate 0: proving the harness against the captured reference before it is trusted
 * to judge the new GL renderer (gates 1-4 diff that against compose_host, the emulator).
 *
 * The harness refuses, with the reason named, a frame captured under a protocol it cannot
 * model: the dots passes (hd_2d_once on: its output is the frame history's) or the band
 * form (hd_2d_bands on). The capture protocol is in docs/ai-tasks/SWITCHGL-progress.md.
 *
 * Build and run (the host's cc; no game data, no GPU):
 *   cc -std=c11 -O2 -ffp-contract=off -Wall -Wextra -Wno-unused-function \
 *      -I port -I port/host/switch/gl2d -o /tmp/frame_diff \
 *      tools/tests/frame_diff.c port/host/switch/gl2d/compose_host.c \
 *      port/host/switch/gl2d/gl2d_state.c && /tmp/frame_diff <a dump dir> [dumpNNN ...]
 *   /tmp/frame_diff --selftest         the plumbing, no data needed
 * Exit 0: every frame judged exact; 1: any refusal or mismatch (the gate's FAIL).
 */

#include "compose_host.h"
#include "gfx/frame.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- the dump format's areas (compose2d_deko3d.c's own table, copied exactly) -------- */

#define PAGE 0x4000u /* KHDAYS_FRAME_VRAM_PAGE */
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

/* ---- the files ------------------------------------------------------------------------ */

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

/* dump_bmp's own layout (compose2d_deko3d.c): 24-bit, rows bottom-up, padded; the return
 * is the RGBA8 rows top-down. Only what the reader needs of it is checked. */
static void write_bmp(const char *path, uint32_t w, uint32_t h, const uint8_t *from); /* the selftest writer, used for the got picture too */

static uint8_t *read_bmp(const char *path, uint32_t *w_out, uint32_t *h_out)
{
    size_t bytes;
    uint8_t *file = read_file(path, &bytes);
    uint32_t row, w, h, offset, i;
    uint8_t *out;
    if (file == NULL || bytes < 54u || file[0] != 'B' || file[1] != 'M' ||
        file[28] != 24 /* the bits a pixel */) {
        free(file);
        return NULL;
    }
    memcpy(&offset, file + 10, 4);
    memcpy(&w, file + 18, 4);
    memcpy(&h, file + 22, 4);
    if (w == 0u || h == 0u || file[14] != 40u ||
        bytes < offset + (size_t)h * ((w * 3u + 3u) & ~3u)) {
        free(file);
        return NULL;
    }
    out = (uint8_t *)malloc((size_t)w * h * 4u);
    if (out == NULL) {
        free(file);
        return NULL;
    }
    row = (w * 3u + 3u) & ~3u;
    for (i = 0; i < h; ++i) {
        /* the BMP's row h-1-i is the picture's row i (rows bottom-up) */
        const uint8_t *src = file + offset + (size_t)(h - 1u - i) * row;
        uint8_t *dst = out + (size_t)i * w * 4u;
        uint32_t x;
        for (x = 0; x < w; ++x, src += 3, dst += 4) {
            dst[0] = src[2]; /* R */
            dst[1] = src[1]; /* G */
            dst[2] = src[0]; /* B */
            dst[3] = 255u;
        }
    }
    free(file);
    *w_out = w;
    *h_out = h;
    return out;
}

/* ---- one dump set ------------------------------------------------------------------------ */

static int judged, failed;

static void judge_dump(const char *dir, const char *seq)
{
    char path[512];
    uint8_t *params = NULL, *mem = NULL, *d3 = NULL, *hd = NULL;
    size_t params_bytes = 0, mem_bytes = 0, d3_bytes = 0, hd_bytes = 0;
    int e;

    snprintf(path, sizeof(path), "%s/%s-params.bin", dir, seq);
    params = read_file(path, &params_bytes);
    snprintf(path, sizeof(path), "%s/%s-mem.bin", dir, seq);
    mem = read_file(path, &mem_bytes);
    snprintf(path, sizeof(path), "%s/%s-3d.bin", dir, seq);
    d3 = read_file(path, &d3_bytes);
    snprintf(path, sizeof(path), "%s/%s-hd.bin", dir, seq);
    hd = read_file(path, &hd_bytes);

    ++judged;
    if (params == NULL || params_bytes < 0x400u) {
        printf("%s: REFUSED -- no params.bin (not a dump set here)\n", seq);
        ++failed;
        goto done;
    }
    if (mem == NULL) {
        printf("%s: REFUSED -- no mem.bin: this dump predates the Step 0 format (the DS 2D\n"
               "     memory areas are what the compose reads; recapture with hd_2d_dump = capture)\n",
               seq);
        ++failed;
        goto done;
    }
    {
        uint32_t want = 0;
        int a;
        for (a = 0; a < AREAS; ++a) {
            want += area_bytes(a);
        }
        if (mem_bytes != want) {
            printf("%s: REFUSED -- mem.bin is %zu bytes, the areas want %u (another layout?)\n",
                   seq, mem_bytes, want);
            ++failed;
            goto done;
        }
    }

    if (hd == NULL) {
        /* without the session's hd.bin, anything naming an HD tile would read past nothing --
         * the emulator would crash, not differ. Both engines' bg and obj map words are scanned
         * (the compose touches layers, sprites and elements alike). */
        const uint32_t *words = (const uint32_t *)mem;
        uint32_t i, hd_words = 0;
        struct { uint32_t at, count; } maps[4] = {
            {0x20000u, 0x4000u},                        /* engine A's layers' map words */
            {area_at(AOBJ) / 4u + 0x10000u, 0x2000u},   /* engine A's sprites' */
            {area_at(BBG) / 4u + 0x8000u, 0x1000u},     /* engine B's layers' */
            {area_at(BOBJ) / 4u + 0x8000u, 0x1000u},    /* engine B's sprites' */
        };
        for (i = 0; i < 4u; ++i) {
            uint32_t k;
            for (k = 0; k < maps[i].count; ++k) {
                hd_words |= words[maps[i].at + k] != 0u;
            }
        }
        if (hd_words != 0u) {
            printf("%s: REFUSED -- no hd.bin and the frame names HD tiles (the writer keeps one "
                   "hd.bin a session; it is with the session's first dump)\n",
                   seq);
            ++failed;
            goto done;
        }
    }
    for (e = 0; e < 2; ++e) {
        uint32_t *desc = (uint32_t *)calloc(0x40000u, 1); /* DESC_ROOM: the dump is its head */
        uint8_t *ref = NULL;
        uint32_t rw = 0, rh = 0;
        size_t desc_bytes = 0;
        const uint32_t *params_page = (const uint32_t *)(params + (size_t)e * 0x100u);
        khdays_compose_host_memory m;
        uint8_t *out;
        const uint32_t scale = params_page[0];
        int verdict;

        snprintf(path, sizeof(path), "%s/%s-e%d-desc.bin", dir, seq, e);
        {
            uint8_t *raw = read_file(path, &desc_bytes);
            if (raw != NULL && desc != NULL && desc_bytes <= 0x40000u) {
                memcpy(desc, raw, desc_bytes);
            }
            free(raw);
        }
        snprintf(path, sizeof(path), "%s/%s-e%d-out.bmp", dir, seq, e);
        ref = read_bmp(path, &rw, &rh);
        if (desc == NULL) {
            printf("%s e%d: REFUSED -- no desc\n", seq, e);
            ++failed;
            free(ref);
            continue;
        }
        if (ref == NULL) {
            /* the dump build writes an engine's out.bmp only when that engine was composed
             * this frame (compose2d's `need`): a missing one means the image was not this
             * frame's, so there is no reference to judge -- the layer gates still can */
            printf("%s e%d: skipped -- not composed this frame (no out.bmp)\n", seq, e);
            free(desc);
            continue;
        }

        memset(&m, 0, sizeof(m));
        {
            /* the bindings the submit makes: the engine's own areas, the VRAM area at the
             * shown bank's +0x8000 step (engine A's desc names it, both engines read there) */
            const uint32_t bank = desc[KD_VRAM] & 3u;
            m.bg = mem + area_at(e != 0 ? BBG : ABG);
            m.obj = mem + area_at(e != 0 ? BOBJ : AOBJ);
            m.bgext = mem + area_at(e != 0 ? BBGEXT : ABGEXT);
            m.objext = mem + area_at(e != 0 ? BOBJEXT : AOBJEXT);
            m.vram = mem + area_at(VRAM) + (size_t)bank * 0x8000u;
            m.hd = (const uint32_t *)hd;
            m.layer3d = (const uint32_t *)d3; /* engine B's params say source3d 0: not read */
        }

        out = (uint8_t *)malloc((size_t)256u * scale * 192u * scale * 4u);
        verdict = khdays_gfx_compose_host(desc, &m, out, params_page);
        if (verdict == 1) {
            printf("%s e%d: REFUSED -- captured with hd_2d_once on (the dots passes: the\n"
                   "     output is the frame history's; recapture with hd_2d_once = off)\n",
                   seq, e);
            ++failed;
        } else if (verdict == 2) {
            printf("%s e%d: REFUSED -- captured with hd_2d_bands on (the band form: recapture\n"
                   "     with the bands off)\n",
                   seq, e);
            ++failed;
        } else if (verdict != 0) {
            printf("%s e%d: REFUSED -- the params page is not the compose's own (scale %u,\n"
                   "     %u x %u)\n",
                   seq, e, scale, params_page[1], params_page[2]);
            ++failed;
        } else {
            /* Gate 0's verdict: the host compose against the captured reference, RGB a
             * pixel (the BMP keeps no alpha) */
            const uint32_t w = 256u * scale, h = 192u * scale;
            uint32_t x, y, bad = 0, shown = 0, worst = 0;
            if (rw != w || rh != h) {
                printf("%s e%d: REFUSED -- out.bmp is %u x %u, the compose makes %u x %u\n",
                       seq, e, rw, rh, w, h);
                ++failed;
            } else {
                for (y = 0; y < h; ++y) {
                    for (x = 0; x < w; ++x) {
                        const uint8_t *got = out + ((size_t)y * w + x) * 4u;
                        const uint8_t *want = ref + ((size_t)y * w + x) * 4u;
                        int c, d = 0;
                        for (c = 0; c < 3; ++c) {
                            const int dc = got[c] > want[c] ? got[c] - want[c] : want[c] - got[c];
                            if (dc > 0 && shown < 8u) {
                                if (shown == 0u) {
                                    printf("%s e%d: first diffs (x, y): got / want RGB:\n",
                                           seq, e);
                                }
                                printf("  (%3u,%3u) %3u,%3u,%3u / %3u,%3u,%3u\n", x, y, got[0],
                                       got[1], got[2], want[0], want[1], want[2]);
                                ++shown;
                            }
                            if (dc > d) {
                                d = dc;
                            }
                        }
                        if (d > 0) {
                            ++bad;
                            if ((uint32_t)d > worst) {
                                worst = (uint32_t)d;
                            }
                        }
                    }
                }
                if (bad == 0u) {
                    printf("%s e%d: exact -- %u x %u, %u pixels, Gate 0 PASS\n", seq, e, w, h,
                           w * h);
                } else {
                    printf("%s e%d: FAIL -- %u of %u pixels differ (%.2f%%), worst channel\n"
                           "     delta %u%s\n",
                           seq, e, bad, w * h, 100.0 * bad / (w * h), worst,
                           worst <= 2u ? " (a rounding/store step: the deltas' places name it)"
                                       : "");
                    ++failed;
                    if (getenv("FRAME_DIFF_WRITE") != NULL) {
                        /* what the host made of it, beside the captured reference */
                        char out_path[512];
                        snprintf(out_path, sizeof(out_path), "%s/%s-e%d-got.bmp", dir, seq, e);
                        write_bmp(out_path, w, h, out);
                        printf("     the host's own picture: %s\n", out_path);
                    }
                }
            }
        }
        free(out);
        free(desc);
        free(ref);
    }
done:
    free(params);
    free(mem);
    free(d3);
    free(hd);
}

/* ---- the self-test: the plumbing with no game data ---------------------------------------
 * A forced-blank screen (the DS's own white), the split and fine forms, and the echo corner
 * every dump build draws: the compose's three output paths and the corner, end to end. */

static int fail_if(int bad, const char *what)
{
    if (bad) {
        printf("selftest: FAIL -- %s\n", what);
        ++failed;
    }
    return bad;
}

/* dump_bmp's own layout, so the reader is tested against the writer's true bytes */
static void write_bmp(const char *path, uint32_t w, uint32_t h, const uint8_t *from)
{
    const uint32_t row = (w * 3u + 3u) & ~3u;
    uint8_t *file = (uint8_t *)calloc(54u + (size_t)row * h, 1);
    uint32_t y, word;
    FILE *f;
    if (file == NULL) {
        return;
    }
    file[0] = 'B';
    file[1] = 'M';
    file[10] = 54;
    file[14] = 40;
    file[26] = 1;
    file[28] = 24;
    word = 54u + row * h;
    memcpy(file + 2, &word, 4);
    word = w;
    memcpy(file + 18, &word, 4);
    word = h;
    memcpy(file + 22, &word, 4);
    word = row * h;
    memcpy(file + 34, &word, 4);
    for (y = h; y-- > 0;) {
        const uint8_t *src = from + (size_t)y * w * 4u;
        uint8_t *dst = file + 54u + (size_t)(h - 1u - y) * row;
        uint32_t x;
        for (x = 0; x < w; ++x, src += 4) {
            *dst++ = src[2];
            *dst++ = src[1];
            *dst++ = src[0];
        }
    }
    f = fopen(path, "wb");
    if (f != NULL) {
        fwrite(file, 1, 54u + (size_t)row * h, f);
        fclose(f);
    }
    free(file);
}

static void selftest(void)
{
    uint32_t desc[KHDAYS_DESC_WORDS + 256u];
    uint32_t params[32];
    uint8_t *out = (uint8_t *)malloc(256u * 192u * 4u);
    uint8_t *bmp;
    uint32_t w, h, i;
    khdays_compose_host_memory m;

    memset(desc, 0, sizeof(desc));
    memset(&m, 0, sizeof(m));
    memset(params, 0, sizeof(params));
    params[0] = 1; /* scale 1x */
    params[1] = 256;
    params[2] = 192;
    ++judged;

    /* the reader against the writer's own bytes */
    {
        uint8_t img[3 * 2 * 4];
        for (i = 0; i < 3 * 2; ++i) {
            img[i * 4 + 0] = (uint8_t)(i * 17);
            img[i * 4 + 1] = (uint8_t)(255 - i * 17);
            img[i * 4 + 2] = (uint8_t)(i * 7);
            img[i * 4 + 3] = 255u;
        }
        write_bmp("/tmp/frame_diff-self.bmp", 3, 2, img);
        bmp = read_bmp("/tmp/frame_diff-self.bmp", &w, &h);
        fail_if(bmp == NULL || w != 3u || h != 2u, "the BMP reader");
        if (bmp != NULL) {
            fail_if(memcmp(bmp, img, sizeof(img)) != 0, "the BMP round trip");
            free(bmp);
        }
    }

    fail_if(out == NULL, "no memory for the selftest's screen");
    if (out != NULL) {
        /* a forced-blank screen: white, the DS's own 6-bit one */
        fail_if(khdays_gfx_compose_host(desc, &m, out, params) != 0, "the compose's entry");
        fail_if(out[0] != 255u || out[1] != 255u || out[2] != 255u || out[3] != 255u,
                "the forced blank's white (0x3f3f3f expanded)");

        /* the fine form: the same white through KDF_FINE's 8 bits */
        desc[KD_FLAGS] = KDF_FINE;
        fail_if(khdays_gfx_compose_host(desc, &m, out, params) != 0, "the fine entry");
        fail_if(out[0] != 255u || out[3] != 255u, "the fine form's white");

        /* the split form: K 0xffffff (the 2D apart from the 3D), alpha 1 = not shown */
        desc[KD_FLAGS] = KDF_SPLIT;
        fail_if(khdays_gfx_compose_host(desc, &m, out, params) != 0, "the split entry");
        fail_if(out[0] != 255u || out[1] != 255u || out[2] != 255u || out[3] != 1u,
                "the split form's white and its 1 + 0 x 254 alpha");

        /* the echo corner (part bit 29, the bands off): grey 128 over the corner, the
         * compose everywhere else */
        desc[KD_FLAGS] = 0;
        params[31] = 1u << 29;
        fail_if(khdays_gfx_compose_host(desc, &m, out, params) != 0, "the echo entry");
        fail_if(out[(size_t)(191 * 256 + 255) * 4 + 0] != 127u ||
                    out[(size_t)(191 * 256 + 255) * 4 + 3] != 255u,
                "the echo corner's grey (0.5 stores 127: deko3d rounds toward zero)");
        fail_if(out[(size_t)(191 * 256 + 100) * 4 + 0] != 255u, "the echo corner's extent");

        /* the refusals: the dots passes and the band form are protocol violations */
        params[31] = 1u << 24;
        fail_if(khdays_gfx_compose_host(desc, &m, out, params) != 1, "the dots-pass refusal");
        params[31] = 1u << 28;
        fail_if(khdays_gfx_compose_host(desc, &m, out, params) != 2, "the band-form refusal");
        free(out);
    }

    printf("selftest: %s\n",
           failed == 0
               ? "PASS (the reader, the three output forms, the echo corner, the refusals)"
               : "see above");
}

/* ---- main ---------------------------------------------------------------------------------- */

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "--selftest") == 0) {
        selftest();
        printf("frame_diff: %d judged, %d failed\n", judged, failed);
        return failed != 0;
    }
    if (argc < 2) {
        printf("usage: frame_diff <dump dir> [dumpNNN ...]   (or --selftest)\n");
        return 1;
    }
    if (argc > 2) {
        int i;
        for (i = 2; i < argc; ++i) {
            judge_dump(argv[1], argv[i]);
        }
    } else {
        /* every dump set the dir holds, in the dump order */
        char find[600];
        FILE *list;
        char seq[32];
        snprintf(find, sizeof(find),
                 "ls %s/*-params.bin 2>/dev/null | sed 's/.*\\///; s/-params\\.bin//'", argv[1]);
        list = popen(find, "r");
        if (list == NULL) {
            printf("frame_diff: %s would not list\n", argv[1]);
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
            printf("frame_diff: no dump sets in %s\n", argv[1]);
            return 1;
        }
    }
    printf("frame_diff: %d dump sets judged, %d refused or failed\n", judged, failed);
    return failed != 0;
}
