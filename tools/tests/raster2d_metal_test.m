/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The SHIPPED raster2d.comp.glsl run on this Mac's GPU (glslang -> spirv-cross -> Metal) against compose_host.c's kd_pixel:
 * raster2d_test.c proves raster2d_draw.c, the shader's twin in C; this proves the shader itself, every pixel and alpha byte, over the
 * same frame builders (raster2d_test.c is included, its main renamed). raster2d_metal_test.sh builds it. It proves the shader's
 * algebra, not the Switch's compiler (uam) or its GPU. */
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#define main raster2d_test_main
#include "raster2d_test.c"
#undef main

static id<MTLDevice> dev;
static id<MTLCommandQueue> queue;
static id<MTLComputePipelineState> pso[2]; /* raster2d.comp.glsl, raster2d_gather.comp.glsl */
static uint32_t g_by_shader[2];
static uint64_t g_off5[2]; /* a 5-bit frame's: equal, not (a tie rounded the other way is 8 there, over a whole flat box) */
static uint64_t g_cells; /* the cells the gather drew */
static int g_real; /* the console's own frames: tally and time them */
static void tally(const Frame *f, const KhR2dInstance *q, int n, const uint32_t *page);
static uint64_t g_off[4]; /* the gather's bytes: equal, a step off, two, more */

static uint32_t put(uint8_t *block, uint32_t *at, const void *from, size_t bytes)
{
    const uint32_t here = *at;
    memcpy(block + here, from, bytes);
    *at = (uint32_t)((here + bytes + 255u) & ~(size_t)255u);
    return here;
}

/* 0 the pictures match, 1 they differ, -1 the gate refused the frame */
static int gpu_frame(Frame *f, uint32_t scale, const char *what, int index)
{
    static KhR2dInstance inst[KHR2D_MAX_INSTANCES];
    static uint32_t bins[KHR2D_BIN_WORDS];
    const uint32_t W = 256u * scale, H = 192u * scale, bin_at = (uint32_t)((sizeof(inst) + 255u) & ~(size_t)255u);
    uint32_t page[KHR2D_PAGE_WORDS], cparams[32] = {scale, W, H, f->l3d != NULL ? 1u : 0u}, at = 0u, words;
    khdays_compose_host_memory mem = {f->bg, f->obj, f->bgext, f->objext, NULL, f->hd_oracle != NULL ? f->hd_oracle : f->hd, f->l3d};
    KhR2dAreas ar;
    int bad = 0;
    memset(page, 0, sizeof(page));
    memset(&ar, 0, sizeof(ar));
    khdays_r2d_set_empty(f->sums);
    const int n = khdays_r2d_build3d(f->desc, f->bg, f->bg_bytes, f->obj, f->obj_bytes, f->hd, f->hd_words,
                                     (f->l3d != NULL ? KHR2D_3D_WORDS | KHR2D_3D_BLEND : 0) | KHR2D_GATHER, inst, KHR2D_MAX_INSTANCES, page);
    if (n < 0) {
        return -1;
    }
    const int which = (page[20] & KHR2D_PARAM_GATHER) != 0u;
    ++g_by_shader[which];
    @autoreleasepool {
        id<MTLBuffer> block = [dev newBufferWithLength:0x200000 options:MTLResourceStorageModeShared];
        uint8_t *const b = block.contents;
        const void *const from[KHR2D_AREAS] = {f->desc, f->bg, f->obj, f->bgext, f->objext, f->l3d};
        const size_t size[KHR2D_AREAS] = {DESC_ALLOC * 4u, f->bg_bytes, f->obj_bytes, 0x9000u, 0x4800u,
                                          f->l3d != NULL ? KHR2D_L3D_WORDS * 4u : 0u};
        for (int k = 0; k < KHR2D_AREAS; ++k) {
            ar.bytes[k] = (uint32_t)size[k];
            ar.at[k] = size[k] != 0u ? put(b, &at, from[k], size[k]) : 0u;
        }
        if (!khdays_r2d_areas(&ar, 0x200000u, page)) {
            printf("raster2d_metal_test: the areas were refused\n");
            return 1;
        }
        page[24] = scale;
        page[25] = bin_at / 4u;
        page[26] = bin_at / 4u + words;
        words = khdays_r2d_bin(inst, n, bins);
        const uint32_t marked = khdays_r2d_mark_cells(inst, n, f->desc, page, bins);
        g_cells += marked;
        id<MTLBuffer> lists = [dev newBufferWithLength:bin_at + words * 4u options:MTLResourceStorageModeShared];
        memcpy(lists.contents, inst, (size_t)n * sizeof(inst[0]));
        memcpy((uint8_t *)lists.contents + bin_at, bins, words * 4u);
        id<MTLBuffer> hd = f->hd != NULL ? [dev newBufferWithBytes:f->hd length:f->hd_words * 4u options:MTLResourceStorageModeShared] : block;
        MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm width:W height:H mipmapped:NO];
        td.usage = MTLTextureUsageShaderWrite;
        td.storageMode = MTLStorageModeShared;
        id<MTLTexture> out = [dev newTextureWithDescriptor:td];
        id<MTLCommandBuffer> cmd = [queue commandBuffer];
        id<MTLComputeCommandEncoder> enc = [cmd computeCommandEncoder];
        [enc setComputePipelineState:pso[0]];
        [enc setBuffer:block offset:0 atIndex:0];
        [enc setBuffer:hd offset:0 atIndex:1];
        [enc setBuffer:lists offset:0 atIndex:2];
        [enc setBytes:page length:sizeof(page) atIndex:5];
        [enc setTexture:out atIndex:0];
        [enc dispatchThreadgroups:MTLSizeMake(32, 24, 1) threadsPerThreadgroup:MTLSizeMake(8, 8, 1)];
        if (which) { /* the marked cells: the other shader, as raster2d_deko3d.c */
            [enc setComputePipelineState:pso[1]];
            [enc dispatchThreadgroups:MTLSizeMake(32, 24, 1) threadsPerThreadgroup:MTLSizeMake(8, 8, 1)];
        }
        [enc endEncoding];
        [cmd commit];
        [cmd waitUntilCompleted];
        if (g_real) {
            tally(f, inst, n, page);
            double best = 1e9;
            for (int turn = 0; turn < 4; ++turn) {
                id<MTLCommandBuffer> tc = [queue commandBuffer];
                id<MTLComputeCommandEncoder> te = [tc computeCommandEncoder];
                [te setBuffer:block offset:0 atIndex:0];
                [te setBuffer:hd offset:0 atIndex:1];
                [te setBuffer:lists offset:0 atIndex:2];
                [te setBytes:page length:sizeof(page) atIndex:5];
                [te setTexture:out atIndex:0];
                for (int d = 0; d < 100; ++d) {
                    for (int s = 0; s <= which; ++s) {
                        [te setComputePipelineState:pso[s]];
                        [te dispatchThreadgroups:MTLSizeMake(32, 24, 1) threadsPerThreadgroup:MTLSizeMake(8, 8, 1)];
                    }
                    [te memoryBarrierWithScope:MTLBarrierScopeTextures];
                }
                [te endEncoding];
                [tc commit];
                [tc waitUntilCompleted];
                best = MIN(best, (tc.GPUEndTime - tc.GPUStartTime) * 1e4);
            }
            printf("  %.1f us a frame on this GPU, the gather's cells %u of 768\n", best, marked);
        }
        uint8_t *want = malloc((size_t)W * H * 4u), *got = malloc((size_t)W * H * 4u);
        [out getBytes:got bytesPerRow:W * 4u fromRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0];
        if (cmd.status != MTLCommandBufferStatusCompleted || khdays_gfx_compose_host(f->desc, &mem, want, cparams) != 0) {
            printf("raster2d_metal_test: %s %d: the GPU or the oracle failed\n", what, index);
            bad = 1;
        }
        if (!g_real) { /* raster2d_keep: a kept cell's pixels stay as they were, every other cell's are the whole frame's */
            uint8_t *const old = malloc((size_t)W * H * 4u), *const part = malloc((size_t)W * H * 4u);
            uint32_t *const lw = (uint32_t *)((uint8_t *)lists.contents + bin_at);
            memset(old, 0x5a, (size_t)W * H * 4u);
            [out replaceRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0 withBytes:old bytesPerRow:W * 4u];
            for (uint32_t c = 0; c < KHR2D_CELLS; ++c) {
                if ((c * 7u + (uint32_t)index) % 3u != 0u) {
                    lw[2u * c + 1u] = KHR2D_CELL_KEPT;
                }
            }
            id<MTLCommandBuffer> kc = [queue commandBuffer];
            id<MTLComputeCommandEncoder> ke = [kc computeCommandEncoder];
            [ke setBuffer:block offset:0 atIndex:0];
            [ke setBuffer:hd offset:0 atIndex:1];
            [ke setBuffer:lists offset:0 atIndex:2];
            [ke setBytes:page length:sizeof(page) atIndex:5];
            [ke setTexture:out atIndex:0];
            for (int s = 0; s < 2; ++s) {
                [ke setComputePipelineState:pso[s]];
                [ke dispatchThreadgroups:MTLSizeMake(32, 24, 1) threadsPerThreadgroup:MTLSizeMake(8, 8, 1)];
            }
            [ke endEncoding];
            [kc commit];
            [kc waitUntilCompleted];
            [out getBytes:part bytesPerRow:W * 4u fromRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0];
            for (size_t i = 0; i < (size_t)W * H && !bad; ++i) {
                const uint32_t c = (uint32_t)(i / W / scale / 8u * 32u + i % W / scale / 8u);
                const uint8_t *const from_ = (c * 7u + (uint32_t)index) % 3u != 0u ? old : got;
                if (memcmp(part + i * 4u, from_ + i * 4u, 4u) != 0) {
                    printf("raster2d_metal_test: MISMATCH %s %d scale %u: cell %u kept or drawn wrongly\n", what, index, scale, c);
                    bad = 1;
                }
            }
            free(old);
            free(part);
        }
        /* the gather samples in floats, and this GPU's division is not the CPU's to the last bit: a step is
         * rounding, which a soft edge makes 2-4 (its share is in 127ths) and a 5-bit frame's cut 8 or 9. They are counted and must stay under one
         * byte in 20000; anything more is a wrong texel or wrong logic. The first shader has no such room */
        const int fine = (f->desc[KD_FLAGS] & KDF_FINE) != 0u, room = !which ? 0 : fine ? 4 : 9;
        for (size_t i = 0; i < (size_t)W * H * 4u; ++i) {
            const int d = abs((int)want[i] - (int)got[i]);
            g_off[d > 3 ? 3 : d] += which && fine;
            g_off5[d != 0] += which && !fine;
        }
        for (size_t i = 0; i < (size_t)W * H * 4u && !bad; ++i) {
            if (abs((int)want[i] - (int)got[i]) > room) {
                const uint8_t *w = want + (i & ~(size_t)3u), *g = got + (i & ~(size_t)3u);
                size_t differ = 0;
                for (size_t j = 0; j < (size_t)W * H * 4u; ++j) {
                    differ += want[j] != got[j];
                }
                printf("raster2d_metal_test: MISMATCH %s %d scale %u at %zu,%zu: oracle %u %u %u %u, shader %u %u %u %u (%zu bytes differ; "
                       "blend %x coef %x flags %x)\n", what, index, scale, i / 4u % W, i / 4u / W, w[0], w[1], w[2], w[3], g[0], g[1],
                       g[2], g[3], differ, f->desc[KD_BLEND], f->desc[KD_COEF], f->desc[KD_FLAGS]);
                bad = 1;
            }
        }
        free(want);
        free(got);
    }
    return bad;
}

/* What a list's quads are, the empty ones apart (a tile with no texel that shows costs the walk as much as one that does) */
static void tally(const Frame *f, const KhR2dInstance *q, int n, const uint32_t *page)
{
    uint32_t plain = 0u, plain_empty = 0u, hd = 0u, hd_empty = 0u, el = 0u, cells = 0u;
    static uint8_t cell[KHR2D_CELLS];
    memset(cell, 0, sizeof(cell));
    for (int i = 0; i < n; ++i) {
        const uint32_t fl = q[i].flags, obj = fl & KHR2D_F_OBJ, mask = page[obj ? 1 : 0], at = q[i].at & mask;
        const uint8_t *m = obj ? f->obj : f->bg;
        if (((fl >> KHR2D_PM_SHIFT) & 3u) == KHR2D_PM_ELEMENT) {
            ++el;
        } else if ((q[i].at & KHR2D_AT_HD) != 0u) {
            uint32_t e, any = 0u;
            memcpy(&e, m + mask + 1u + (at >> 5) * 4u, 4);
            const uint32_t *h = f->hd + ((e >> 20) - 1u) * 4u, sc = (h[3] >> 8) & 255u, col = h[3] >> 16, t = e & 0xfffffu;
            for (uint32_t k = 0; sc != 0u && col != 0u && (h[3] & 4u) == 0u && k < 64u * sc * sc; ++k) {
                const uint32_t x = t % col * 8u * sc + k % (8u * sc), y = t / col * 8u * sc + k / (8u * sc);
                if (x < h[1] && y < h[2]) {
                    any |= (h[0] >> 28) != 0u ? 1u : (h[3] & 1u) != 0u ? f->hd[h[0] + y * h[1] + x] & 255u : f->hd[h[0] + y * h[1] + x] >> 24;
                }
            }
            ++hd;
            hd_empty += any == 0u;
            const int cx = ((int)q[i].sx - (int)KHR2D_BIAS) >> 3, cy = ((int)q[i].sy - (int)KHR2D_BIAS) >> 3;
            if (any != 0u && cx >= 0 && cx < 32 && cy >= 0 && cy < 24) {
                cell[cy * 32 + cx] = 1u;
            }
        } else {
            uint32_t any = 0u;
            for (uint32_t k = 0; k < ((fl & KHR2D_F_256) != 0u ? 64u : 32u); ++k) {
                any |= m[(at + k) & mask];
            }
            ++plain;
            plain_empty += any == 0u;
        }
    }
    for (uint32_t i = 0; i < KHR2D_CELLS; ++i) {
        cells += cell[i];
    }
    printf("  quads %d: plain %u (%u empty), HD %u (%u empty), element pieces %u; cells with a HD tile that shows about %u of 768\n", n, plain,
           plain_empty, hd, hd_empty, el, cells);
}

static uint8_t *slurp(const char *dir, const char *name, size_t *bytes)
{
    NSData *d = [NSData dataWithContentsOfFile:[NSString stringWithFormat:@"%s/%s", dir, name]];
    uint8_t *p = d != nil ? malloc(d.length) : NULL;
    *bytes = d.length;
    if (p != NULL) {
        memcpy(p, d.bytes, d.length);
    }
    return p;
}

/* R2D_REAL=<dir>: the console's own captured frames (hd_2d_dump = capture; they stay local: game data), compared and timed */
static int real_frames(const char *dir)
{
    size_t hd_bytes, bytes;
    uint8_t *hd = slurp(dir, "dump000-hd.bin", &hd_bytes);
    int bad = 0;
    for (int i = 0; i < 40 && hd != NULL; ++i) {
        char name[64];
        snprintf(name, sizeof(name), "dump%03d-mem.bin", i);
        uint8_t *mem = slurp(dir, name, &bytes);
        if (mem == NULL || bytes != 1503232u) {
            continue;
        }
        for (int e = 0; e < 2; ++e) {
            static const uint32_t at[2][4] = {{0u, 589824u, 1179648u, 1216512u}, {884736u, 1032192u, 1234944u, 1271808u}};
            Frame f;
            uint8_t *desc;
            snprintf(name, sizeof(name), "dump%03d-e%d-desc.bin", i, e);
            desc = slurp(dir, name, &bytes);
            if (desc == NULL) {
                continue;
            }
            frame_alloc(&f, e);
            memcpy(f.desc, desc, bytes < DESC_ALLOC * 4u ? bytes : DESC_ALLOC * 4u);
            free(desc);
            memcpy(f.bg, mem + at[e][0], f.bg_bytes);
            memcpy(f.obj, mem + at[e][1], f.obj_bytes);
            memcpy(f.bgext, mem + at[e][2], 0x9000u);
            memcpy(f.objext, mem + at[e][3], 0x4800u);
            f.hd = malloc(hd_bytes);
            memcpy(f.hd, hd, hd_bytes);
            f.hd_words = hd_bytes / 4u;
            if ((f.desc[KD_FLAGS] & KDF_BG0_IS_3D) != 0u) { /* the captures hold no 3D: an opaque one, as the field's */
                f.l3d = malloc(KHR2D_L3D_WORDS * 4u);
                for (uint32_t k = 0; k < KHR2D_L3D_WORDS; ++k) {
                    f.l3d[k] = 0x1f000000u | (k * 2654435u & 0xffffffu);
                }
            }
            printf("frame %d engine %d: scene flags %x blend %x elements %u\n", i, e, f.desc[KD_FLAGS], f.desc[KD_BLEND], f.desc[KD_ELEMENTS]);
            g_real = 1;
            add_sums(&f, 0);
            const int res = gpu_frame(&f, 2u, "real", i * 2 + e);
            printf("  %s\n", res < 0 ? "refused by the gate" : res ? "MISMATCH" : "the same picture");
            bad += res > 0;
            frame_free(&f);
        }
        free(mem);
    }
    free(hd);
    return bad;
}

#define KINDS 9
int main(int argc, char **argv)
{
    NSError *err = nil;
    uint32_t drawn[KINDS] = {0}, tried[KINDS] = {0};
    HdCover hc;
    static const char *const kind[KINDS] = {"plain", "elements", "folds", "behind the 3D", "blends on the 3D", "HD tiles", "HD tiles on the 3D",
                                            "folds, blends, HD tiles on the 3D", "folds in two layers"};
    int bad = 0;
    dev = MTLCreateSystemDefaultDevice();
    if (dev == nil || argc < 3) {
        printf("raster2d_metal_test: SKIPPED (no GPU)\n");
        return 2;
    }
    MTLCompileOptions *opt = [MTLCompileOptions new];
    opt.mathMode = MTLMathModeSafe;
    memset(&hc, 0, sizeof(hc));
    for (int i = 0; i < 2; ++i) {
        NSString *src = [NSString stringWithContentsOfFile:@(argv[1 + i]) encoding:NSUTF8StringEncoding error:&err];
        id<MTLLibrary> lib = [dev newLibraryWithSource:src options:opt error:&err];
        pso[i] = lib != nil ? [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"main0"] error:&err] : nil;
        if (pso[i] == nil) {
            printf("raster2d_metal_test: %s did not build: %s\n", argv[1 + i], err.description.UTF8String);
            return 1;
        }
    }
    queue = [dev newCommandQueue];
    if (getenv("R2D_REAL") != NULL) {
        return real_frames(getenv("R2D_REAL")) != 0;
    }
    for (int i = 0; i < 300 * KINDS && bad < 5; ++i) {
        Frame f;
        ElCover cv;
        const int k = i % KINDS, j = i / KINDS;
        memset(&cv, 0, sizeof(cv));
        g_semi_mode = (k == 4 || k >= 7) && j % 3 != 1;
        g_fold_mode = k == 2 || k == 7 ? 1 : k == 8 ? 2 : 0;
        if (k == 0 || k == 5) {
            make_frame(&f, j & 1);
        } else if (k <= 2 || k == 8) {
            make_element_frame(&f, j & 1, &cv);
            f.desc[KD_FLAGS] |= k != 1 ? KDF_FINE : 0u;
        } else if (k == 4 && j % 4 == 0) {
            make_3d_frame(&f);
        } else {
            make_3d_behind_frame(&f, k == 7 || j % 2 == 1, &cv);
        }
        if (k >= 5) {
            add_hd_tiles(&f, &hc);
        }
        g_semi_mode = g_fold_mode = 0;
        if (j % 4 != 3) {
            add_sums(&f, 1);
        }
        if (k == 4 || k >= 7 || ((k <= 1 || k == 5) && j % 2 == 1)) { /* a blend, brighter / darker, or none (the semi elements alone) */
            f.desc[KD_BLEND] = (f.desc[KD_BLEND] & 0x3f3fu) | ((j % 7 == 2 ? 0u : j % 7 == 5 ? 2u + rn(2) : 1u) << 16);
            f.desc[KD_BLEND] |= (rnd() & 0x3eu) | (rnd() & 0x1e00u) | (j % 6 != 5 ? 1u << 8 : 0u);
            f.desc[KD_COEF] = j % 9 == 4 ? (16u + rn(16)) << 8 : rn(6) == 0u ? rnd() : rn(17) | (rn(17) << 8) | (rn(17) << 16);
            f.desc[KD_BLEND] &= j % 8 == 4 ? ~(1u << 13) : ~0u;
            if (k >= 5 && j % 8 == 4 && ((f.desc[KD_COEF] >> 16) & 31u) > 16u) {
                f.desc[KD_COEF] &= ~(15u << 16); /* an EVY past 16 makes a 5-bit rounding step larger: raster2d_test.c has those, byte for byte */
            }
            f.desc[KD_FLAGS] = j % 8 == 4 ? f.desc[KD_FLAGS] & ~(uint32_t)KDF_FINE : f.desc[KD_FLAGS] | KDF_FINE;
        }
        const int r = gpu_frame(&f, 1u + (uint32_t)(j % 3), kind[k], j);
        ++tried[k];
        drawn[k] += r == 0;
        bad += r == 1;
        frame_free(&f);
    }
    for (int k = 0; k < KINDS; ++k) {
        printf("raster2d_metal_test: %s: %u of %u frames drawn by the shader as the compose does\n", kind[k], drawn[k], tried[k]);
        bad += drawn[k] < 40u;
    }
    printf("raster2d_metal_test: the first shader alone drew %u, the two together %u (the gather %.0f%% of their cells)\n", g_by_shader[0],
           g_by_shader[1], g_by_shader[1] != 0u ? 100.0 * (double)g_cells / (768.0 * g_by_shader[1]) : 0.0);
    printf("raster2d_metal_test: the gather's bytes: %llu equal, %llu a step off, %llu two, %llu more\n", g_off[0], g_off[1], g_off[2], g_off[3]);
    printf("raster2d_metal_test: the 5-bit frames' bytes: %llu equal, %llu a 5-bit step off\n", g_off5[0], g_off5[1]);
    if (g_off5[1] * 200u > g_off5[0]) {
        printf("raster2d_metal_test: too many 5-bit steps for rounding\n");
        ++bad;
    }
    if ((g_off[1] + g_off[2] + g_off[3]) * 20000u > g_off[0]) {
        printf("raster2d_metal_test: too many for rounding\n");
        ++bad;
    }
    printf(bad ? "raster2d_metal_test: FAIL\n" : "raster2d_metal_test: PASS (%s)\n", dev.name.UTF8String);
    return bad ? 1 : 0;
}
