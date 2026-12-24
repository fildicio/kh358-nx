/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
#include "capture_copy.h"
#include "dual_copy.h"

#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* --- The copy ------------------------------------------------------------------------------ */

/* The areas the software 3D and engine A's layers read. */
static const int areas[] = {KHDAYS_AREA_ABG,     KHDAYS_AREA_AOBJ, KHDAYS_AREA_ABGEXT,
                            KHDAYS_AREA_AOBJEXT, KHDAYS_AREA_TEX,  KHDAYS_AREA_TEXPAL};

static int copy_list(KhdaysG3dList *to, const KhdaysG3dList *from)
{
    int32_t polys = 0, verts = 0;
    for (int32_t i = 0; i < from->npolys; ++i) {
        if (!(from->polys[i].flags & (KHDAYS_G3D_BEYOND_DS | KHDAYS_G3D_MOD))) { /* khdays_gpu3d_draw's own rule */
            ++polys;
            verts += from->polys[i].count;
        }
    }
    if (!khdays_g3d_list_reserve(to, polys, verts)) {
        return 0;
    }
    to->swap_params = from->swap_params;
    to->widen = from->widen;
    to->npolys = to->nverts = 0;
    for (int32_t i = 0; i < from->npolys; ++i) {
        const KhdaysG3dPolygon *p = &from->polys[i];
        if (p->flags & (KHDAYS_G3D_BEYOND_DS | KHDAYS_G3D_MOD)) {
            continue;
        }
        memcpy(&to->verts[to->nverts], &from->verts[p->first], sizeof(KhdaysG3dVertex) * (size_t)p->count);
        to->polys[to->npolys] = *p;
        to->polys[to->npolys++].first = to->nverts;
        to->nverts += p->count;
    }
    return 1;
}

int khdays_capture_copy_take(KhdaysCaptureCopy *c, uint32_t cnt, const KhdaysGpuInput *in, const KhdaysG3dList *list,
                             const KhdaysGpu2dState *window)
{
    uint32_t pages = 0, at = 0;
    c->valid = 0;
    memset(&c->pages, 0, sizeof(c->pages));
    for (size_t a = 0; a < sizeof(areas) / sizeof(areas[0]); ++a) {
        for (int n = 0; n < KHDAYS_AREA_MAX_PAGES; ++n) {
            pages += in->vram->page[areas[a]][n] != NULL;
        }
    }
    if (pages > c->vram_pages) {
        uint8_t *grown = (uint8_t *)realloc(c->vram, (size_t)pages * KHDAYS_VRAM_PAGE);
        if (grown == NULL) {
            return 0;
        }
        c->vram = grown;
        c->vram_pages = pages;
    }
    if (!copy_list(&c->list, list)) {
        return 0;
    }
    for (size_t a = 0; a < sizeof(areas) / sizeof(areas[0]); ++a) {
        for (int n = 0; n < KHDAYS_AREA_MAX_PAGES; ++n) {
            const uint8_t *from = in->vram->page[areas[a]][n];
            if (from != NULL) {
                uint8_t *to = c->vram + (size_t)at++ * KHDAYS_VRAM_PAGE;
#ifdef CAPTURE_COPY_SABOTAGE_LIVE /* the test's: the game's own memory read by the thread */
                (void)to;
                c->pages.page[areas[a]][n] = in->vram->page[areas[a]][n];
#else
                memcpy(to, from, KHDAYS_VRAM_PAGE);
                c->pages.page[areas[a]][n] = to;
#endif
            }
        }
    }
    memcpy(c->io, in->io, sizeof(c->io));
    memcpy(c->palette, in->palette, sizeof(c->palette));
    memcpy(c->oam, in->oam, sizeof(c->oam));
    c->has_left_out = in->left_out_cells != NULL;
    if (c->has_left_out) {
        memcpy(c->left_out, in->left_out_cells, sizeof(c->left_out));
    }
    c->window = *window;
    c->cnt = cnt;
    c->bytes = (uint32_t)(pages * KHDAYS_VRAM_PAGE + sizeof(c->io) + sizeof(c->palette) + sizeof(c->oam) +
                          sizeof(c->left_out) + (size_t)c->list.npolys * sizeof(KhdaysG3dPolygon) +
                          (size_t)c->list.nverts * sizeof(KhdaysG3dVertex));
    c->valid = 1;
    return 1;
}

void khdays_capture_copy_draw(const KhdaysCaptureCopy *c, KhdaysGpu3d *gpu, uint32_t *layer, uint16_t *out)
{
    khdays_gpu3d_draw(gpu, &c->list, c->io, &c->pages, layer);
    if (c->cnt & (1u << 24)) { /* the 3D alone */
        for (int i = 0; i < KHDAYS_CAPTURE_PIXELS; ++i) {
            const uint32_t p = layer[i];
            out[i] = (uint16_t)(((p >> 24) & 31 ? 0x8000u : 0u) | ((p >> 1) & 31) | ((p >> 9) & 31) << 5 |
                                ((p >> 17) & 31) << 10);
        }
    } else {
        KhdaysGpuInput in;
        memset(&in, 0, sizeof(in));
        in.io = c->io;
        in.palette = c->palette;
        in.oam = c->oam;
        in.vram = &c->pages;
        in.layer3d = layer;
        in.left_out_cells = c->has_left_out ? c->left_out : NULL;
        khdays_gpu2d_graphics(&in, &c->window, out);
        for (int i = 0; i < KHDAYS_CAPTURE_PIXELS; ++i) {
            out[i] |= 0x8000u;
        }
    }
}

void khdays_capture_copy_free(KhdaysCaptureCopy *c)
{
    khdays_g3d_list_free(&c->list);
    free(c->vram);
    memset(c, 0, sizeof(*c));
}

/* --- The thread ---------------------------------------------------------------------------- */

/* The job's owner is `state`: the thread's while BUSY, the game's thread's otherwise. */
static KhdaysCaptureCopy job;
static uint16_t job_out[KHDAYS_CAPTURE_PIXELS];
static uint32_t job_layer[KHDAYS_CAPTURE_PIXELS], job_sequence;
static double job_ms;
static KhdaysGpu3d *job_gpu;
static atomic_int state = KHDAYS_COPY_IDLE;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t go = PTHREAD_COND_INITIALIZER;
static int started; /* 1 running, -1 it would not start */

#ifdef KHDAYS_SWITCH
int khdays_switch_sys_pin_spare(int fallback, const char *who); /* switch_sys.c */
#endif

static double now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

static void breathe(void)
{
    sched_yield();
}

static void *copy_main(void *unused)
{
    (void)unused;
#ifdef KHDAYS_SWITCH
    /* the lowest priority an application has: the HUD's worker and the cloth go ahead of it on core 3; the loads,
     * its equals, get their turn between its polygons (breathe) */
    khdays_switch_sys_pin_spare(2, "the second screen's copy");
#endif
    for (;;) {
        double at;
        pthread_mutex_lock(&lock);
        while (atomic_load_explicit(&state, memory_order_acquire) != KHDAYS_COPY_BUSY) {
            pthread_cond_wait(&go, &lock);
        }
        pthread_mutex_unlock(&lock);
        at = now_ms();
        khdays_capture_copy_draw(&job, job_gpu, job_layer, job_out);
        job_ms = now_ms() - at;
        atomic_store_explicit(&state, KHDAYS_COPY_DONE, memory_order_release);
    }
    return NULL;
}

int khdays_copy_thread_ready(void)
{
    if (started == 0) {
        pthread_t thread;
        job_gpu = khdays_gpu3d_open(KHDAYS_SCREEN_W);
        khdays_gpu3d_breathe(job_gpu, breathe);
        started = job_gpu != NULL && pthread_create(&thread, NULL, copy_main, NULL) == 0 ? 1 : -1;
        if (started == 1) {
            pthread_detach(thread);
        }
    }
    return started == 1;
}

int khdays_copy_thread_state(void)
{
    return atomic_load_explicit(&state, memory_order_acquire);
}

KhdaysCaptureCopy *khdays_copy_thread_job(void)
{
    return &job;
}

void khdays_copy_thread_begin(uint32_t sequence)
{
    job_sequence = sequence;
    pthread_mutex_lock(&lock);
    atomic_store_explicit(&state, KHDAYS_COPY_BUSY, memory_order_release);
    pthread_cond_signal(&go);
    pthread_mutex_unlock(&lock);
}

const uint16_t *khdays_copy_thread_result(uint32_t *cnt, uint32_t *sequence, double *ms)
{
    *cnt = job.cnt;
    *sequence = job_sequence;
    *ms = job_ms;
    return job_out;
}

void khdays_copy_thread_done_with(void)
{
    atomic_store_explicit(&state, KHDAYS_COPY_IDLE, memory_order_release);
}
