/* The KH2 HUD's native sequence images on the CPU: port/shaders/kh2_sequence.hlsl and
 * kh2_sequence_sample.hlsli line for line, each texel of an output picture from the program's ordered quads
 * (affine, source-alpha/add/subtract), its text face and the radar's mask. The PC draws them on its GPU
 * into the HD buffer; here the one-screen pass reads the pictures' texels, so they are drawn there. */
#include "sequence_switch.h"
#include "wait_watch.h"

#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

void log_present(const char *format, ...);
int khdays_switch_sys_pin(int core, const char *who); /* switch_sys.c */
int khdays_switch_seq_worker_core(void);            /* profile_switch.c: settings.ini seq_worker_core */
int khdays_switch_sys_pin_spare(int fallback, const char *who); /* switch_sys.c */

#include "../../gfx/sequence_image.h"
#include "../../runtime/mods/textures.h"
#include "switch_sys.h"
#include "hd_deko3d.h"
#include "overlap_switch.h"
#include "kh2_sequence_comp_dksh.h"

#include <switch.h>

DkDevice khdays_present_device(void); /* present_deko3d.cpp's */
int khdays_nx_load_shader(DkMemBlock code, const unsigned char *dksh, unsigned size, DkShader *shader,
                          uint32_t *code_at); /* raster3d_deko3d.c's */
DkMemBlock khdays_nx_make_block(DkDevice device, uint32_t size, uint32_t flags);

typedef struct {
    float r, g, b, a;
} C4;

typedef struct {
    const uint32_t *rgba;
    int w, h;
} Pic;

/* A quad made ready: its corner and edges in output texels, their determinant, and its box. */
typedef struct {
    float p0x, p0y, ax, ay, bx, by, det;
    int x0, y0, x1, y1;
    /* the words sample() reads, looked up once per picture instead of once per texel */
    uint32_t flags, z, blend;
    C4 c0, c1, c2, c3;
    Pic atlas;
    float u0, v0, u1, v1, u2, v2, uscale, vscale;
} Quad;

static const uint32_t white = 0xffffffffu; /* hd_deko3d.c's WHITE: an absent picture's one texel */
static const unsigned *program;
static Quad quads[KSI_MAX_QUADS];

/* The last image drawn into each output (kh2_sequence_gpu.c's): its words' hash with its faces' versions,
 * and the output's version after it. */
enum { DRAWN_SLOTS = 32 };
enum { SEQ_HALF_TEXELS = 100000 }; /* seq_half: the 1119x129 bars, not the 288x288 minimap */
static struct {
    uint32_t output, version;
    uint64_t hash;
} drawn[DRAWN_SLOTS];
static uint32_t drawn_count;

/* The drawing's own cost, said every 300 frames: how many images drew again, how long each way took, and
 * the worst of them (onescreen_switch.c's split logs the pass's whole span). */
static unsigned seq_frames, seq_drawn, seq_skipped;
static double seq_ms, seq_hash_ms, seq_frame_ms, seq_frame_worst, seq_worst_ms;
static uint32_t seq_worst_output, seq_worst_count, seq_worst_w, seq_worst_h;
static uint64_t seq_texels, seq_all_texels; /* the worker's drawn texels, of its pictures' */

/* The CPU's clock (seconds): only the differences are read. */
static double seq_now(void)
{
    struct timespec at;
    clock_gettime(CLOCK_MONOTONIC, &at);
    return (double)at.tv_sec + (double)at.tv_nsec / 1.0e9;
}

static uint32_t word(uint32_t at)
{
    return program[at];
}

static float number(uint32_t at)
{
    float f;
    memcpy(&f, &program[at], 4);
    return f;
}

static Pic pic(uint32_t id)
{
    const int count = khdays_textures_replacements();
    const KhdaysTextureReplacement *r = (int)id < count ? khdays_textures_replacement((int)id) : NULL;
    Pic out = {&white, 1, 1};
    if (r != NULL && r->rgba != NULL && r->width > 0 && r->height > 0) {
        out.rgba = r->rgba;
        out.w = r->width;
        out.h = r->height;
    }
    return out;
}

static C4 unpack(uint32_t t)
{
    C4 c = {(float)(t & 255u), (float)((t >> 8) & 255u), (float)((t >> 16) & 255u), (float)(t >> 24)};
    return c;
}

static uint32_t channel(float v)
{
    v = v < 0.0f ? 0.0f : v > 255.0f ? 255.0f : v;
    return (uint32_t)(v + 0.5f);
}

static uint32_t pack(C4 c)
{
    return channel(c.r) | (channel(c.g) << 8) | (channel(c.b) << 16) | (channel(c.a) << 24);
}

static C4 texel(Pic p, int x, int y)
{
    x = x < 0 ? 0 : x >= p.w ? p.w - 1 : x;
    y = y < 0 ? 0 : y >= p.h ? p.h - 1 : y;
    return unpack(p.rgba[(size_t)y * (size_t)p.w + (size_t)x]);
}

static C4 lerp4(C4 a, C4 b, float f)
{
    C4 c = {a.r + (b.r - a.r) * f, a.g + (b.g - a.g) * f, a.b + (b.b - a.b) * f, a.a + (b.a - a.a) * f};
    return c;
}

static C4 texture(Pic p, float u, float v, int filtered)
{
    u = u < 0.0f ? 0.0f : u > (float)p.w ? (float)p.w : u;
    v = v < 0.0f ? 0.0f : v > (float)p.h ? (float)p.h : v;
    if (!filtered) {
        return texel(p, (int)floorf(u), (int)floorf(v));
    }
    u -= 0.5f;
    v -= 0.5f;
    const int x = (int)floorf(u), y = (int)floorf(v);
    const float fx = u - (float)x, fy = v - (float)y;
    return lerp4(lerp4(texel(p, x, y), texel(p, x + 1, y), fx), lerp4(texel(p, x, y + 1), texel(p, x + 1, y + 1), fx),
                 fy);
}

static C4 over(C4 dst, C4 src)
{
    const float a = src.a / 255.0f, b = dst.a / 255.0f * (1.0f - a), total = a + b;
    C4 c = {0, 0, 0, 0};
    if (total != 0.0f) {
        c.r = (src.r * a + dst.r * b) / total;
        c.g = (src.g * a + dst.g * b) / total;
        c.b = (src.b * a + dst.b * b) / total;
        c.a = total * 255.0f;
    }
    return c;
}

static C4 blend_with(C4 dst, C4 src, uint32_t blend)
{
    C4 result = over(dst, src);
    const float k = src.a / 255.0f;
    if (blend == 1u) {
        result.r = dst.r + src.r * k;
        result.g = dst.g + src.g * k;
        result.b = dst.b + src.b * k;
    } else if (blend == 2u) {
        result.r = dst.r - src.r * k;
        result.g = dst.g - src.g * k;
        result.b = dst.b - src.b * k;
    }
    return unpack(pack(result));
}

static void prepare(uint32_t count)
{
    const float scale = number(KSI_SCALE), vx = number(KSI_VIEW_X), vy = number(KSI_VIEW_Y);
    for (uint32_t q = 0; q < count; ++q) {
        const uint32_t base = KSI_HEADER + q * KSI_QUAD_WORDS;
        Quad *d = &quads[q];
        float xs[4], ys[4];
        for (int c = 0; c < 4; ++c) {
            xs[c] = number(base + (uint32_t)c * 5u) * scale + vx;
            ys[c] = number(base + (uint32_t)c * 5u + 1u) * scale + vy;
        }
        d->p0x = xs[0];
        d->p0y = ys[0];
        d->ax = xs[1] - xs[0];
        d->ay = ys[1] - ys[0];
        d->bx = xs[2] - xs[0];
        d->by = ys[2] - ys[0];
        d->det = d->ax * d->by - d->ay * d->bx;
        /* the parallelogram p0 + s*a + t*b's box, a texel wider each side (texel centres are tested) */
        float lx = xs[0], hx = xs[0], ly = ys[0], hy = ys[0];
        const float ex[3] = {xs[1], xs[2], xs[0] + d->ax + d->bx}, ey[3] = {ys[1], ys[2], ys[0] + d->ay + d->by};
        for (int c = 0; c < 3; ++c) {
            lx = ex[c] < lx ? ex[c] : lx;
            hx = ex[c] > hx ? ex[c] : hx;
            ly = ey[c] < ly ? ey[c] : ly;
            hy = ey[c] > hy ? ey[c] : hy;
        }
        d->x0 = (int)floorf(lx) - 1;
        d->y0 = (int)floorf(ly) - 1;
        d->x1 = (int)ceilf(hx) + 1;
        d->y1 = (int)ceilf(hy) + 1;
        if (fabsf(d->det) < 1e-8f) {
            d->x0 = 1; /* an empty box: sample() never draws it */
            d->x1 = 0;
        }
        d->flags = word(base + KSI_FLAGS);
        d->z = word(base + KSI_DEPTH);
        d->blend = word(base + KSI_BLEND);
        d->c0 = unpack(word(base + 4u));
        d->c1 = unpack(word(base + 9u));
        d->c2 = unpack(word(base + 14u));
        d->c3 = unpack(word(base + 19u));
        d->atlas = pic(0xffffffffu);
        d->uscale = d->vscale = 1.0f;
        if (d->flags & 8u) {
            const int radar_icon = word(KSI_RADAR_MASK) != 0 && q > 0;
            d->atlas = pic(radar_icon ? word(KSI_RADAR_ICONS) : word(KSI_ATLAS));
            const float lw = (float)(radar_icon ? word(KSI_RADAR_ICON_W) : word(KSI_LOGICAL_W));
            const float lh = (float)(radar_icon ? word(KSI_RADAR_ICON_H) : word(KSI_LOGICAL_H));
            d->uscale = (float)d->atlas.w / lw;
            d->vscale = (float)d->atlas.h / lh;
        }
        d->u0 = number(base + 2u);
        d->v0 = number(base + 3u);
        d->u1 = number(base + 7u);
        d->v1 = number(base + 8u);
        d->u2 = number(base + 12u);
        d->v2 = number(base + 13u);
    }
}

/* seq_sample: quad q's colour at `at` (0: not drawn there) */
static int sample(uint32_t q, int x, int y, float atx, float aty, uint32_t *depth, C4 *src, uint32_t *blend)
{
    const Quad *d = &quads[q];
    if (x < d->x0 || x > d->x1 || y < d->y0 || y > d->y1) {
        return 0;
    }
    const float dx = atx - d->p0x, dy = aty - d->p0y, det = d->det;
    const float sn = dx * d->by - dy * d->bx, tn = d->ax * dy - d->ay * dx;
    if (det > 0.0f ? (sn < 0.0f || sn >= det || tn < 0.0f || tn >= det)
                   : (sn > 0.0f || sn <= det || tn > 0.0f || tn <= det)) {
        return 0;
    }
    const float s = sn / det, t = tn / det;
    const uint32_t flags = d->flags, z = d->z;
    if ((flags & 1u) && z < *depth) {
        return 0;
    }
    if (flags & 2u) {
        *depth = z;
    }
    if ((flags & 4u) == 0) {
        return 0;
    }
    const C4 c0 = d->c0, c1 = d->c1, c2 = d->c2, c3 = d->c3;
    C4 tint;
    if (s + t <= 1.0f) {
        tint.r = c0.r + (c1.r - c0.r) * s + (c2.r - c0.r) * t;
        tint.g = c0.g + (c1.g - c0.g) * s + (c2.g - c0.g) * t;
        tint.b = c0.b + (c1.b - c0.b) * s + (c2.b - c0.b) * t;
        tint.a = c0.a + (c1.a - c0.a) * s + (c2.a - c0.a) * t;
    } else {
        tint.r = c3.r + (c2.r - c3.r) * (1.0f - s) + (c1.r - c3.r) * (1.0f - t);
        tint.g = c3.g + (c2.g - c3.g) * (1.0f - s) + (c1.g - c3.g) * (1.0f - t);
        tint.b = c3.b + (c2.b - c3.b) * (1.0f - s) + (c1.b - c3.b) * (1.0f - t);
        tint.a = c3.a + (c2.a - c3.a) * (1.0f - s) + (c1.a - c3.a) * (1.0f - t);
    }
    C4 c = {255.0f, 255.0f, 255.0f, 255.0f};
    if (flags & 8u) {
        c = texture(d->atlas, (d->u0 + (d->u1 - d->u0) * s + (d->u2 - d->u0) * t) * d->uscale,
                    (d->v0 + (d->v1 - d->v0) * s + (d->v2 - d->v0) * t) * d->vscale, (flags & 16u) != 0);
    }
    c.r = c.r * tint.r / 128.0f;
    c.g = c.g * tint.g / 128.0f;
    c.b = c.b * tint.b / 128.0f;
    c.a = c.a * tint.a / 128.0f;
    c.r = c.r < 0.0f ? 0.0f : c.r > 255.0f ? 255.0f : c.r;
    c.g = c.g < 0.0f ? 0.0f : c.g > 255.0f ? 255.0f : c.g;
    c.b = c.b < 0.0f ? 0.0f : c.b > 255.0f ? 255.0f : c.b;
    c.a = c.a < 0.0f ? 0.0f : c.a > 255.0f ? 255.0f : c.a;
    *src = c;
    *blend = d->blend;
    return 1;
}

static C4 text_over(C4 colour, float atx, float aty, Pic face, Pic hd_face)
{
    if (word(KSI_FACE) == 0xffffffffu) {
        return colour;
    }
    const float fx = atx - number(KSI_FACE_X), fy = aty - number(KSI_FACE_Y);
    const int text = word(KSI_TEXT_INSERT) != 0;
    const float scale = text ? number(KSI_TEXT_SCALE) : 1.0f;
    if (text) {
        const float cx = atx - number(KSI_TEXT_CLIP_X), cy = aty - number(KSI_TEXT_CLIP_Y);
        if (cx < 0.0f || cy < 0.0f || cx >= number(KSI_TEXT_CLIP_W) || cy >= number(KSI_TEXT_CLIP_H)) {
            return colour;
        }
    }
    if (fx >= 0.0f && fy >= 0.0f && fx < number(KSI_FACE_W) && fy < number(KSI_FACE_H)) {
        const int x = (int)floorf(fx / scale), y = (int)floorf(fy / scale);
        C4 src = texel(face, x, y);
        if (text) {
            src.a *= number(KSI_TEXT_ALPHA);
        }
        colour = over(colour, src);
        if (word(KSI_HD_FACE) != 0xffffffffu) {
            colour = over(colour, texel(hd_face, x, y));
        }
    }
    return colour;
}

/* RadarRect's 80x80 alpha centre and mirrored 8-texel strips and corners in radar.tm2 */
static float radar_alpha(float px, float py, Pic mask)
{
    const int left = px < 8.0f, right = px >= 88.0f, top = py < 8.0f, bottom = py >= 88.0f;
    float u, v;
    if (!left && !right && !top && !bottom) {
        return number(KSI_RADAR_ALPHA);
    }
    if ((left || right) && (top || bottom)) {
        u = left ? 7.5f - px * 0.875f : 0.5f + (px - 88.0f) * 0.875f;
        v = top ? 15.5f - py * 0.875f : 8.5f + (py - 88.0f) * 0.875f;
    } else if (top || bottom) {
        u = 24.5f + (px - 8.0f) * 7.0f / 80.0f;
        v = top ? 0.5f + py * 0.875f : 7.5f - (py - 88.0f) * 0.875f;
    } else {
        u = left ? 7.5f - px * 0.875f : 0.5f + (px - 88.0f) * 0.875f;
        v = 0.5f + (py - 8.0f) * 7.0f / 80.0f;
    }
    return texture(mask, u * (float)mask.w / 64.0f, v * (float)mask.h / 16.0f, 1).a / 255.0f *
           number(KSI_RADAR_ALPHA);
}

static uint64_t hash_of(const void *data, uint32_t bytes, uint64_t h)
{
    const uint8_t *b = (const uint8_t *)data;
    for (uint32_t i = 0; i < bytes; ++i) {
        h = (h ^ b[i]) * 1099511628211ull; /* FNV-1a */
    }
    return h;
}

static uint32_t version_of(uint32_t id)
{
    return id == 0xffffffffu ? 0u : khdays_textures_version((int)id);
}

/* The picture being drawn, as draw_rows reads it (the window thread and the helper alike). */
static struct {
    Pic face, hd_face, mask;
    float scale;
    uint32_t *out;
    int width, height, stride;
    uint32_t count, insert, radar;
    int yield; /* the async worker's: core 2's other threads go between its rows */
    int part, x0, y0, x1, y1; /* part: only the texels x0 <= x < x1, y0 <= y < y1 (draw_job's changed box) */
    int half; /* seq_half: one texel worked out per 2x2 block, copied to the other three */
    int shrink; /* with half: that texel written once into a half-size picture (seq_3d) */
} rows;

/* Rows `first`, first + step, ... of the picture: each texel the program's quads in order, only those
 * whose box holds the row looked at (the same texels as testing them all). */
static void draw_rows(int first, int step)
{
    uint32_t active[KSI_MAX_QUADS];
    const uint32_t count = rows.count, insert = rows.insert;
    const int h = rows.half ? 2 : 1;
    const int x_from = rows.part ? rows.x0 & ~(h - 1) : 0, x_to = rows.part ? rows.x1 : rows.width;
    for (int y = first * h; y < rows.height; y += step * h) {
        if (rows.part && (y + h <= rows.y0 || y >= rows.y1)) {
            continue;
        }
        const float aty = (float)y + 0.5f;
        uint32_t n = 0;
        for (uint32_t q = 0; q < count; ++q) {
            if (y >= quads[q].y0 && y <= quads[q].y1) {
                active[n++] = q;
            }
        }
        if (rows.yield) {
            svcSleepThread(YieldType_WithoutCoreMigration); /* a row (~0.5 ms) at most before a waiting equal */
        }
        for (int x = x_from; x < x_to; x += h) {
            const float atx = (float)x + 0.5f;
            uint32_t depth = 0;
            int inserted = 0;
            C4 colour = {0.0f, 0.0f, 0.0f, rows.radar != 0 ? 255.0f : 0.0f};
            for (uint32_t i = 0; i < n; ++i) {
                const uint32_t q = active[i];
                C4 src;
                uint32_t blend;
                if (!inserted && insert != 0 && q >= insert - 1u) {
                    colour = text_over(colour, atx, aty, rows.face, rows.hd_face);
                    inserted = 1;
                }
                if (sample(q, x, y, atx, aty, &depth, &src, &blend)) {
                    colour = blend_with(colour, src, blend);
                }
            }
            if (insert == 0 || (!inserted && insert - 1u <= count)) {
                colour = text_over(colour, atx, aty, rows.face, rows.hd_face);
            }
            if (rows.radar != 0) {
                colour.a *= radar_alpha(atx / rows.scale, aty / rows.scale, rows.mask);
            }
            const uint32_t texel = pack(colour);
            if (rows.shrink) {
                rows.out[(size_t)(y >> 1) * (size_t)rows.stride + (size_t)(x >> 1)] = texel;
                continue;
            }
            uint32_t *const at = rows.out + (size_t)y * (size_t)rows.stride + (size_t)x;
            at[0] = texel;
            if (h == 2) {
                const int right = x + 1 < rows.width, below = y + 1 < rows.height;
                if (right) {
                    at[1] = texel;
                }
                if (below) {
                    at[rows.stride] = texel;
                    if (right) {
                        at[rows.stride + 1] = texel;
                    }
                }
            }
        }
    }
}

/* seq_split: a helper on the third core drawing the odd rows while the window thread draws the even */
static pthread_mutex_t helper_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t helper_go = PTHREAD_COND_INITIALIZER, helper_done = PTHREAD_COND_INITIALIZER;
static unsigned helper_given, helper_finished;
static int helper_state; /* 0 not started, 1 running, -1 would not start */

static void *helper_main(void *unused)
{
    unsigned seen = 0;
    (void)unused;
    khdays_switch_sys_pin(2, "the HUD's helper");
    for (;;) {
        pthread_mutex_lock(&helper_lock);
        while (helper_given == seen) {
            pthread_cond_wait(&helper_go, &helper_lock);
        }
        seen = helper_given;
        pthread_mutex_unlock(&helper_lock);
        draw_rows(1, 2);
        pthread_mutex_lock(&helper_lock);
        helper_finished = seen;
        pthread_cond_broadcast(&helper_done);
        pthread_mutex_unlock(&helper_lock);
    }
    return NULL;
}

static int helper_start(void)
{
    if (helper_state == 0) {
        pthread_t thread;
        helper_state = pthread_create(&thread, NULL, helper_main, NULL) == 0 ? 1 : -1;
        log_present(helper_state > 0 ? "seq: the HUD's pictures drawn by two cores (seq_split)"
                                     : "seq: the HUD's helper would not start: one core draws");
    }
    return helper_state > 0;
}

static void helper_run(void)
{
    pthread_mutex_lock(&helper_lock);
    ++helper_given;
    pthread_cond_signal(&helper_go);
    pthread_mutex_unlock(&helper_lock);
}

static void helper_wait(void)
{
    pthread_mutex_lock(&helper_lock);
    while (helper_finished != helper_given) {
        pthread_cond_wait(&helper_done, &helper_lock);
    }
    pthread_mutex_unlock(&helper_lock);
}

/* seq_async: a worker on core 3 (seq_worker_core) draws each changed picture into its own pixels; the window thread copies the
 * finished ones into their outputs at the next frame's start, so no frame waits for a drawing (the HUD shows a
 * change a frame or two late). It copies the faces it reads under their locks first, so the game's thread,
 * which writes them (ui/elements.c), never waits for a whole drawing either. */
enum { JOBS = 8 };
enum { JOB_FREE, JOB_QUEUED, JOB_DRAWING, JOB_DONE };
typedef struct {
    int state;
    uint32_t output;
    uint64_t hash;
    KhdaysSequenceImage image;
    uint32_t *pixels, *face, *hd_face;
    size_t pixels_cap, face_cap, hd_face_cap;
    int width, height;
    double drew;
    uint32_t texels, all_texels; /* the texels drawn (a partial redraw's box) of the picture's */
    uint32_t ticket; /* seq_fifo: when it was queued (job_tickets), kept while a newer program replaces its own */
    double queued_at; /* seq_fifo: seq_now() then (a long wait logged) */
} Job;
static Job jobs[JOBS];
static pthread_mutex_t job_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t job_go = PTHREAD_COND_INITIALIZER;
static int worker_state; /* 0 not started, 1 running, -1 would not start */
/* seq_fifo: the worker draws the job queued longest ago. It took the lowest-numbered one, and the freed numbers
 * go to whichever picture asks first in each_image's order: two pictures that change all the time (the minimap
 * and its radar while Roxas walks, each 200-600 ms a drawing while a load holds core 3) took the low numbers
 * in turn and a later one never drew -- the KH2 portrait's face blank in the HUD's circle for seconds (1222f,
 * the Grey Room). Oldest first, a queued picture waits at most JOBS-1 drawings. */
static uint32_t job_tickets;
static unsigned job_waits_said; /* the long waits logged (at most 20) */
static uint32_t seq_frame_count; /* the window thread's frames, for seq_every */
static struct {
    uint32_t output, frame;
} shown_at[JOBS * 4];
static uint32_t shown_count;

/* seq_every: whether output may be shown again this frame (and if so, it is now) */
static int show_due(uint32_t output)
{
    const uint32_t every = (uint32_t)khdays_switch_settings()->seq_every;
    uint32_t i = 0;
    while (i < shown_count && shown_at[i].output != output) {
        ++i;
    }
    if (i < shown_count && seq_frame_count - shown_at[i].frame < every) {
        return 0;
    }
    if (i == shown_count && shown_count < JOBS * 4u) {
        ++shown_count;
    }
    if (i < shown_count) {
        shown_at[i].output = output;
        shown_at[i].frame = seq_frame_count;
    }
    return 1;
}

static int room_for(uint32_t **buffer, size_t *cap, size_t texels)
{
    if (texels > *cap) {
        uint32_t *grown = (uint32_t *)realloc(*buffer, texels * 4u);
        if (grown == NULL) {
            return 0;
        }
        *buffer = grown;
        *cap = texels;
    }
    return 1;
}

/* face `id`'s texels copied into the job's own buffer (white if absent or no room) */
static Pic face_copy(uint32_t id, uint32_t **buffer, size_t *cap)
{
    Pic out = pic(0xffffffffu);
    if (id == 0xffffffffu) {
        return out;
    }
    khdays_textures_read_begin((int)id);
    const Pic face = pic(id);
    if (face.rgba != &white && room_for(buffer, cap, (size_t)face.w * (size_t)face.h)) {
        memcpy(*buffer, face.rgba, (size_t)face.w * (size_t)face.h * 4u);
        out.rgba = *buffer;
        out.w = face.w;
        out.h = face.h;
    }
    khdays_textures_read_end((int)id);
    return out;
}

/* Partial redraws (the worker's): each output's last drawing, its program and its inputs' versions
 * kept in seq_memo.c's memos -- its box logic is pure C, shared by the 2D and 3D pictures and driven
 * on the host by tools/tests/seq_memo_test.sh with vanishing and moving quads. */
#include "seq_memo.h"
static KhdaysSeqMemoSet memo_set;

int khdays_switch_ui_fixes_on(void); /* host/switch/compose2d_deko3d.c's ui_fixes lever (UIFIXES) */

/* The proof's whole draw: the same rows into the memo's scratch, the job's pixels to come back to
 * (draw_rows reads rows.out and rows.part). */
static void memo_draw_whole(void *ctx, uint32_t *out)
{
    Job *j = (Job *)ctx;
    const int x0 = rows.x0, y0 = rows.y0, x1 = rows.x1, y1 = rows.y1;
    rows.out = out;
    rows.part = 0;
    draw_rows(0, 1);
    rows.out = j->pixels;
    rows.part = 1;
    rows.x0 = x0, rows.y0 = y0, rows.x1 = x1, rows.y1 = y1;
}

/* seq_3d: a 3D sequence program (the reaction/examine mark) is drawn by raster3d.comp, every quad at every
 * pixel it covers (~20 ms of GPU each frame). The worker draws it here instead, once per change, into a picture
 * of the program's own WIDTHxHEIGHT space (half size when big) that raster3d reads one texel of. Its quads are
 * blended into one picture first ("over" is associative: the picture over the scene is the quads over it, but
 * for 8-bit rounding and the rare additive quads). No text or radar: the GPU loop has none. */
#define SEQ3D_TAG 0x80000000u
#define SEQ3D_HALF_TEXELS 65536 /* 188x168 (the examine mark) whole: halved it looked blocky */
static void draw_3d_job(Job *j, double at)
{
    uint32_t *words = j->image.words;
    const int full_w = (int)words[KSI_WIDTH], full_h = (int)words[KSI_HEIGHT];
    j->width = j->height = 0;
    if (full_w <= 0 || full_h <= 0 || full_w > 4096 || full_h > 4096) {
        return;
    }
    const int half = full_w * full_h > SEQ3D_HALF_TEXELS;
    const int width = half ? (full_w + 1) / 2 : full_w, height = half ? (full_h + 1) / 2 : full_h;
    if (!room_for(&j->pixels, &j->pixels_cap, (size_t)width * (size_t)height)) {
        return;
    }
    words[KSI_FACE] = 0xffffffffu;
    words[KSI_TEXT_INSERT] = 0;
    words[KSI_RADAR_MASK] = 0;
    program = words;
    prepare(words[KSI_COUNT]);
    rows.face = rows.hd_face = rows.mask = pic(0xffffffffu);
    rows.radar = 0;
    rows.scale = number(KSI_SCALE);
    rows.out = j->pixels;
    rows.width = full_w;
    rows.height = full_h;
    rows.stride = width;
    rows.count = words[KSI_COUNT];
    rows.insert = 0;
    rows.yield = 1;
    rows.part = 0;
    rows.half = half;
    rows.shrink = half;
    /* UIFIXES (ui_fixes = on|ab): draw_job's partial redraw for these pictures too. The counter's
     * programs change one quad at a time and every change drew the whole picture (5.17 ms each in
     * the Day-72 log); one changed box is drawn again now. The memo's boxes are the full program
     * space's (draw_rows' own), the kept picture half size when big: its texels are the 2x2 blocks'
     * even samples, so the box covers them all. */
    int boxes[KSI_MAX_QUADS][4];
    for (uint32_t q = 0; q < words[KSI_COUNT]; ++q) {
        boxes[q][0] = quads[q].x0;
        boxes[q][1] = quads[q].y0;
        boxes[q][2] = quads[q].x1;
        boxes[q][3] = quads[q].y1;
    }
    const uint32_t versions[5] = {0, 0, version_of(words[KSI_ATLAS]), 0, 0}; /* its faces and mask are white */
    KhdaysSeqMemo *m = NULL;
    int partial = 0;
    if (khdays_switch_ui_fixes_on()) {
        int box[4];
        m = khdays_seq_memo_for(&memo_set, j->output);
        partial = khdays_seq_memo_box(&memo_set, m, j->output, words, versions, boxes, width, height, full_w, full_h,
                                      box);
        if (partial) {
            memcpy(j->pixels, m->pixels, (size_t)width * (size_t)height * 4u);
            rows.part = 1;
            rows.x0 = box[0], rows.y0 = box[1], rows.x1 = box[2], rows.y1 = box[3];
        }
    }
    draw_rows(0, 1);
    if (m && partial && khdays_seq_memo_check(&memo_set, m, j->pixels, width, height, memo_draw_whole, j)) {
        khdays_seq_memo_disable(&memo_set); /* never again: every later drawing is whole, as before */
        log_present("seq: a partial seq_3d redraw (program %u, box %d,%d-%d,%d) differed from the whole one: "
                    "partial redraws turned off",
                    j->output & ~SEQ3D_TAG, rows.x0, rows.y0, rows.x1, rows.y1);
    }
    if (m)
        khdays_seq_memo_keep(&memo_set, m, j->output, words, versions, boxes, j->pixels, width, height);
    rows.shrink = 0;
    j->width = width;
    j->height = height;
    j->texels = j->all_texels = (uint32_t)(width * height);
    j->drew = seq_now() - at;
}

static void draw_job(Job *j)
{
    const double at = seq_now();
    if (j->output & SEQ3D_TAG) {
        draw_3d_job(j, at);
        return;
    }
    const uint32_t *words = j->image.words;
    const uint32_t count = words[KSI_COUNT], output = words[KSI_OUTPUT];
    const KhdaysTextureReplacement *r = khdays_textures_replacement((int)output);
    j->width = j->height = 0;
    if (r == NULL || r->rgba == NULL) {
        return;
    }
    const int width = (int)words[KSI_WIDTH] < r->width ? (int)words[KSI_WIDTH] : r->width;
    const int height = (int)words[KSI_HEIGHT] < r->height ? (int)words[KSI_HEIGHT] : r->height;
    if (width <= 0 || height <= 0 || !room_for(&j->pixels, &j->pixels_cap, (size_t)width * (size_t)height)) {
        return;
    }
    const uint32_t face_id = words[KSI_FACE];
    program = words;
    prepare(count);
    rows.face = face_copy(face_id, &j->face, &j->face_cap);
    rows.hd_face = face_id != 0xffffffffu ? face_copy(words[KSI_HD_FACE], &j->hd_face, &j->hd_face_cap)
                                          : pic(words[KSI_HD_FACE]);
    rows.radar = words[KSI_RADAR_MASK];
    rows.mask = pic(rows.radar - 1u);
    rows.scale = number(KSI_SCALE);
    rows.out = j->pixels;
    rows.width = width;
    rows.height = height;
    rows.stride = width;
    rows.count = count;
    rows.insert = word(KSI_TEXT_INSERT);
    rows.yield = 1;
    rows.part = 0;
    /* seq_half: the wide bars (INFORMATION, the reaction/examine bar: 1119x129) at half resolution, a quarter
     * of the work; the minimap (288x288) stays whole */
    rows.half = khdays_switch_settings()->seq_half && width * height > SEQ_HALF_TEXELS;
    int boxes[KSI_MAX_QUADS][4]; /* the quads' boxes as draw_rows sees them, the memo keeps its own */
    for (uint32_t q = 0; q < count; ++q) {
        boxes[q][0] = quads[q].x0;
        boxes[q][1] = quads[q].y0;
        boxes[q][2] = quads[q].x1;
        boxes[q][3] = quads[q].y1;
    }
    KhdaysSeqMemo *m = khdays_seq_memo_for(&memo_set, output);
    const uint32_t versions[5] = {version_of(face_id), version_of(words[KSI_HD_FACE]), version_of(words[KSI_ATLAS]),
                                  version_of(rows.radar - 1u), version_of(words[KSI_RADAR_ICONS])};
    int box[4];
    const int partial =
        khdays_seq_memo_box(&memo_set, m, output, words, versions, boxes, width, height, width, height, box);
    if (partial) {
        memcpy(j->pixels, m->pixels, (size_t)width * (size_t)height * 4u);
        rows.part = 1;
        rows.x0 = box[0], rows.y0 = box[1], rows.x1 = box[2], rows.y1 = box[3];
    }
    draw_rows(0, 1);
    j->texels = rows.part ? (uint32_t)((rows.x1 - rows.x0) * (rows.y1 - rows.y0)) : (uint32_t)(width * height);
    j->all_texels = (uint32_t)(width * height);
    if (partial && khdays_seq_memo_check(&memo_set, m, j->pixels, width, height, memo_draw_whole, j)) {
        khdays_seq_memo_disable(&memo_set); /* never again: every later drawing is whole, as before */
        log_present("seq: a partial HUD redraw (output %u, box %d,%d-%d,%d) differed from the whole one: "
                    "partial redraws turned off",
                    output, rows.x0, rows.y0, rows.x1, rows.y1);
    }
    khdays_seq_memo_keep(&memo_set, m, output, words, versions, boxes, j->pixels, width, height);
    j->width = width;
    j->height = height;
    j->drew = seq_now() - at;
}

static void *worker_main(void *unused)
{
    (void)unused;
    /* seq_worker_core: core 3 (default), the 4th, idle but for loads (imports, video, first texture reads: all
     * above this worker, so a load still goes first); 2 shares the sound and the compose helper as before */
    if (khdays_switch_seq_worker_core() == 2) {
        khdays_switch_sys_pin(2, "the HUD's worker");
    } else {
        khdays_switch_sys_pin_spare(2, "the HUD's worker"); /* hbmenu's NRO has no core 3: core 2 there */
    }
    /* hud_first: one step up, level with the game's tasks (split.c, 0x3A) and above the loads on core 3 (the ROM's
     * preload, the textures' first load, the models' imports: 0x3B). At 0x3B a HUD picture took 300-800 ms while the
     * first world loaded, Roxas's face in the HUD a second or two late (1222i); its drawing still yields between
     * rows (draw_rows), so the game's tasks go on beside it */
    if (khdays_switch_settings()->hud_first) {
        khdays_switch_sys_raise(1, "the HUD's worker");
    }
    /* 0x3b, the lowest an application may take (lower is refused): the game's tasks, the compose helper and
     * the sound sit above it, and its drawing yields between rows to its equals (draw_rows) */
    for (;;) {
        Job *j = NULL;
        pthread_mutex_lock(&job_lock);
        for (;;) {
            for (int i = 0; i < JOBS; ++i) {
                if (jobs[i].state == JOB_QUEUED && (j == NULL || (int32_t)(jobs[i].ticket - j->ticket) < 0)) {
                    j = &jobs[i]; /* seq_fifo: the oldest (the ticket's difference: right past the wrap) */
                }
            }
            if (j != NULL) {
                break;
            }
            pthread_cond_wait(&job_go, &job_lock);
        }
        j->state = JOB_DRAWING;
        const double waited = seq_now() - j->queued_at;
        const uint32_t waited_output = j->output;
        pthread_mutex_unlock(&job_lock);
        if (waited > 1.0 && job_waits_said < 20u) {
            ++job_waits_said; /* seq_fifo's evidence: a picture that waited over a second to be drawn */
            log_present("seq: output %u waited %.0f ms in the HUD worker's queue", waited_output & ~SEQ3D_TAG,
                        waited * 1000.0);
        }
        draw_job(j);
        pthread_mutex_lock(&job_lock);
        j->state = JOB_DONE;
        pthread_mutex_unlock(&job_lock);
    }
    return NULL;
}

static int worker_start(void)
{
    if (worker_state == 0) {
        pthread_t thread;
        worker_state = pthread_create(&thread, NULL, worker_main, NULL) == 0 ? 1 : -1;
        log_present(worker_state > 0 ? "seq: the HUD's pictures drawn in the background (seq_async)"
                                     : "seq: the HUD's worker would not start: the frame draws them");
    }
    return worker_state > 0;
}

static void record_drawn(uint32_t output, uint64_t hash);

/* seq_3d's pictures as raster3d reads them (the window thread's: publish_jobs fills them, raster3d reads them) */
static struct {
    uint32_t *pixels;
    size_t cap;
    int width, height, logged;
    int box[4]; /* its visible texels' box: x0, y0, x1, y1 (x1, y1 past it; empty when x1 <= x0) */
    uint64_t hash; /* the shown picture's program hash */
} seq3d[KSI_3D_PROGRAMS];
static unsigned seq3d_drawn;
static double seq3d_ms, seq3d_worst;

static void publish_3d(Job *j)
{
    const uint32_t program = j->output & ~SEQ3D_TAG;
    if (program >= KSI_3D_PROGRAMS || j->width <= 0 ||
        !room_for(&seq3d[program].pixels, &seq3d[program].cap, (size_t)j->width * (size_t)j->height)) {
        return;
    }
    memcpy(seq3d[program].pixels, j->pixels, (size_t)j->width * (size_t)j->height * 4u);
    seq3d[program].width = j->width;
    seq3d[program].height = j->height;
    seq3d[program].hash = j->hash;
    {
        int x0 = j->width, y0 = j->height, x1 = 0, y1 = 0;
        for (int y = 0; y < j->height; ++y) {
            const uint32_t *row = j->pixels + (size_t)y * (size_t)j->width;
            for (int x = 0; x < j->width; ++x) {
                if (row[x] >> 24) {
                    x0 = x < x0 ? x : x0;
                    x1 = x + 1 > x1 ? x + 1 : x1;
                    y0 = y < y0 ? y : y0;
                    y1 = y + 1;
                }
            }
        }
        seq3d[program].box[0] = x0;
        seq3d[program].box[1] = y0;
        seq3d[program].box[2] = x1;
        seq3d[program].box[3] = y1;
    }
    ++seq3d_drawn;
    seq3d_ms += j->drew;
    if (j->drew > seq3d_worst) {
        seq3d_worst = j->drew;
    }
    if (!seq3d[program].logged) {
        seq3d[program].logged = 1;
        log_present("seq: 3D sequence program %u (%ux%u, %u quads) drawn on the CPU as %dx%d in %.2f ms (seq_3d)",
                    program, j->image.words[KSI_WIDTH], j->image.words[KSI_HEIGHT], j->image.words[KSI_COUNT],
                    j->width, j->height, j->drew * 1000.0);
    }
}

/* the finished drawings into their outputs (the window thread, each frame's start) */
static void publish_jobs(void)
{
    pthread_mutex_lock(&job_lock);
    khdays_ww_step("HUD worker's lock");
    for (int i = 0; i < JOBS; ++i) {
        Job *j = &jobs[i];
        if (j->state == JOB_DONE && (j->output & SEQ3D_TAG)) {
            publish_3d(j);
            j->state = JOB_FREE;
            continue;
        }
        if (j->state != JOB_DONE || (j->width > 0 && !show_due(j->output))) {
            continue; /* not drawn yet, or seq_every: kept for a later frame */
        }
        const KhdaysTextureReplacement *r = khdays_textures_replacement((int)j->output);
        if (j->width > 0 && r != NULL && r->rgba != NULL && j->width <= r->width && j->height <= r->height) {
            uint32_t *out = khdays_textures_change_begin((int)j->output);
            for (int y = 0; y < j->height; ++y) {
                memcpy(out + (size_t)y * (size_t)r->width, j->pixels + (size_t)y * (size_t)j->width,
                       (size_t)j->width * 4u);
            }
            khdays_textures_change_end((int)j->output);
            record_drawn(j->output, j->hash);
            seq_ms += j->drew;
            seq_texels += j->texels;
            seq_all_texels += j->all_texels;
            ++seq_drawn;
            if (j->drew > seq_worst_ms) {
                seq_worst_ms = j->drew;
                seq_worst_output = j->output;
                seq_worst_count = j->image.words[KSI_COUNT];
                seq_worst_w = (uint32_t)j->width;
                seq_worst_h = (uint32_t)j->height;
            }
        }
        j->state = JOB_FREE;
    }
    pthread_mutex_unlock(&job_lock);
}

/* image (hash `hash`) handed to the worker: 1 if it took it, or already has it */
static int queue_job(const KhdaysSequenceImage *image, uint32_t output, uint64_t hash)
{
    int taken = 0;
    pthread_mutex_lock(&job_lock);
    Job *j = NULL, *free_one = NULL;
    for (int i = 0; i < JOBS; ++i) {
        if (jobs[i].state != JOB_FREE && jobs[i].output == output) {
            j = &jobs[i];
        } else if (jobs[i].state == JOB_FREE && free_one == NULL) {
            free_one = &jobs[i];
        }
    }
    if (j != NULL && j->state != JOB_QUEUED) {
        taken = 1; /* drawing or done: the next frames see whether it is still the latest */
    } else if (j != NULL || free_one != NULL) {
        if (j == NULL) {
            j = free_one;
            j->ticket = job_tickets++; /* seq_fifo: a newer program for a queued job keeps its place */
            j->queued_at = seq_now();
        }
        const uint32_t count = image->words[KSI_COUNT];
        memcpy(j->image.words, image->words, (KSI_HEADER + count * KSI_QUAD_WORDS) * 4u);
        j->output = output;
        j->hash = hash;
        j->state = JOB_QUEUED;
        pthread_cond_signal(&job_go);
        taken = 1;
    }
    pthread_mutex_unlock(&job_lock);
    return taken;
}

static void draw_image(const KhdaysSequenceImage *image)
{
    const uint32_t count = image->words[KSI_COUNT], output = image->words[KSI_OUTPUT];
    if ((count == 0 && !image->words[KSI_CLEAR]) || count > KSI_MAX_QUADS || image->words[KSI_HELD]) {
        ++seq_skipped;
        return;
    }
    const int replacements = khdays_textures_replacements();
    const KhdaysTextureReplacement *r = (int)output < replacements ? khdays_textures_replacement((int)output) : NULL;
    if (r == NULL || r->rgba == NULL || khdays_textures_version((int)output) == 0) {
        ++seq_skipped;
        return; /* not a UI image the runtime lets change */
    }
    const uint32_t face_id = image->words[KSI_FACE], hd_face_id = image->words[KSI_HD_FACE];
    if (face_id == output || hd_face_id == output) {
        ++seq_skipped;
        return;
    }
    /* every picture the quads read: a refilled atlas or radar (the minimap's map) must draw it again */
    const uint32_t radar = image->words[KSI_RADAR_MASK];
    const uint32_t versions[5] = {version_of(face_id), version_of(hd_face_id),
                                  count != 0 ? version_of(image->words[KSI_ATLAS]) : 0u,
                                  radar != 0 ? version_of(radar - 1u) : 0u,
                                  radar != 0 ? version_of(image->words[KSI_RADAR_ICONS]) : 0u};
    const double hash_at = seq_now();
    const uint64_t hash = hash_of(versions, sizeof(versions),
                                  hash_of(image, (KSI_HEADER + count * KSI_QUAD_WORDS) * 4u, 1469598103934665603ull));
    seq_hash_ms += seq_now() - hash_at;
    uint32_t slot = 0;
    while (slot < drawn_count && drawn[slot].output != output) {
        ++slot;
    }
    if (slot < drawn_count && drawn[slot].hash == hash && drawn[slot].version == khdays_textures_version((int)output)) {
        ++seq_skipped;
        return; /* already there */
    }
    if (khdays_switch_settings()->seq_async && worker_start()) {
        if (!queue_job(image, output, hash)) {
            ++seq_skipped; /* every job busy: a later frame hands it over (the worker owns the drawing's state) */
        }
        return; /* publish_jobs shows it when drawn */
    }

    const double draw_at = seq_now();
    program = image->words;
    prepare(count);
    const int width = (int)image->words[KSI_WIDTH] < r->width ? (int)image->words[KSI_WIDTH] : r->width;
    const int height = (int)image->words[KSI_HEIGHT] < r->height ? (int)image->words[KSI_HEIGHT] : r->height;
    const uint32_t insert = word(KSI_TEXT_INSERT);
    const int faces = face_id != 0xffffffffu;
    if (faces) {
        khdays_textures_read_begin((int)face_id);
        if (hd_face_id != 0xffffffffu) {
            khdays_textures_read_begin((int)hd_face_id);
        }
    }
    rows.face = pic(face_id);
    rows.hd_face = pic(hd_face_id);
    rows.mask = pic(radar - 1u);
    rows.scale = number(KSI_SCALE);
    rows.out = khdays_textures_change_begin((int)output);
    rows.width = width;
    rows.height = height;
    rows.stride = r->width;
    rows.count = count;
    rows.insert = insert;
    rows.yield = 0;
    rows.part = 0;
    rows.half = 0;
    rows.radar = radar;
    if (khdays_switch_settings()->seq_split && helper_start()) {
        helper_run(); /* the odd rows there, the even ones here */
        draw_rows(0, 2);
        helper_wait();
    } else {
        draw_rows(0, 1);
    }
    khdays_textures_change_end((int)output);
    if (faces) {
        if (hd_face_id != 0xffffffffu) {
            khdays_textures_read_end((int)hd_face_id);
        }
        khdays_textures_read_end((int)face_id);
    }

    {
        const double drew = seq_now() - draw_at;
        seq_ms += drew;
        ++seq_drawn;
        if (drew > seq_worst_ms) {
            seq_worst_ms = drew;
            seq_worst_output = output;
            seq_worst_count = count;
            seq_worst_w = (uint32_t)width;
            seq_worst_h = (uint32_t)height;
        }
    }

    record_drawn(output, hash);
}

static void record_drawn(uint32_t output, uint64_t hash)
{
    uint32_t slot = 0;
    while (slot < drawn_count && drawn[slot].output != output) {
        ++slot;
    }
    if (slot == drawn_count && drawn_count < DRAWN_SLOTS) {
        ++drawn_count;
    }
    if (slot < drawn_count) {
        drawn[slot].output = output;
        drawn[slot].hash = hash;
        drawn[slot].version = khdays_textures_version((int)output);
    }
}

/* gfx_render.c's order of the package's 2D sequence images */
static void each_image(const KhdaysFramePackage *p, void (*fn)(const KhdaysSequenceImage *))
{
    fn(&p->sequence_image);
    fn(&p->enemy_image);
    for (int i = 0; i < 2; ++i) {
        fn(&p->information_images[i]);
    }
    for (int i = 0; i < 4; ++i) {
        fn(&p->minimap_images[i]);
    }
    for (int i = 0; i < 3; ++i) {
        fn(&p->notification_images[i]);
    }
    fn(&p->radar_image);
    fn(&p->mission_panel_image);
    fn(&p->obtained_image);
    fn(&p->command_image_image);
    fn(&p->reaction_command_image);
    for (int i = 0; i < 3; ++i) {
        fn(&p->party_images[i]);
    }
    for (int i = 0; i < 4; ++i) {
        fn(&p->portrait_images[i]);
    }
    for (int i = 0; i < 5; ++i) {
        fn(&p->label_images[i]);
    }
}

void khdays_sequence_nx_draw(const KhdaysFramePackage *p)
{
    const double at = seq_now();
    ++seq_frame_count;
    publish_jobs();
    khdays_ww_step("HUD pictures taken");
    each_image(p, draw_image);
    khdays_ww_step("HUD pictures asked");
    {
        const double frame = seq_now() - at;
        seq_frame_ms += frame;
        if (frame > seq_frame_worst) {
            seq_frame_worst = frame;
        }
    }
    if (++seq_frames == 300) {
        if (seq_all_texels != 0) {
            log_present("seq: partial redraws: %.1f%% of the redrawn pictures' texels drawn again%s",
                        100.0 * (double)seq_texels / (double)seq_all_texels,
                        khdays_seq_memo_off(&memo_set) ? " (turned off)" : "");
        }
        seq_texels = seq_all_texels = 0;
        log_present("seq: the HUD's own pictures: %u of the calls drew again (%u skipped), the whole pass "
                    "%.2f ms each frame (its worst %.2f), the drawing %.2f ms each one drew (its worst "
                    "%.2f: output %u, %ux%u, %u quads), the hashes %.3f ms each frame",
                    seq_drawn, seq_skipped, seq_frame_ms / 0.3, seq_frame_worst * 1000.0,
                    seq_drawn != 0 ? seq_ms * 1000.0 / (double)seq_drawn : 0.0, seq_worst_ms * 1000.0,
                    seq_worst_output, seq_worst_w, seq_worst_h, seq_worst_count, seq_hash_ms / 0.3);
        if (seq3d_drawn != 0) {
            log_present("seq: the 3D sequences (seq_3d): %u drawn on the CPU, %.2f ms each (its worst %.2f)",
                        seq3d_drawn, seq3d_ms * 1000.0 / (double)seq3d_drawn, seq3d_worst * 1000.0);
            seq3d_drawn = 0;
            seq3d_ms = seq3d_worst = 0.0;
        }
        seq_frames = 0;
        seq_drawn = seq_skipped = 0;
        seq_ms = seq_hash_ms = seq_frame_ms = seq_frame_worst = seq_worst_ms = 0.0;
        seq_worst_output = seq_worst_count = seq_worst_w = seq_worst_h = 0;
    }
}

/* seq_gpu: kh2_sequence.hlsl itself on the GPU (host/render/kh2_sequence_gpu.c's pass), straight into the HD
 * buffer's places of the output pictures. Their CPU texels are left as they were: the CPU cache above forgets
 * an output the GPU drew, and a place refilled from the CPU texels (khdays_hd_nx_fills) is drawn again. */
#define GPU_SLOTS 32u
#define IMAGE_BYTES ((uint32_t)((sizeof(KhdaysSequenceImage) + 255u) & ~(size_t)255u))
#define CMD_BYTES 0x8000u

static struct {
    int state; /* 0 not made, 1 ready, -1 given up */
    DkDevice device;
    DkQueue queue;
    DkCmdBuf cmdbuf;
    DkMemBlock code, words, cmd;
    DkShader shader;
    uint32_t n; /* this frame's dispatches */
    uint32_t w[GPU_SLOTS], h[GPU_SLOTS];
} gq;

static struct {
    uint32_t output, fills;
    uint64_t hash;
} gdrawn[DRAWN_SLOTS];
static uint32_t gdrawn_count;
static unsigned gpu_frames, gpu_drawn, gpu_cpu;
static double gpu_ms, gpu_worst;

static int gpu_open(void)
{
    DkQueueMaker queue;
    DkCmdBufMaker cmdbuf;
    uint32_t code_at = 0;
    if (gq.state != 0) {
        return gq.state > 0;
    }
    gq.state = -1;
    gq.device = khdays_present_device();
    if (gq.device == NULL) {
        return 0;
    }
    const uint32_t *header = (const uint32_t *)kh2_sequence_comp_dksh;
    const uint32_t scratch = ((const uint32_t *)(kh2_sequence_comp_dksh + header[4]))[5];
    dkQueueMakerDefaults(&queue, gq.device);
    queue.flags = DkQueueFlags_Compute | DkQueueFlags_MediumPrio;
    queue.perWarpScratchMemorySize =
        (scratch + DK_PER_WARP_SCRATCH_MEM_ALIGNMENT - 1u) & ~(uint32_t)(DK_PER_WARP_SCRATCH_MEM_ALIGNMENT - 1u);
    gq.queue = dkQueueCreate(&queue);
    dkCmdBufMakerDefaults(&cmdbuf, gq.device);
    gq.cmdbuf = dkCmdBufCreate(&cmdbuf);
    gq.code = khdays_nx_make_block(gq.device, kh2_sequence_comp_dksh_size + DK_SHADER_CODE_ALIGNMENT,
                                   DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code);
    gq.words = khdays_nx_make_block(gq.device, GPU_SLOTS * IMAGE_BYTES,
                                    DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    gq.cmd = khdays_nx_make_block(gq.device, CMD_BYTES, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    if (gq.queue == NULL || gq.cmdbuf == NULL || gq.code == NULL || gq.words == NULL || gq.cmd == NULL ||
        !khdays_nx_load_shader(gq.code, kh2_sequence_comp_dksh, kh2_sequence_comp_dksh_size, &gq.shader,
                               &code_at)) {
        log_present("seq: the GPU pass could not be made: the CPU draws the HUD");
        return 0;
    }
    gq.state = 1;
    log_present("seq: the HUD's pictures drawn by the GPU (seq_gpu, kh2_sequence.comp, %u bytes of code, "
                "%u bytes of scratch a warp)", kh2_sequence_comp_dksh_size, scratch);
    return 1;
}

static int held(uint32_t id)
{
    return id == 0xffffffffu || khdays_hd_nx_holds(id, 1, 1);
}

/* 1: drawn on the GPU (or nothing to draw); 0: the CPU's to draw */
static int gpu_image(const KhdaysSequenceImage *image)
{
    const uint32_t count = image->words[KSI_COUNT], output = image->words[KSI_OUTPUT];
    if ((count == 0 && !image->words[KSI_CLEAR]) || count > KSI_MAX_QUADS || image->words[KSI_HELD]) {
        return 1;
    }
    const int replacements = khdays_textures_replacements();
    const KhdaysTextureReplacement *r = (int)output < replacements ? khdays_textures_replacement((int)output) : NULL;
    if (r == NULL || r->rgba == NULL || khdays_textures_version((int)output) == 0) {
        return 1;
    }
    const uint32_t face_id = image->words[KSI_FACE], hd_face_id = image->words[KSI_HD_FACE];
    if (face_id == output || hd_face_id == output) {
        return 1;
    }
    const uint32_t width = image->words[KSI_WIDTH], height = image->words[KSI_HEIGHT];
    const uint32_t radar = image->words[KSI_RADAR_MASK];
    /* the shader's rows are `width` texels apart, as the picture's; what it reads must be on the GPU too */
    if (width != (uint32_t)r->width || height > (uint32_t)r->height || !khdays_hd_nx_holds(output, width, height) ||
        !held(face_id) || !held(hd_face_id) || ((count != 0) && !held(image->words[KSI_ATLAS])) ||
        (radar != 0 && (!held(radar - 1u) || !held(image->words[KSI_RADAR_ICONS])))) {
        return 0;
    }
    const uint32_t bytes = (KSI_HEADER + count * KSI_QUAD_WORDS) * 4u;
    const uint32_t versions[5] = {version_of(face_id), version_of(hd_face_id),
                                  count != 0 ? version_of(image->words[KSI_ATLAS]) : 0u,
                                  radar != 0 ? version_of(radar - 1u) : 0u,
                                  radar != 0 ? version_of(image->words[KSI_RADAR_ICONS]) : 0u};
    const uint64_t hash = hash_of(versions, sizeof(versions), hash_of(image, bytes, 1469598103934665603ull));
    const uint32_t fills = khdays_hd_nx_fills(output);
    uint32_t slot = 0;
    while (slot < gdrawn_count && gdrawn[slot].output != output) {
        ++slot;
    }
    if (slot < gdrawn_count && gdrawn[slot].hash == hash && gdrawn[slot].fills == fills) {
        return 1; /* already there */
    }
    if (gq.n == GPU_SLOTS) {
        return 0;
    }
    memcpy((uint8_t *)dkMemBlockGetCpuAddr(gq.words) + gq.n * IMAGE_BYTES, image, bytes);
    gq.w[gq.n] = width;
    gq.h[gq.n] = height;
    ++gq.n;
    if (slot == gdrawn_count && gdrawn_count < DRAWN_SLOTS) {
        ++gdrawn_count;
    }
    if (slot < gdrawn_count) {
        gdrawn[slot].output = output;
        gdrawn[slot].hash = hash;
        gdrawn[slot].fills = fills;
    }
    for (uint32_t k = 0; k < drawn_count; ++k) {
        if (drawn[k].output == output) {
            drawn[k].version = 0xffffffffu; /* the CPU texels are not what the GPU drew: drawn again there */
        }
    }
    return 1;
}

static void gpu_or_cpu(const KhdaysSequenceImage *image)
{
    if (!gpu_image(image)) {
        ++gpu_cpu;
        draw_image(image);
    }
}

/* seqcheck: a GPU-drawn picture drawn again by the CPU into scratch and compared with the GPU's copy, a few
 * times a boot. A texel whose GPU copy equals the picture's undrawn texel says the GPU's drawing was lost
 * or overwritten; any other difference, that the shader drew something else. */
static unsigned check_logs;

/* seqcheck: an input picture's CPU texels against the HD buffer's copy the shader reads */
static void check_input(const char *what, uint32_t id)
{
    if (id == 0xffffffffu) {
        return;
    }
    const int replacements = khdays_textures_replacements();
    const KhdaysTextureReplacement *r = (int)id < replacements ? khdays_textures_replacement((int)id) : NULL;
    const uint32_t *table = (const uint32_t *)dkMemBlockGetCpuAddr(khdays_hd_nx_block());
    const uint32_t first = khdays_hd_nx_first(id);
    int drawn = 0;
    for (uint32_t i = 0; i < gdrawn_count; ++i) {
        drawn |= gdrawn[i].output == id;
    }
    if (r == NULL || r->rgba == NULL || first == 0) {
        log_present("seqcheck:   %s %u: cpu %s, gpu %s%s", what, id, r && r->rgba ? "has it" : "none",
                    first ? "has it" : "none", drawn ? " (a GPU-drawn picture)" : "");
        return;
    }
    const uint32_t w = table[id * 4u + 1u], h = table[id * 4u + 2u];
    if (w != (uint32_t)r->width || h != (uint32_t)r->height) {
        log_present("seqcheck:   %s %u: cpu %dx%d, gpu %ux%u%s", what, id, r->width, r->height, w, h,
                    drawn ? " (a GPU-drawn picture)" : "");
        return;
    }
    const int fp = first >> 28 != 0; /* hd_rgb16: a packed picture's entry holds slots (the format in 28-29) */
    const uint32_t *gpu = table + ((first & 268435455u) >> (fp ? 1 : 0)), *cpu = (const uint32_t *)r->rgba;
    uint32_t differ = 0, at = 0, at_cpu = 0, at_gpu = 0;
    for (uint32_t i = 0; i < w * h; ++i) {
        /* hd_rgb16: a packed copy is compared in 565 space (khdays_hd_nx_565's dither included) */
        const uint32_t g = fp ? (gpu[i >> 1] >> ((i & 1u) * 16u)) & 65535u : gpu[i];
        const uint32_t c = fp ? khdays_hd_nx_565(cpu[i], i % w, i / w) : cpu[i];
        if (g != c && differ++ == 0) {
            at = i;
            at_cpu = c;
            at_gpu = g;
        }
    }
    log_present("seqcheck:   %s %u (%ux%u, version %u): %u texels differ%s", what, id, w, h,
                khdays_textures_version((int)id), differ, drawn ? " (a GPU-drawn picture)" : "");
    if (differ) {
        log_present("seqcheck:     first at %u,%u: cpu %08x gpu %08x", at % w, at / w, at_cpu, at_gpu);
    }
}

static void check_image(const KhdaysSequenceImage *image)
{
    const uint32_t count = image->words[KSI_COUNT], output = image->words[KSI_OUTPUT];
    if ((count == 0 && !image->words[KSI_CLEAR]) || count > KSI_MAX_QUADS || image->words[KSI_HELD]) {
        return;
    }
    const int replacements = khdays_textures_replacements();
    const KhdaysTextureReplacement *r = (int)output < replacements ? khdays_textures_replacement((int)output) : NULL;
    if (r == NULL || r->rgba == NULL || khdays_textures_version((int)output) == 0) {
        return;
    }
    const uint32_t face_id = image->words[KSI_FACE], hd_face_id = image->words[KSI_HD_FACE];
    const uint32_t width = image->words[KSI_WIDTH], height = image->words[KSI_HEIGHT];
    uint32_t slot = 0;
    while (slot < gdrawn_count && gdrawn[slot].output != output) {
        ++slot;
    }
    const uint32_t first = khdays_hd_nx_first(output);
    if (slot == gdrawn_count || first == 0 || face_id == output || hd_face_id == output || width != (uint32_t)r->width ||
        height > (uint32_t)r->height || khdays_hd_nx_block() == NULL) {
        return;
    }
    uint32_t *mine = (uint32_t *)malloc((size_t)width * height * 4u);
    if (mine == NULL) {
        return;
    }
    const uint32_t *gpu = (const uint32_t *)dkMemBlockGetCpuAddr(khdays_hd_nx_block()) + first;
    const uint32_t *raw = (const uint32_t *)r->rgba;
    program = image->words;
    prepare(count);
    if (face_id != 0xffffffffu) {
        khdays_textures_read_begin((int)face_id);
    }
    if (hd_face_id != 0xffffffffu) {
        khdays_textures_read_begin((int)hd_face_id);
    }
    rows.face = pic(face_id);
    rows.hd_face = pic(hd_face_id);
    rows.mask = pic(image->words[KSI_RADAR_MASK] - 1u);
    rows.scale = number(KSI_SCALE);
    rows.out = mine;
    rows.width = (int)width;
    rows.height = (int)height;
    rows.stride = (int)width;
    rows.count = count;
    rows.insert = image->words[KSI_TEXT_INSERT];
    rows.yield = 0;
    rows.part = 0;
    rows.half = 0;
    rows.radar = image->words[KSI_RADAR_MASK];
    draw_rows(0, 1);
    if (hd_face_id != 0xffffffffu) {
        khdays_textures_read_end((int)hd_face_id);
    }
    if (face_id != 0xffffffffu) {
        khdays_textures_read_end((int)face_id);
    }
    uint32_t differ = 0, lost = 0, fx = 0, fy = 0, fc = 0, fg = 0, fr = 0;
    for (uint32_t y = 0; y < height; ++y) {
        for (uint32_t x = 0; x < width; ++x) {
            const uint32_t c = mine[y * width + x], g = gpu[y * width + x];
            int far = 0;
            for (int k = 0; k < 32; k += 8) {
                const int d = (int)((c >> k) & 255u) - (int)((g >> k) & 255u);
                far |= d > 2 || d < -2;
            }
            if (far) {
                if (differ == 0) {
                    fx = x, fy = y, fc = c, fg = g, fr = raw[y * width + x];
                }
                ++differ;
                lost += g == raw[y * width + x];
            }
        }
    }
    if (differ != 0 && check_logs < 8u) {
        /* both drawings and the program, for a look on a computer */
        static const char *const names[3] = {"cpu", "gpu", "words"};
        const void *const data[3] = {mine, gpu, image->words};
        const size_t sizes[3] = {(size_t)width * height * 4u, (size_t)width * height * 4u,
                                 (size_t)(KSI_HEADER + count * KSI_QUAD_WORDS) * 4u};
        for (int k = 0; k < 3; ++k) {
            char path[96];
            snprintf(path, sizeof(path), "sdmc:/switch/khdays/logs/seqcheck-%u-%ux%u-%s.bin", output, width, height,
                     names[k]);
            FILE *f = fopen(path, "wb");
            if (f != NULL) {
                fwrite(data[k], 1, sizes[k], f);
                fclose(f);
            }
        }
    }
    free(mine);
    log_present("seqcheck: output %u (%ux%u, %u quads, face %d/%d, atlas %u, radar %u): %u of %u texels differ "
                "(%u of them the undrawn texel)%s",
                output, width, height, count, (int)face_id, (int)hd_face_id, image->words[KSI_ATLAS],
                image->words[KSI_RADAR_MASK], differ, width * height, lost, differ ? ";" : "");
    if (differ) {
        log_present("seqcheck:   first at %u,%u: cpu %08x gpu %08x undrawn %08x", fx, fy, fc, fg, fr);
        check_input("atlas", image->words[KSI_ATLAS]);
        check_input("face", face_id);
        check_input("hd face", hd_face_id);
        if (image->words[KSI_RADAR_MASK] != 0) {
            check_input("radar mask", image->words[KSI_RADAR_MASK] - 1u);
            check_input("radar icons", image->words[KSI_RADAR_ICONS]);
        }
    }
}

const uint32_t *khdays_sequence_nx_3d(const KhdaysSequenceImage *image, uint32_t program, int *width, int *height,
                                      int box[4])
{
    const uint32_t count = image->words[KSI_COUNT];
    if (program >= KSI_3D_PROGRAMS || count == 0 || count > KSI_MAX_QUADS || !khdays_switch_settings()->seq_3d ||
        !khdays_switch_settings()->seq_async || !worker_start()) {
        return NULL;
    }
    const uint32_t atlas = version_of(image->words[KSI_ATLAS]);
    const uint64_t hash = hash_of(&atlas, sizeof(atlas),
                                  hash_of(image, (KSI_HEADER + count * KSI_QUAD_WORDS) * 4u, 1469598103934665603ull));
    if (seq3d[program].pixels == NULL || seq3d[program].hash != hash) {
        queue_job(image, SEQ3D_TAG | program, hash); /* busy: tried again next frame */
    }
    if (seq3d[program].pixels == NULL || seq3d[program].width <= 0) {
        return NULL; /* not drawn yet: raster3d draws its quads */
    }
    *width = seq3d[program].width;
    *height = seq3d[program].height;
    memcpy(box, seq3d[program].box, sizeof(seq3d[program].box));
    return seq3d[program].pixels;
}

int khdays_sequence_nx_gpu_on(void)
{
    return khdays_switch_settings()->seq_gpu && gq.state >= 0;
}

void khdays_sequence_nx_gpu(const KhdaysFramePackage *p)
{
    const double at = seq_now();
    const DkBufExtents hd = khdays_hd_nx_buffer();
    if (!gpu_open() || hd.size == 0) {
        khdays_sequence_nx_draw(p);
        return;
    }
    gq.n = 0;
    each_image(p, gpu_or_cpu);
    if (gq.n != 0) {
        const DkGpuAddr words = dkMemBlockGetGpuAddr(gq.words);
        dkCmdBufClear(gq.cmdbuf);
        dkCmdBufAddMemory(gq.cmdbuf, gq.cmd, 0, CMD_BYTES);
        /* the CPU's words and texels: the readonly words come through the texture cache, which kept the last
         * frame's (the HUD's speckles) when only L2 was invalidated -- as every pass here starts */
        dkCmdBufBarrier(gq.cmdbuf, DkBarrier_None,
                        DkInvalidateFlags_Shader | DkInvalidateFlags_Descriptors | DkInvalidateFlags_Image |
                            DkInvalidateFlags_L2Cache);
        const DkShader *shaders[1] = {&gq.shader};
        dkCmdBufBindShaders(gq.cmdbuf, DkStageFlag_Compute, shaders, 1);
        for (uint32_t k = 0; k < gq.n; ++k) {
            const DkBufExtents buffers[2] = {{words + k * IMAGE_BYTES, IMAGE_BYTES}, hd};
            dkCmdBufBindStorageBuffers(gq.cmdbuf, DkStage_Compute, 0, buffers, 2);
            if (k != 0) {
                /* in order, as the CPU's: a later picture (a portrait's face) may read an earlier one's texels,
                 * which the global-data cache (Shader) and the texture cache (Image) could hold stale */
                dkCmdBufBarrier(gq.cmdbuf, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Shader);
            }
            dkCmdBufDispatchCompute(gq.cmdbuf, (gq.w[k] + 7u) >> 3, (gq.h[k] + 7u) >> 3, 1);
        }
        dkCmdBufBarrier(gq.cmdbuf, DkBarrier_Full, DkInvalidateFlags_L2Cache);
        khdays_overlap_guard_all(); /* gpu_overlap: the last picture may read the HD places drawn here */
        dkQueueSubmitCommands(gq.queue, dkCmdBufFinishList(gq.cmdbuf));
        dkQueueWaitIdle(gq.queue); /* the 2D's and the 3D's queues read the pictures next */
        gpu_drawn += gq.n;
    }
    {
        const double took = seq_now() - at;
        gpu_ms += took;
        gpu_worst = took > gpu_worst ? took : gpu_worst;
    }
    if (gpu_frames == 150 && check_logs < 8u) {
        ++check_logs;
        each_image(p, check_image);
    }
    if (++gpu_frames == 300) {
        log_present("seq: the GPU drew %u pictures in 300 frames, %u left to the CPU; the pass %.2f ms each frame "
                    "(its worst %.2f)", gpu_drawn, gpu_cpu, gpu_ms / 0.3, gpu_worst * 1000.0);
        gpu_frames = gpu_drawn = gpu_cpu = 0;
        gpu_ms = gpu_worst = 0.0;
    }
}
