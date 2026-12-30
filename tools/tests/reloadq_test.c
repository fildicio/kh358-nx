/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* reloadq_test: the reload worker's queue (port/runtime/mods/reloadq.h: FIFO, dedupe by id, bounded, frames waited)
 * and, through the real textures.c (#included, KHDAYS_SWITCH on, its world stubbed), a freed file-backed texture read
 * again on the worker thread (never the asking one): try_resident says 0 then 1, the file is read once however often it
 * is asked, the texels are the file's, stop joins and later asks read on the caller. The -DRELOADQ_SABOTAGE build (the
 * queue pops newest first) must FAIL.   tools/tests/reloadq_test.sh */
#define KHDAYS_SWITCH 1
#include "../../port/runtime/mods/textures.c"
#include <pthread.h>
#include <unistd.h>
#include <stdarg.h>

/* ---- stubs (the world textures.c links against) ---- */
static unsigned char g_vram[0x4000];
static const char *g_file = "A";
static unsigned g_changes;
int khdays_host_graphics_flags(void)
{
    return KHDAYS_HOST_HD_GRAPHICS; /* hd on, hd_bc off, dump off */
}

const KhdaysVramPages *khdays_vram_pages(void)
{
    static KhdaysVramPages pages;
    pages.page[KHDAYS_AREA_TEX][0] = g_vram;
    pages.page[KHDAYS_AREA_TEXPAL][0] = g_vram;
    return &pages;
}

const unsigned char *khdays_vram_bank(int bank)
{
    return bank == 0 ? g_vram : NULL;
}

const unsigned int khdays_vram_bank_size[KHDAYS_VRAM_BANKS] = {0x4000u};

int khdays_origin_of_bank(int bank, unsigned offset, const char **file, unsigned *file_offset, unsigned *run)
{
    if (bank != 0)
        return 0;
    *file = g_file;
    *file_offset = offset;
    *run = 8;
    return 1;
}

unsigned khdays_origin_bank_changes(int bank)
{
    return bank == 0 ? g_changes : 0;
}

/* The name a mod's PNG is keyed by: "<file>/tex/<texture>@<palette>". */
int khdays_names_texture(const char *file, unsigned offset, int format, const char *pltt_file,
                         unsigned pltt_offset, char *out, int size)
{
    (void)offset;
    (void)format;
    (void)pltt_file;
    (void)pltt_offset;
    snprintf(out, (size_t)size, "%s/tex/t@p", file);
    return 1;
}


/* ---- the rest of textures.c's world: never used by this path, present to link ---- */

void khdays_png_free(unsigned char *p) { free(p); }
const char *khdays_png_write(const char *p, const unsigned char *r, int w, int h)
{
    (void)p; (void)r; (void)w; (void)h; return NULL;
}
const char *khdays_png_write_indexed(const char *p, const uint8_t *ix, int w, int h,
                                     const uint8_t *pal, int n, int t)
{
    (void)p; (void)ix; (void)w; (void)h; (void)pal; (void)n; (void)t; return NULL;
}
unsigned long long khdays_stall_part_now(void) { return 0; }
void khdays_stall_part_add(int part, unsigned long long since) { (void)part; (void)since; }
unsigned long long khdays_phase_start(void) { return 0; }
void khdays_phase_end(KhdaysPhase phase, unsigned long long started) { (void)phase; (void)started; }
DWORD khdays_switch_create_directory(const char *p) { (void)p; return 0; }
void khdays_tex_decode(const KhdaysVramPages *v, unsigned param, unsigned pltt, unsigned *out)
{
    (void)v; (void)pltt;
    int w, h;
    khdays_tex_size(param, &w, &h);
    memset(out, 0, (size_t)w * (size_t)h * 4u); /* the guard decodes the game's own: all clear, nothing to compare */
    (void)param;
}
int32_t khdays_texture_banks_replacement(int32_t bank, unsigned param, unsigned pltt)
{
    (void)bank; (void)param; (void)pltt; return -1;
}


int khdays_mods_find(const char *relative, char *path, int size)
{
    (void)relative;
    snprintf(path, (size_t)size, "/fake/x.png");
    return 1;
}
int khdays_names_file_textures(const char *file, void (*each)(void *ctx, const char *name), void *ctx)
{
    (void)file, (void)each, (void)ctx;
    return 0;
}
int khdays_names_file_palettes(const char *file, void (*each)(void *ctx, const char *name), void *ctx)
{
    (void)file, (void)each, (void)ctx;
    return 0;
}
int khdays_mods_folder_names(const char *relative, void (*each)(void *ctx, const char *name), void *ctx)
{
    (void)relative;
    (void)each;
    (void)ctx;
    return 0;
}
#define SZ 512 /* 1 MB of texels */
static pthread_t g_main;
static volatile int g_reads, g_off_thread;
static unsigned char *g_pixels(int seed)
{
    unsigned char *p = (unsigned char *)malloc((size_t)SZ * SZ * 4u);
    for (size_t i = 0; i < (size_t)SZ * SZ * 4u; ++i) {
        p[i] = (unsigned char)(i * 7u + (unsigned)seed);
    }
    return p;
}
static volatile int g_seed = 1;
unsigned char *khdays_png_read(const char *path, int *width, int *height, const char **error)
{
    (void)path;
    ++g_reads;
    g_off_thread += !pthread_equal(pthread_self(), g_main);
    usleep(20000); /* a decode takes a while: the asker must not wait for it */
    *width = *height = SZ;
    *error = NULL;
    return g_pixels(g_seed);
}
void log_present(const char *format, ...) { (void)format; }
int khdays_switch_sys_pin(int fallback, const char *who) { (void)who; return fallback; }
int khdays_switch_sys_pin_shared(int fallback, const char *who) { (void)who; return fallback; }
void khdays_switch_load_boost_enter(const char *reason) { (void)reason; }
void khdays_switch_load_boost_leave(void) {}

static int failures;
#define CHECK(c)                                                                                                      \
    do {                                                                                                              \
        if (!(c)) {                                                                                                   \
            printf("reloadq_test:%d failed: %s\n", __LINE__, #c);                                                     \
            ++failures;                                                                                               \
        }                                                                                                             \
    } while (0)

static void queue_cases(void)
{
    KhdaysReloadQ q;
    memset(&q, 0, sizeof(q));
    CHECK(khdays_reloadq_push(&q, 5, 10) == 1);
    CHECK(khdays_reloadq_push(&q, 5, 11) == 0); /* deduped */
    CHECK(khdays_reloadq_push(&q, 3, 10) == 1);
    CHECK(khdays_reloadq_push(&q, 9, 10) == 1);
    CHECK(q.count == 3);
    CHECK(khdays_reloadq_pop(&q) == 5); /* oldest first */
    CHECK(khdays_reloadq_push(&q, 5, 12) == 0); /* still being reloaded: not queued twice */
    khdays_reloadq_done(&q, 5);
    CHECK(khdays_reloadq_pop(&q) == 3);
    CHECK(khdays_reloadq_pop(&q) == 9);
    CHECK(khdays_reloadq_pop(&q) == -1);
    khdays_reloadq_seen(&q, 5, 13); /* asked on 10, seen on 13: 3 frames later */
    khdays_reloadq_seen(&q, 5, 20); /* counted once */
    CHECK(q.waits_n == 1 && q.waits_max == 3 && q.waits_sum == 3);
    for (uint32_t i = 0; i < KHDAYS_RELOADQ_CAP; ++i) {
        CHECK(khdays_reloadq_push(&q, 100 + i, 30) == 1);
    }
    CHECK(khdays_reloadq_push(&q, 999, 30) == -1); /* bounded */
    CHECK(q.full_n == 1);
    free(q.busy);
    free(q.since);
}

static void worker_cases(void)
{
    int a, b, got, tries;
    unsigned long long w, s, n, sum, mx;
    g_main = pthread_self();
    khdays_textures_set_cpu_cap_mb(1);
    a = replacement_for_body("A", 0x04000000u);
    g_seed = 2;
    b = replacement_for_body("B", 0x04000000u);
    CHECK(a >= 0 && b >= 0 && entry(a)->lockable && entry(b)->lockable);
    khdays_textures_gpu_has(a);
    khdays_textures_gpu_has(b); /* 2 MB kept, cap 1 MB: the least recent (a) is freed */
    CHECK(khdays_textures_evicted(a) && !khdays_textures_evicted(b));
    g_reads = 0;
    khdays_textures_set_frame(100);
    CHECK(khdays_textures_try_resident(a) == 0); /* freed: asked, not waited for */
    CHECK(khdays_textures_try_resident(a) == 0); /* asked again: deduped */
    CHECK(khdays_textures_replacement(a)->rgba == NULL);
    for (tries = 0; tries < 400 && (khdays_textures_set_frame(101 + (unsigned)tries / 20u), (got = khdays_textures_try_resident(a)) == 0); ++tries) {
        usleep(5000);
    }
    CHECK(got == 1);
    CHECK(g_reads == 1);       /* one read, however often it was asked */
    CHECK(g_off_thread == 1);  /* on the worker, not the asking thread */
    khdays_textures_read_begin(a);
    CHECK(khdays_textures_replacement(a)->rgba != NULL);
    CHECK(((const unsigned char *)khdays_textures_replacement(a)->rgba)[3] == (unsigned char)(3u * 7u + 2u) ||
          ((const unsigned char *)khdays_textures_replacement(a)->rgba)[3] == (unsigned char)(3u * 7u + 1u));
    khdays_textures_read_end(a);
    khdays_textures_reload_stats(&w, &s, &n, &sum, &mx);
    CHECK(w == 1 && s == 0);
    CHECK(n == 1 && mx >= 1);
    khdays_textures_reload_stop(); /* joined */
    /* after stop, a freed one is read on the asking thread */
    khdays_textures_gpu_has(a);
    khdays_textures_gpu_has(b);
    if (khdays_textures_evicted(b)) {
        const int off = g_off_thread;
        CHECK(khdays_textures_try_resident(b) == 1);
        CHECK(g_off_thread == off);
        khdays_textures_reload_stats(&w, &s, &n, &sum, &mx);
        CHECK(s == 1);
    } else {
        CHECK(khdays_textures_try_resident(a) == 1);
    }
}

/* hd_title_animations.cpp's: no title keeps Days's model here */
int khdays_hd_title_animations_texture(const char *name) { (void)name; return 0; }
int khdays_hd_title_animations_active(void) { return 1; }

int main(void)
{
    queue_cases();
    worker_cases();
    if (failures) {
        printf("reloadq_test: %d FAILED\n", failures);
        return 1;
    }
    printf("reloadq_test: PASS\n");
    return 0;
}
