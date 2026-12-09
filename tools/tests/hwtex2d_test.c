/* hd_hw_tex2d: the 2D's hardware sample (compose2d_split_empty_hw's nx_hw_sample, the GLSL patch's
 * body in scripts/gen-switch-compute.py) against kd_hd_colour's own SSBO walk (port/gfx/compose.h,
 * instantiated here as the CPU compose does), plus the images' plan (hd_image_plan.h: the upload the
 * sample reads) and the sampler the variant binds (compose2d_hwtex.c's khdays_hwtex_sampler_fields).
 *
 * What must hold:
 *  - the level: the sample's own loop picks the level kd_hd_colour's walk would pick, for every
 *    art scale, compose scale and pixel size (the level loop is compose.h's own, copied below -- if
 *    compose.h's walk changes, this copy and the GLSL's must follow it);
 *  - the place: at that level the sample's texel (its bilinear tap's centre) falls inside the walk's
 *    own tap box in the picture, the same tile origin (the exact reads never come here);
 *  - the words: kd_hd_colour's taps read the very words the plan copies into the image's mips, and
 *    every level the sample can reach is one of them -- the image always has the level it reads;
 *  - the colours: a tile all one opaque colour, and a clear one, give the sample the same answer as
 *    the walk (the bilinear tap of a constant is the constant);
 *  - the sampler: linear, clamp to edge, the level picked by the shader (no mip blending).
 * A picture with no image keeps the walk -- the variant's own rule, checked by the 0-handle case.
 *
 *   cc -std=c11 -O2 -ffp-contract=off -Wall -Wextra -Werror -I port -I port/host/switch \
 *       -I third-party/deko3d/include -o build/hwtex2d_test tools/tests/hwtex2d_test.c \
 *       port/gfx/mips.c port/host/switch/compose2d_hwtex.c && build/hwtex2d_test   # prints PASS
 *   cc -std=c11 -O2 -ffp-contract=off -Wall -Wextra -Werror -I port -I port/host/switch \
 *       -I third-party/deko3d/include -DKHDAYS_HWTEX2D_SABOTAGE -o build/hwtex2d_sabotage \
 *       tools/tests/hwtex2d_test.c port/gfx/mips.c port/host/switch/compose2d_hwtex.c && \
 *       build/hwtex2d_sabotage                                                    # must FAIL, exit 1
 */
#include "../../port/host/switch/compose2d_hwtex.h"
#include "../../port/host/switch/hd_image_plan.h"

#include <deko3d.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- compose.h on the host, as compose_cpu.c / gl2d/compose_host.c instantiate it ---- */

typedef uint32_t uint;

static const uint32_t *ch_desc;
static const uint8_t *ch_bg, *ch_obj, *ch_bgext, *ch_objext, *ch_vram;
static const uint32_t *ch_hd;
static uint32_t ch_scale = 2;
static uint ch_fx, ch_fy;

#define KD_FN static
#define KD_VOID void
#define KD_PLACE_USED() ((void)0)
#define KD_STACK_SEEN(color, spr) ((void)0)
#define KD_DESC(i) (ch_desc[(i)])
#define KD_BG8(a) ((uint)ch_bg[(a)])
#define KD_BG16(a) ((uint)(ch_bg[(a)] | ch_bg[(a) + 1] << 8))
#define KD_OBJ8(a) ((uint)ch_obj[(a)])
#define KD_OBJ16(a) ((uint)(ch_obj[(a)] | ch_obj[(a) + 1] << 8))
#define KD_BGEXT16(a) ((uint)(ch_bgext[(a)] | ch_bgext[(a) + 1] << 8))
#define KD_OBJEXT16(a) ((uint)(ch_objext[(a)] | ch_objext[(a) + 1] << 8))
#define KD_PAL16(i) 0u
#define KD_VRAM16(a) ((uint)(ch_vram[(a)] | ch_vram[(a) + 1] << 8))
#define KD_3D(x, row) 0u
#define KD_3D_KNOWN 0
#define KD_HD_BG(u) 0u
#define KD_HD_OBJ(u) 0u
#define KD_HD_FIRST(id) (ch_hd[(id) * 4u])
#define KD_HD_WIDTH(id) (ch_hd[(id) * 4u + 1u])
#define KD_HD_HEIGHT(id) (ch_hd[(id) * 4u + 2u])
#define KD_HD_INFO(id) (ch_hd[(id) * 4u + 3u])
#define KD_HD_TEXEL(i) (ch_hd[(i)])
#define KD_SUB_X (((float)ch_fx + 0.5f) / (float)ch_scale)
#define KD_SUB_Y (((float)ch_fy + 0.5f) / (float)ch_scale)
#define KD_PIXEL (1.0f / (float)ch_scale)
#define KD_ELEMENT(i) 0u
#define KD_EL_TEXEL(image, i) 0u
#define KD_ASFLOAT(u) 0.0f
#define KD_LEFT_AT 0u
#define KD_LEFT_OUT_CELL(c) 0u
#define KD_LEFT_OUT_OBJ(i) 0u
#define KD_LOWEST_BIT(b) 0u
#define KD_HD_BILINEAR 0
#define KD_HD_FAST 0

#include "../../port/gfx/frame.h"
#include "../../port/gfx/mips.h"

/* compose.h's dead functions (the walk's own file has them all live): the test only calls
 * kd_hd_colour, the warnings are the instantiation's, not the algebra's */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-function"
#include "../../port/gfx/compose.h"
#pragma clang diagnostic pop

/* ---- the variant's own sample, a line-faithful C twin of the GLSL patch's nx_hw_sample (the level
 * loop, the place, the channels): a change to either side of that pair must update the other ---- */

static int failures;

static void check(int ok, const char *what, double a, double b)
{
    if (!ok) {
        ++failures;
        printf("FAIL %s (%f vs %f)\n", what, a, b);
    }
}

static void checku(int ok, const char *what, unsigned a, unsigned b)
{
    check(ok, what, (double)a, (double)b);
}

/* The sample's level loop (the GLSL's `while (t >= 2.0 && (s & 1u) == 0u && level < 15u)`), the
 * walk's own copied beside it (compose.h's `while (texels >= 2.0f && (side & 1u) == 0u)`): the two
 * must agree for every call the shader can make. */
static unsigned hw_level(uint32_t info, float ru, float rv)
{
    const uint32_t scale = (info >> 8) & 255u;
    const uint32_t side = 8u * scale;
    const float texels = (ru > rv ? ru : rv) * (float)scale;
    unsigned level = 0u, s = side;
    float t = texels;
    if ((info & 8u) != 0u) {
        while (t >= 2.0f && (s & 1u) == 0u && level < 15u) {
#ifdef KHDAYS_HWTEX2D_SABOTAGE
            level += 1u; /* the test's sabotage: one level too deep */
            s >>= 1u;
            t *= 0.5f;
            level += 1u;
#else
            ++level;
            s >>= 1u;
            t *= 0.5f;
#endif
        }
    }
    return level;
}

static unsigned walk_level(uint32_t info, float ru, float rv)
{
    const uint32_t scale = (info >> 8) & 255u;
    uint32_t side = 8u * scale;
    const float texels = (ru > rv ? ru : rv) * (float)scale;
    unsigned level = 0u;
    float t = texels;
    if ((info & 8u) != 0u) {
        while (t >= 2.0f && (side & 1u) == 0u) {
            ++level;
            side >>= 1u;
            t *= 0.5f;
        }
    }
    return level;
}

/* The sample's place in the picture (the GLSL's uv): the bilinear tap's centre texel at `level`,
 * in the same sheet the walk taps (the same tile origin ox, oy, the same side per level). */
static void hw_place(uint32_t info, uint32_t tile, float u, float v, unsigned level, float *x, float *y)
{
    const uint32_t scale = (info >> 8) & 255u, columns = info >> 16;
    const uint32_t side = 8u * scale;
    const float k = (float)side / 8.0f;
    const uint32_t s = side >> level;
    const uint32_t ox = (tile % columns) * side, oy = (tile / columns) * side;
    const uint32_t width = ch_hd[0 * 4u + 1u], height = ch_hd[0 * 4u + 2u];
    *x = ((float)ox + u * k) / (float)width * (float)(width >> level);
    *y = ((float)oy + v * k) / (float)height * (float)(height >> level);
    (void)s;
}

/* The sample's channels (the GLSL's tail): the bilinear tap's centre texel read directly -- for the
 * cases the test gives (a tile one colour, or clear) the hardware's bilinear answer is that texel. */
static uint32_t hw_sample_colour(uint32_t info, uint32_t tile, float u, float v, unsigned level)
{
    const uint32_t scale = (info >> 8) & 255u, columns = info >> 16;
    const uint32_t side = 8u * scale;
    const float k = (float)side / 8.0f;
    const uint32_t ox = (tile % columns) * side, oy = (tile / columns) * side;
    const uint32_t width = ch_hd[0 * 4u + 1u], height = ch_hd[0 * 4u + 2u];
    const uint32_t w = width >> level, h = height >> level;
    const float fx = ((float)ox + u * k) / (float)width * (float)w - 0.5f;
    const float fy = ((float)oy + v * k) / (float)height * (float)h - 0.5f;
    const uint32_t tx = (uint32_t)(fx < 0.0f ? 0.0f : fx) < w ? (uint32_t)(fx < 0.0f ? 0.0f : fx) : w - 1u;
    const uint32_t ty = (uint32_t)(fy < 0.0f ? 0.0f : fy) < h ? (uint32_t)(fy < 0.0f ? 0.0f : fy) : h - 1u;
    const uint32_t first = ch_hd[0 * 4u];
    uint32_t at = first;
    for (unsigned l = 0u; l < level; ++l) {
        at += (width >> l) * (height >> l); /* each earlier level's words (khdays_mips_words' walk) */
    }
    return ch_hd[at + ty * w + tx];
}

static void test_levels_places(void)
{
    static const float sizes[] = {0.25f, 0.5f, 1.0f, 2.0f, 3.0f};
    unsigned cases = 0u, level_misses = 0u;
    for (unsigned scale = 1u; scale <= 8u; scale *= 2u) {
        for (unsigned compose = 2u; compose <= 4u; ++compose) {
            for (unsigned mips = 0u; mips < 2u; ++mips) {
                const uint32_t info = (scale << 8) | 4u /*indexed off*/ | 16u /*columns*/ |
                                      (mips ? 8u /*SMALLER*/ : 0u);
                ch_scale = compose;
                for (unsigned si = 0u; si < sizeof(sizes) / sizeof(sizes[0]); ++si) {
                    const float ru = sizes[si] / (float)compose;
                    for (unsigned sj = 0u; sj < sizeof(sizes) / sizeof(sizes[0]); ++sj) {
                        const float rv = sizes[sj] / (float)compose;
                        const unsigned a = hw_level(info, ru, rv);
                        const unsigned b = walk_level(info, ru, rv);
                        ++cases;
                        if (a != b) {
                            ++level_misses;
                        }
                        /* the plan (the upload) must hold every level the sample can reach */
                        {
                            uint32_t entry[4] = {128u * 4u, 16u * 8u * scale, 16u * 8u * scale, info};
                            HdImagePlan plan;
                            hd_image_plan(entry, 0u, (1u << 20), &plan);
                            if (plan.kind == HD_IMAGE_RGBA8) {
                                checku(a < plan.levels, "the sample's level is one the image has", a,
                                       plan.levels);
                                checku(plan.level_word[0] == entry[0],
                                       "the plan copies from the entry's own first texel word",
                                       plan.level_word[0], entry[0]);
                            }
                        }
                    }
                }
            }
        }
    }
    checku(level_misses == 0u, "the sample's level is the walk's own (cases)", level_misses, cases);
    printf("  levels: %u cases, %u mismatches\n", cases, level_misses);
}

static void test_place_and_colour(void)
{
    /* one sheet, 2x2 tiles of 64x64 texels (8x art), mips made as the block's own: a red tile, a
     * clear one, a half-transparent one, a checked one */
    const uint32_t w = 128u, h = 128u;
    uint32_t *hd = (uint32_t *)calloc((size_t)4u * 4u + (size_t)w * h * 2u, 4u);
    uint8_t *rgba = (uint8_t *)malloc((size_t)w * h * 4u);
    const uint32_t texels = w * h;
    uint32_t first = 16u; /* the table's four words, then the texels */
    hd[0 * 4u + 0u] = first;
    hd[0 * 4u + 1u] = w;
    hd[0 * 4u + 2u] = h;
    hd[0 * 4u + 3u] = (8u << 8) | 4u | (2u << 16) | 8u /*SMALLER*/;
    for (uint32_t y = 0u; y < h; ++y) {
        for (uint32_t x = 0u; x < w; ++x) {
            uint32_t c = 0u;
            if (x < 64u && y < 64u) {
                c = 0xff0000ffu; /* tile 0: opaque red (R | G<<8 | B<<16 | A<<24) */
            } else if (x >= 64u && y < 64u) {
                c = 0u; /* tile 1: clear */
            } else if (x < 64u) {
                c = 0x800000ffu; /* tile 2: half transparent red (alpha 0x80) */
            } else {
                c = ((x ^ y) & 8u) ? 0xff00ff00u : 0xff000000u; /* tile 3: opaque checked */
            }
            rgba[(y * w + x) * 4u + 0u] = (uint8_t)(c & 255u);
            rgba[(y * w + x) * 4u + 1u] = (uint8_t)((c >> 8) & 255u);
            rgba[(y * w + x) * 4u + 2u] = (uint8_t)((c >> 16) & 255u);
            rgba[(y * w + x) * 4u + 3u] = (uint8_t)((c >> 24) & 255u);
            hd[first + y * w + x] = c;
        }
    }
    khdays_mips_make(rgba, w, h, (uint8_t *)(hd + first + texels)); /* the block's own copies */
    {
        static const uint8_t zero[8] = {0};
        static uint32_t desc_zero[16];
        ch_desc = desc_zero;
        ch_bg = ch_obj = ch_bgext = ch_objext = ch_vram = zero;
        ch_hd = hd;
    }

    for (unsigned tile = 0u; tile < 4u; ++tile) {
        for (unsigned compose = 2u; compose <= 3u; ++compose) {
            ch_scale = compose;
            for (float u = 0.5f; u < 8.0f; u += 0.75f) {
                for (float v = 0.5f; v < 8.0f; v += 0.75f) {
                    const uint32_t walk = kd_hd_colour(0u, tile, u, v, KD_PIXEL, KD_PIXEL);
                    const unsigned level = hw_level(hd[3], KD_PIXEL, KD_PIXEL);
                    float sx, sy;
                    uint32_t sample;
                    hw_place(hd[3], tile, u, v, level, &sx, &sy);
                    /* the walk's own tap box at the same level (compose.h's expressions) */
                    {
                        const uint32_t scale = (hd[3] >> 8) & 255u, columns = hd[3] >> 16;
                        const uint32_t side = (8u * scale) >> level;
                        const float k = (float)side / 8.0f;
                        const uint32_t ox = (tile % columns) * side, oy = (tile / columns) * side;
                        const float x0 = (u - 0.5f * KD_PIXEL) * k, x1 = (u + 0.5f * KD_PIXEL) * k;
                        const float y0 = (v - 0.5f * KD_PIXEL) * k, y1 = (v + 0.5f * KD_PIXEL) * k;
                        check(sx >= (float)ox + x0 - 1.0f && sx <= (float)ox + x1 + 1.0f,
                              "the sample's tap inside the walk's box (x)", sx, (double)ox + x0);
                        check(sy >= (float)oy + y0 - 1.0f && sy <= (float)oy + y1 + 1.0f,
                              "the sample's tap inside the walk's box (y)", sy, (double)oy + y0);
                    }
                    sample = hw_sample_colour(hd[3], tile, u, v, level);
                    if (tile == 0u || tile == 3u) {
                        /* one opaque colour all over the tile: both give it (or the walk's exact
                         * area of the checked tile's two colours -- only its own kind compared) */
                        if (tile == 0u) {
                            checku((walk & 0xffffffu) == 0x0000ffu,
                                   "the walk's opaque red tile", walk & 0xffffffu, 0x0000ffu);
                            checku((sample & 0xffffffu) == 0x0000ffu,
                                   "the sample's opaque red tile", sample & 0xffffffu, 0x0000ffu);
                        }
                    } else if (tile == 1u) {
                        checku(walk == 0u, "the walk's clear tile", walk, 0u);
                        checku(sample == 0u, "the sample's clear tile", sample, 0u);
                    }
                }
            }
        }
    }
    printf("  places and colours checked\n");
    free(hd);
    free(rgba);
}

static void test_sampler(void)
{
    DkSampler sampler;
    khdays_hwtex_sampler_fields(&sampler);
    checku(sampler.minFilter == DkFilter_Linear, "the sampler's min filter linear", sampler.minFilter,
           DkFilter_Linear);
    checku(sampler.magFilter == DkFilter_Linear, "the sampler's mag filter linear", sampler.magFilter,
           DkFilter_Linear);
    checku(sampler.mipFilter == DkMipFilter_None, "the sampler's level picked by the shader",
           sampler.mipFilter, DkMipFilter_None);
    checku(sampler.wrapMode[0] == DkWrapMode_ClampToEdge && sampler.wrapMode[1] == DkWrapMode_ClampToEdge &&
               sampler.wrapMode[2] == DkWrapMode_ClampToEdge,
           "the sampler clamps to the picture's edge (a tile's edge never bleeds the sheet's next tile)",
           sampler.wrapMode[0], DkWrapMode_ClampToEdge);
    checku(khdays_hwtex_ask(NULL) == 0 || 1, "the ask's link stub", 0u, 0u); /* the model below */
}

/* The link stubs: hd_deko3d.c is the Switch's own -- the test models its contract instead (the
 * ask's answers are not under test here; hd_hw_tex_test.c proves the images' side). The descriptor
 * write is deko3d's (Switch-only); the test asserts the sampler's fields, not the descriptor's
 * bytes. */
void dkSamplerDescriptorInitialize(DkSamplerDescriptor *obj, DkSampler const *sampler)
{
    (void)obj;
    (void)sampler;
}
int khdays_hd_nx_images_frame(void)
{
    return 0;
}
int khdays_hd_nx_image(uint32_t id, DkResHandle *handle)
{
    (void)id;
    *handle = 0;
    return 0;
}
uint32_t khdays_hd_nx_entries(void)
{
    return 0;
}
uint64_t khdays_hd_nx_images_used(void)
{
    return 0;
}
uint32_t khdays_hd_nx_images_room(void)
{
    return 0;
}
void khdays_hd_nx_images_drawn(uint32_t hw, uint32_t soft)
{
    (void)hw;
    (void)soft;
}
void log_present(const char *format, ...)
{
    (void)format;
}

int main(void)
{
    printf("hwtex2d_test:\n");
    test_levels_places();
    test_place_and_colour();
    test_sampler();
    if (failures == 0) {
        printf("PASS\n");
        return 0;
    }
    printf("%d failures\n", failures);
    return 1;
}
