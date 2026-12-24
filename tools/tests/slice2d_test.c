/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gpu2d_slice's proof (port/host/switch/gpu2d_slice.c, gpu2d_slice.h): the two bands' rows cover the
 * screen exactly once (no seam left uncomposed -- the ghost's stripe), an in-flight slice always
 * completes its image (band by band while the inputs hold, else a fresh whole compose), the picture
 * is never taken from a half-composed image (the hold), and a sliced picture is bit for bit the
 * whole compose's -- for the still scene, and for the vanishing and moving box scenarios where the
 * inputs drift between the bands and the slice must abandon to the whole compose (the plan's ghost
 * lesson: a band composed from newer inputs than the one before it seams the picture).
 *
 * The compose is compose_host.c (compose.h, the GPU's own source): a band's rows are that compose's
 * rows (the bounded dispatch is the same pass over an origin), spliced as the two frames write them.
 *
 *     cc -O2 -std=c11 -I port -I port/host/switch/gl2d -o slice2d_test \
 *        tools/tests/slice2d_test.c port/host/switch/gpu2d_slice.c -lm
 *     ./slice2d_test            # PASS
 *     cc ... -DSLICE_SABOTAGE   # the inputs drift ignored (the slice seamed two frames): FAIL
 *                               # slice2d_test.sh builds both
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "compose_host.c"
#include "../../port/host/switch/gpu2d_slice.h"

#define WORDS 0x8000u
#define HD_WORDS 0x40000u
#define BG_BYTES 0x80000u
#define OBJ_BYTES 0x20000u

static int fails;

static void fail(const char *what)
{
    ++fails;
    printf("slice2d_test: FAIL -- %s\n", what);
}

/* ---- the scene: two text layers and two sprites, one of them the "box" the scenarios move ---- */

static uint32_t desc[WORDS];
static uint8_t bg[BG_BYTES + 0x10000u] /* the HD tiles' words follow the bytes (compose_host.c KD_HD_BG) */, obj[OBJ_BYTES];
static uint32_t hd[HD_WORDS];

static void build_scene(int box_x, int box_shown)
{
    uint32_t *d = desc;
    memset(d, 0, sizeof(uint32_t) * WORDS);
    memset(bg, 0, sizeof(bg));
    memset(obj, 0, sizeof(obj));
    d[KD_FLAGS] = 1u | KDF_OBJ_ON | 0xfu << KDF_BG_ON_SHIFT | KDF_SPLIT | KDF_FINE;
    d[KD_OBJ] = KDO_TILE_1D;
    d[KD_BACKDROP] = 0x1234u;
    d[KD_WIN0X] = d[KD_WIN1X] = KDW_NONE;
    d[KD_MOSAIC] = 0x0101u;
    for (uint32_t l = 0; l < 2; ++l) {
        const uint32_t base = KD_LAYERS + l * KD_LAYER_WORDS;
        d[base + KDL_KIND] = KDK_TEXT | (l == 1 ? KDL_256COLOURS : 0u);
        d[base + KDL_WIDTH] = 256u;
        d[base + KDL_HEIGHT] = 256u;
        d[base + KDL_CHARS] = l * 0x4000u;
        d[base + KDL_MAP] = 0x10000u + l * 0x800u;
        d[base + KDL_HOFS] = l * 3u;
        d[base + KDL_VOFS] = l * 5u;
    }
    for (uint32_t k = 0; k < 256u; ++k) {
        d[KHDAYS_DESC_WORDS + k] = (k * 0x9e3779b1u) & 0x7fff7fffu;
    }
    for (uint32_t i = 0; i < 128u; ++i) {
        const uint32_t base = KD_SPRITES + i * KD_SPRITE_WORDS;
        d[base + KDS_PAPB] = d[base + KDS_PCPD] = 0u;
    }
    {
        /* the fixed sprite (the scene's texture of changes) */
        const uint32_t base = KD_SPRITES;
        d[base + KDS_X] = 40u;
        d[base + KDS_BOX] = 60u | 24u << 8 | 16u << 16;
        d[base + KDS_SIZE] = 8u | 8u << 8 | KDS_SHOWN | 1u << KDS_PRIO_SHIFT;
        d[base + KDS_TILE] = 3u;
    }
    {
        /* the box the scenarios move or vanish */
        const uint32_t base = KD_SPRITES + KD_SPRITE_WORDS;
        d[base + KDS_X] = (uint32_t)box_x;
        d[base + KDS_BOX] = 30u | 32u << 8 | 32u << 16;
        d[base + KDS_SIZE] = 8u | 8u << 8 | (box_shown ? KDS_SHOWN : 0u); /* priority 0: in front of the layers */
        d[base + KDS_TILE] = 7u | 3u << 12;
    }
    d[KD_ELEMENTS] = 0u;
    for (uint32_t a = 0; a < BG_BYTES; ++a) {
        bg[a] = (uint8_t)((a * 0x9e3779b1u) >> 24);
    }
    for (uint32_t a = 0; a < OBJ_BYTES; ++a) {
        obj[a] = (uint8_t)((a * 0x85ebca6bu) >> 24);
    }
}

static void compose_scene(uint8_t *out)
{
    khdays_compose_host_memory m;
    uint32_t params[32];
    memset(&m, 0, sizeof(m));
    memset(params, 0, sizeof(params));
    memset(out, 0, 256u * 192u * 4u);
    m.bg = bg;
    m.obj = obj;
    m.hd = hd;
    params[0] = 1;
    params[1] = 256;
    params[2] = 192;
    khdays_gfx_compose_host(desc, &m, out, params);
}

/* the picture frame's rows spliced from the frames that composed them */
static void splice(uint8_t *out, const uint8_t *from, int y0, int y1)
{
    memcpy(out + (size_t)y0 * 256u * 4u, from + (size_t)y0 * 256u * 4u, (size_t)(y1 - y0) * 256u * 4u);
}

static int differ(const uint8_t *a, const uint8_t *b)
{
    return memcmp(a, b, 256u * 192u * 4u) != 0;
}

/* ---- the geometry: the bands' rows cover the screen exactly once ---- */

static void test_geometry(void)
{
    static const int hs[2] = {192, 200};
    for (int hi = 0; hi < 2; ++hi) {
        const int h = hs[hi];
        for (int bands = 1; bands <= 4; ++bands) {
            int cover[256];
            memset(cover, 0, sizeof(cover));
            for (int b = 0; b < bands; ++b) {
                int y0, y1;
                khdays_gpu2d_slice_band(b, bands, 256, h, &y0, &y1);
                if (y0 < 0 || y1 > h || y0 >= y1) {
                    fail("a band's rows are out of the screen");
                    return;
                }
                if (h % 8 == 0 && (y0 % 8 != 0 || y1 % 8 != 0)) {
                    fail("a band's rows are not 8-dot groups (the dispatch could not make them)");
                    return;
                }
                for (int y = y0; y < y1; ++y) {
                    if (cover[y]++) {
                        fail("two bands compose the same row (or one twice)");
                        return;
                    }
                }
            }
            for (int y = 0; y < h; ++y) {
                if (cover[y] != 1) {
                    fail("a row no band composes (the ghost's seam)");
                    return;
                }
            }
        }
    }
    { /* the dispatch's own encoding, as the bounded forms' rects use it */
        int y0, y1;
        uint32_t gw, gh;
        khdays_gpu2d_slice_band(1, 2, 256, 192, &y0, &y1);
        if (y0 != 96 || y1 != 192) {
            fail("N = 2's second band is not rows 96-191");
        }
        if (khdays_gpu2d_slice_origin(0, y0) != (uint32_t)(96 / 8) << 12) {
            fail("the band's origin is not its rows in part bits 0-23");
        }
        khdays_gpu2d_slice_groups(0, y0, 256, y1, &gw, &gh);
        if (gw != 32u || gh != 12u) {
            fail("the band's dispatch shape is not its rows in 8-dot groups");
        }
    }
}

/* ---- the state machine and the bit-for-bit picture ---- */

/* one frame of a scenario: the action, the rows it composes into `out`, and whether the picture
 * may be taken (the hold: never from a half-composed image) */
static int frame(int *flight, int bands, const uint8_t *composed, uint8_t *out, int compose, int whole,
                 int same, int eligible, const char *what)
{
    int band = 0, y0, y1;
    const int action = khdays_gpu2d_slice_step(flight, bands, &band, compose, whole, same, eligible);
    if (action == KHDAYS_GPU2D_SLICE_NONE) {
        return action;
    }
    if (action == KHDAYS_GPU2D_SLICE_ABANDON) {
        y0 = 0;
        y1 = 192;
    } else {
        khdays_gpu2d_slice_band(band, bands, 256, 192, &y0, &y1);
    }
    splice(out, composed, y0, y1);
    (void)what;
    return action;
}

static void test_still(void)
{
    static uint8_t ref[256 * 192 * 4], a[256 * 192 * 4], b[256 * 192 * 4], shown[256 * 192 * 4];
    int flight = 0;
    build_scene(100, 1);
    compose_scene(ref);
    compose_scene(a); /* frame k */
    compose_scene(b); /* frame k+1: the inputs held */
    memset(shown, 0, sizeof(shown));
    if (frame(&flight, 2, a, shown, 1, 1, 0, 1, "k") != KHDAYS_GPU2D_SLICE_BAND0 || flight != 1) {
        fail("the still scene did not slice (band 0)");
        return;
    }
    /* the picture is held: the half image is never shown */
    if (frame(&flight, 2, b, shown, 1, 1, 1, 1, "k+1") != KHDAYS_GPU2D_SLICE_BAND || flight != 0) {
        fail("the still scene's slice did not complete (band 1)");
        return;
    }
    if (differ(shown, ref)) {
        fail("the sliced picture is not bit for bit the whole compose's");
    }
}

static void test_drift(int bands, int vanish, const char *what)
{
    static uint8_t ref0[256 * 192 * 4], ref1[256 * 192 * 4], a[256 * 192 * 4], b[256 * 192 * 4];
    static uint8_t shown[256 * 192 * 4];
    int flight = 0;
    build_scene(100, 1);
    compose_scene(ref0);
    compose_scene(a); /* frame k: the box at 100, shown */
    build_scene(vanish ? 100 : 140, vanish ? 0 : 1); /* frame k+1: the box gone, or moved */
    compose_scene(ref1);
    compose_scene(b);
    if (!differ(ref0, ref1)) {
        fail("the scenario did not change the picture (it proves nothing)");
        return;
    }
    memset(shown, 0, sizeof(shown));
    if (frame(&flight, bands, a, shown, 1, 1, 0, 1, "k") != KHDAYS_GPU2D_SLICE_BAND0) {
        fail("the drifting scene did not slice (band 0)");
        return;
    }
    for (int k = 1; k < bands - 1; ++k) {
        if (frame(&flight, bands, b, shown, 1, 1, 1, 1, "k+n") != KHDAYS_GPU2D_SLICE_BAND) {
            fail("a held band did not compose while the inputs held");
            return;
        }
    }
    if (frame(&flight, bands, b, shown, 1, 1, 0, 1, "k+n") != KHDAYS_GPU2D_SLICE_ABANDON) {
        fail(what);
        return;
    }
    if (flight != 0) {
        fail("the abandon left a slice in flight (the image stays half composed)");
        return;
    }
    if (differ(shown, ref1)) {
        fail("the drifted picture is not the whole compose's (a ghost band stood)");
    }
}

static void test_machine(void)
{
    int flight = 0, band = 0;
    /* a half-composed image is never left to a skip: the caller's forced compose aside, the machine
     * itself abandons rather than lets the frame pass it by */
    flight = 1;
    if (khdays_gpu2d_slice_step(&flight, 2, &band, 0, 0, 1, 1) != KHDAYS_GPU2D_SLICE_ABANDON || flight != 0) {
        fail("a slice in flight could be skipped (its half image left for a later reuse)");
    }
    /* never a slice over a slice: the second start's gates see no flight again */
    flight = 0;
    if (khdays_gpu2d_slice_step(&flight, 2, &band, 1, 1, 0, 1) != KHDAYS_GPU2D_SLICE_BAND0 || flight != 1) {
        fail("the first band did not start the slice");
    }
    if (khdays_gpu2d_slice_step(&flight, 2, &band, 1, 1, 1, 1) != KHDAYS_GPU2D_SLICE_BAND || band != 1) {
        fail("the second band did not take the slice's own band");
    }
    /* not eligible, no slice: today's whole compose stands */
    flight = 0;
    if (khdays_gpu2d_slice_step(&flight, 2, &band, 1, 1, 0, 0) != KHDAYS_GPU2D_SLICE_NONE || flight != 0) {
        fail("a frame that is not eligible sliced");
    }
    /* N = 3: band by band, the picture held until the last */
    flight = 0;
    if (khdays_gpu2d_slice_step(&flight, 3, &band, 1, 1, 0, 1) != KHDAYS_GPU2D_SLICE_BAND0 || band != 0) {
        fail("N = 3's first band is wrong");
    }
    if (khdays_gpu2d_slice_step(&flight, 3, &band, 1, 1, 1, 1) != KHDAYS_GPU2D_SLICE_BAND || band != 1 ||
        flight != 2) {
        fail("N = 3's second band is wrong (or the hold ended early)");
    }
    if (khdays_gpu2d_slice_step(&flight, 3, &band, 1, 1, 1, 1) != KHDAYS_GPU2D_SLICE_BAND || band != 2 ||
        flight != 0) {
        fail("N = 3's last band is wrong (or the slice stayed in flight)");
    }
}

int main(void)
{
    test_geometry();
    test_still();
    test_drift(2, 1, "the vanishing box did not abandon the slice");
    test_drift(2, 0, "the moving box did not abandon the slice");
    test_drift(3, 1, "the vanishing box (N = 3) did not abandon the slice");
    test_machine();
    if (fails == 0) {
        printf("slice2d_test: PASS\n");
    }
    return fails == 0 ? 0 : 1;
}
