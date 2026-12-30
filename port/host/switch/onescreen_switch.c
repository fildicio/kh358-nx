/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The one-screen picture on the Switch (host/render/onescreen.c's and gpu_present.c's stage, run on
 * the CPU): for each frame package the window thread composes both screens from the package's own
 * records (gfx/compose_cpu.c -- the same code the PC's GPU runs as compose2d), rasterizes engine
 * A's 3D in software at the widened columns (gpu/gpu3d.c, the reference rasterizer), and runs the
 * one-screen pass's own steps (gfx/onescreen.h's KO_STEPS, the same C the PC's onescreen.hlsl
 * includes) into the single picture present_deko3d.cpp draws. Nothing of the game's thread runs
 * through it: the package is plain data, as the PC's is.
 *
 * The stages and their constants are the PC's at 1x (N=1, the DS's own resolution, the display's
 * scale-up the GPU's): the two sources composed with KDF_SPLIT | KDF_FINE (kd_split: K in bits
 * 0-23, 1 + F x 254 in bits 24-31), the 3D at the list's widened columns with its middle 256 the
 * compose reads, the pass per texel of `columns` x 192, the picture in 0x00RRGGBB rows. What the
 * CPU route keeps out, marked where it shows: the 3D's over-2D polygons (rare, the game over's
 * orb) drawn as the rest of the 3D, and the screen-blend capture frames drawn from their records
 * as any other frame.
 *
 * One thread only, the window's (window_switch.c); the game's thread may be running the reference
 * 2D beside it, the one thing each keeps to its own memory. The frame's cost is told to the SD
 * with the window's own line, for the pacing pass that follows. */
#include "../render/onescreen.h"
#include "wait_watch.h"
#include "bands.h"
#include "whole_same.h"
#include "present_deko3d.h"
#include "compose2d_deko3d.h"
#include "onescreen_deko3d.h"
#include "hd_deko3d.h"
#include "overlap_switch.h"
#include "sequence_switch.h"
#include "raster3d_deko3d.h"
#include "skin_deko3d.h"
#include "gpu3d_trim.h"
#include "switch_sys.h"
#include "bench_switch.h"
#include "slow_watch.h"

#include "../../gfx/describe.h"
#include "../../gfx/frame.h"
#include "../../gfx/onescreen.h"
#include "../../gfx/character_shadow.h"
#include "../../gfx/g3d_interp.h"
#include "../../gpu/gpu3d.h"
#include "../../runtime/display/frame_package.h"
#include "../../runtime/mods/textures.h"
#include "../../runtime/mods/textures.h"
#include "../../ui/elements.h"

#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

void log_present(const char *format, ...);

/* The pass's own C is plain of anything but `uint`, `int` and `float` (docs/RENDERING.md). */
typedef uint32_t uint;

#define W 256
#define H 192
#define MAX_COLUMNS 768 /* gpu2d.h KHDAYS_GPU2D_MAX_COLUMNS */

/* The software 3D's target: one for the window thread, reopened if the picture widens. Its output
 * (6-bit channels in bits 0-5/8-13/16-21, alpha in 24-28) is what the pass reads at the texel. The
 * compose reads no 3D of this: the package carries the reference's own 256-wide layer3d. */
static KhdaysGpu3d *gpu3d;
static int gpu3d_columns = -1;
/* CUT3D (gpu3d_trim): the kept picture (its image, slot and fences) re-presented on the frames the
 * picture pass is skipped -- present60's re-present contract (present_deko3d.cpp) */
extern int khdays_switch_gpu3d_trim_on(void); /* compose2d_deko3d.c: the lever's way this frame */
#include "tt_test.h"
extern int khdays_switch_ab_turn(void);       /* compose2d_deko3d.c: lever_turn's bit 0 (the flip) */
static KhdaysOneScreenNxPicture trim_made;
static int trim_made_ok;

static uint32_t raster3d[MAX_COLUMNS * H];

/* The two sources (kd_split's form) and the picture (0x00RRGGBB). */
static uint32_t split[2][W * H];
static uint32_t picture[MAX_COLUMNS * H];
static uint32_t desc_copy[2][KHDAYS_DESC_WORDS];

/* The situation's composition and the draw it hands the pass; the storage is onescreen.c's own
 * (valid until the next prepare). */
static KhdaysComposition composition;
static KhdaysOneScreenDraw draw;
static int one_made; /* a picture has been made: the others keep it (makes_picture) */

/* The package's own memory, as the compose reads it: each 16 KB page of each area a pointer into
 * the package's copy, the palette and the four banks likewise, the elements' records and their
 * image store shared (ui/elements.h: the game's thread fills, this reads). */
static KhdaysVramPages pages;
static KhdaysGfxMemory memory[2];

static void package_pages(const KhdaysFramePackage *p)
{
    static const struct {
        int area, first, count;
    } areas[] = {
        {KHDAYS_AREA_ABG, KHDAYS_2D_ABG, 32},      {KHDAYS_AREA_AOBJ, KHDAYS_2D_AOBJ, 16},
        {KHDAYS_AREA_BBG, KHDAYS_2D_BBG, 8},       {KHDAYS_AREA_BOBJ, KHDAYS_2D_BOBJ, 8},
        {KHDAYS_AREA_ABGEXT, KHDAYS_2D_ABGEXT, 2}, {KHDAYS_AREA_AOBJEXT, KHDAYS_2D_AOBJEXT, 1},
        {KHDAYS_AREA_BBGEXT, KHDAYS_2D_BBGEXT, 2}, {KHDAYS_AREA_BOBJEXT, KHDAYS_2D_BOBJEXT, 1},
    };
    memset(&pages, 0, sizeof(pages));
    for (size_t i = 0; i < sizeof(areas) / sizeof(areas[0]); ++i) {
        for (int n = 0; n < areas[i].count; ++n) {
            pages.page[areas[i].area][n] =
                (uint8_t *)p->mem2d + (size_t)(areas[i].first + n) * KHDAYS_FRAME_VRAM_PAGE;
        }
    }
    for (int n = 0; n < 32; ++n) { /* the 3D texture image slots, 512 KB */
        pages.page[KHDAYS_AREA_TEX][n] = (uint8_t *)p->tex + (size_t)n * KHDAYS_FRAME_VRAM_PAGE;
    }
    for (int n = 0; n < 6; ++n) { /* the palette slots, 96 KB */
        pages.page[KHDAYS_AREA_TEXPAL][n] = (uint8_t *)p->texpal + (size_t)n * KHDAYS_FRAME_VRAM_PAGE;
    }
    for (int e = 0; e < 2; ++e) {
        memory[e].vram = &pages;
        memory[e].palette = p->palette2d;
        memory[e].layer3d = e == 0 ? p->layer3d : NULL; /* the reference's own 256-wide 3D */
        memory[e].elements = p->elements[e].records;
        memory[e].element_texels = khdays_ui_texels;
        memory[e].left_out_cells = p->left_out_cells[e];
        memory[e].left_out_obj = p->left_out_obj[e];
    }
    for (int bank = 0; bank < 4; ++bank) { /* a VRAM display: the four banks, 32 KB each */
        memory[0].bank[bank] = (uint8_t *)p->mem2d +
                               (size_t)KHDAYS_2D_VRAM * KHDAYS_FRAME_VRAM_PAGE +
                               (size_t)bank * 0x8000u;
    }
}

/* The pass's shapes and keys, as the PC's shader reads them from its buffers. */
static const uint32_t *pass_shapes;
static const uint32_t *pass_keys;

static float as_float(uint u)
{
    float f;
    memcpy(&f, &u, sizeof(f));
    return f;
}

/* A source screen's texel at (x, y) DS dots: the nearest of the pass's own (N=1). `split` holds
 * the engines' compositions; the screens' are the engines the frame put on them (`split_upper`). */
static int split_upper;

static uint source(int lower, float x, float y)
{
    const int tx = x < 0.0f ? 0 : x > (float)(W - 1) ? W - 1 : (int)x;
    const int ty = y < 0.0f ? 0 : y > (float)(H - 1) ? H - 1 : (int)y;
    return split[lower != 0 ? split_upper ^ 1 : split_upper][ty * W + tx];
}

/* An independent image's texel (KOF_IMAGE): the port's image store, the replacement its id names. */
static uint image_at(uint image, float x, float y)
{
    const KhdaysTextureReplacement *const r = khdays_textures_replacement((int)image);
    if (r == NULL || r->rgba == NULL || x < 0.0f || y < 0.0f || x >= (float)r->width || y >= (float)r->height) {
        return 0u;
    }
    return r->rgba[(uint)y * (uint)r->width + (uint)x];
}

/* ko_pixel_fast's ground (gfx/onescreen.h): the same reads pass_rows gives ko_pixel before its call, here
 * for the walk to make on demand. Defined below `job`, the picture they read. */
static uint ko_x3d(uint at_x, uint at_y);
static uint ko_backdrop(uint at_x, uint at_y);

#define KO_STEPS
#define KO_FN static inline
#define KO_SHAPE(i, w) pass_shapes[(i) * KO_WORDS + (w)]
#define KO_KEY(i) pass_keys[(i)]
#define KO_ASFLOAT(u) as_float((u))
#define KO_FLOOR(f) floorf(f)
#define KO_ABS(i) ((i) < 0 ? -(i) : (i))
#define KO_SOURCE(lower, x, y) source((lower), (x), (y))
#define KO_IMAGE(image, x, y) image_at((image), (x), (y))
#define KO_X3D(at_x, at_y) ko_x3d((at_x), (at_y))
#define KO_BACKDROP(at_x, at_y) ko_backdrop((at_x), (at_y))
#include "../../gfx/onescreen.h"

/* The frame colour beside the picture, what the frame screen shows where nothing is drawn: its 3D's clear
 * colour when its BG0 is the 3D, shown and cleared opaque (a camera cut's frame with no 3D yet showed black
 * in the 4:3 and the backdrop's raw colour, blue, beside it), else its backdrop. BGR555 widened to 8-bit
 * channels as kd_fine does, with the screen's brightness effect (BLDY) when that layer is its first target,
 * as the DS fades it (a scene fading to black that way, Twilight Town's Vexen). */
static uint32_t frame_colour(const uint32_t *desc, const uint8_t *io3d)
{
    const uint32_t clear = (uint32_t)io3d[0x50] | (uint32_t)io3d[0x51] << 8 | (uint32_t)io3d[0x52] << 16;
    const int on3d = (desc[KD_FLAGS] & KDF_BG0_IS_3D) && (desc[KD_FLAGS] & (1u << KDF_BG_ON_SHIFT)) &&
                     ((clear >> 16) & 31u) != 0u;
    const uint32_t bd = (on3d ? clear : desc[KD_BACKDROP]) & 0x7fffu;
    const uint32_t target = on3d ? 1u : 1u << 5;
    const uint32_t r = bd & 31u, g = (bd >> 5) & 31u, b = (bd >> 10) & 31u;
    const uint32_t effect = (desc[KD_BLEND] >> 16) & 3u;
    const uint32_t c = ((r << 3) | (r >> 2)) | (((g << 3) | (g >> 2)) << 8) | (((b << 3) | (b >> 2)) << 16);
    if ((desc[KD_BLEND] & target) == 0u || (effect != 2u && effect != 3u)) {
        return c;
    }
    return ko_bright(c, (effect == 2u ? 1u : 2u) << 14 | ((desc[KD_COEF] >> 16) & 31u));
}

/* The 3D at the texel, as the pass takes it: 8-bit channels, bit 24 it shows there, bit 25 drawn
 * over all the 2D (KHDAYS_G3D_OVER_2D -- not tracked by the software rasterizer, the CPU route's
 * one gap), its alpha in bits 26-30. */
static uint x3d_at(int has3d, const uint32_t *raster, int columns, int x, int y)
{
    uint c, r, g, b;
    if (has3d == 0) {
        return 0u;
    }
    c = raster[y * columns + x];
    if (((c >> 24) & 31u) == 0u) {
        return 0u;
    }
    r = c & 63u;
    g = (c >> 8) & 63u;
    b = (c >> 16) & 63u;
    return ((r << 2) | (r >> 4)) | (((g << 2) | (g >> 4)) << 8) | (((b << 2) | (b >> 4)) << 16) | 0x1000000u |
           (((c >> 24) & 31u) << 26);
}

/* --- What is behind everything at the texel (onescreen.hlsl's backdrop_at) ------------------- */

typedef struct {
    float r, g, b, a;
} Float4;

static float sat(float v)
{
    return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
}

static float sat8(float v)
{
    return v < 0.0f ? 0.0f : v > 255.0f ? 255.0f : v;
}

static Float4 image_texel(const uint8_t *image, int w, int x, int y)
{
    const uint32_t word = *(const uint32_t *)(const void *)(image + ((size_t)y * w + x) * 4);
    Float4 c;
    c.r = (float)(word & 255u);
    c.g = (float)((word >> 8) & 255u);
    c.b = (float)((word >> 16) & 255u);
    c.a = (float)((word >> 24) & 255u);
    return c;
}

/* The picture at (ix, iy) of its texels (their middles at .5), filtered between the four nearest
 * within (lo_x, lo_y)-(hi_x, hi_y): as the shader's backdrop_texel. */
static Float4 backdrop_texel(const KhdaysOneScreenDraw *one, float ix, float iy, int lo_x, int lo_y, int hi_x,
                             int hi_y)
{
    const int x0 = (int)floorf(ix - 0.5f), y0 = (int)floorf(iy - 0.5f);
    const float fx = ix - 0.5f - (float)x0, fy = iy - 0.5f - (float)y0;
    const int ax = x0 < lo_x ? lo_x : x0 > hi_x ? hi_x : x0;
    const int bx = x0 + 1 < lo_x ? lo_x : x0 + 1 > hi_x ? hi_x : x0 + 1;
    const int ay = y0 < lo_y ? lo_y : y0 > hi_y ? hi_y : y0;
    const int by = y0 + 1 < lo_y ? lo_y : y0 + 1 > hi_y ? hi_y : y0 + 1;
    const Float4 c00 = image_texel(one->backdrop, one->backdrop_w, ax, ay);
    const Float4 c10 = image_texel(one->backdrop, one->backdrop_w, bx, ay);
    const Float4 c01 = image_texel(one->backdrop, one->backdrop_w, ax, by);
    const Float4 c11 = image_texel(one->backdrop, one->backdrop_w, bx, by);
    Float4 out;
    out.r = (c00.r * (1.0f - fx) + c10.r * fx) * (1.0f - fy) + (c01.r * (1.0f - fx) + c11.r * fx) * fy;
    out.g = (c00.g * (1.0f - fx) + c10.g * fx) * (1.0f - fy) + (c01.g * (1.0f - fx) + c11.g * fx) * fy;
    out.b = (c00.b * (1.0f - fx) + c10.b * fx) * (1.0f - fy) + (c01.b * (1.0f - fx) + c11.b * fx) * fy;
    out.a = (c00.a * (1.0f - fx) + c10.a * fx) * (1.0f - fy) + (c01.a * (1.0f - fx) + c11.a * fx) * fy;
    return out;
}

/* An animated picture at (px, py) of its texels: its ground, then each piece over it whose
 * rectangle holds the point, its atlas texels times its corners' colours blended across it
 * (KhdaysPiece: rect, texels, four corners of four floats, the blend). */
static Float4 animated_at(const KhdaysOneScreenDraw *one, float px, float py)
{
    Float4 c;
    c.r = (float)(one->ground & 255u) / 255.0f;
    c.g = (float)((one->ground >> 8) & 255u) / 255.0f;
    c.b = (float)((one->ground >> 16) & 255u) / 255.0f;
    c.a = 1.0f;
    for (int i = 0; i < one->piece_count; ++i) {
        const KhdaysPiece *const piece = (const KhdaysPiece *)one->pieces + i;
        float fx, fy;
        Float4 s, k;
        if (px < piece->rect[0] || py < piece->rect[1] || px >= piece->rect[2] || py >= piece->rect[3]) {
            continue;
        }
        fx = (px - piece->rect[0]) / (piece->rect[2] - piece->rect[0]);
        fy = (py - piece->rect[1]) / (piece->rect[3] - piece->rect[1]);
        {
            /* the piece's atlas rectangle, whichever way round its texels run */
            const float u0 = piece->texels[0] < piece->texels[0] + piece->texels[2]
                                 ? piece->texels[0]
                                 : piece->texels[0] + piece->texels[2];
            const float u1 = piece->texels[0] < piece->texels[0] + piece->texels[2]
                                 ? piece->texels[0] + piece->texels[2]
                                 : piece->texels[0];
            const float v0 = piece->texels[1] < piece->texels[1] + piece->texels[3]
                                 ? piece->texels[1]
                                 : piece->texels[1] + piece->texels[3];
            const float v1 = piece->texels[1] < piece->texels[1] + piece->texels[3]
                                 ? piece->texels[1] + piece->texels[3]
                                 : piece->texels[1];
            s = backdrop_texel(one, piece->texels[0] + fx * piece->texels[2],
                               piece->texels[1] + fy * piece->texels[3], (int)u0, (int)v0, (int)u1 - 1,
                               (int)v1 - 1);
        }
        {
            float *const corner = (float *)&k;
            for (int n = 0; n < 4; ++n) {
                const float top = piece->corners[n] * (1.0f - fx) + piece->corners[4 + n] * fx;
                const float bottom = piece->corners[8 + n] * (1.0f - fx) + piece->corners[12 + n] * fx;
                corner[n] = top * (1.0f - fy) + bottom * fy;
            }
        }
        s.r = sat(s.r / 255.0f * k.r);
        s.g = sat(s.g / 255.0f * k.g);
        s.b = sat(s.b / 255.0f * k.b);
        s.a = sat(s.a / 255.0f * k.a);
        switch (piece->blend) {
        case 1u: /* KHDAYS_PIECE_ADD */
            c.r = sat(c.r + s.r * s.a);
            c.g = sat(c.g + s.g * s.a);
            c.b = sat(c.b + s.b * s.a);
            break;
        case 2u: /* KHDAYS_PIECE_TAKE */
            c.r = sat(c.r - s.r * s.a);
            c.g = sat(c.g - s.g * s.a);
            c.b = sat(c.b - s.b * s.a);
            break;
        default:
            c.r = c.r * (1.0f - s.a) + s.r * s.a;
            c.g = c.g * (1.0f - s.a) + s.g * s.a;
            c.b = c.b * (1.0f - s.a) + s.b * s.a;
            break;
        }
    }
    return c;
}

/* What is behind everything at the texel: an animated picture, the backdrop picture filtered
 * between its four nearest texels, or the frame's own colour (the pass's `backdrop` word). */
static uint backdrop_at(const KhdaysOneScreenDraw *one, uint frame_colour, int columns, int x, int y)
{
    float px, py;
    if (one->backdrop == NULL || one->backdrop_w <= 0) {
        return frame_colour;
    }
    {
        /* covering the picture (or inside it: backdrop_fit), its aspect kept, held at its anchor
         * -- the placement gfx_render.c computes for the shader */
        const int pw = one->picture_w > 0 ? one->picture_w : one->backdrop_w;
        const int ph = one->picture_h > 0 ? one->picture_h : one->backdrop_h;
        const float sw = (float)columns / (float)pw, sh = (float)H / (float)ph;
        const float s = (sw > sh) != (one->backdrop_fit != 0) ? sw : sh;
        const float at_x = ((float)columns - (float)pw * s) * one->backdrop_ax;
        const float at_y = ((float)H - (float)ph * s) * one->backdrop_ay;
        px = ((float)x + 0.5f - at_x) / s;
        py = ((float)y + 0.5f - at_y) / s;
    }
    if (one->animated) {
        const Float4 c = animated_at(one, px, py);
        return (uint)sat8(c.r * 255.0f) | ((uint)sat8(c.g * 255.0f) << 8) | ((uint)sat8(c.b * 255.0f) << 16);
    }
    {
        const Float4 c = backdrop_texel(one, px, py, 0, 0, one->backdrop_w - 1, one->backdrop_h - 1);
        return (uint)sat8(c.r + 0.5f) | ((uint)sat8(c.g + 0.5f) << 8) | ((uint)sat8(c.b + 0.5f) << 16);
    }
}

/* --- The frame ------------------------------------------------------------------------------- */

static double seconds_now(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)now.tv_sec + (double)now.tv_nsec / 1.0e9;
}

static unsigned timed_frames;
static int last_has3d, last_npolys;
static double raster_ms, compose_ms, pass_ms; /* the whole-life averages' windows, said every 300 */

/* The field's room change (the package's `field_wipe`): a quad of the world's shape, over the DS's
 * 256 columns only -- the picture's widened sides would show the room behind the wipe as it runs.
 * gpu_present.c's find_wipe and draw_wipe, here in the picture's own texels: the quad found in the
 * frame's 3D list (its texture A5I3, 64 x 32, or its HD replacement's name), black round it over the
 * picture's whole width, half a texel inside its edge (the texture's border texels are black
 * anyway). */
static struct {
    int on;
    float x0, y0, x1, y1;
} wipe, wipe_next;

static int wipe_polygon(const KhdaysG3dPolygon *poly, const KhdaysG3dVertex *v)
{
    float x0, x1, y0, y1, w, h;
    if (poly->count < 3 || (poly->flags & (KHDAYS_G3D_HUD | KHDAYS_G3D_MOD)) ||
        ((poly->tex >> 26) & 7u) != 6u || ((poly->tex >> 20) & 7u) != 3u || ((poly->tex >> 23) & 7u) != 2u) {
        return 0; /* the shape: A5I3, 64 x 32 */
    }
    if (poly->replacement >= 0) {
        const char *name = khdays_textures_name(poly->replacement);
        if (name == NULL || strstr(name, "ba/tr/") == NULL || strstr(name, "_wipe") == NULL) {
            return 0;
        }
    }
    x0 = x1 = v[0].x;
    y0 = y1 = v[0].y;
    for (int k = 0; k < poly->count; ++k) {
        if (fabsf(v[k].w - v[0].w) > 0.5f) {
            return 0; /* not drawn in screen space */
        }
        x0 = fminf(x0, v[k].x);
        x1 = fmaxf(x1, v[k].x);
        y0 = fminf(y0, v[k].y);
        y1 = fmaxf(y1, v[k].y);
    }
    w = x1 - x0;
    h = y1 - y0;
    if (w < 2.0f || h < 2.0f || fabsf((x0 + x1) / 2 - W / 2.0f) > 1.5f ||
        fabsf((y0 + y1) / 2 - H / 2.0f) > 1.5f) {
        return 0; /* the view's middle */
    }
    /* 4:3, unless cut at the top and bottom of the view (then wider than it, and centred) */
    return fabsf(w / h - 4.0f / 3.0f) < 0.04f || (y0 <= 0.5f && y1 >= (float)H - 0.5f && w >= (float)W - 1.0f);
}

static void find_wipe(const KhdaysG3dList *list)
{
    memset(&wipe_next, 0, sizeof(wipe_next));
    if (list == NULL || list->polys == NULL || list->verts == NULL) {
        return;
    }
    for (int i = 0; i < list->npolys; ++i) {
        const KhdaysG3dPolygon *poly = &list->polys[i];
        const KhdaysG3dVertex *v = poly->first >= 0 && poly->first + poly->count <= list->nverts
                                       ? &list->verts[poly->first]
                                       : NULL;
        if (v == NULL || !wipe_polygon(poly, v)) {
            continue;
        }
        for (int k = 0; k < poly->count; ++k) {
            if (!wipe_next.on) {
                wipe_next.x0 = wipe_next.x1 = v[k].x;
                wipe_next.y0 = wipe_next.y1 = v[k].y;
                wipe_next.on = 1;
            }
            wipe_next.x0 = fminf(wipe_next.x0, v[k].x);
            wipe_next.x1 = fmaxf(wipe_next.x1, v[k].x);
            wipe_next.y0 = fminf(wipe_next.y0, v[k].y);
            wipe_next.y1 = fmaxf(wipe_next.y1, v[k].y);
        }
        return; /* the game draws one */
    }
}

/* Black outside the wipe's quad, the picture's own texels (`columns` wide, the DS's 256 in its
 * middle). The top and bottom bands cover whole rows; the side ones the rows between. */
static void paint_wipe(int columns)
{
    const float ds0 = ((float)columns - (float)W) / 2.0f;
    const float x0 = ds0 + wipe.x0 + 0.5f, x1 = ds0 + wipe.x1 - 0.5f;
    const float y0 = wipe.y0 + 0.5f, y1 = wipe.y1 - 0.5f;
    for (int y = 0; y < H; ++y) {
        if ((float)(y + 1) <= y0 || (float)y >= y1) { /* the top and bottom bands */
            memset(&picture[y * columns], 0, (size_t)columns * sizeof(picture[0]));
        } else { /* the side ones */
            for (int x = 0; x < columns && (float)(x + 1) <= x0; ++x) {
                picture[y * columns + x] = 0;
            }
            for (int x = (int)fmaxf(x1, 0.0f); x < columns; ++x) {
                picture[y * columns + x] = 0;
            }
        }
    }
}

/* The list as the PC's raster3d draws it at `columns` (gpu_raster3d.c's draw): a picture drawn over the
 * whole DS view in screen space (a fade, Sora's memories) stretched from 256 columns to the width
 * (stretch_overlay), then every vertex moved by the target's origin -- the game's columns run from
 * -(columns - 256) / 2, the target's from 0 -- then the HUD placed as the composition's 3D shapes say
 * (place_hud). */
/* The HUD's place on the one-screen picture, as the PC's raster3d (gpu_raster3d.c's place_hud and
 * place_all) works it: the composition's 3D shapes (ui/composition.h) in `hud_shapes` and the frame's
 * native sequence images (a placed image's anchor is its box). The pieces the last frame with shapes
 * found are kept, so a frame the situation gives no shapes places its HUD as the game drew it. */
static const KhdaysShape3d *hud_shapes;
static int hud_shape_count;
static const KhdaysSequenceImage *hud_programs;
static int *hud_index, *hud_group;
static float *hud_x0, *hud_x1, *hud_y0, *hud_y1;
static int hud_pieces_room, hud_pieces_count;
static uint8_t *hud_vertex_moved; /* group "all": a flag per vertex, the shapes of one placing */
static int32_t hud_vertex_room;
static KhdaysG3dPolygon *placed_polys; /* the list's polygons with the HUD's placed */
static KhdaysG3dVertex *hud_verts; /* and its vertices (placed_list's own placed_verts come after) */
static int32_t hud_verts_room;
static int32_t placed_polys_room;

static KhdaysG3dVertex *placed_verts;
static int32_t placed_room;
static int lower_whole; /* this frame's composition shows the lower screen whole (KhdaysComposition) */

int khdays_onescreen_switch_lower_whole(void)
{
    return lower_whole;
}

/* BLACKDIAG: the last composition the situation made (what covers the 3D when the list is only the mods'): the
 * screens shown, 3D hidden (`hide3d all`), the 3D shapes, the situation's scene, movie/tutorial/pause, the engine
 * A screen (p->upper), the engine A and B master brightness words. Written on the window's thread, read for a log. */
static int comp_diag[16];

void khdays_onescreen_switch_diag(int out[16])
{
    memcpy(out, comp_diag, sizeof(comp_diag));
}

/* Room for `n` HUD pieces, as many boxes and groups: 0 when there is none. */
static int hud_pieces_for(int n)
{
    int grown;
    int *a, *b;
    float *c;
    if (n <= hud_pieces_room) {
        return 1;
    }
    grown = n * 2;
    a = (int *)realloc(hud_index, sizeof(int) * (size_t)grown);
    if (a != NULL) {
        hud_index = a;
    }
    b = a != NULL ? (int *)realloc(hud_group, sizeof(int) * (size_t)grown) : NULL;
    if (b != NULL) {
        hud_group = b;
    }
    c = b != NULL ? (float *)realloc(hud_x0, sizeof(float) * (size_t)grown * 4) : NULL;
    if (c == NULL) {
        return 0;
    }
    hud_x0 = c;
    hud_x1 = hud_x0 + grown;
    hud_y0 = hud_x0 + 2 * grown;
    hud_y1 = hud_x0 + 3 * grown;
    hud_pieces_room = grown;
    return 1;
}
/* A HUD polygon's box in DS dots, as gpu_raster3d.c's hud_pieces takes it: an anchored sequence
 * image's box is its anchor, used as it is (as on the PC). */
static void hud_box(const KhdaysG3dList *list, const KhdaysG3dPolygon *p, int origin_x, float *x0, float *x1,
                    float *y0, float *y1)
{
    *x0 = 1e9f;
    *x1 = -1e9f;
    for (int k = 0; k < p->count; ++k) {
        const float x = list->verts[p->first + k].x;
        *x0 = x < *x0 ? x : *x0;
        *x1 = x > *x1 ? x : *x1;
    }
    *y0 = p->ymin;
    *y1 = p->ymax;
    if ((p->flags & KHDAYS_G3D_SEQUENCE) && hud_programs != NULL && p->pltt / 4u < KSI_3D_PROGRAMS) {
        const unsigned *const words = hud_programs[p->pltt / 4u].words;
        if (words[KSI_OUTPUT] == p->pltt && words[KSI_ANCHORED]) {
            memcpy(x0, words + KSI_ANCHOR_X, sizeof(float));
            memcpy(y0, words + KSI_ANCHOR_Y, sizeof(float));
            *x1 = *x0;
            *y1 = *y0;
        }
    }
}

/* Finds the HUD's pieces as gpu_raster3d.c's hud_pieces does: each HUD polygon (shown over the 2D
 * only with `over_2d`) gets its list index in hud_index and its box in hud_x0..hud_y1; polygons
 * whose boxes touch (within a pixel) share a group in hud_group -- the digits of a number, a gauge
 * and its frame. Returns how many polygons. */
static int hud_pieces(const KhdaysG3dList *list, int origin_x, int over_2d)
{
    int *const hud = hud_index, *const group = hud_group;
    float *const x0 = hud_x0, *const x1 = hud_x1, *const y0 = hud_y0, *const y1 = hud_y1;
    int n = 0;
    for (int i = 0; i < list->npolys; ++i) {
        const KhdaysG3dPolygon *p = &list->polys[i];
        if (!(p->flags & KHDAYS_G3D_HUD) || (!over_2d && (p->flags & KHDAYS_G3D_OVER_2D)) || p->count <= 0 ||
            p->first < 0 || p->first + p->count > list->nverts) {
            continue;
        }
        hud_box(list, p, origin_x, &x0[n], &x1[n], &y0[n], &y1[n]);
        hud[n] = i;
        group[n] = n;
        ++n;
    }
    /* join the groups of polygons whose boxes touch (within a pixel), until no two groups touch */
    for (int changed = 1; changed;) {
        changed = 0;
        for (int i = 0; i < n; ++i) {
            for (int j = i + 1; j < n; ++j) {
                if (group[j] != group[i] && x0[i] <= x1[j] + 1.0f && x0[j] <= x1[i] + 1.0f && y0[i] <= y1[j] + 1.0f &&
                    y0[j] <= y1[i] + 1.0f) {
                    const int from = group[j] > group[i] ? group[j] : group[i];
                    const int to = group[j] < group[i] ? group[j] : group[i];
                    for (int k = 0; k < n; ++k) {
                        group[k] = group[k] == from ? to : group[k];
                    }
                    changed = 1;
                }
            }
        }
    }
    return n;
}

/* PARTIAL2D (gpu2d_partial) step 3: engine B's window for the submit to come -- the HUD pieces'
 * source rects from this frame's own package (hud_pieces' boxes: each polygon's place on the lower
 * screen's image, one group a piece). Only the normal one-screen case takes it: the lower screen
 * shown whole (lower_whole's card), a package whose engine A is the lower screen (p->upper), or no
 * pieces at all compose the whole screen as before. The guess path says "whole" outright (its
 * composition is not this frame's yet). */
static void b_pieces_window(const KhdaysFramePackage *p, int columns, int whole, const KhdaysOneScreenDraw *one)
{
    int n = 0;
    if (!whole && !lower_whole && p->upper == 0 && !p->situation.tutorial && !p->situation.movie &&
        hud_pieces_for(p->list3d.npolys)) { /* the tutorial's panel is no HUD piece: whole screen */
        n = hud_pieces(&p->list3d, columns > W ? -((columns - W) / 2) : 0, 1);
    }
    khdays_compose2d_nx_b_pieces(hud_x0, hud_x1, hud_y0, hud_y1, hud_group, n, whole || n == 0);
    /* gpu2d_shown (ONESCREEN): the window from the picture's own shapes -- what its pass reads of engine B,
     * never the HUD pieces alone (the lower screen's own shapes read it too). Its call clears what the line
     * above set, so it follows it */
    khdays_compose2d_nx_b_shown(one != NULL ? one->shapes : NULL, one != NULL ? one->shape_count : 0, p->upper,
                                whole || one == NULL, p->situation.tutorial || p->situation.movie);
}

/* The shapes of group "all": every polygon whose box's middle is in a shape's rectangle is placed
 * as the shape says (a model in a menu's frame, drawn larger; each vertex moved once), every other
 * one hidden; a `whole` shape places them all, and a `world` one leaves the HUD's where place_hud
 * put them. Works on placed_polys and placed_verts, which place_hud filled; whether any changed. */
static int place_all(const KhdaysG3dList *list, int origin_x)
{
    int any = 0;
    if (list->nverts > hud_vertex_room) {
        uint8_t *grown = (uint8_t *)realloc(hud_vertex_moved, (size_t)list->nverts * 2);
        if (grown == NULL) {
            return 0;
        }
        hud_vertex_moved = grown;
        hud_vertex_room = list->nverts * 2;
    }
    for (int s = 0; s < hud_shape_count; ++s) {
        const KhdaysShape3d *h = &hud_shapes[s];
        if (h->group != KHDAYS_SHAPE3D_ALL) {
            continue;
        }
        memset(hud_vertex_moved, 0, (size_t)list->nverts);
        if (h->whole) {
            /* the GPU-skinned rows are not the list's vertices: the kernel places them (skin_deko3d.c) */
            khdays_skin_nx_place(h->scale, h->x + (float)origin_x - h->src_x * h->scale, h->y - h->src_y * h->scale);
            any = 1;
        }
        for (int i = 0; i < list->npolys; ++i) {
            KhdaysG3dPolygon *const p = &placed_polys[i];
            float x0 = 1e9f, x1 = -1e9f, mx, my;
            if (p->flags & KHDAYS_G3D_SKINNED) {
                if (!h->whole) {
                    p->ymin = p->ymax = -100000.0f; /* its box is the kernel's: hidden, as one outside */
                    any = 1;
                }
                continue;
            }
            if ((p->flags & KHDAYS_G3D_SHADOW_SOURCE) || p->count <= 0 || p->first < 0 ||
                p->first + p->count > list->nverts || (h->world && (p->flags & KHDAYS_G3D_HUD))) {
                continue;
            }
            for (int k = 0; k < p->count; ++k) {
                const float x = list->verts[p->first + k].x;
                x0 = x < x0 ? x : x0;
                x1 = x > x1 ? x : x1;
            }
            mx = (x0 + x1) / 2.0f;
            my = (list->polys[i].ymin + list->polys[i].ymax) / 2.0f;
            if (!h->whole && (mx < h->src_x || mx > h->src_x + h->src_w || my < h->src_y ||
                              my > h->src_y + h->src_h)) {
                p->ymin = p->ymax = -100000.0f;
                any = 1;
                continue;
            }
            for (int k = 0; k < p->count; ++k) {
                const int v = p->first + k;
                if (!hud_vertex_moved[v]) {
                    hud_verts[v].x = (list->verts[v].x - h->src_x) * h->scale + h->x + (float)origin_x;
                    hud_verts[v].y = (list->verts[v].y - h->src_y) * h->scale + h->y;
                    hud_vertex_moved[v] = 1;
                }
            }
            p->ymin = (list->polys[i].ymin - h->src_y) * h->scale + h->y;
            p->ymax = (list->polys[i].ymax - h->src_y) * h->scale + h->y;
            any = 1;
        }
    }
    return any;
}

/* Places the HUD on the one-screen picture as gpu_raster3d.c's place_hud does: each piece of the HUD
 * lying wholly inside a 3D shape's rectangle (the first that holds it) is placed as the shape says,
 * or hidden. By pieces, not polygons, so a number crossing a shape's edge stays whole where the game
 * draws it (the portal countdown's hundreds digit was lost to the hearts counter's shape). `out` gets
 * the list with the placed polygons and vertices. Returns 0 when no shape moves anything (then `out`
 * is untouched and the list is drawn as it came). */
static int place_hud(const KhdaysG3dList *list, int origin_x, KhdaysG3dList *out)
{
    const int *hud, *group;
    const float *x0, *x1, *y0, *y1;
    int any = 0, n;
    if (hud_shape_count == 0 || list->npolys <= 0) {
        return 0;
    }
    if (list->npolys > placed_polys_room) {
        KhdaysG3dPolygon *grown =
            (KhdaysG3dPolygon *)realloc(placed_polys, sizeof(KhdaysG3dPolygon) * (size_t)list->npolys * 2);
        if (grown == NULL) {
            return 0;
        }
        placed_polys = grown;
        placed_polys_room = list->npolys * 2;
    }
    if (list->nverts > hud_verts_room) {
        KhdaysG3dVertex *grown =
            (KhdaysG3dVertex *)realloc(hud_verts, sizeof(KhdaysG3dVertex) * (size_t)list->nverts * 2);
        if (grown == NULL) {
            return 0;
        }
        hud_verts = grown;
        hud_verts_room = list->nverts * 2;
    }
    memcpy(placed_polys, list->polys, sizeof(KhdaysG3dPolygon) * (size_t)list->npolys);
    memcpy(hud_verts, list->verts, sizeof(KhdaysG3dVertex) * (size_t)list->nverts);
    /* the HUD's pieces now -- unless the menu's card is laid over the lower screen whole
     * (composition.lower_whole): it shows that HUD, so the 3D is placed without it */
    if (!lower_whole && hud_pieces_for(list->npolys)) {
        n = hud_pieces(list, origin_x, 1);
    } else {
        n = 0; /* the pieces the last frame with shapes found, at this frame's origin */
    }
    /* read the arrays only now: hud_pieces_for may have moved them (realloc), and the old ones are freed */
    hud = hud_index;
    group = hud_group;
    x0 = hud_x0;
    x1 = hud_x1;
    y0 = hud_y0;
    y1 = hud_y1;
    for (int g = 0; g < n; ++g) {
        /* one piece: find its box and the first shape that holds it whole, then place its polygons */
        float gx0 = 1e9f, gx1 = -1e9f, gy0 = 1e9f, gy1 = -1e9f;
        int members = 0;
        const KhdaysShape3d *h = NULL;
        for (int i = 0; i < n; ++i) {
            if (group[i] == g) {
                gx0 = x0[i] < gx0 ? x0[i] : gx0;
                gx1 = x1[i] > gx1 ? x1[i] : gx1;
                gy0 = y0[i] < gy0 ? y0[i] : gy0;
                gy1 = y1[i] > gy1 ? y1[i] : gy1;
                ++members;
            }
        }
        if (members == 0) {
            continue;
        }
        for (int s = 0; s < hud_shape_count && h == NULL; ++s) {
            const KhdaysShape3d *c = &hud_shapes[s];
            if (c->group == KHDAYS_SHAPE3D_HUD && gx0 >= c->src_x && gx1 <= c->src_x + c->src_w &&
                gy0 >= c->src_y && gy1 <= c->src_y + c->src_h) {
                h = c;
            }
        }
        if (h == NULL) {
            continue;
        }
        for (int i = 0; i < n; ++i) {
            KhdaysG3dPolygon *const p = &placed_polys[hud[i]];
            if (group[i] != g) {
                continue;
            }
            for (int k = 0; k < p->count; ++k) {
                KhdaysG3dVertex *const v = &hud_verts[p->first + k];
                if (h->hide) {
                    v->x = v->y = -100000.0f;
                } else {
            /* the picture's columns are the 3D target's: the vertex's own column is that minus origin_x */
                    v->x = (v->x - h->src_x) * h->scale + h->x + (float)origin_x;
                    v->y = (v->y - h->src_y) * h->scale + h->y;
                }
            }
            if (h->hide) {
                p->ymin = p->ymax = -100000.0f;
            } else {
                p->ymin = (p->ymin - h->src_y) * h->scale + h->y;
                p->ymax = (p->ymax - h->src_y) * h->scale + h->y;
            }
        }
        any = 1;
    }
    any |= place_all(list, origin_x);
    if (!any) {
        return 0;
    }
    *out = *list;
    out->polys = placed_polys;
    out->verts = hud_verts;
    return 1;
}

static int overlay_polygon(const KhdaysG3dPolygon *p, const KhdaysG3dVertex *v)
{
    if ((p->flags & (KHDAYS_G3D_HUD | KHDAYS_G3D_SHADOW_SOURCE | KHDAYS_G3D_SHADOW_RECEIVER | KHDAYS_G3D_SKINNED)) ||
        p->count <= 0) {
        return 0;
    }
    for (int k = 0; k < p->count; ++k) {
        if (v[p->first + k].w != 4096.0f) {
            return 0;
        }
    }
    return 1;
}

static const KhdaysG3dList *placed_list(const KhdaysG3dList *list, int columns, KhdaysG3dList *out)
{
    const float origin = (float)((columns - W) / 2);
    float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
    int any = 0, stretch;
    khdays_skin_nx_place(1.0f, 0.0f, 0.0f); /* place_all sets it again when a shape moves the whole 3D */
    /* the HUD first, in the game's columns, as gpu_raster3d.c's draw does: place_hud's origin_x turns a
     * shape's picture column into the game's, the shift below brings every vertex to the target's */
    if (hud_shape_count > 0 && place_hud(list, columns > W ? -((columns - W) / 2) : 0, out)) {
        list = out;
    }
    if (columns <= W || list->nverts <= 0) {
        return list;
    }
    if (list->nverts > placed_room) {
        KhdaysG3dVertex *grown = (KhdaysG3dVertex *)realloc(placed_verts, sizeof(*grown) * (size_t)list->nverts * 2);
        if (grown == NULL) {
            return list;
        }
        placed_verts = grown;
        placed_room = list->nverts * 2;
    }
    memcpy(placed_verts, list->verts, sizeof(*placed_verts) * (size_t)list->nverts);
    for (int i = 0; i < list->npolys; ++i) {
        const KhdaysG3dPolygon *p = &list->polys[i];
        if (p->first < 0 || p->first + p->count > list->nverts || !overlay_polygon(p, list->verts)) {
            continue;
        }
        for (int k = 0; k < p->count; ++k) {
            const float x = list->verts[p->first + k].x;
            x0 = x < x0 ? x : x0;
            x1 = x > x1 ? x : x1;
        }
        y0 = p->ymin < y0 ? p->ymin : y0;
        y1 = p->ymax > y1 ? p->ymax : y1;
        any = 1;
    }
    stretch = any && x0 <= 0.5f && x1 >= (float)W - 0.5f && y0 <= 0.5f && y1 >= (float)H - 0.5f;
    if (stretch) {
        const float k = (float)columns / (float)W, mid = (float)W / 2.0f;
        for (int i = 0; i < list->npolys; ++i) {
            const KhdaysG3dPolygon *p = &list->polys[i];
            if (p->first < 0 || p->first + p->count > list->nverts || !overlay_polygon(p, list->verts)) {
                continue;
            }
            for (int j = 0; j < p->count; ++j) {
                placed_verts[p->first + j].x = mid + (list->verts[p->first + j].x - mid) * k;
            }
        }
    }
    for (int v = 0; v < list->nverts; ++v) {
        placed_verts[v].x += origin;
    }
    *out = *list;
    out->verts = placed_verts;
    return out;
}

/* A helper thread on the third core (khdays_switch_sys_pin) that takes half of each picture's work:
 * the other engine's composition while this thread rasterizes the 3D and composes the first, then
 * the lower half of the pass's rows. Each job reads the frame's state below; the compose keeps its
 * own per thread (compose_cpu.c's KD_THREAD), the pass only reads what both share. With no helper
 * (its thread would not start) both halves run here, one after the other. */
typedef void (*Job)(void);
static pthread_mutex_t job_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t job_go = PTHREAD_COND_INITIALIZER, job_done = PTHREAD_COND_INITIALIZER;
static Job job_fn;
static unsigned job_given, job_finished;
static int helper_state; /* 0 not started, 1 running, -1 would not start */

static void *helper_main(void *unused)
{
    unsigned seen = 0;
    (void)unused;
    khdays_switch_sys_pin(2, "the compose helper");
    khdays_switch_sys_raise(1, "the compose helper"); /* the window waits for it: before the HUD's worker */
    for (;;) {
        Job fn;
        pthread_mutex_lock(&job_lock);
        while (job_given == seen) {
            pthread_cond_wait(&job_go, &job_lock);
        }
        seen = job_given;
        fn = job_fn;
        pthread_mutex_unlock(&job_lock);
        fn();
        pthread_mutex_lock(&job_lock);
        job_finished = seen;
        pthread_cond_broadcast(&job_done);
        pthread_mutex_unlock(&job_lock);
    }
    return NULL;
}

static void run_both(Job helper, Job here)
{
    unsigned want;
    if (helper_state == 0) {
        pthread_t thread;
        helper_state = pthread_create(&thread, NULL, helper_main, NULL) == 0 ? 1 : -1;
        if (helper_state < 0) {
            log_present("one: the compose helper would not start: one core composes");
        }
    }
    if (helper_state < 0) {
        helper();
        here();
        return;
    }
    pthread_mutex_lock(&job_lock);
    job_fn = helper;
    want = ++job_given;
    pthread_cond_signal(&job_go);
    pthread_mutex_unlock(&job_lock);
    here();
    pthread_mutex_lock(&job_lock);
    while (job_finished != want) {
        pthread_cond_wait(&job_done, &job_lock);
    }
    pthread_mutex_unlock(&job_lock);
}

/* The picture being made, as the jobs read it. */
static struct {
    const KhdaysFramePackage *p;
    const KhdaysOneScreenDraw *one;
    int columns, has3d;
    int upper; /* the package's p->upper: the pass reads no package, the game may refill it */
    uint32_t masters, frame_colour;
} job;

static uint ko_x3d(uint at_x, uint at_y)
{
    return x3d_at(job.has3d && job.one->hide3d_all == 0, raster3d, job.columns, (int)at_x, (int)at_y);
}

static uint ko_backdrop(uint at_x, uint at_y)
{
    return backdrop_at(job.one, job.frame_colour, job.columns, (int)at_x, (int)at_y);
}

static void compose_engine(int e)
{
    memcpy(desc_copy[e], job.p->desc2d[e], sizeof(desc_copy[e]));
    desc_copy[e][KD_FLAGS] |= KDF_FINE; /* the pass's sources: gfx_render.c's */
    if (e == 0 && lower_whole && job.p->upper != 0) {
        /* engine A whole, its 3D in it from layer3d (gfx_render.c's whole_a, compose2d_deko3d.c's write_desc):
         * the story's Panels page's card, not the split form */
        desc_copy[e][KD_MASTER] = 0;
        if (desc_copy[e][KD_FLAGS] & KDF_BG0_IS_3D) {
            desc_copy[e][KD_FLAGS] &= ~(uint32_t)KDF_FINE; /* layer3d is 6-bit DS colour (compose2d_deko3d.c) */
        }
    } else {
        desc_copy[e][KD_FLAGS] |= KDF_SPLIT;
    }
    khdays_gfx_compose_cpu_split(desc_copy[e], &memory[e], split[e]);
}

/* The GPU's split checked against the CPU's, every 300th picture, the first 6 times: the pixels that
 * differ said, and the first two such pictures' four sources written to logs/ (both engines, both
 * makers, W x H words each) with the descriptions. The CPU's result is the one kept. */
static int picture_dump; /* the check's number whose finished picture is to be written, 0: none */

static void check_gpu2d(void)
{
    static uint32_t gpu_split[2][W * H];
    static int pictures, checks, dumps;
    if (++pictures % 300 != 0 || checks >= 6) {
        return;
    }
    ++checks;
    memcpy(gpu_split, split, sizeof(split));
    compose_engine(0);
    compose_engine(1);
    for (int e = 0; e < 2; ++e) {
        int differ = 0, said = 0;
        for (int i = 0; i < W * H; ++i) {
            if (gpu_split[e][i] != split[e][i]) {
                if (said < 4) {
                    log_present("gpu2d check: engine %d (%d,%d) gpu %08x cpu %08x", e, i % W, i / W,
                                (unsigned)gpu_split[e][i], (unsigned)split[e][i]);
                    ++said;
                }
                ++differ;
            }
        }
        log_present("gpu2d check %d: engine %d, %d of %d pixels differ, flags %08x, %u elements, left out %u", checks,
                    e, differ, W * H, (unsigned)desc_copy[e][KD_FLAGS], (unsigned)desc_copy[e][KD_ELEMENTS],
                    (unsigned)desc_copy[e][KD_LEFT_OUT]);
        if ((differ != 0 || desc_copy[e][KD_ELEMENTS] != 0) && dumps < 2) {
            char path[96];
            FILE *f;
            snprintf(path, sizeof(path), "sdmc:/switch/khdays/logs/gpu2d-%d-e%d.bin", checks, e);
            f = fopen(path, "wb");
            if (f != NULL) {
                fwrite(gpu_split[e], sizeof(uint32_t), W * H, f);
                fwrite(split[e], sizeof(uint32_t), W * H, f);
                fwrite(desc_copy[e], sizeof(uint32_t), KHDAYS_DESC_WORDS, f);
                fclose(f);
            }
            if (e == 1) {
                ++dumps;
                picture_dump = checks;
            }
        }
    }
}

/* The package's 3D submitted before the pending pass (early_3d), placed with the last composition's HUD
 * shapes, so the GPU draws it while the CPU runs that pass; kept when this package's composition has the
 * same shapes, else dropped and drawn again (the HUD placed by the right ones). */
static int early3d;
static KhdaysShape3d *guess_shapes;
static int guess_count, guess_room, guess_lower_whole;
static unsigned early_kept, early_dropped;

static void early_3d(const KhdaysFramePackage *p, int columns)
{
    KhdaysG3dList placed;
    if (!khdays_switch_settings()->gpu3d || !(p->wants & KHDAYS_WANT_3D) || !p->info[0].is3d) {
        return;
    }
    if (hud_shape_count > guess_room) {
        KhdaysShape3d *grown =
            (KhdaysShape3d *)realloc(guess_shapes, sizeof(KhdaysShape3d) * (size_t)hud_shape_count * 2);
        if (grown == NULL) {
            return;
        }
        guess_shapes = grown;
        guess_room = hud_shape_count * 2;
    }
    if (hud_shape_count > 0) {
        memcpy(guess_shapes, hud_shapes, sizeof(KhdaysShape3d) * (size_t)hud_shape_count);
    }
    guess_count = hud_shape_count;
    guess_lower_whole = lower_whole;
    hud_programs = p->sequence3d_images;
    early3d = khdays_raster3d_nx_submit(p, placed_list(&p->list3d, columns, &placed), columns,
                                        columns > W ? (columns - W) / 2 : 0, 1);
}

static int early_matches(void)
{
    return guess_count == hud_shape_count && guess_lower_whole == lower_whole &&
           (guess_count == 0 || memcmp(guess_shapes, hud_shapes, sizeof(KhdaysShape3d) * (size_t)guess_count) == 0);
}

/* The early 3D waited for and thrown away: the GPU's 3D is used one list at a time. */
static void drop_early_3d(void)
{
    if (early3d) {
        early3d = 0;
        khdays_raster3d_nx_collect(NULL);
        ++early_dropped;
    }
}

static void raster_3d(void)
{
    const KhdaysFramePackage *p = job.p;
    const int columns = job.columns;
    const double at_raster = seconds_now();
    int drawn = 0;
    if (early3d && job.has3d && khdays_switch_settings()->gpu3d && early_matches()) {
        early3d = 0;
        drawn = khdays_raster3d_nx_collect(raster3d);
        ++early_kept;
    }
    drop_early_3d();
    if (job.has3d && khdays_switch_settings()->gpu3d && !drawn) {
        KhdaysG3dList placed;
        /* raster3d.hlsl on the GPU; the CPU below when it cannot */
        drawn = khdays_raster3d_nx_draw(p, placed_list(&p->list3d, columns, &placed), columns,
                                        columns > W ? (columns - W) / 2 : 0, raster3d);
    }
    if (job.has3d && !drawn) {
        if (gpu3d == NULL || gpu3d_columns != columns) {
            if (gpu3d != NULL) {
                khdays_gpu3d_close(gpu3d);
            }
            gpu3d = khdays_gpu3d_open(columns);
            gpu3d_columns = columns;
        }
        if (gpu3d != NULL) {
            /* gpu3d.c reads the registers by their offsets from 0x04000000 (display.c hands it the whole
             * I/O area); the package carries DISP3DCNT and the 0x300-0x3ff block, put back in place */
            static uint8_t io[0x400];
            KhdaysG3dList placed;
            io[0x60] = (uint8_t)p->disp3dcnt;
            io[0x61] = (uint8_t)(p->disp3dcnt >> 8);
            memcpy(io + 0x300, p->io3d, sizeof(p->io3d));
            khdays_gpu3d_draw(gpu3d, placed_list(&p->list3d, columns, &placed), io, &pages, raster3d);
        }
    }
    if (!job.has3d || (!drawn && gpu3d == NULL)) {
        memset(raster3d, 0, sizeof(raster3d));
    }
    raster_ms += seconds_now() - at_raster;
}

static void first_half(void)
{
    raster_3d();
    compose_engine(0);
}

static void first_engine(void)
{
    compose_engine(0);
}

static void second_half(void)
{
    compose_engine(1);
}

static void pass_rows(int y0, int y1)
{
    const KhdaysOneScreenDraw *one = job.one;
    const int columns = job.columns;
    const uint rule = (uint)one->rule, shape_count = (uint)one->shape_count;
    const uint a_upper = job.upper == 0 ? 1u : 0u;
    const float half = (float)columns / 2.0f;
    const int show3d = job.has3d && one->hide3d_all == 0;
    for (int y = y0; y < y1; ++y) {
        for (int x = 0; x < columns; ++x) {
            const uint c = ko_pixel((float)x + 0.5f, (float)y + 0.5f, 1.0f, x3d_at(show3d, raster3d, columns, x, y),
                                    shape_count, rule, job.masters, backdrop_at(one, job.frame_colour, columns, x, y),
                                    half, a_upper);
            /* the pass's red-first word to the present's 0x00RRGGBB rows */
            picture[y * columns + x] = (c & 0xffu) << 16 | (c & 0xff00u) | (c & 0xff0000u) >> 16;
        }
    }
}

static void pass_top(void)
{
    pass_rows(0, H / 2);
}

static void pass_bottom(void)
{
    pass_rows(H / 2, H);
}

/* The pipeline: a package's 2D goes to the GPU (stage_package), the last picture's pass runs on the
 * CPU while the GPU composes it (pass_and_present), then the package's own 3D and the wait
 * (compose_picture) leave its pass pending for the next package -- the GPU's 2D and the CPU's pass
 * at once instead of one after the other, a picture shown a package later. The pass reads only the
 * window's own buffers (split, raster3d, picture, job, the composition's draw), never the package. */
static int pending; /* job, the draw and the pass's globals hold a picture whose pass has not run */

/* The engines whose screen the picture's shapes read (bit 0 engine A, bit 1 B): a shape of the 3D or of
 * an image reads neither; no shapes known yet, both. */
static unsigned engines_read(const KhdaysOneScreenDraw *one, int upper)
{
    unsigned screens = 0;
    if (one->shapes == NULL) {
        return 3u;
    }
    for (int i = 0; i < one->shape_count; ++i) {
        const uint32_t flags = one->shapes[i * KO_WORDS + KO_FLAGS];
        if (!(flags & (KOF_3D | KOF_IMAGE))) {
            screens |= (flags & KOF_LOWER) ? 2u : 1u;
        }
    }
    return ((screens & 1u) ? 1u << upper : 0u) | ((screens & 2u) ? 1u << (upper ^ 1) : 0u);
}

static unsigned engines_late; /* composed by the CPU after a wrong guess, said with the "one:" line */
static unsigned current2d; /* the engines the GPU's split holds this package's of (compose2d's `current`) */

/* The KH2 HUD's pictures, the replacement graphics, and the 2D of the engines `want` names handed to the
 * GPU: 1 when compose2d has it. The HUD's pictures are drawn in place, so a pending pass sees this
 * package's. */
/* frame_interp (the GPU-3D roadmap's extra job 7, data only): the window thread keeps the previous and
 * current list3d and pairs them with g3d_interp's rule (step 6's: a newer model drawing to the nearest older
 * drawing of the same model, polygons by same_key), logging how often they pair cleanly -- whether 60 fps
 * interpolation is possible before it is built. Nothing new is drawn: the blended list is thrown away and only
 * matched/polygons is read. */
static KhdaysG3dList fi_older, fi_newer; /* the two kept game frames' 3D lists */
static uint64_t fi_time_older, fi_time_newer;
static KhdaysG3dInterp fi_work;
static uint64_t fi_serial = (uint64_t)-1; /* the game frame's list3d taken last */
static int fi_have;                       /* how many lists are kept (2 are needed to pair) */
static uint32_t fi_pairs, fi_matched, fi_polys;
static uint32_t fi_calls, fi_skip_no3d, fi_skip_nopoly, fi_skip_serial, fi_skip_copy; /* job 3: why a frame did not pair */

static void frame_interp_note(const KhdaysFramePackage *p)
{
    KhdaysG3dList scratch;
    if (!khdays_switch_settings()->frame_interp) {
        return;
    }
    ++fi_calls;
    if (!(p->wants & KHDAYS_WANT_3D)) {
        ++fi_skip_no3d;
    } else if (p->list3d.npolys <= 0) {
        ++fi_skip_nopoly;
    } else if (p->list3d_serial == fi_serial) {
        ++fi_skip_serial;
    } else {
        fi_serial = p->list3d_serial;
        { /* the current newest becomes the older; the recycled buffer takes the new package (no leak) */
            KhdaysG3dList tmp = fi_older;
            fi_older = fi_newer;
            fi_newer = tmp;
            fi_time_older = fi_time_newer;
        }
        fi_time_newer = p->list3d_time;
        if (fi_have < 2) {
            ++fi_have;
        }
        if (khdays_g3d_list_copy(&fi_newer, &p->list3d) && fi_have >= 2) {
            memset(&scratch, 0, sizeof(scratch));
            khdays_g3d_interp_pair(&fi_work, fi_time_older, fi_time_newer);
            if (khdays_g3d_interpolate(&fi_work, &fi_older, &fi_newer, 0.5f, &scratch)) {
                fi_matched += (uint32_t)fi_work.matched;
                fi_polys += (uint32_t)fi_work.polygons;
            }
            khdays_g3d_list_free(&scratch);
            ++fi_pairs;
        } else {
            ++fi_skip_copy;
        }
    }
    /* Job 3's report: the pairable % and, when it is low, which guard kept frames from pairing. Every 300
     * calls (~10 s at the game's 30 fps) so a short scene still yields a number to read. */
    if (fi_calls >= 300u) {
        log_present("interp: %u%% pairable (%u of %u polygons over %u pairs); %u calls: no3d %u nopoly %u serial %u copy %u",
                    fi_polys ? (unsigned)((uint64_t)fi_matched * 100u / fi_polys) : 0u, fi_matched, fi_polys, fi_pairs,
                    fi_calls, fi_skip_no3d, fi_skip_nopoly, fi_skip_serial, fi_skip_copy);
        fi_pairs = fi_matched = fi_polys = 0;
        fi_calls = fi_skip_no3d = fi_skip_nopoly = fi_skip_serial = fi_skip_copy = 0;
    }
}

static int stage_package(const KhdaysFramePackage *p, unsigned want)
{
    const double at = seconds_now();
    const KhdaysSwitchSettings *settings = khdays_switch_settings();
    int submitted = 0;
    khdays_sequence_nx_draw(p); /* the KH2 HUD's pictures, before either pass (or the HD sync) reads them */
    if (settings->gpu3d || settings->gpu2d) {
        khdays_hd_nx_sync(p); /* the replacement graphics both passes read, the GPU idle */
    }
    if (settings->gpu2d) {
        submitted = khdays_compose2d_nx_submit(p, want, &current2d, 1); /* compose2d.hlsl for the engines */
    }
    compose_ms += seconds_now() - at;
    return submitted;
}

/* The pending picture's pass, its wipe and its present. */
static void pass_and_present(void)
{
    const int columns = job.columns;
    const KhdaysOneScreenDraw *one = job.one;
    pending = 0;
    {
        const double at_pass = seconds_now();
        run_both(pass_bottom, pass_top);
        pass_ms += seconds_now() - at_pass;
        if (picture_dump != 0) {
            char path[96];
            FILE *f;
            snprintf(path, sizeof(path), "sdmc:/switch/khdays/logs/picture-%d-%dx%d.bin", picture_dump, columns, H);
            f = fopen(path, "wb");
            if (f != NULL) {
                fwrite(picture, sizeof(uint32_t), (size_t)columns * H, f);
                fwrite(raster3d, sizeof(uint32_t), (size_t)columns * H, f);
                fclose(f);
            }
            picture_dump = 0;
        }
    }

    /* The quad's cover over the picture this frame made (a picture made is the PC's drawn), the
     * transitions said once each. */
    if (wipe_next.on && !wipe.on) {
        log_present("field wipe: the room change's quad found (%.0f-%.0f x %.0f-%.0f): the widescreen "
                    "beside it made black",
                    (double)wipe_next.x0, (double)wipe_next.x1, (double)wipe_next.y0, (double)wipe_next.y1);
    } else if (!wipe_next.on && wipe.on) {
        log_present("field wipe: over");
    }
    wipe = wipe_next;
    if (wipe.on) {
        paint_wipe(columns);
    }
    khdays_present_one(picture, columns);
    if (++timed_frames % 300 == 0) {
        log_present("one: %u pictures, raster %.1f compose %.1f pass %.1f ms each, %d columns, %d shapes, "
                    "3d flags %x, %d polys, rule %d, early 3D %u kept %u dropped, 2D engines %u late",
                    timed_frames, raster_ms / 300.0 * 1000.0, compose_ms / 300.0 * 1000.0,
                    pass_ms / 300.0 * 1000.0, columns, one->shape_count, last_has3d, last_npolys, one->rule,
                    early_kept, early_dropped, engines_late);
        raster_ms = compose_ms = pass_ms = 0.0;
        early_kept = early_dropped = engines_late = 0;
    }
}

/* The window's thread with no fresh package for a while: the pending picture shown. */
void khdays_onescreen_switch_flush(void)
{
    if (pending) {
        pass_and_present();
    }
}

/* Makes the one picture's sources (`columns` x 192): the two split-composed from the package (the GPU's,
 * handed by stage_package when `submitted`; else the CPU's), the 3D rasterized at the same width, and
 * the pass's inputs. The pass itself is left pending. gpu2d_slice: 1 returned when the picture is held
 * (a half-composed 2D in flight: the last complete picture stays shown, no job, no pass). */
static int compose_picture(const KhdaysFramePackage *p, const KhdaysOneScreenDraw *one, int columns, int submitted)
{
    const int upper = p->upper;
    const uint32_t *desc_upper = p->desc2d[upper], *desc_lower = p->desc2d[upper ^ 1];
    const int has3d = (p->wants & KHDAYS_WANT_3D) && p->info[0].is3d && one->hide3d_all == 0;
    if (khdays_compose2d_nx_slice_hold()) {
        /* TAIL2D's gpu2d_slice: the picture held -- a half-updated picture is never made (the machine's
         * ghost lesson). The band's dispatch is waited (the next submit rewrites what it reads) */
        if (submitted) {
            khdays_compose2d_nx_wait(split[0], split[1]);
        }
        return 1;
    }

    package_pages(p);
    split_upper = upper;
    job.p = p;
    job.one = one;
    job.columns = columns;
    job.has3d = has3d;
    job.upper = upper;
    {
        const double at_compose = seconds_now();
        /* the 3D drawn while the GPU composes the 2D; the CPU's 2D when it cannot */
        if (submitted) {
            raster_3d();
            const unsigned need = engines_read(one, upper);
            if (!khdays_compose2d_nx_wait(split[0], split[1])) {
                run_both(second_half, first_engine);
            } else {
                /* an engine the guess left out (or a reused image gone stale): the CPU's */
                for (int e = 0; e < 2; ++e) {
                    if ((need & ~current2d) & (1u << e)) {
                        compose_engine(e);
                        ++engines_late;
                    }
                }
                if (current2d == 3u && khdays_switch_settings()->session_log) {
                    check_gpu2d();
                }
            }
        } else {
            run_both(second_half, first_half);
        }
        compose_ms += seconds_now() - at_compose;
    }
    last_has3d = has3d | (p->info[0].is3d ? 2 : 0) | ((p->wants & KHDAYS_WANT_3D) ? 4 : 0) | (one->hide3d_all ? 8 : 0);
    last_npolys = p->list3d.npolys;

    /* The room change's quad, in the list the picture was drawn from, when the field's 3D shows in
     * it (gpu_present.c's condition: the field's screen, engine A's, its 3D rastered). */
    find_wipe(has3d && p->field_wipe && one->frame == (int)KOS_UPPER && p->upper == 0 ? &p->list3d : NULL);

    job.masters = (desc_upper[KD_MASTER] & 0xffffu) | (desc_lower[KD_MASTER] & 0xffffu) << 16;
    job.frame_colour = frame_colour(one->frame == (int)KOS_UPPER ? desc_upper : desc_lower, p->io3d);
    pass_shapes = one->shapes;
    pass_keys = one->keys;
    return 0;
}

static unsigned tl_window_frame; /* switch_frame's calls */

/* --- Both screens whole (the rule's SIDE_BY_SIDE, STACKED): eight rows at a time, by three cores -- */
/* 30 Dec, a mission's results: a core a screen took 68 ms for one and 45 for the other, 13 pictures a second. */

static uint32_t whole_screens[2][W * H];
static const KhdaysFramePackage *whole_package;
static KhdaysBands whole_bands = KHDAYS_BANDS_INITIALIZER;
enum { WHOLE_ROWS = 8, WHOLE_BANDS = 2 * H / WHOLE_ROWS };
static KhdaysWholeKey whole_keys[2]; /* each screen's last drawing's inputs (whole_same.h) */
static int whole_first; /* the first piece drawn: engine B's when A's screen is kept */
static unsigned whole_kept[2];

static uint32_t whole_version(uint32_t image, uint32_t *there)
{
    *there = khdays_ui_texels(image) != NULL;
    return khdays_textures_version((int)image);
}

static void whole_piece(int band)
{
    band += whole_first;
    const int screen = band / (WHOLE_BANDS / 2), row = band % (WHOLE_BANDS / 2) * WHOLE_ROWS;
    khdays_gfx_compose_cpu_rect(whole_package->desc2d[screen], &memory[screen], whole_screens[screen], 0, row, W,
                                row + WHOLE_ROWS);
}

static void whole_share(void)
{
    khdays_bands_take(&whole_bands, 0);
}

static void *whole_main(void *unused)
{
    (void)unused;
    khdays_switch_sys_pin_shared(3, "the two screens' third core");
    khdays_bands_take(&whole_bands, 1);
    return NULL;
}

static void whole_compose(const KhdaysFramePackage *p)
{
    static int third; /* asked for once; without it two cores do */
    static unsigned last_frame; /* the window's: after another path's frames nothing is kept */
    int same[2];
    whole_package = p;
    if (last_frame + 1u != tl_window_frame) {
        whole_keys[0].valid = whole_keys[1].valid = 0;
    }
    last_frame = tl_window_frame;
    for (int e = 0; e < 2; ++e) {
        same[e] = khdays_whole_same(&whole_keys[e], p, e, whole_version);
        whole_kept[e] += (unsigned)same[e];
    }
    if (same[0] && same[1]) {
        return; /* whole_screens as they are */
    }
    whole_first = same[0] ? WHOLE_BANDS / 2 : 0;
    if (!third) {
        pthread_t thread;
        third = 1;
        if (pthread_create(&thread, NULL, whole_main, NULL) != 0) {
            log_present("two: the third core's thread would not start: two compose");
        }
    }
    khdays_bands_begin(&whole_bands, same[0] || same[1] ? WHOLE_BANDS / 2 : WHOLE_BANDS, whole_piece);
    run_both(whole_share, whole_share);
    khdays_bands_wait(&whole_bands); /* the third's last rows */
}

/* --- The HD picture: the GPU makes it at the display's size (onescreen_deko3d.c) ---------------- */

static unsigned hd_frames, hd_fallbacks;
static unsigned hd_ds_size; /* of the last 300, those whose 3D was drawn at the DS's size (slow3d.h) */
static double hd_ms; /* the window thread's own time for an HD picture, waits included */
static int hd_unsettled_2d, hd_unsettled_3d; /* the last HD picture's 2D and 3D, the GPU's waits only */

/* The CPU's side of the last HD picture's 2D and 3D (their fences waited, the 3D's timing taken): done
 * before anything submits them again. Usually long done on the GPU, so no wait. */
/* the window's frame, since the last report (seconds): hd_frame's steps, then the settle's wait and prepare */
static double hd_split_ms[10];

/* The settle's own waits (said with its split): the 2D's fence, the 3D's fence */
static double hd_wait_2d_ms, hd_wait_3d_ms;

static void hd_settle(void)
{
    if (hd_unsettled_2d) {
        const double at = seconds_now();
        hd_unsettled_2d = 0;
        khdays_compose2d_nx_wait(NULL, NULL);
        hd_wait_2d_ms += seconds_now() - at;
    }
    if (hd_unsettled_3d) {
        const double at = seconds_now();
        hd_unsettled_3d = 0;
        khdays_raster3d_nx_collect(NULL);
        hd_wait_3d_ms += seconds_now() - at;
    }
}

/* The GPU's own timeline of a frame's three passes, from their stamps read once their fences waited
 * (hd_settle's above, idle's in hd_frame): their spans, the 2D's and the 3D's overlap, the picture's
 * against the 3D drawn after it, and the idle before the 2D. The 2D's and the 3D's queues run beside each
 * other unless hd_serial makes the 3D wait on the 2D's fence. */
#define HD_GPU_TICKS_PER_MS 614400.0 /* the Switch GPU's timer (compose2d's, raster3d's, onescreen's) */
#define TALLY_GAPS 300
static int tl_had_2d, tl_had_3d, tl_had_pic; /* the last frame's passes: its 2D dispatched, its 3D, its picture */
static unsigned tl_samples;
static double tl_2d_ms, tl_3d_ms, tl_pic_ms, tl_overlap_ms, tl_pic_3d_ms, tl_span_ms, tl_gap_ms;
/* FSRMASK: the frame's total GPU span (the 2D's start to the picture's end), for the fsr_mask window line */
static double fsr_frame_ms;
static unsigned fsr_frame_n;
static uint64_t tl_prev_pic[2]; /* the frame before's picture, against the 3D drawn after it */
/* the window's frames (switch_frame's calls): the last picture's and the one before's, so the timeline compares only
 * pictures of back-to-back frames (a skipped or CPU-made frame between them is not GPU idle) */
static unsigned tl_pic_frame, tl_prev_pic_frame;
static unsigned tl_gaps;
static int tl_gap_samples;
static double tl_gap_all_ms, tl_gap_sorted[TALLY_GAPS];
/* the frame's 2D and 3D stamps, read once their fences are waited (hd_timeline_take: before they are sent again) */
static int tl_taken, tl_taken_2d, tl_taken_reused;
static uint64_t tl_d2[2], tl_d3[2];

/* step 2's table: the frame's real GPU time per pass over 300 frames, grouped by whether reuse2d skipped a
 * wanted compose (its image reused) -- median and p95 in the log, not just a mean. The 2D's own time is 0 on
 * a frame with nothing dispatched (nothing wanted, or all reused); the sum is the GPU work the frame asked
 * for. The passes' own stamps (614.4 MHz ticks), read as hd_timeline reads them. */
#define TALLY 300
static double tl_tally[2][TALLY][4]; /* group (0: the composes ran, 1: reuse2d skipped one), frame: gpu2d, gpu3d, picture, sum */
static int tl_tally_n[2];
static double tl_sort[TALLY];

static double tally_at(const double *v, int n, int p) /* p percent, the sorted value at or past it */
{
    int i = (p * n + 99) / 100 - 1;
    if (i < 0) {
        i = 0;
    }
    if (i > n - 1) {
        i = n - 1;
    }
    return v[i];
}

int khdays_gpu2d_sprites_window(void); /* compose2d_deko3d.c: SPRITES2D's window (0 off, 1 on, 2 ab off-turn, 3 ab on-turn) */
static void tally_log(int group)
{
    static const char *const name[2] = {"the composes ran", "reuse2d skipped a compose"};
    double m[4], med[4], p95[4];
    const int n = tl_tally_n[group];
    int k, i, j;
    if (n <= 0) {
        return;
    }
    for (k = 0; k < 4; ++k) {
        for (i = 0; i < n; ++i) {
            tl_sort[i] = tl_tally[group][i][k];
        }
        for (i = 1; i < n; ++i) { /* insertion sort: 300 once every 300 frames */
            const double v = tl_sort[i];
            for (j = i; j > 0 && tl_sort[j - 1] > v; --j) {
                tl_sort[j] = tl_sort[j - 1];
            }
            tl_sort[j] = v;
        }
        med[k] = (n & 1) != 0 ? tl_sort[n / 2] : (tl_sort[n / 2 - 1] + tl_sort[n / 2]) / 2.0;
        p95[k] = tally_at(tl_sort, n, 95);
        m[k] = 0.0;
        for (i = 0; i < n; ++i) {
            m[k] += tl_tally[group][i][k];
        }
        m[k] /= n;
    }
    log_present("gpu frame (%s, %d of 300): gpu2d med %.2f p95 %.2f, gpu3d med %.2f p95 %.2f, "
                "picture med %.2f p95 %.2f, sum med %.2f p95 %.2f (means %.2f %.2f %.2f %.2f)",
                name[group], n, med[0], p95[0], med[1], p95[1], med[2], p95[2], med[3], p95[3],
                m[0], m[1], m[2], m[3]);
    if (khdays_gpu2d_sprites_window() >= 2) { /* SPRITES2D's with/without time, the ab turns' windows */
        log_present("gpu2d_sprites ab time: window %s (the turn at this tally), %s: gpu2d mean %.2f ms, sum mean %.2f ms "
                    "over %d frames", khdays_gpu2d_sprites_window() == 3 ? "on" : "off", name[group], m[0], m[3], n);
    }
}

/* SPIKES (13 Dec, the architect's): what makes the slow frames. GPU side (tally): a frame whose three passes sum
 * over 40 ms, counted under the pass that took the most, the worst kept. Wall side (switch_frame): a gap over 50 ms
 * between two game frames, counted as GPU-led (the last tallied frame's sum over 33 ms), at a scene change (the
 * scene id moved in the last 30 frames), in a movie or the pause, or else CPU/other. One `spikes` line each 300
 * frames; counted only. */
static unsigned spk_gpu[3], spk_gpu_n, spk_frames;
static double spk_gpu_worst[4], spk_last_sum;
static unsigned spk_wall_n, spk_wall_gpu, spk_wall_scene, spk_wall_movie, spk_wall_cpu;
static double spk_wall_worst, spk_wall_sum, spk_last_at;
static int32_t spk_scene = -1;
static unsigned spk_scene_age = 1000u;
static void spikes_gpu(const double *out)
{
    spk_last_sum = out[3];
    if (out[3] <= 40.0) {
        return;
    }
    ++spk_gpu_n;
    ++spk_gpu[out[0] >= out[1] && out[0] >= out[2] ? 0 : out[1] >= out[2] ? 1 : 2];
    if (out[3] > spk_gpu_worst[3]) {
        memcpy(spk_gpu_worst, out, sizeof(spk_gpu_worst));
    }
}
static void spikes_frame(const KhdaysFramePackage *p)
{
    const double now = seconds_now();
    if (p->situation.scene != spk_scene) {
        spk_scene = p->situation.scene;
        spk_scene_age = 0u;
    } else if (spk_scene_age < 1000u) {
        ++spk_scene_age;
    }
    if (spk_last_at > 0.0) {
        const double gap = (now - spk_last_at) * 1000.0;
        if (gap > 50.0) {
            ++spk_wall_n;
            spk_wall_sum += gap;
            if (gap > spk_wall_worst) {
                spk_wall_worst = gap;
            }
            if (spk_scene_age < 30u) {
                ++spk_wall_scene;
            } else if (p->situation.movie != 0 || p->situation.pause_mode != 0) {
                ++spk_wall_movie;
            } else if (spk_last_sum > 33.0) {
                ++spk_wall_gpu;
            } else {
                ++spk_wall_cpu;
            }
        }
    }
    spk_last_at = now;
    if (++spk_frames >= 300u) {
        log_present("spikes: of 300 frames, GPU over 40 ms %u (2D-led %u, 3D-led %u, picture-led %u; worst 2D %.1f 3D %.1f "
                    "picture %.1f = %.1f ms); wall gaps over 50 ms %u (mean %.0f, worst %.0f ms): GPU-led %u, scene change "
                    "%u, movie/pause %u, CPU/other %u",
                    spk_gpu_n, spk_gpu[0], spk_gpu[1], spk_gpu[2], spk_gpu_worst[0], spk_gpu_worst[1], spk_gpu_worst[2],
                    spk_gpu_worst[3], spk_wall_n, spk_wall_n ? spk_wall_sum / spk_wall_n : 0.0, spk_wall_worst, spk_wall_gpu,
                    spk_wall_scene, spk_wall_movie, spk_wall_cpu);
        spk_frames = spk_gpu_n = spk_wall_n = spk_wall_gpu = spk_wall_scene = spk_wall_movie = spk_wall_cpu = 0u;
        memset(spk_gpu, 0, sizeof(spk_gpu));
        memset(spk_gpu_worst, 0, sizeof(spk_gpu_worst));
        spk_wall_worst = spk_wall_sum = 0.0;
    }
}

static void tally(int reused, int had_2d, const uint64_t d2[2], const uint64_t d3[2], const uint64_t pic[2])
{
    const int group = reused ? 1 : 0;
    double *out;
    if (tl_tally_n[group] >= TALLY) {
        return;
    }
    out = tl_tally[group][tl_tally_n[group]++];
    out[0] = had_2d ? (double)(d2[1] - d2[0]) / HD_GPU_TICKS_PER_MS : 0.0;
    out[1] = (double)(d3[1] - d3[0]) / HD_GPU_TICKS_PER_MS;
    out[2] = (double)(pic[1] - pic[0]) / HD_GPU_TICKS_PER_MS;
    out[3] = out[0] + out[1] + out[2];
    spikes_gpu(out); /* SPIKES: counted only */
    khdays_tt_gpu(out[0], out[1], out[2]);
    if (tl_tally_n[0] + tl_tally_n[1] >= TALLY) {
        log_present("gpu frame: 300 frames tallied (%d composes ran, %d reuse2d skipped), the two groups below",
                    tl_tally_n[0], tl_tally_n[1]);
        tally_log(0);
        tally_log(1);
        tl_tally_n[0] = tl_tally_n[1] = 0;
    }
}

/* gpu_overlap's measure: the GPU idle from the picture before's end to this frame's first pass (its 2D, or its 3D
 * when reuse2d skipped the 2D), back-to-back frames only -- what queuing the next frame's passes early removes */
static void gap_note(int had_2d, const uint64_t d2[2], const uint64_t d3[2])
{
    const uint64_t first = had_2d && d2[0] < d3[0] ? d2[0] : d3[0];
    double gap;
    if (tl_prev_pic[1] == 0 || tl_prev_pic_frame + 1u != tl_pic_frame) {
        return;
    }
    gap = first > tl_prev_pic[1] ? (double)(first - tl_prev_pic[1]) / HD_GPU_TICKS_PER_MS : 0.0;
    tl_gap_all_ms += gap;
    if (tl_gap_samples < TALLY_GAPS) {
        tl_gap_sorted[tl_gap_samples++] = gap;
    }
    ++tl_gaps;
}

/* the frame's 2D and 3D stamps (their fences waited by hd_settle), before the next submits write them again */
static void hd_timeline_take(void)
{
    const int had_all = tl_had_3d && tl_had_pic;
    tl_taken = 0;
    tl_taken_2d = tl_had_2d;
    tl_taken_reused = khdays_compose2d_nx_reused(); /* the frame's own (gpu_overlap reads it after the next submit) */
    tl_had_2d = tl_had_3d = tl_had_pic = 0;
    if (!had_all) {
        return; /* the last frame's passes not all three (a fallback, a menu without the 3D) */
    }
    khdays_raster3d_nx_stamp(&tl_d3[0], &tl_d3[1]);
    if (tl_taken_2d) {
        khdays_compose2d_nx_stamp(&tl_d2[0], &tl_d2[1]);
    } else {
        tl_d2[0] = tl_d2[1] = 0; /* nothing dispatched: its stamps an older frame's, not this one's */
    }
    tl_taken = 1;
}

/* hd_timeline_take's frame with its picture's stamps (its fence waited: idle) */
static void hd_timeline(void)
{
    uint64_t d2[2], d3[2], pic[2];
    double overlap;
    const int had_2d = tl_taken_2d;
    const int taken = tl_taken;
    tl_taken = 0;
    if (!taken) {
        tl_prev_pic[0] = tl_prev_pic[1] = 0;
        return;
    }
    if (!khdays_onescreen_nx_stamp(&pic[0], &pic[1])) {
        tl_prev_pic[0] = tl_prev_pic[1] = 0;
        return; /* the picture's fence not waited since it was drawn: the stamps not one frame's */
    }
    d2[0] = tl_d2[0];
    d2[1] = tl_d2[1];
    d3[0] = tl_d3[0];
    d3[1] = tl_d3[1];
    if ((had_2d && (d2[0] == 0 || d2[1] < d2[0])) || d3[0] == 0 || d3[1] < d3[0] || pic[1] < pic[0]) {
        tl_prev_pic[0] = tl_prev_pic[1] = 0;
        return;
    }
    { /* dyn_res: the frame's GPU span, its first pass's start to its picture's end */
        const uint64_t start = had_2d && d2[0] < d3[0] ? d2[0] : d3[0];
        khdays_raster3d_nx_dyn_step(pic[1] > start ? (double)(pic[1] - start) / HD_GPU_TICKS_PER_MS : 0.0);
    }
    tally(tl_taken_reused, had_2d, d2, d3, pic);
    gap_note(had_2d, d2, d3);
    if (!had_2d) {
        tl_prev_pic[0] = pic[0];
        tl_prev_pic[1] = pic[1];
        tl_prev_pic_frame = tl_pic_frame;
        return; /* below: the three passes' overlaps, the frames that ran all three alone */
    }
    ++tl_samples;
    tl_2d_ms += (double)(d2[1] - d2[0]) / HD_GPU_TICKS_PER_MS;
    tl_3d_ms += (double)(d3[1] - d3[0]) / HD_GPU_TICKS_PER_MS;
    tl_pic_ms += (double)(pic[1] - pic[0]) / HD_GPU_TICKS_PER_MS;
    overlap = (double)(d2[1] < d3[1] ? d2[1] : d3[1]) - (double)(d2[0] > d3[0] ? d2[0] : d3[0]);
    tl_overlap_ms += overlap > 0.0 ? overlap / HD_GPU_TICKS_PER_MS : 0.0; /* the passes together */
    if (tl_prev_pic[1] != 0 && tl_prev_pic_frame + 1u == tl_pic_frame) {
        /* the frame before's picture, against the 3D drawn after it */
        overlap = (double)(tl_prev_pic[1] < d3[1] ? tl_prev_pic[1] : d3[1]) -
                  (double)(tl_prev_pic[0] > d3[0] ? tl_prev_pic[0] : d3[0]);
        tl_pic_3d_ms += overlap > 0.0 ? overlap / HD_GPU_TICKS_PER_MS : 0.0;
        overlap = (double)d2[0] - (double)tl_prev_pic[1];
        tl_gap_ms += overlap > 0.0 ? overlap / HD_GPU_TICKS_PER_MS : 0.0; /* the GPU idle before the 2D */
    }
    overlap = (double)pic[1] - (double)d2[0];
    tl_span_ms += overlap > 0.0 ? overlap / HD_GPU_TICKS_PER_MS : 0.0; /* the 2D's start to the picture's end */
    fsr_frame_ms += overlap > 0.0 ? overlap / HD_GPU_TICKS_PER_MS : 0.0; /* FSRMASK's: the frame's total */
    ++fsr_frame_n;
    khdays_bench_add(BENCH_2D, (double)(d2[1] - d2[0]) / HD_GPU_TICKS_PER_MS);
    khdays_bench_add(BENCH_3D, (double)(d3[1] - d3[0]) / HD_GPU_TICKS_PER_MS);
    khdays_bench_add(BENCH_PIC, (double)(pic[1] - pic[0]) / HD_GPU_TICKS_PER_MS);
    khdays_bench_add(BENCH_SPAN, overlap > 0.0 ? overlap / HD_GPU_TICKS_PER_MS : 0.0);
    tl_prev_pic[0] = pic[0];
    tl_prev_pic[1] = pic[1];
    tl_prev_pic_frame = tl_pic_frame;
}

/* gpu_overlap's log line, with the timeline's every 300 pictures: the GPU idle between frames, and how often the CPU
 * still had to wait the picture before the HD sync's writes (an image it reads refilled, the block changed) */
static double overlap_idle_ms;
static unsigned overlap_idle_n;

static void overlap_log(void)
{
    double med = 0.0;
    int i, j;
    for (i = 1; i < tl_gap_samples; ++i) { /* insertion sort: 300 once every 300 frames */
        const double v = tl_gap_sorted[i];
        for (j = i; j > 0 && tl_gap_sorted[j - 1] > v; --j) {
            tl_gap_sorted[j] = tl_gap_sorted[j - 1];
        }
        tl_gap_sorted[j] = v;
    }
    if (tl_gap_samples > 0) {
        med = (tl_gap_samples & 1) != 0 ? tl_gap_sorted[tl_gap_samples / 2]
                                        : (tl_gap_sorted[tl_gap_samples / 2 - 1] + tl_gap_sorted[tl_gap_samples / 2]) / 2.0;
    }
    log_present("overlap: gpu_overlap %s: the GPU idle from a picture's end to the next frame's first pass mean %.2f "
                "med %.2f p95 %.2f ms (%u back-to-back frames); the CPU waited the picture: in the HD sync %u, "
                "before the picture %u (%.2f ms each)",
                khdays_switch_settings()->gpu_overlap ? "on" : "off", tl_gaps != 0 ? tl_gap_all_ms / tl_gaps : 0.0,
                med, tl_gap_samples > 0 ? tally_at(tl_gap_sorted, tl_gap_samples, 95) : 0.0, tl_gaps,
                khdays_overlap_waits(), overlap_idle_n, overlap_idle_n != 0 ? overlap_idle_ms * 1000.0 / overlap_idle_n : 0.0);
    tl_gaps = 0;
    tl_gap_samples = 0;
    tl_gap_all_ms = 0.0;
    overlap_idle_ms = 0.0;
    overlap_idle_n = 0;
}

/* hd_settle, its wait counted in the split (7); 1 */
/* wait_watch.h: what is left of each HD_SPLIT step after the marks inside it */
static const char *const ww_rest[7] = {"GPU's last picture", "HUD pictures", "HD pictures changed", "2D handed to the GPU",
                                       "3D rest", "picture", "present"};
void khdays_ww_step(const char *step)
{
    khdays_ww_mark(step, seconds_now() * 1000.0, khdays_switch_sys_thread_ms());
}

static int hd_settle_timed(void)
{
    khdays_ww_step("prepare");
    const double at = seconds_now();
    hd_settle();
    hd_split_ms[7] += seconds_now() - at;
    khdays_ww_step("GPU settle");
    return 1;
}

static int hd_on(void)
{
    const KhdaysSwitchSettings *settings = khdays_switch_settings();
    return settings->hd_picture && settings->gpu2d && settings->gpu3d && !khdays_onescreen_nx_given_up() &&
           !khdays_raster3d_nx_given_up();
}

/* The picture's N: the setting's, or the display's: handheld 4 (768 lines shrunk to 720 -- supersampled,
 * sharper than drawn at 720's own 3.75), docked 5 (960 lines, grown to 1080: 6 would cost the GPU 44% more);
 * the pictures are made for the largest of them. */
static int hd_scale_draw(void)
{
    const KhdaysSwitchSettings *settings = khdays_switch_settings();
    const int set = khdays_present_height() > 720 && settings->hd_scale_docked > 0 ? settings->hd_scale_docked
                                                                                   : settings->hd_scale;
    const int n = set > 0 ? set : khdays_present_height() > 720 ? 1080 / H : (720 + H - 1) / H;
    return n < 1 ? 1 : n > 6 ? 6 : n;
}

/* FSR3D (fsr3d.h): the picture composed at the display's game image (4 handheld: 1024 lines shrunk to 960x720; 6 docked:
 * 1152 to 1440x1080, by the present's plain linear stretch as for the 2D today), the 3D drawn at hd_scale_draw's N (the
 * settings' 3 / 4) and grown to it by EASU in raster3d's pack. fsr_cached is the frame's answer (hd_frame's start): the
 * ab turn must not change N between one call and the next of one frame. */
static int fsr_cached;
extern int khdays_switch_fsr3d_on(void); /* compose2d_deko3d.c: the setting, ab by lever_turn's bit 0 */

static int fsr_pic_scale(void)
{
    const int n = (khdays_present_height() + H - 1) / H;
    return n < 1 ? 1 : n > 6 ? 6 : n;
}

/* 1 when fsr3d is on this frame and has something to do (the 3D drawn finer than nothing, under the picture's N) */
static int fsr_wanted(void)
{
    const KhdaysSwitchSettings *settings = khdays_switch_settings();
    return settings->fsr3d != 0 && khdays_switch_fsr3d_on() && settings->hd_3d && hd_scale_draw() < fsr_pic_scale();
}

static int hd_scale(void)
{
    return fsr_cached ? fsr_pic_scale() : hd_scale_draw();
}

static unsigned fsr_fallbacks_seen, fsr_light_seen, fsr_draw_w, fsr_draw_h, fsr_tgt_w, fsr_tgt_h;

/* FSR3D's window line (compose2d_deko3d.c's flip calls it, before the turn: the window that just ran) */
void khdays_fsr3d_window_say(void)
{
    double easu_ms = 0.0, on_ms = 0.0, off_ms = 0.0;
    unsigned counts[4] = {0, 0, 0, 0};
    khdays_raster3d_nx_fsr3d_take(&easu_ms, counts);
    khdays_onescreen_nx_fsr3d_take(&on_ms, &off_ms);
    log_present("fsr3d: %s window, 3D %ux%u -> %ux%u (%s), EASU ms mean %.2f, picture ms mean %.2f (on) vs %.2f (off); "
                "frames grown by EASU %u, bilinear (the picture fell back the frame before) %u, drawn whole "
                "(native3d full_only / no pack) %u, not native %u",
                fsr_cached ? "on" : "off", fsr_draw_w, fsr_draw_h, fsr_tgt_w, fsr_tgt_h,
                khdays_present_height() > 720 ? "docked" : "handheld", easu_ms, on_ms, off_ms, counts[0], counts[1],
                counts[2], counts[3]);
    fsr_light_seen = 0;
}

/* FSRMASK's window line (compose2d_deko3d.c's flip calls it, before the turn: the window that just ran): the
 * upscale pass (the picture's grow to the screen) GPU ms by the way it grew -- masked on vs plain off -- and
 * the frame's total GPU span beside it */
void khdays_fsr_mask_window_say(void)
{
    double on_ms = 0.0, off_ms = 0.0;
    unsigned on_n = 0, off_n = 0;
    extern int khdays_switch_fsr_mask_on(void); /* compose2d_deko3d.c: the window that just ran's own way */
    khdays_present_fsr_mask_take(&on_ms, &off_ms, &on_n, &off_n);
    log_present("fsr_mask: %s window, upscale pass GPU ms mean %.2f (on) vs %.2f (off), the frame's total "
                "GPU ms mean %.2f",
                khdays_switch_fsr_mask_on() ? "on" : "off", on_n != 0u ? on_ms / (double)on_n : 0.0,
                off_n != 0u ? off_ms / (double)off_n : 0.0, fsr_frame_n != 0u ? fsr_frame_ms / (double)fsr_frame_n
                                                                              : 0.0);
    fsr_frame_ms = 0.0;
    fsr_frame_n = 0u;
}

/* The HD picture's N, for the game's own pictures (window_switch.c's khdays_host_frame_scale) */
static int hd_scale2d(void)
{
    const int set = khdays_switch_settings()->hd_2d_scale, n = hd_scale();
    return set > 0 && set < n ? set : n;
}

/* hd_2d_text: the text drawn apart at the picture's N, over a 2D composed coarser (compose2d_deko3d.c) */
static int text_apart(void)
{
    const KhdaysSwitchSettings *settings = khdays_switch_settings();
    return settings->hd_2d_text && settings->hd_2d_quads && hd_scale2d() < hd_scale();
}

/* The HD 2D's N, for the game's own pictures (window_switch.c's khdays_host_frame_scale): its text and HUD
 * drawn at the size compose2d reads them; with hd_2d_text at the picture's, for the text drawn apart */
int khdays_onescreen_switch_hd_scale(void)
{
    return text_apart() ? hd_scale() : hd_scale2d();
}


#define HD_2D_POLYS 64 /* a menu's 3D at most (the load menu's 1), the field's hundreds */

static int hd_largest(void)
{
    const KhdaysSwitchSettings *settings = khdays_switch_settings();
    const int set = settings->hd_scale, docked = settings->hd_scale_docked;
    const int handheld_n = set > 0 ? set : (720 + H - 1) / H;
    const int docked_n = docked > 0 ? docked : set > 0 ? set : 1080 / H;
    const int n = handheld_n > docked_n ? handheld_n : docked_n;
    return settings->fsr3d != 0 && n < 6 ? 6 : n; /* fsr3d: the picture at 4 / 6 (fsr_pic_scale) in its on windows */ /* either mode's, switched to while playing */
}

static uint32_t word_at(const uint8_t *io, unsigned at)
{
    return (uint32_t)io[at] | (uint32_t)io[at + 1] << 8 | (uint32_t)io[at + 2] << 16 | (uint32_t)io[at + 3] << 24;
}

/* The picture `one` says made on the GPU and shown: the 2D its shapes read composed (compose2d), the 3D drawn
 * and left unfinished (raster3d), then onescreen.comp over both at N -- gfx_render.c's one-screen pass, its
 * parameters as it fills them. 0: not made (the CPU's pass makes this one). */
static int hd_frame(const KhdaysFramePackage *p, const KhdaysOneScreenDraw *one, int columns)
{
    const int settled = hd_settle_timed(); /* hd_pipeline's: deferred past prepare to here */
    fsr_cached = fsr_wanted(); /* FSR3D: before every hd_scale of this frame */
    const int upper = p->upper;
    const uint32_t *desc_upper = p->desc2d[upper], *desc_lower = p->desc2d[upper ^ 1];
    const int has3d = (p->wants & KHDAYS_WANT_3D) && p->info[0].is3d && one->hide3d_all == 0;
    const unsigned need = engines_read(one, upper);
    const int scale = hd_scale();
    const double at = seconds_now();
    KhdaysOneScreenNxParams op;
    KhdaysOneScreenNxPicture made;
    unsigned current = 0;
    int drawn = 0;
    const int scale3d = khdays_switch_settings()->hd_3d ? khdays_raster3d_nx_scale(&p->list3d, scale) : 1;
    /* the 2D at N (the mods' HD tiles and elements sharp) where it costs little: a menu, its 3D a few
     * polygons; the field's 2D (recomposed each frame, 16 times the dots at 4x) stays the DS's */
    const int hd_2d = khdays_switch_settings()->hd_2d;
    const int scale2d = (hd_2d == 2 || (hd_2d && (!has3d || p->list3d.npolys <= HD_2D_POLYS))) &&
                                !khdays_compose2d_nx_slow()
                            ? hd_scale2d()
                            : 1;
    const int overlap = khdays_switch_settings()->gpu_overlap;

    double split = at;
    (void)settled;
#define HD_SPLIT(k)                                \
    do {                                           \
        const double now_ = seconds_now();         \
        hd_split_ms[k] += now_ - split;            \
        split = now_;                              \
        khdays_ww_step(ww_rest[k]);                \
    } while (0)

    drop_early_3d();
    /* the last picture made: what it read (the 2D's and the 3D's images, the HD buffer) may be written. gpu_overlap:
     * not waited here -- the 2D's and the 3D's queues wait it on the GPU, the HD sync on the CPU only before writing
     * what it reads (overlap_switch.h); the CPU waits it below, before the picture's own buffers */
    if (!overlap && !khdays_onescreen_nx_idle()) {
        return 0;
    }
    HD_SPLIT(0);
    khdays_bench_frame();
    void khdays_mem_tick(void); /* memory_switch.c: the mem: line every 5 minutes (step 0) */
    khdays_mem_tick();
    hd_timeline_take(); /* the frame before's 2D and 3D: their fences waited (hd_settle) */
    if (!overlap) {
        hd_timeline(); /* and its picture's */
    }
    const int seq_gpu = khdays_sequence_nx_gpu_on();
    if (!seq_gpu) {
        khdays_sequence_nx_draw(p);
    }
    HD_SPLIT(1);
    khdays_hd_nx_sync(p);
    HD_SPLIT(2);
    if (seq_gpu) {
        khdays_sequence_nx_gpu(p); /* into the places the sync just made, the GPU idle */
        HD_SPLIT(1);
    }
    khdays_compose2d_nx_text_next(text_apart() ? scale : 0);
    b_pieces_window(p, columns, 0, one); /* PARTIAL2D step 3: engine B's one-screen window */
    if (!khdays_compose2d_nx_submit(p, need, &current, scale2d)) {
        ++hd_fallbacks;
        return 0;
    }
    hd_unsettled_2d = 1;
    HD_SPLIT(3);
    if (khdays_compose2d_nx_slice_hold()) {
        /* TAIL2D's gpu2d_slice: a half-composed 2D is in flight -- the picture is held (the last
         * complete one stays shown: never a half-updated one) until next frame's submit completes the
         * slice. The band's dispatch is waited here (the next submit rewrites the fixed pool it reads)
         * and the 3D raster and the present sit out: next frame redraws both */
        const double at_hold = seconds_now();
        khdays_compose2d_nx_wait(NULL, NULL); /* (hd_frame's `split` is its timing variable, not the CPU's two sources) */
        hd_unsettled_2d = 0;
        hd_wait_2d_ms += seconds_now() - at_hold;
        return 1;
    }
    if (has3d) {
        KhdaysG3dList placed;
        khdays_raster3d_nx_unfinished(1);
        khdays_raster3d_nx_after(khdays_switch_settings()->hd_serial || khdays_switch_settings()->gpu3d_probe
                                     ? khdays_compose2d_nx_fence()
                                     : NULL);
        {
            /* FSR3D: the 3D drawn at the setting's N into the picture's N targets; a picture that fell back last frame
             * (animated pieces, a heavy frame: hd_fallbacks moved) is grown by the cheaper bilinear pack, counted */
            const int light = hd_fallbacks != fsr_fallbacks_seen;
            fsr_fallbacks_seen = hd_fallbacks;
            khdays_raster3d_nx_fsr3d(fsr_cached && scale3d > 1 ? hd_scale_draw() : 0, light);
            fsr_light_seen += fsr_cached && scale3d > 1 && light;
            fsr_draw_w = (unsigned)columns * (unsigned)(fsr_cached && scale3d > 1 ? hd_scale_draw() : scale3d);
            fsr_tgt_w = (unsigned)columns * (unsigned)scale3d;
            fsr_draw_h = (unsigned)H * (unsigned)(fsr_cached && scale3d > 1 ? hd_scale_draw() : scale3d);
            fsr_tgt_h = (unsigned)H * (unsigned)scale3d;
        }
        drawn = khdays_raster3d_nx_submit(p, placed_list(&p->list3d, columns, &placed), columns,
                                          columns > W ? (columns - W) / 2 : 0, scale3d);
        khdays_raster3d_nx_unfinished(0);
        hd_unsettled_3d = drawn;
    }
    if ((need & ~current) != 0 || (has3d && !drawn)) {
        hd_settle();
        ++hd_fallbacks;
        return 0;
    }
    HD_SPLIT(4);
    if (overlap) {
        /* the last picture, its next frame's 2D and 3D already queued behind it: waited now (onescreen_nx_draw
         * would), its stamps then read */
        const double idle_at = seconds_now();
        const int was = khdays_overlap_armed();
        if (!khdays_onescreen_nx_idle()) {
            hd_settle();
            ++hd_fallbacks;
            return 0;
        }
        if (was) {
            overlap_idle_ms += seconds_now() - idle_at;
            ++overlap_idle_n;
        }
        hd_timeline();
        HD_SPLIT(0);
    }

    khdays_onescreen_nx_fsr3d_window(fsr_cached);
    memset(&op, 0, sizeof(op));
    op.scale = (uint32_t)scale;
    op.width = (uint32_t)(columns * scale);
    op.height = (uint32_t)(H * scale);
    op.has3d = (uint32_t)drawn;
    op.scale2d = (uint32_t)scale2d; /* compose2d's screens: at N, or the DS's own */
    op.cull = (uint32_t)khdays_switch_settings()->hd_cull;
    op.shape_cache = khdays_switch_settings()->shape_cache ? 1u : 0u;
    op.piece_cache = khdays_switch_settings()->piece_cache ? 1u : 0u;
    op.key_cache = khdays_switch_settings()->key_cache ? 1u : 0u;
    op.scale3d = (uint32_t)scale3d; /* raster3d's 3D: at N, or the DS's read at its nearest texel */
    op.width3d = (uint32_t)(columns * scale3d);
    op.height3d = (uint32_t)(H * scale3d);
    if (drawn) {
        op.disp3dcnt = p->disp3dcnt;
        op.swap_params = p->list3d.swap_params;
        op.clear_color = word_at(p->io3d, 0x50);
        op.clear_depth = word_at(p->io3d, 0x54);
        op.fog_color = word_at(p->io3d, 0x58);
        op.fog_offset = word_at(p->io3d, 0x5c);
        for (int i = 0; i < 4; ++i) {
            op.edge_colors[i] = word_at(p->io3d, 0x30 + 4u * (unsigned)i);
        }
        for (int i = 0; i < 8; ++i) {
            op.fog_table[i] = word_at(p->io3d, 0x60 + 4u * (unsigned)i);
        }
    }
    op.shape_count = (uint32_t)(one->shapes != NULL ? one->shape_count : 0);
    op.frame = (uint32_t)one->frame;
    op.rule = (uint32_t)one->rule;
    op.masters = (desc_upper[KD_MASTER] & 0xffffu) | (desc_lower[KD_MASTER] & 0xffffu) << 16;
    op.backdrop = frame_colour(one->frame == (int)KOS_UPPER ? desc_upper : desc_lower, p->io3d);
    op.a_upper = upper == 0 ? 1u : 0u;
    op.hide3d = one->hide3d_all ? 1u : 0u;
    {
        /* a polygon drawn over all the 2D (KHDAYS_G3D_OVER_2D): the picture's lean pass off this
         * frame, a shown shape then blends such a 3D over it (ko_pixel's walk) */
        uint32_t over = 0u;
        for (int i = 0; i < p->list3d.npolys && over == 0u; ++i) {
            over = (p->list3d.polys[i].flags & KHDAYS_G3D_OVER_2D) != 0 ? 1u : 0u;
        }
        op.over2d = over;
    }
    if (one->backdrop != NULL && one->backdrop_w > 0 && one->backdrop_h > 0) {
        /* covering the picture (or inside it: backdrop_fit), its aspect kept, held at its anchor */
        const int pw = one->picture_w > 0 ? one->picture_w : one->backdrop_w;
        const int ph = one->picture_h > 0 ? one->picture_h : one->backdrop_h;
        const float sw = (float)op.width / (float)pw, sh = (float)op.height / (float)ph;
        const float s = (sw > sh) != (one->backdrop_fit != 0) ? sw : sh;
        op.backdrop_w = (uint32_t)one->backdrop_w;
        op.backdrop_h = (uint32_t)one->backdrop_h;
        op.backdrop_scale = s;
        op.backdrop_x = ((float)op.width - (float)pw * s) * one->backdrop_ax;
        op.backdrop_y = ((float)op.height - (float)ph * s) * one->backdrop_ay;
        if (one->animated) {
            op.animated = 1u;
            op.piece_count = (uint32_t)(one->pieces != NULL ? one->piece_count : 0);
            op.backdrop = one->ground & 0xffffffu;
        }
    }
    { /* CUT3D (gpu3d_trim): the picture remade only when an input moved; identical inputs take the
       * kept picture's image, slot and fences back through the present (present60's re-present
       * contract: the slot's `done` re-signals, the pass waits it before drawing there again) */
        KhdaysOneScreenNxParams op_copy = op; /* the draw sets op.lists: the guard keeps the pre-draw bytes */
        KhdaysTrimPicInputs in;
        int kept_pic = 0;
        memset(&in, 0, sizeof in);
        in.p = p;
        in.one = one;
        in.params = &op_copy;
        in.params_len = (uint32_t)sizeof op_copy;
        in.window = khdays_switch_ab_turn();
        in.largest = hd_largest();
        in.settings = khdays_switch_settings();
        in.settings_len = (uint32_t)sizeof *khdays_switch_settings();
        in.has3d_images = drawn != 0;
        in.hd_changes = khdays_hd_nx_changes();
        in.hd_layout = khdays_hd_nx_layout();
        if (khdays_switch_gpu3d_trim_on() && trim_made_ok && khdays_gpu3d_trim_pic_same(&in)) {
            made = trim_made;
            kept_pic = 1;
        } else if (!khdays_onescreen_nx_draw(&op, one, khdays_compose2d_nx_image(upper),
                                             khdays_compose2d_nx_image(upper ^ 1),
                                             drawn ? khdays_raster3d_nx_image(0) : NULL,
                                             drawn ? khdays_raster3d_nx_image(1) : NULL,
                                             khdays_compose2d_nx_text(upper, scale),
                                             khdays_compose2d_nx_text(upper ^ 1, scale), khdays_compose2d_nx_fence(),
                                             drawn ? khdays_raster3d_nx_fence() : NULL, hd_largest(), &made)) {
            hd_settle();
            ++hd_fallbacks;
            return 0;
        } else if (khdays_switch_gpu3d_trim_on()) {
            trim_made = made;
            trim_made_ok = 1;
            khdays_gpu3d_trim_pic_keep(&in);
        }
        khdays_gpu3d_trim_note_pic(kept_pic);
    }
    HD_SPLIT(5);
    if (overlap) {
        khdays_overlap_arm(one->shapes, one->shapes != NULL ? one->shape_count : 0, made.ready,
                           khdays_onescreen_nx_idle);
    }
    tl_had_2d = khdays_compose2d_nx_fence() != NULL; /* this frame's 2D dispatched: its stamps then its */
    tl_had_3d = drawn != 0;
    tl_had_pic = 1;
    tl_pic_frame = tl_window_frame;
    last_has3d = has3d | (p->info[0].is3d ? 2 : 0) | ((p->wants & KHDAYS_WANT_3D) ? 4 : 0) | (one->hide3d_all ? 8 : 0);
    last_npolys = p->list3d.npolys;

    /* the room change's wipe (pass_and_present's): only the picture inside its quad drawn */
    find_wipe(has3d && p->field_wipe && one->frame == (int)KOS_UPPER && p->upper == 0 ? &p->list3d : NULL);
    if (wipe_next.on != wipe.on) {
        log_present(wipe_next.on ? "field wipe: the room change's quad found: the widescreen beside it made black"
                                 : "field wipe: over");
    }
    wipe = wipe_next;
    {
        const float ds0 = ((float)columns - (float)W) / 2.0f;
        const float clip[4] = {(ds0 + wipe.x0) / (float)columns, wipe.y0 / (float)H, (ds0 + wipe.x1) / (float)columns,
                               wipe.y1 / (float)H};
        if (khdays_present_one_gpu(made.image, made.width, made.height, made.slot, columns, scale, made.ready,
                                   made.done, wipe.on ? clip : NULL)) {
            khdays_onescreen_nx_shown(made.slot);
        }
    }
    HD_SPLIT(6);
#undef HD_SPLIT
    hd_ms += seconds_now() - at;
    hd_ds_size += drawn && scale > 1 && scale3d == 1 && khdays_switch_settings()->hd_3d;
    if (++hd_frames % 300 == 0) {
        if (hd_ds_size != 0) {
            log_present("hd: the 3D in the DS's dots in %u of these 300 pictures", hd_ds_size);
            hd_ds_size = 0;
        }
        static uint64_t filled_said;
        const uint64_t filled_now = khdays_hd_nx_filled_bytes();
        log_present("hd: the window thread's split (ms each): GPU idle wait %.1f, sequences %.1f, HD pictures "
                    "upload %.1f (%.2f MB), 2D submit %.1f, 3D submit %.1f, picture %.1f, present %.1f",
                    hd_split_ms[0] / 0.3, hd_split_ms[1] / 0.3, hd_split_ms[2] / 0.3,
                    (double)(filled_now - filled_said) / 300.0 / 1048576.0, hd_split_ms[3] / 0.3,
                    hd_split_ms[4] / 0.3, hd_split_ms[5] / 0.3, hd_split_ms[6] / 0.3);
        filled_said = filled_now;
        log_present("hd: and before it: 2D and 3D settle wait %.1f (the 2D %.1f, the 3D %.1f), prepare %.1f "
                    "(hd_pipeline %s); the whole frame %.1f",
                    hd_split_ms[7] / 0.3, hd_wait_2d_ms / 0.3, hd_wait_3d_ms / 0.3, hd_split_ms[8] / 0.3,
                    khdays_switch_settings()->hd_pipeline ? "on" : "off", hd_split_ms[9] / 0.3);
        hd_wait_2d_ms = hd_wait_3d_ms = 0.0;
        if (tl_samples != 0) {
            log_present("hd: the GPU's own timeline (ms each of %u): 2D %.1f, 3D %.1f, picture %.1f; the 2D and the "
                        "3D overlapping %.1f, the picture and the 3D after it %.1f; the 2D's start to the "
                        "picture's end %.1f, the GPU idle before the 2D %.1f", tl_samples,
                        tl_2d_ms / (double)tl_samples, tl_3d_ms / (double)tl_samples,
                        tl_pic_ms / (double)tl_samples, tl_overlap_ms / (double)tl_samples,
                        tl_pic_3d_ms / (double)tl_samples, tl_span_ms / (double)tl_samples,
                        tl_gap_ms / (double)tl_samples);
            tl_samples = 0;
            tl_2d_ms = tl_3d_ms = tl_pic_ms = tl_overlap_ms = tl_pic_3d_ms = tl_span_ms = tl_gap_ms = 0.0;
        }
        overlap_log();
        memset(hd_split_ms, 0, sizeof(hd_split_ms));
        log_present("hd: %u pictures at %dx (%dx%d), %.1f ms each on the window thread, %u by the CPU instead, "
                    "%d columns, %d shapes, 3d flags %x, %d polys",
                    hd_frames, scale, columns * scale, H * scale, hd_ms / 300.0 * 1000.0, hd_fallbacks, columns,
                    one->shape_count, last_has3d, last_npolys);
        hd_ms = 0.0;
        hd_fallbacks = 0;
    }
    return 1;
}

/* The window thread's one-screen frame: the package the newest finished one, taken under the
 * mailbox's swap (window_switch.c). What the composition says the frame is decides the present's
 * path: a picture of one screen made here, or both screens self-composed as they are. */
static void switch_frame(const KhdaysFramePackage *p);

/* tt_test: a picture's 3D by its counts, its camera and a few of its corners */
static uint32_t tt_signature(const KhdaysG3dList *l)
{
    uint32_t h = 2166136261u;
    const uint8_t *b = (const uint8_t *)l->camera;
    const int n = l->nverts, step = n > 64 ? n / 64 : 1;
    h = (h ^ (uint32_t)l->npolys) * 16777619u;
    h = (h ^ (uint32_t)n) * 16777619u;
    for (size_t i = 0; i < sizeof(l->camera); ++i) {
        h = (h ^ b[i]) * 16777619u;
    }
    for (int v = 0; l->verts != NULL && v < n; v += step) {
        b = (const uint8_t *)&l->verts[v];
        for (size_t i = 0; i < sizeof(l->verts[v]); ++i) {
            h = (h ^ b[i]) * 16777619u;
        }
    }
    return h;
}

static void tt_say(const char *line)
{
    log_present("%s", line);
}

/* SLOWFRAME: a window frame over SLOW_FRAME_MS says where its time went (15 Dec session: 12 frames of 450 ms in
 * 5 s with the GPU idle and the window thread 97% busy, and the 300-picture split line never came, 300
 * pictures taking 2 minutes). The steps' own clocks are the HD_SPLIT ones (hd_frame) plus the CPU path's
 * three calls; `slow_path` says which way the frame went. At most 40 lines a session, 2 s apart
 * (slow_watch.h). Counted only: nothing here changes a picture. */
#define SLOW_FRAME_MS 100.0
static int slow_path; /* 1 hd_frame made the picture, 2 the CPU's compose, 3 the two screens whole, 4 early returns */
static double slow_cpu_ms[3]; /* b_pieces_window + stage_package, compose_picture, pass_and_present (seconds) */
static KhdaysSlowLimiter slow_limiter;

void khdays_onescreen_switch_frame(const KhdaysFramePackage *p)
{
    const double at = seconds_now();
    const int tt = khdays_switch_settings()->tt_test;
    const double tt_ran = tt ? khdays_switch_sys_thread_ms() : 0.0;
    double before[10], before_cpu[3], before_wait[2];
    unsigned i;
    for (i = 0; i < 10; ++i) {
        before[i] = hd_split_ms[i];
    }
    for (i = 0; i < 3; ++i) {
        before_cpu[i] = slow_cpu_ms[i];
    }
    before_wait[0] = hd_wait_2d_ms;
    before_wait[1] = hd_wait_3d_ms;
    slow_path = 4;
    khdays_switch_sys_threads_look(NULL, 0);
    khdays_ww_begin(at * 1000.0, khdays_switch_sys_thread_ms());
    switch_frame(p);
    {
        char steps[300], who[300];
        if (khdays_ww_end(seconds_now() * 1000.0, khdays_switch_sys_thread_ms(), steps, (int)sizeof(steps))) {
            khdays_switch_sys_threads_look(who, (int)sizeof(who));
            log_present("wait_watch: frame %u, %.1f ms: %s | ran meanwhile: %s", tl_window_frame,
                        (seconds_now() - at) * 1000.0, steps, who);
        }
    }
    {
        const double cost = (seconds_now() - at) * 1000.0;
        hd_split_ms[9] += seconds_now() - at;
        if (tt) {
            KhdaysTtFrame f = {.at = at, .cost = cost, .signature = tt_signature(&p->list3d), .number = p->frame,
                               .polys = (unsigned)p->list3d.npolys};
            const double ran = khdays_switch_sys_thread_ms();
            f.busy = tt_ran < 0.0 || ran < 0.0 ? -1.0 : ran - tt_ran;
            for (i = 0; i < TT_PARTS; ++i) {
                /* (the 300-picture line sets them to 0 mid-frame: that one's part is not known) */
                f.part[i] = hd_split_ms[i] >= before[i] ? (hd_split_ms[i] - before[i]) * 1000.0 : 0.0;
            }
            khdays_tt_frame(&f, tt_say);
        }
        if (khdays_slow_say(&slow_limiter, at, cost, SLOW_FRAME_MS, 2.0, 40u)) {
            double d[10], c[3], rest;
            for (i = 0; i < 10; ++i) {
                d[i] = (hd_split_ms[i] - before[i]) * 1000.0;
            }
            for (i = 0; i < 3; ++i) {
                c[i] = (slow_cpu_ms[i] - before_cpu[i]) * 1000.0;
            }
            rest = cost - d[8] - d[0] - d[1] - d[2] - d[3] - d[4] - d[5] - d[6] - d[7] - c[0] - c[1] - c[2];
            log_present("hd: slow window frame %.0f ms (frame %u, path %d: 1 hd_frame, 2 CPU compose, 3 both whole, "
                        "4 early): GPU idle wait %.1f, sequences %.1f, upload %.1f, 2D submit %.1f, 3D submit %.1f, "
                        "picture %.1f, present %.1f, settle %.1f (2D %.1f, 3D %.1f), prepare %.1f; CPU path: pieces "
                        "%.1f, compose %.1f, pass %.1f; unattributed %.1f; %d polys, wide %.2f, upper %d, "
                        "wants %x",
                        cost, tl_window_frame, slow_path, d[0], d[1], d[2], d[3], d[4], d[5], d[6], d[7],
                        (hd_wait_2d_ms - before_wait[0]) * 1000.0, (hd_wait_3d_ms - before_wait[1]) * 1000.0, d[8],
                        c[0], c[1], c[2], rest, (int)p->list3d.npolys,
                        (double)p->list3d.widen, (int)p->upper, (unsigned)p->wants);
        }
    }
}

static void switch_frame(const KhdaysFramePackage *p)
{
    int columns, staged = 0, submitted = 0;
    const int pipelined = khdays_switch_settings()->hd_pipeline && hd_on();
    double prepare_at;
    ++tl_window_frame;
    spikes_frame(p); /* SPIKES: counted only */
    frame_interp_note(p); /* job 3, data only: pair this frame's list3d with the last, on every present path
                           * (the HD picture path never stages a package, so this is the one place that sees
                           * every game frame) */
    if (khdays_switch_settings()->hd_picture && khdays_switch_settings()->hd_3d) {
        khdays_raster3d_nx_largest(hd_largest()); /* before raster3d makes its targets */
    }
    if (khdays_switch_settings()->hd_picture && khdays_switch_settings()->hd_2d) {
        khdays_compose2d_nx_largest(hd_largest()); /* before compose2d makes its images */
    }
    /* hd_pipeline: the last frame's GPU 2D and 3D waited for only where this one's writes what they read (hd_frame,
     * or below before the CPU's own paths), so the CPU's prepare runs while the GPU still draws */
    if (!pipelined) {
        hd_settle_timed();
    }
    if (!(p->wants & KHDAYS_WANT_2D) || !(p->wants & KHDAYS_WANT_SITUATION)) {
        hd_settle();
        /* the records are not in (the host's own fallback mail, or a host not asking): the
         * reference's composed screens are what there is */
        khdays_onescreen_switch_flush();
        khdays_present_frame(p->screens[p->upper], p->screens[p->upper ^ 1]);
        return;
    }
    {
        const int wide = (int)lroundf((double)p->list3d.widen * W);
        columns = wide > W ? wide : W;
        if (columns > MAX_COLUMNS) {
            columns = MAX_COLUMNS;
        }
        columns &= ~1;
    }
    /* a picture pending (the last one-screen frame's): this package's 2D to the GPU first, guessed a
     * picture by the last situation, so the pass runs while the GPU composes; prepare (below) reuses
     * the storage the pending pass reads, so it waits for the pass */
    if (pipelined && pending) {
        hd_settle(); /* the flush's pass (below) */
    }
    if (pending && khdays_switch_settings()->gpu2d && !hd_on() && khdays_onescreen_makes_picture(p)) {
        b_pieces_window(p, columns, 1, NULL); /* the guess's composition is not this frame's: whole as before */
        submitted = stage_package(p, engines_read(&draw, p->upper)); /* the last composition's guess */
        staged = 1;
        early_3d(p, columns);
    }
    khdays_onescreen_switch_flush();
    if (pipelined && !khdays_sequence_nx_gpu_on()) {
        /* the KH2 HUD's pictures: the CPU's own memory (hd_frame's sync copies them), drawn while the GPU works */
        const double at = seconds_now();
        khdays_sequence_nx_draw(p);
        hd_split_ms[1] += seconds_now() - at;
    }
    prepare_at = seconds_now();
    khdays_onescreen_prepare(p, columns, &composition, &draw);
    draw.no_quads = p->situation.tutorial || p->situation.movie; /* PICRASTER: these scenes keep today's pass */
    hd_split_ms[8] += seconds_now() - prepare_at;
    /* the HUD's place on this frame's picture: the composition's 3D shapes, and the package's own
     * native 3D sequence images (a placed image's anchor is its box) */
    hud_shapes = composition.shapes3d;
    hud_shape_count = composition.shape3d_count;
    hud_programs = p->sequence3d_images;
    lower_whole = composition.lower_whole;
    comp_diag[0] = composition.screens;
    comp_diag[1] = composition.hide3d_all;
    comp_diag[2] = composition.shape3d_count;
    {
        unsigned states = 0;
        khdays_onescreen_situation_diag(&comp_diag[3], &states); /* KHDAYS_SIT_* the layout was chosen for */
        comp_diag[14] = (int)states;
    }
    comp_diag[4] = (int)p->situation.engine_swaps;
    comp_diag[5] = (int)p->situation.master[0];
    comp_diag[6] = (int)p->situation.master[1];
    comp_diag[7] = p->upper;
    comp_diag[8] = (int)p->desc2d[0][KD_MASTER];
    comp_diag[9] = (int)p->desc2d[1][KD_MASTER];
    comp_diag[10] = composition.lower_whole;
    comp_diag[11] = composition.shape_count;
    comp_diag[12] = composition.brightness;
    comp_diag[13] = (int)p->situation.bldcnt[0] | ((int)p->situation.bldalpha[0] << 16);
    comp_diag[15] = composition.hide3d_all | (composition.backdrop != NULL ? 2 : 0) | (composition.animated ? 4 : 0) |
                    (p->situation.movie ? 8 : 0) | (p->situation.pause_mode ? 16 : 0);
    /* the card whole with its 3D in it: engine A composed so (the GPU's compose from the next submit on), and the
     * game's thread told to draw the software 3D's picture for it (KHDAYS_WANT_LAYER3D, window_switch.c) -- the
     * Switch's compose reads no raster targets, the 3D comes to it from layer3d */
    khdays_compose2d_nx_whole_a(lower_whole);
    if (composition.screens == KHDAYS_SCREENS_UPPER || composition.screens == KHDAYS_SCREENS_LOWER) {
        if (one_made && !khdays_onescreen_makes_picture(p)) {
            drop_early_3d();
            if (submitted) {
                khdays_compose2d_nx_wait(split[0], split[1]); /* the guess was wrong: the GPU's 2D unused */
            }
            return; /* this VBlank's 3D is the other screen's: the last picture stays shown */
        }
        if (hd_on() && !staged) {
            slow_path = 1;
            if (hd_frame(p, &draw, columns)) {
                one_made = 1;
                return;
            }
            slow_path = 2;
            khdays_onescreen_nx_idle(); /* the CPU's pass below writes what the GPU's may still read */
        }
        hd_settle(); /* (hd_pipeline's: not yet, when hd_frame was not tried) */
        slow_path = 2;
        if (!staged) {
            const double cpu_at = seconds_now();
            b_pieces_window(p, columns, 0, &draw); /* PARTIAL2D step 3: engine B's one-screen window */
            submitted = stage_package(p, engines_read(&draw, p->upper)); /* this composition's */
            slow_cpu_ms[0] += seconds_now() - cpu_at;
        }
        {
            const double cpu_at = seconds_now();
            const int held = compose_picture(p, &draw, columns, submitted);
            slow_cpu_ms[1] += seconds_now() - cpu_at;
            if (held) {
                one_made = 1;
                return; /* gpu2d_slice: the picture held -- the last complete one stays shown */
            }
        }
        one_made = 1;
        pending = 1;
        if (!khdays_switch_settings()->gpu2d || hd_on()) {
            const double cpu_at = seconds_now();
            pass_and_present(); /* nothing to overlap the pass with: no picture's delay */
            slow_cpu_ms[2] += seconds_now() - cpu_at;
        }
        return;
    }
    slow_path = 3;
    drop_early_3d();
    hd_settle();
    if (submitted) {
        khdays_compose2d_nx_wait(split[0], split[1]); /* the guess was wrong: the GPU's 2D unused */
    }
    /* the two screens as they are (side by side, stacked): self-composed, the reference not
     * drawing them while the wants are on */
    {
        static double whole_ms, present_ms;
        static unsigned whole_frames;
        const double at = seconds_now();
        double composed_at;
        package_pages(p);
        whole_compose(p);
        composed_at = seconds_now();
        khdays_present_frame_side(whole_screens[p->upper], whole_screens[p->upper ^ 1],
                                  composition.screens == KHDAYS_SCREENS_SIDE_BY_SIDE);
        whole_ms += composed_at - at;
        present_ms += seconds_now() - composed_at;
        if (++whole_frames % 120 == 0) {
            log_present("two: %u frames of both screens whole, compose %.1f present %.1f ms each; of 120, kept as "
                        "drawn: engine A %u, engine B %u", whole_frames, whole_ms / 120.0 * 1000.0,
                        present_ms / 120.0 * 1000.0, whole_kept[0], whole_kept[1]);
            whole_kept[0] = whole_kept[1] = 0;
            whole_ms = present_ms = 0.0;
        }
    }
}
