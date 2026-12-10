/* capture_fast (port/host/switch/capture_fast.h) lever 2: describe_wide's coverage scan
 * (port/gfx/compose_cpu.c, the `step:` line's c2 wide) skipped when it cannot set a cell -- the
 * layer's BG off (the old walk's own per-pixel gate) or a kind kd_layer draws nothing for.
 *
 * What must hold:
 *  - KDK_NONE draws nothing: the real kd_layer (compose.h, instantiated here as compose_cpu.c
 *    does) answers 0 for every pixel of a none layer, whatever its words and the memory behind
 *    them say -- the skip's whole claim;
 *  - the gate's equivalence: the old scan and the gated one leave the very same covered cells for
 *    every kind, BG-on pattern and `way`, over random descriptions run through the real kd_layer;
 *  - `way` 0 (capture_fast off) is the old walk, always;
 *  - the test can see a missing scan: a drawing layer with its BG on marks cells the old walk
 *    sets (the case the sabotage drops, so the equivalence FAILs when the gate skips it).
 *
 * A line-faithful twin of compose_cpu.c's scan loops runs below (the old walk and the gated one):
 * if compose_cpu.c's loop changes, this pair must follow it.
 *
 * Build and run (the host's cc; no game data, no GPU), from the repository root:
 *   mkdir -p build/tests && cc -std=c11 -O2 -Wall -Wextra -Werror -I port -I port/host/switch \
 *      -I third-party/deko3d/include -o build/tests/capture_wide_test tools/tests/capture_wide_test.c \
 *      port/gfx/mips.c && build/tests/capture_wide_test
 * Sabotage (must print FAIL and exit 1): the same with -DCAPTURE_FAST_SABOTAGE.
 */
#include <deko3d.h>

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../port/host/switch/capture_fast.h"

/* ---- compose.h on the host, as compose_cpu.c / gl2d/compose_host.c instantiate it ---- */

typedef uint32_t uint;

static const uint32_t *ch_desc;
static const uint8_t *ch_bg, *ch_obj, *ch_bgext, *ch_objext, *ch_vram;
static const uint32_t *ch_hd;
static uint32_t ch_scale = 2;
static uint ch_fx, ch_fy, ch_3d_salt;

/* the stubs' arrays are 64 KB; random descriptions may name any address, so reads wrap -- both
 * scan twins read through the same stubs, so the wrapping cannot hide an answer difference */
#define CH_MASK 0xffffu

static uint ch_3d_at(int x, int row)
{ /* a 3D pixel whose alpha (the top 5 bits of byte 3) is sometimes 0, sometimes not */
    uint h = (uint)x * 0x9e3779b9u + (uint)row * 0x85ebca6bu + ch_3d_salt;
    h ^= h >> 16;
    h *= 0x45d9f3bu;
    h ^= h >> 16;
    return h;
}

#define KD_FN static
#define KD_VOID void
#define KD_PLACE_USED() ((void)0)
#define KD_STACK_SEEN(color, spr) ((void)0)
#define KD_DESC(i) (ch_desc[(i)])
#define KD_BG8(a) ((uint)ch_bg[(a) & CH_MASK])
#define KD_BG16(a) ((uint)(ch_bg[(a) & CH_MASK] | ch_bg[((a) + 1) & CH_MASK] << 8))
#define KD_OBJ8(a) ((uint)ch_obj[(a) & CH_MASK])
#define KD_OBJ16(a) ((uint)(ch_obj[(a) & CH_MASK] | ch_obj[((a) + 1) & CH_MASK] << 8))
#define KD_BGEXT16(a) ((uint)(ch_bgext[(a) & CH_MASK] | ch_bgext[((a) + 1) & CH_MASK] << 8))
#define KD_OBJEXT16(a) ((uint)(ch_objext[(a) & CH_MASK] | ch_objext[((a) + 1) & CH_MASK] << 8))
#define KD_PAL16(i) 0u
#define KD_VRAM16(a) ((uint)(ch_vram[(a) & CH_MASK] | ch_vram[((a) + 1) & CH_MASK] << 8))
#define KD_3D(x, row) ch_3d_at((x), (row))
#define KD_3D_KNOWN 0
#define KD_HD_BG(u) 0u
#define KD_HD_OBJ(u) 0u
#define KD_HD_FIRST(id) (ch_hd[((id) * 4u) & 0x3fffu])
#define KD_HD_WIDTH(id) (ch_hd[((id) * 4u + 1u) & 0x3fffu])
#define KD_HD_HEIGHT(id) (ch_hd[((id) * 4u + 2u) & 0x3fffu])
#define KD_HD_INFO(id) (ch_hd[((id) * 4u + 3u) & 0x3fffu])
#define KD_HD_TEXEL(i) (ch_hd[(i) & 0x3fffu])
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
 * kd_layer, the warnings are the instantiation's, not the algebra's */
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-function"
#include "../../port/gfx/compose.h"
#pragma clang diagnostic pop

/* ---- the scan twins (compose_cpu.c's loops) ------------------------------------------------------------------- */

int khdays_capture_fast_way; /* display.c's, in the real build: the frame's way */

static int failures;

#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                               \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

/* A line-faithful twin of compose_cpu.c's describe_wide coverage scan, the old walk (every frame
 * before capture_fast). If compose_cpu.c's loop changes, this must follow it. */
static void scan_old(uint8_t covered[24][32], int b, uint32_t flags)
{
    memset(covered, 0, 24 * 32);
    for (int cy = 0; cy < 24; ++cy) {
        for (int cx = 0; cx < 32; ++cx) {
            for (int i = 0; i < 64 && !covered[cy][cx]; ++i) {
                const int x = cx * 8 + (i & 7), y = cy * 8 + (i >> 3);
                if ((flags & (1u << (KDF_BG_ON_SHIFT + (uint)b))) && (kd_layer(b, x, y) & KD_OPAQUE)) {
                    covered[cy][cx] = 1;
                }
            }
        }
    }
}

/* The same loop behind capture_fast's gate (khdays_capture_wide_scan). */
static void scan_new(uint8_t covered[24][32], int b, uint32_t flags)
{
    const uint base = KD_LAYERS + (uint)b * KD_LAYER_WORDS;
    const uint kind = KD_DESC(base + KDL_KIND);
    memset(covered, 0, 24 * 32);
    if (khdays_capture_wide_scan(khdays_capture_fast_way, (int)((flags >> (KDF_BG_ON_SHIFT + (uint)b)) & 1u),
                                 (kind & 0xffu) != (uint)KDK_NONE)) {
        for (int cy = 0; cy < 24; ++cy) {
            for (int cx = 0; cx < 32; ++cx) {
                for (int i = 0; i < 64 && !covered[cy][cx]; ++i) {
                    const int x = cx * 8 + (i & 7), y = cy * 8 + (i >> 3);
                    if ((flags & (1u << (KDF_BG_ON_SHIFT + (uint)b))) && (kd_layer(b, x, y) & KD_OPAQUE)) {
                        covered[cy][cx] = 1;
                    }
                }
            }
        }
    }
}

/* ---- the descriptions and memory the twins run over ---------------------------------------------------------- */

static uint32_t desc[KHDAYS_DESC_WORDS];
static uint8_t mem[CH_MASK + 1]; /* ch_bg/ch_obj/ch_bgext/ch_objext/ch_vram all read through this */
static uint32_t hd[0x4000];

static uint32_t random_state = 0x9e3779b9u;
static uint32_t random_next(void)
{
    random_state ^= random_state << 13;
    random_state ^= random_state >> 17;
    random_state ^= random_state << 5;
    return random_state;
}

static void random_world(void)
{
    for (int i = 0; i < KHDAYS_DESC_WORDS; ++i) {
        desc[i] = random_next();
    }
    for (size_t i = 0; i < sizeof(mem); ++i) {
        mem[i] = (uint8_t)random_next();
    }
    for (size_t i = 0; i < sizeof(hd) / sizeof(hd[0]); ++i) {
        hd[i] = random_next();
    }
    ch_3d_salt = random_next();
}

static void set_kind(int b, uint32_t kind)
{
    desc[KD_LAYERS + b * KD_LAYER_WORDS + KDL_KIND] = kind;
}

/* ---- the proofs ----------------------------------------------------------------------------------------------- */

static void none_draws_nothing(void)
{
    /* KDK_NONE: kd_layer answers 0 for every pixel whatever the words say (the skip's claim) */
    for (int round = 0; round < 8; ++round) {
        const int b = 1 + round % 3;
        random_world();
        set_kind(b, KDK_NONE | (random_next() & ~0xffu)); /* any flags, priority, mosaic; the kind's own byte 0 */
        for (int y = 0; y < 192; y += 7) {
            for (int x = 0; x < 512; x += 3) {
                CHECK(kd_layer(b, x, y) == 0);
            }
        }
    }
}

static void random_equivalence(void)
{
    /* old walk against the gated one, `way` 0 and 1, over random worlds through the real kd_layer */
    static uint8_t was[24][32], now[24][32];
    for (int round = 0; round < 48; ++round) {
        const int b = 1 + round % 3;
        uint32_t flags = random_next();
        random_world();
        if ((round & 7) == 0) { /* some rounds a plain drawing world: cells do get set */
            set_kind(b, KDK_3D);
            flags |= 1u << (KDF_BG_ON_SHIFT + (uint)b);
        }
        scan_old(was, b, flags);
        for (int way = 0; way < 2; ++way) {
            khdays_capture_fast_way = way;
            scan_new(now, b, flags);
            CHECK(memcmp(was, now, sizeof(was)) == 0);
        }
    }
}

static void directed(void)
{
    static uint8_t was[24][32], now[24][32];
    const int b = 2;
    /* a drawing layer with its BG on marks cells: the test can see a missing scan */
    random_world();
    set_kind(b, KDK_3D);
    scan_old(was, b, 1u << (KDF_BG_ON_SHIFT + (uint)b));
    CHECK(memchr(was, 1, sizeof(was)) != NULL);
    /* its BG off: the old walk leaves no cell whatever the kind draws */
    random_world();
    set_kind(b, KDK_TEXT);
    scan_old(was, b, 0);
    CHECK(memchr(was, 1, sizeof(was)) == NULL);
    /* and the gated scan agrees with the old walk in each of those worlds, both ways */
    khdays_capture_fast_way = 0;
    set_kind(b, KDK_3D);
    scan_old(was, b, 1u << (KDF_BG_ON_SHIFT + (uint)b));
    scan_new(now, b, 1u << (KDF_BG_ON_SHIFT + (uint)b));
    CHECK(memcmp(was, now, sizeof(was)) == 0);
    khdays_capture_fast_way = 1;
    scan_old(was, b, 1u << (KDF_BG_ON_SHIFT + (uint)b));
    scan_new(now, b, 1u << (KDF_BG_ON_SHIFT + (uint)b));
    CHECK(memcmp(was, now, sizeof(was)) == 0); /* the sabotage drops this world's scan: FAIL */
    set_kind(b, KDK_NONE);
    scan_old(was, b, 1u << (KDF_BG_ON_SHIFT + (uint)b));
    scan_new(now, b, 1u << (KDF_BG_ON_SHIFT + (uint)b));
    CHECK(memcmp(was, now, sizeof(was)) == 0);
}

int main(void)
{
    ch_desc = desc;
    ch_bg = ch_obj = ch_bgext = ch_objext = ch_vram = mem;
    ch_hd = hd;
    none_draws_nothing();
    random_equivalence();
    directed();
    if (failures) {
        fprintf(stderr, "capture_wide_test: %d FAIL\n", failures);
        return 1;
    }
    printf("capture_wide_test: OK\n");
    return 0;
}
