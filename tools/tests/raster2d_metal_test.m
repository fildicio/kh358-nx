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
static id<MTLComputePipelineState> pso;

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
    const int n = khdays_r2d_build3d(f->desc, f->bg, f->bg_bytes, f->obj, f->obj_bytes, f->hd, f->hd_words,
                                     f->l3d != NULL ? KHR2D_3D_WORDS | KHR2D_3D_BLEND : 0, inst, KHR2D_MAX_INSTANCES, page);
    if (n < 0) {
        return -1;
    }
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
        words = khdays_r2d_bin(inst, n, bins);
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
        [enc setComputePipelineState:pso];
        [enc setBuffer:block offset:0 atIndex:0];
        [enc setBuffer:hd offset:0 atIndex:1];
        [enc setBuffer:lists offset:0 atIndex:2];
        [enc setBytes:page length:sizeof(page) atIndex:5];
        [enc setTexture:out atIndex:0];
        [enc dispatchThreadgroups:MTLSizeMake(32, 24, 1) threadsPerThreadgroup:MTLSizeMake(8, 8, 1)];
        [enc endEncoding];
        [cmd commit];
        [cmd waitUntilCompleted];
        uint8_t *want = malloc((size_t)W * H * 4u), *got = malloc((size_t)W * H * 4u);
        [out getBytes:got bytesPerRow:W * 4u fromRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0];
        if (cmd.status != MTLCommandBufferStatusCompleted || khdays_gfx_compose_host(f->desc, &mem, want, cparams) != 0) {
            printf("raster2d_metal_test: %s %d: the GPU or the oracle failed\n", what, index);
            bad = 1;
        }
        for (size_t i = 0; i < (size_t)W * H * 4u && !bad; ++i) {
            if (want[i] != got[i]) {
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

int main(int argc, char **argv)
{
    NSError *err = nil;
    uint32_t drawn[5] = {0}, tried[5] = {0};
    static const char *const kind[5] = {"plain", "elements", "folds", "behind the 3D", "blends on the 3D"};
    int bad = 0;
    dev = MTLCreateSystemDefaultDevice();
    if (dev == nil || argc < 2) {
        printf("raster2d_metal_test: SKIPPED (no GPU)\n");
        return 2;
    }
    MTLCompileOptions *opt = [MTLCompileOptions new];
    opt.mathMode = MTLMathModeSafe;
    NSString *src = [NSString stringWithContentsOfFile:@(argv[1]) encoding:NSUTF8StringEncoding error:&err];
    id<MTLLibrary> lib = [dev newLibraryWithSource:src options:opt error:&err];
    pso = lib != nil ? [dev newComputePipelineStateWithFunction:[lib newFunctionWithName:@"main0"] error:&err] : nil;
    if (pso == nil) {
        printf("raster2d_metal_test: the shader did not build: %s\n", err.description.UTF8String);
        return 1;
    }
    queue = [dev newCommandQueue];
    for (int i = 0; i < 1500 && bad < 5; ++i) {
        Frame f;
        ElCover cv;
        const int k = i % 5, j = i / 5;
        memset(&cv, 0, sizeof(cv));
        g_semi_mode = k == 4 && j % 3 != 1;
        g_fold_mode = k == 2;
        if (k == 0) {
            make_frame(&f, j & 1);
        } else if (k <= 2) {
            make_element_frame(&f, j & 1, &cv);
            f.desc[KD_FLAGS] |= k == 2 ? KDF_FINE : 0u;
        } else if (k == 4 && j % 4 == 0) {
            make_3d_frame(&f);
        } else {
            make_3d_behind_frame(&f, j % 2 == 1, &cv);
        }
        g_semi_mode = g_fold_mode = 0;
        if (k == 4 || (k <= 1 && j % 2 == 1)) { /* a blend, brighter / darker, or none (the semi elements alone) */
            f.desc[KD_BLEND] = (f.desc[KD_BLEND] & 0x3f3fu) | ((j % 7 == 2 ? 0u : j % 7 == 5 ? 2u + rn(2) : 1u) << 16);
            f.desc[KD_BLEND] |= (rnd() & 0x3eu) | (rnd() & 0x1e00u) | (j % 6 != 5 ? 1u << 8 : 0u);
            f.desc[KD_COEF] = j % 9 == 4 ? (16u + rn(16)) << 8 : rn(6) == 0u ? rnd() : rn(17) | (rn(17) << 8) | (rn(17) << 16);
            f.desc[KD_BLEND] &= j % 8 == 4 ? ~(1u << 13) : ~0u;
            f.desc[KD_FLAGS] = j % 8 == 4 ? f.desc[KD_FLAGS] & ~(uint32_t)KDF_FINE : f.desc[KD_FLAGS] | KDF_FINE;
        }
        const int r = gpu_frame(&f, 1u + (uint32_t)(j % 3), kind[k], j);
        ++tried[k];
        drawn[k] += r == 0;
        bad += r == 1;
        frame_free(&f);
    }
    for (int k = 0; k < 5; ++k) {
        printf("raster2d_metal_test: %s: %u of %u frames drawn by the shader, equal to the compose\n", kind[k], drawn[k], tried[k]);
        bad += drawn[k] < 40u;
    }
    printf(bad ? "raster2d_metal_test: FAIL\n" : "raster2d_metal_test: PASS (%s)\n", dev.name.UTF8String);
    return bad ? 1 : 0;
}
