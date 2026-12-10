/* The 2D compose's HD walk, counted (wip-compress): how many SSBO texel reads kd_hd_colour really
 * makes per output pixel (port/gfx/compose.h instantiated here as hwtex2d_test.c instantiates it,
 * the KD_HD_TEXEL macro counting), and what the walked bytes are per compose at 2x and 3x -- today
 * (RGBA8 words, or RGB565 halfwords where hd_rgb16 packs the sheets) and under each candidate
 * compression (BC1, BC3), so the report's "compressing the walked bytes buys ~0 ms" is a number,
 * not a claim.
 *
 * What must hold (the counts' closed forms, computed beside the walk):
 *  - a magnified pixel (texels < 1) reads exactly the 4 x 4 Catmull-Rom taps (16 interior);
 *  - an area pixel reads its own box: (ceil(x1) - floor(x0)) x (ceil(y1) - floor(y0)) taps at the
 *    level the walk's own loop picks (the model beside it copies the loop's arithmetic, not its C);
 *  - the bytes table is arithmetic on those counts (printed; no check beyond the counts).
 *
 * Build and run (the host's cc; no game data, no GPU), from the repository root:
 *   mkdir -p build/tests && cc -std=c11 -O2 -ffp-contract=off -Wall -Wextra -Werror -I port \
 *      -I port/host/switch -I third-party/deko3d/include -o build/tests/compr_bytes_test \
 *      tools/tests/compr_bytes_test.c && build/tests/compr_bytes_test
 * Sabotage (must print FAIL and exit 1): the same with -DCOMPR_BYTES_SABOTAGE (the counter drops
 * the even taps; the 16-tap check catches it).
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

/* ---- compose.h on the host, as compose_cpu.c / gl2d/compose_host.c instantiate it (the macros'
 * block copied from tools/tests/hwtex2d_test.c -- KD_HD_TEXEL now counting its reads) ---- */

typedef uint32_t uint;

static const uint32_t *ch_desc;
static const uint8_t *ch_bg, *ch_obj, *ch_bgext, *ch_objext, *ch_vram;
static const uint32_t *ch_hd;
static uint32_t ch_scale = 2;
static uint ch_fx, ch_fy;
static unsigned long long compr_reads;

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
#ifdef COMPR_BYTES_SABOTAGE
/* the counter drops the even taps (the 16-tap check must catch it) */
#define KD_HD_TEXEL(i) ((void)(compr_reads += ((i)&1u) != 0u), ch_hd[(i)])
#else
#define KD_HD_TEXEL(i) ((void)++compr_reads, ch_hd[(i)])
#endif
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

/* compose.h's dead functions (the walk's own file has them all live): the test only calls
 * kd_hd_colour, the warnings are the instantiation's, not the algebra's */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-function"
#include "../../port/gfx/compose.h"
#pragma clang diagnostic pop

static int failures;

static void check(int ok, const char *what, unsigned long long a, unsigned long long b)
{
    if (!ok) {
        printf("FAIL %s: %llu vs %llu\n", what, a, b);
        ++failures;
    }
}

/* the walk's level and box, modeled from its own arithmetic (compose.h's loop beside it): the
 * level the smaller copies stop at, then the tap box there */
static unsigned long long model_box(float u, float v, float ru, float rv, uint32_t scale)
{
    float texels = (ru > rv ? ru : rv) * (float)scale;
    float k, x0, x1, y0, y1;
    unsigned side = 8u * scale;
    while (texels >= 2.0f && (side & 1u) == 0u) {
        side >>= 1;
        texels *= 0.5f;
    }
    k = (float)side / 8.0f;
    x0 = (u - 0.5f * ru) * k > 0.0f ? (u - 0.5f * ru) * k : 0.0f;
    x1 = (u + 0.5f * ru) * k < (float)side ? (u + 0.5f * ru) * k : (float)side;
    y0 = (v - 0.5f * rv) * k > 0.0f ? (v - 0.5f * rv) * k : 0.0f;
    y1 = (v + 0.5f * rv) * k < (float)side ? (v + 0.5f * rv) * k : (float)side;
    return (unsigned long long)(ceil((double)x1) - floor((double)x0)) *
           (unsigned long long)(ceil((double)y1) - floor((double)y0));
}

int main(void)
{
    /* one replacement: 256 x 256 opaque with its smaller copies (info bit 3), art scale 4, tile 0
     * (its tile at the picture's corner: no edge clamps in the interior taps) */
    enum { W = 256, H = 256, FIRST = 4, SCALE = 4, COLUMNS = 8 };
    static uint32_t hd[FIRST + W * H + W * H / 4];
    for (unsigned i = 0; i < sizeof(hd) / sizeof(hd[0]); ++i) {
        hd[i] = 0xff204060u;
    }
    hd[0] = FIRST;
    hd[1] = W;
    hd[2] = H;
    hd[3] = 8u | (SCALE << 8) | (COLUMNS << 16);
    ch_hd = hd;

    /* (1) magnified (texels < 1): exactly the 4 x 4 taps */
    compr_reads = 0u;
    (void)kd_hd_colour(0, 0, 4.0f, 4.0f, 0.2f, 0.2f); /* 0.8 texels under the pixel */
    check(compr_reads == 16u, "magnified taps", compr_reads, 16u);

    /* (2) an area pixel: its own box at the level the walk picks */
    {
        static const float rus[] = {1.0f, 1.2f, 2.0f, 2.7f, 4.0f, 8.0f, 0.6f};
        for (unsigned n = 0; n < sizeof(rus) / sizeof(rus[0]); ++n) {
            const float ru = rus[n];
            compr_reads = 0u;
            (void)kd_hd_colour(0, 0, 4.0f, 4.0f, ru, ru);
            check(compr_reads == model_box(4.0f, 4.0f, ru, ru, SCALE), "area taps", compr_reads,
                  model_box(4.0f, 4.0f, ru, ru, SCALE));
        }
    }

    /* (3) the counts -> the report's bytes table: reads an output pixel at the compose's own
     * magnifications (art scale 4; 2x = 0.5 DS px a pixel, 3x = 1/3), the walked bytes a compose
     * at 2x (2560 x 1440) and 3x (3840 x 2160) -- one kd_hd_colour call an output pixel -- under
     * RGBA8 (today's plain words), RGB565 (hd_rgb16's packed halfwords), BC3 and BC1 (the candidate
     * compressions: 1.0 and 0.5 bytes a texel) */
    {
        static const char *const names[] = {"RGBA8 4B", "RGB565 2B", "BC3 1B", "BC1 0.5B"};
        static const double pertexel[] = {4.0, 2.0, 1.0, 0.5};
        double r2, r3;
        compr_reads = 0u;
        (void)kd_hd_colour(0, 0, 4.0f, 4.0f, 0.5f, 0.5f);
        r2 = (double)compr_reads;
        compr_reads = 0u;
        (void)kd_hd_colour(0, 0, 4.0f, 4.0f, 1.0f / 3.0f, 1.0f / 3.0f);
        r3 = (double)compr_reads;
        printf("walked bytes a compose (pixels x %.0f / %.0f reads x bytes a texel):\n", r2, r3);
        printf("  format       2x (3.69M px)   3x (8.29M px)\n");
        for (unsigned k = 0; k < 4u; ++k) {
            const double b2 = 2560.0 * 1440.0 * r2 * pertexel[k] / 1048576.0;
            const double b3 = 3840.0 * 2160.0 * r3 * pertexel[k] / 1048576.0;
            printf("  %-11s  %9.1f MB   %9.1f MB\n", names[k], b2, b3);
        }
        printf("  (at the Switch's ~20 GB/s shared: 100 MB ~ 5 ms if every read were coalesced;\n"
               "   the SSBO walk's scattered 4-byte reads fetch a 32-byte sector each, so the saved\n"
               "   bytes' share is all halving them could save -- and hd_2d_fast's 4x-fewer taps and\n"
               "   the 3D's BC 19 -> 8 MB both moved the clock ~0: the walk is latency/ALU-bound,\n"
               "   so byte counts understate what must change)\n");
    }

    if (failures) {
        printf("FAIL compr_bytes: %d checks\n", failures);
        return 1;
    }
    printf("PASS compr_bytes\n");
    return 0;
}
