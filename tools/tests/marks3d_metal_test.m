/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* seq_marks: the shipped marks3d.comp.glsl (one polygon a dispatch, over marks3d.h's parameters and tiles) against the
 * shipped raster3d.comp.glsl resumed over the same targets, on this Mac's GPU: both targets word for word, over random
 * polygons (markers and depth-tested ones, flat and in perspective, three to seven corners), random programs (over, add,
 * subtract, depth masks, plain and textured quads) and every scale. A capture (MARKS_REAL: program after program, the
 * first 16 bytes the atlas's width and height) is drawn as the game draws its marks, and timed.
 * It proves the shader's algebra, not the Switch's compiler (uam). marks3d_metal_test.sh builds it. */
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <stddef.h>
#include "host/switch/marks3d.h"
#include "host/switch/raster3d_work.h"

enum { COLUMNS = 344, ROWS = 192, TILES_X = 43, TILES_Y = 24, POLYS = 6, ATLASES = 3 };
typedef struct {
    uint32_t scale, width, height, disp3dcnt, swap_params, tiles_x, tiles_y, alpha_ref, clear_color, clear_depth, smooth;
    int32_t origin_x;
    uint32_t fine, npolys, nverts, entries, resume, unused0, unused1, unused2, toon[16];
} Params;

static id<MTLDevice> dev;
static id<MTLCommandQueue> queue;
static id<MTLComputePipelineState> pso[2];
static uint32_t seed = 1;
static uint32_t rnd(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    return seed ^= seed << 5;
}
static float between(float a, float b)
{
    return a + (b - a) * (float)(rnd() & 0xffffffu) / 16777215.0f;
}
static id<MTLComputePipelineState> pipeline(const char *path)
{
    NSError *err = nil;
    NSString *src = [NSString stringWithContentsOfFile:@(path) encoding:NSUTF8StringEncoding error:&err];
    MTLCompileOptions *opt = [MTLCompileOptions new];
    opt.mathMode = MTLMathModeSafe;
    id<MTLLibrary> lib = src ? [dev newLibraryWithSource:src options:opt error:&err] : nil;
    id<MTLComputePipelineState> p =
        lib ? [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"main0"] error:&err] : nil;
    if (p == nil) {
        printf("%s: %s\n", path, err.localizedDescription.UTF8String);
        exit(2);
    }
    return p;
}
static id<MTLTexture> target(int w, int h, const uint32_t *from)
{
    MTLTextureDescriptor *d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR32Uint
                                                                                 width:(NSUInteger)w
                                                                                height:(NSUInteger)h
                                                                             mipmapped:NO];
    d.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
    d.storageMode = MTLStorageModeShared;
    id<MTLTexture> t = [dev newTextureWithDescriptor:d];
    [t replaceRegion:MTLRegionMake2D(0, 0, (NSUInteger)w, (NSUInteger)h) mipmapLevel:0 withBytes:from bytesPerRow:(NSUInteger)w * 4];
    return t;
}
static id<MTLBuffer> buffer(const void *from, size_t bytes)
{
    return [dev newBufferWithBytes:from length:bytes options:MTLResourceStorageModeShared];
}

/* one scene */
static KhdaysSequenceImage programs[KSI_3D_PROGRAMS];
static KhdaysG3dPolygon polys[POLYS];
static KhdaysG3dVertex verts[POLYS * KHDAYS_MARKS_VERTS];
static KhdaysG3dList list;
static id<MTLBuffer> hd;

static void number(KhdaysSequenceImage *im, uint32_t at, float v)
{
    memcpy(&im->words[at], &v, 4);
}
static void random_program(KhdaysSequenceImage *im, uint32_t token)
{
    const uint32_t quads = 1u + rnd() % (rnd() % 8u == 0u ? KSI_MAX_QUADS : 14u);
    const float w = between(20, 260), h = between(20, 260);
    memset(im, 0, sizeof(*im));
    im->words[KSI_OUTPUT] = token;
    im->words[KSI_ATLAS] = rnd() % ATLASES;
    im->words[KSI_LOGICAL_W] = 64;
    im->words[KSI_LOGICAL_H] = 32;
    im->words[KSI_WIDTH] = (uint32_t)w;
    im->words[KSI_HEIGHT] = (uint32_t)h;
    im->words[KSI_COUNT] = quads;
    number(im, KSI_VIEW_X, between(0, w));
    number(im, KSI_VIEW_Y, between(0, h));
    number(im, KSI_SCALE, between(0.4f, 2.0f));
    for (uint32_t q = 0; q < quads; ++q) {
        const uint32_t base = KSI_HEADER + q * KSI_QUAD_WORDS;
        const float x = between(-w, w), y = between(-h, h), a = between(0, 6.3f), l = between(4, w), t = between(4, h);
        const float ax = cosf(a) * l, ay = sinf(a) * l, bx = -sinf(a) * t, by = cosf(a) * t;
        const float u = between(0, 60), v = between(0, 30), du = between(-60, 60), dv = between(-30, 30);
        const float corner[4][4] = {{x, y, u, v}, {x + ax, y + ay, u + du, v}, {x + bx, y + by, u, v + dv},
                                    {x + ax + bx, y + ay + by, u + du, v + dv}};
        for (uint32_t c = 0; c < 4; ++c) {
            for (uint32_t k = 0; k < 4; ++k) {
                number(im, base + c * 5u + k, corner[c][k]);
            }
            im->words[base + c * 5u + 4u] = rnd() & (rnd() & 1u ? 0x80808080u : 0xffffffffu);
        }
        im->words[base + KSI_FLAGS] = rnd() % 10u == 0u ? 2u : 4u | (rnd() & 0x18u) | (rnd() % 4u == 0u ? 1u : 0u);
        im->words[base + KSI_DEPTH] = rnd() % 4u;
        im->words[base + KSI_BLEND] = rnd() % 3u;
    }
}
static void random_polygon(int i, uint32_t token)
{
    KhdaysG3dPolygon *p = &polys[i];
    KhdaysG3dVertex *v = &verts[i * KHDAYS_MARKS_VERTS];
    const int n = rnd() % 3u ? 4 : 3 + (int)(rnd() % 5u), flat = rnd() & 1u;
    const float cx = between(0, COLUMNS), cy = between(0, ROWS), r = between(3, 160), turn = between(0, 1.5f);
    const float gx = between(-0.4f, 0.4f) / r, gy = between(-0.4f, 0.4f) / r, z = between(-0.9f, 0.9f), slope = between(-0.001f, 0.001f);
    memset(p, 0, sizeof(*p));
    p->attr = 0xc0u | ((rnd() % 32u) << 16) | ((rnd() & 1u) << 11) | ((rnd() & 1u) << 15) | ((rnd() % 64u) << 24);
    p->pltt = token;
    p->first = i * KHDAYS_MARKS_VERTS;
    p->count = n;
    p->ymin = 1e30f;
    p->ymax = -1e30f;
    p->flags = KHDAYS_G3D_SEQUENCE | (rnd() & 1u ? KHDAYS_G3D_MARKER : 0) | (rnd() & 1u ? KHDAYS_G3D_OVER_2D : 0);
    p->replacement = -1;
    for (int k = 0; k < n; ++k) {
        const float a = turn + 6.2831853f * (float)k / (float)n, dx = cosf(a) * r, dy = sinf(a) * r * 0.8f;
        const float iw = flat ? 1.0f / 1024.0f : (1.0f + gx * dx + gy * dy) / 1024.0f;
        v[k].x = cx + dx;
        v[k].y = cy + dy;
        v[k].w = 1.0f / iw;
        v[k].z = z + slope * dx;
        v[k].r = v[k].g = v[k].b = 63;
        /* s/w and t/w planes over the screen, as a flat picture's are in any projection */
        v[k].s = (64.0f + 64.0f * dx / r) * v[k].w / 1024.0f;
        v[k].t = (64.0f + 64.0f * dy / r) * v[k].w / 1024.0f;
        v[k].a = between(0.3f, 1.2f);
        p->ymin = fminf(p->ymin, v[k].y);
        p->ymax = fmaxf(p->ymax, v[k].y);
    }
}

static double g_ms[2];
static uint64_t g_same, g_step, g_more, g_drawn, g_attr;
static void run(int scale, int fine, int origin, int times)
{
    const int w = COLUMNS * scale, h = ROWS * scale, npolys = list.npolys;
    const size_t pixels = (size_t)w * (size_t)h;
    uint32_t *colour = malloc(pixels * 4), *attr = malloc(pixels * 4), *got[2][2];
    static uint32_t tiles[TILES_X * TILES_Y * (POLYS + 1) + 1], count[TILES_X * TILES_Y];
    static KhdaysG3dVertex moved[POLYS * KHDAYS_MARKS_VERTS];
    const uint32_t cmask = fine ? 0xffffffu : 0x3f3f3fu;
    uint32_t entries = TILES_X * TILES_Y + 1;
    for (size_t i = 0; i < pixels; ++i) {
        colour[i] = (rnd() & cmask) | ((rnd() % 32u) << 24) | ((rnd() & 1u) << 29) | ((rnd() & 1u) << 31);
        attr[i] = (0x600000u + (rnd() & 0x3fffffu)) | (rnd() & 0xff000000u);
    }
    for (int t = 0; t < TILES_X * TILES_Y; ++t) {
        tiles[t] = entries;
        for (int i = 0; i < npolys; ++i) {
            tiles[entries++] = (uint32_t)i;
        }
    }
    tiles[TILES_X * TILES_Y] = entries;
    memcpy(moved, verts, sizeof(moved));
    for (int i = 0; i < list.nverts; ++i) {
        moved[i].x -= (float)origin;
    }
    Params r = {.scale = (uint32_t)scale, .width = (uint32_t)w, .height = (uint32_t)h, .swap_params = list.swap_params,
                .tiles_x = TILES_X, .tiles_y = TILES_Y, .origin_x = -origin, .fine = (uint32_t)fine,
                .npolys = (uint32_t)npolys, .nverts = (uint32_t)list.nverts, .entries = entries, .resume = 1};
    id<MTLTexture> t[2][2];
    static uint8_t zero[256];
    for (int s = 0; s < 2; ++s) {
        double best = 1e9;
        for (int again = 0; again < times; ++again) {
            t[s][0] = target(w, h, colour);
            t[s][1] = target(w, h, attr);
            id<MTLCommandBuffer> c = [queue commandBuffer];
            id<MTLComputeCommandEncoder> e = [c computeCommandEncoder];
            [e setComputePipelineState:pso[s]];
            [e setTexture:t[s][0] atIndex:0];
            [e setTexture:t[s][1] atIndex:1];
            if (s == 0) {
                [e setBuffer:buffer(polys, sizeof(polys)) offset:0 atIndex:0];
                [e setBuffer:buffer(moved, sizeof(moved)) offset:0 atIndex:1];
                [e setBuffer:buffer(tiles, entries * 4u) offset:0 atIndex:2];
                [e setBuffer:buffer(zero, 256) offset:0 atIndex:3];
                [e setBuffer:hd offset:0 atIndex:4];
                [e setBuffer:buffer(programs, sizeof(programs)) offset:0 atIndex:5];
                [e setBuffer:buffer(zero, 256) offset:0 atIndex:6];
            } else {
                [e setBuffer:hd offset:0 atIndex:0];
            }
            /* today's own dispatch for the timing: the tiles with work of every polygon together */
            static uint32_t all[TILES_X * TILES_Y];
            memset(all, 0, sizeof(all));
            for (int i = 0; i < npolys; ++i) {
                static KhdaysMark m;
                KhdaysRaster3dWork box[KHDAYS_WORK_BOXES];
                if (!khdays_mark_can(&polys[i], programs)) {
                    printf("marks3d_metal_test: a polygon marks3d.h refuses\n");
                    exit(2);
                }
                if (!khdays_mark_pack(&m, count, &list, &polys[i], programs, origin, scale, w, h, fine, 8, TILES_X, TILES_Y)) {
                    continue;
                }
                for (int k = 0; k < TILES_X * TILES_Y; ++k) {
                    all[k] += count[k];
                }
                if (s == 0) {
                    continue;
                }
                const int n = khdays_raster3d_boxes(count, TILES_X, TILES_Y, 8, scale, (uint32_t)w / 8, (uint32_t)h / 8, box);
                [e setBuffer:buffer(&m, sizeof(m)) offset:0 atIndex:8];
                for (int k = 0; k < n; ++k) {
                    const uint32_t first[4] = {box[k].gx0 * 8u, box[k].gy0 * 8u, 0, 0};
                    [e setBytes:first length:16 atIndex:9];
                    [e dispatchThreadgroups:MTLSizeMake(box[k].gx, box[k].gy, 1) threadsPerThreadgroup:MTLSizeMake(8, 8, 1)];
                }
                [e memoryBarrierWithScope:MTLBarrierScopeTextures];
            }
            if (s == 0) {
                KhdaysRaster3dWork box[KHDAYS_WORK_BOXES] = {{0, 0, (uint32_t)w / 8, (uint32_t)h / 8}};
                const int n = times > 1 ? khdays_raster3d_boxes(all, TILES_X, TILES_Y, 8, scale, (uint32_t)w / 8, (uint32_t)h / 8, box) : 1;
                for (int k = 0; k < n; ++k) {
                    r.unused0 = box[k].gx0 * 8u;
                    r.unused1 = box[k].gy0 * 8u;
                    [e setBuffer:buffer(&r, sizeof(r)) offset:0 atIndex:8];
                    [e dispatchThreadgroups:MTLSizeMake(box[k].gx, box[k].gy, 1) threadsPerThreadgroup:MTLSizeMake(8, 8, 1)];
                }
            }
            [e endEncoding];
            [c commit];
            [c waitUntilCompleted];
            if (c.error != nil) {
                printf("marks3d_metal_test: %s\n", c.error.localizedDescription.UTF8String);
                exit(2);
            }
            best = fmin(best, (c.GPUEndTime - c.GPUStartTime) * 1e3);
        }
        g_ms[s] += best;
        for (int k = 0; k < 2; ++k) {
            got[s][k] = malloc(pixels * 4);
            [t[s][k] getBytes:got[s][k] bytesPerRow:(NSUInteger)w * 4 fromRegion:MTLRegionMake2D(0, 0, (NSUInteger)w, (NSUInteger)h) mipmapLevel:0];
        }
    }
    for (size_t i = 0; i < pixels; ++i) {
        const uint32_t a = got[0][0][i], b = got[1][0][i];
        g_drawn += a != colour[i];
        if (got[0][1][i] != got[1][1][i]) {
            ++g_attr;
        }
        if (a == b) {
            ++g_same;
            continue;
        }
        int far = (int)((a ^ b) >> 29) != 0;
        for (int k = 0; k < 4; ++k) {
            const int d = (int)((a >> (8 * k)) & (k == 3 ? 31u : 255u)) - (int)((b >> (8 * k)) & (k == 3 ? 31u : 255u));
            far |= d > 1 || d < -1;
        }
        far ? ++g_more : ++g_step;
    }
    for (int s = 0; s < 2; ++s) {
        free(got[s][0]);
        free(got[s][1]);
    }
    free(colour);
    free(attr);
}

static void make_atlas(uint32_t w, uint32_t h, const uint32_t *pixels)
{
    /* ATLASES entries (4 words each), then the texels: 0 and 1 RGBA8, 2 hd_rgb16's halves */
    const uint32_t texels = w * h;
    uint32_t *words = calloc(ATLASES * 4u + texels * 2u + (texels + 1u) / 2u, 4), at = ATLASES * 4u;
    for (uint32_t k = 0; k < ATLASES; ++k) {
        uint32_t *e = words + k * 4u;
        e[0] = k == 2 ? (at * 2u) | (1u << 28) : at;
        e[1] = w;
        e[2] = h;
        for (uint32_t i = 0; i < texels; ++i) {
            if (k == 2) {
                words[at + (i >> 1)] |= (rnd() & 0xffffu) << ((i & 1u) << 4);
            } else {
                words[at + i] = pixels ? pixels[i] : rnd();
            }
        }
        at += k == 2 ? (texels + 1u) / 2u : texels;
    }
    hd = buffer(words, at * 4u);
    free(words);
}

int main(int argc, char **argv)
{
    @autoreleasepool {
        const char *real = getenv("MARKS_REAL");
        if (argc < 3 || (dev = MTLCreateSystemDefaultDevice()) == nil) {
            printf("marks3d_metal_test: no GPU here\n");
            return 77;
        }
        queue = [dev newCommandQueue];
        pso[0] = pipeline(argv[1]);
        pso[1] = pipeline(argv[2]);
        list.polys = polys;
        list.verts = verts;
        int scenes = 0;
        if (real != NULL) {
            NSData *d = [NSData dataWithContentsOfFile:@(real)];
            const uint32_t *in = d.bytes, w = in[0], h = in[1], n = in[2];
            const KhdaysSequenceImage *im = (const void *)(in + 4 + w * h);
            make_atlas(w, h, in + 4);
            for (uint32_t k = 0; k < n; ++k, ++scenes) @autoreleasepool {
                programs[2] = im[k];
                programs[2].words[KSI_OUTPUT] = 8;
                programs[2].words[KSI_ATLAS] = 0;
                const float W = (float)im[k].words[KSI_WIDTH], H = (float)im[k].words[KSI_HEIGHT], x = 172 - W / 2, y = 96 - H / 2;
                polys[0] = (KhdaysG3dPolygon){.attr = 0xc0u | (31u << 16), .pltt = 8, .count = 4, .ymin = y, .ymax = y + H,
                                              .flags = KHDAYS_G3D_SEQUENCE | KHDAYS_G3D_MARKER, .replacement = -1};
                for (int c = 0; c < 4; ++c) {
                    const int right = c == 1 || c == 2, low = c > 1;
                    verts[c] = (KhdaysG3dVertex){.x = x + (right ? W : 0), .y = y + (low ? H : 0), .z = -0.9f, .w = 1024,
                                                 .r = 63, .g = 63, .b = 63, .s = right ? 128 : 0, .t = low ? 128 : 0, .a = 1};
                }
                list.npolys = 1;
                list.nverts = 4;
                run(3, 0, 43, 5);
            }
        } else {
            make_atlas(96, 48, NULL);
            for (; scenes < 240; ++scenes) @autoreleasepool {
                seed = 77u + (uint32_t)scenes * 2654435761u;
                list.npolys = 1 + (int)(rnd() % POLYS);
                list.nverts = list.npolys * KHDAYS_MARKS_VERTS;
                list.swap_params = (rnd() % 4u == 0u) << 1;
                for (int i = 0; i < list.npolys; ++i) {
                    const uint32_t token = (rnd() % KSI_3D_PROGRAMS) * 4u + (rnd() & 3u);
                    random_program(&programs[token / 4u], token);
                    random_polygon(i, token);
                }
                run(1 + scenes % 4, scenes % 5 == 0, scenes % 3 ? 43 : 0, 1);
            }
        }
        printf("marks3d_metal_test: %d scenes, %llu pixels drawn on: %llu same, %llu a step off, %llu more; %llu "
               "attribute words differ; GPU ms a scene: raster3d.comp %.3f, marks3d.comp %.3f\n",
               scenes, g_drawn, g_same, g_step, g_more, g_attr, g_ms[0] / scenes, g_ms[1] / scenes);
        /* the two compile the same sums apart: a tie or an edge may round the other way on a few pixels in a million */
        return g_drawn < (real ? 1000u : 100000u) || (g_more + g_attr) * 50000u > g_drawn || g_step * 5000u > g_drawn;
    }
}
