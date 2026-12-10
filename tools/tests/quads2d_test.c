/* gpu2d_quads (port/host/switch/quads2d_plan.h): the contract's own lever and the quads path's
 * element folds, checked on the host against the per-pixel compose's own reference
 * (gl2d/compose_host.c). No GPU, no game data: everything here is fuzzed synthetic frames.
 *
 * The five parts:
 *   1. the lever -- off / on / ab's turns of KHDAYS_QUADS_TURN composes, never without the
 *      backend ready (khdays_quads2d_active, khdays_quads2d_next_turn), and the pictures' own
 *      gate gpu2d_pics (khdays_quads2d_pics: off never, on always, ab its turn);
 *   2. the coverage rule -- the fuzzed descs' layer kinds, the element count cap (the stream's
 *      128), the scale cap (4), and the one-screen KES_PICTURE HUD picture's gate -- with
 *      gpu2d_pics's verdict a separate input (khdays_quads2d_can) -- against the rule written
 *      out here;
 *   3. the element fallback -- an element whose image is not in the HD buffer (the writer zeroes
 *      its iw/ih) is drawn transparent, never another's texels (khdays_quads2d_element_shown);
 *   4. the folds -- fuzzed frames (elements over layer and sprite slots: direct alpha
 *      accumulation, indexed opaque cover, the extended palette form, the sprites' half-alpha
 *      and semi modes, the picture early-out, unheld-image elements among shown ones) through
 *      the real quad stream (gl2d/render2d.c) and its offline model (gl2d/eval_element.c),
 *      diffed PIXEL-EXACT against kd_element_layer's and kd_element_sprites' own answers
 *      (khdays_gfx_compose_host_element_fold / _element_sprites_fold) at every (dot, place) of
 *      the sampled dots. This is where an encoding bug -- one vertex word swapped -- is caught:
 *      the model reads only what the renderer wrote. The fuzzed geometry is the 10 Dec field
 *      run's own classes, the ones the first fuzz never generated and the hardware then broke:
 *      non-square boxes and images (w/h and iw/ih independent -- a transposition is a visible
 *      wrong answer), wide thin panel strips, tall label elements, fractional and negative
 *      places. Every frame's vertex CORNER words (POS_X/POS_Y/U/V) are checked against the
 *      flat words' invariant too -- the stream's placement/shear surface, invisible to the
 *      folds (the model reads the flat words, not the corners);
 *   5. the popup/drop sequence -- a scripted multi-frame run (a menu's label rows, a panel
 *      strip, a popup appearing over them and dropping again): each frame's stream must hold
 *      exactly its own shown elements -- a quad kept from the frame before (the stuck-popup
 *      class) is a count mismatch here -- and its folds are exact on the frame after the drop.
 *
 * Build and run (the host's cc; no game data, no GPU), from the repository root:
 *   cc -std=c11 -O2 -ffp-contract=off -Wall -Wextra -Wno-unused-function \
 *      -Wno-unused-parameter -Wno-unused-variable -I port -I port/host/switch \
 *      -I port/host/switch/gl2d -o /tmp/quads2d_test tools/tests/quads2d_test.c \
 *      port/host/switch/gl2d/compose_host.c port/host/switch/gl2d/gl2d_state.c \
 *      port/host/switch/gl2d/render2d.c port/host/switch/gl2d/eval_element.c \
 *      && /tmp/quads2d_test
 * Sabotage (must print FAIL and exit 1): the same with -DQUADS2D_SABOTAGE. Six deliberate
 * bugs then live in the path, each a part's own to catch: (1) ab never leaves the quads path
 * (part 1's turns), (2) a layer kind the programs do not draw -- and a one-screen picture's
 * frame -- is let through (part 2's fuzz and picture cases), (3) the element fallback rule
 * inverted -- the unheld kept, the shown dropped (part 3's fuzz
 * and part 4's quads count), (4) the element stream's image and width words swapped -- the
 * box-vs-image encoding bug class (part 4's pixel-exact folds), (5) the pictures' gate ab never
 * keeps a picture frame out (part 1's gate table), (6) the element corners' x and y places
 * transposed in the vertex stream -- the placement/shear bug class (part 4's corner words).
 * Exit 0: every part exact; 1: any mismatch.
 */

#include "quads2d_plan.h"

#include "compose_host.h"
#include "eval_element.h"
#include "gfx/elements.h"
#include "gfx/frame.h"
#include "gl2d.h"
#include "render2d.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* the compose's colour-word bits (port/gfx/compose.h's own values; that header is
 * per-instantiation, so the test names the bits itself) */
#define KD_OPAQUE 0x8000u
#define KD_HD 0x80000000u

static int failures;

#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                               \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

/* xorshift32: deterministic fuzz, no library surprises */
static uint32_t rng_state = 0x2545f491u;
static uint32_t rng(void)
{
    uint32_t x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

/* ---- part 1: the lever ------------------------------------------------------------------- */

static void test_lever(void)
{
    /* off: never; on: always; ab: its turn's; none without the backend ready */
    for (int turn = 0; turn < 2; ++turn) {
        CHECK(!khdays_quads2d_active(0, turn, 1));
        CHECK(khdays_quads2d_active(1, turn, 1));
        CHECK(khdays_quads2d_active(2, turn, 1) == turn);
        for (int setting = 0; setting < 3; ++setting) {
            CHECK(!khdays_quads2d_active(setting, turn, 0));
        }
    }

    /* ab over 1200 composes as compose2d_deko3d.c counts them: 300 quads, 300 per-pixel,
     * 300 quads, 300 per-pixel */
    {
        int turn = 0, on = 0, flips = 0, off = 0;
        uint32_t composes = 0;
        for (int frame = 0; frame < 1200; ++frame) {
            const int active = khdays_quads2d_active(2, turn, 1);
            on += active;
            off += active != ((frame / KHDAYS_QUADS_TURN) & 1);
            ++composes;
            {
                const int next = khdays_quads2d_next_turn(turn, composes);
                if (next != turn) {
                    ++flips;
                }
                turn = next;
            }
            if (composes == KHDAYS_QUADS_TURN) {
                composes = 0;
            }
        }
        CHECK(off == 0); /* every frame's way, the 300-frame turn's */
        CHECK(flips == 4);
        CHECK(on == 600);
    }

    /* gpu2d_pics (quads2d_plan.h's khdays_quads2d_pics): the pictures' own gate. off (the
     * default): a KES_PICTURE frame never enters the raster path; on: always; ab: the quads
     * path's own turn only */
    for (int turn = 0; turn < 2; ++turn) {
        CHECK(!khdays_quads2d_pics(0, turn));
        CHECK(khdays_quads2d_pics(1, turn));
        CHECK(khdays_quads2d_pics(2, turn) == turn);
    }
}

/* ---- part 2: the coverage rule ------------------------------------------------------------ */

/* the rule written out here, the spec the header is judged against */
static int can_spec(const uint32_t *desc, uint32_t elements, uint32_t scale, int picture,
                    int pics_ok)
{
    if (picture && !pics_ok) {
        return 0; /* a one-screen KES_PICTURE HUD picture: the per-pixel compose's own split */
    }
    if (elements > 128u || scale > 4u) {
        return 0;
    }
    for (int b = 0; b < 4; ++b) {
        if ((desc[KD_LAYERS + (uint32_t)b * KD_LAYER_WORDS + KDL_KIND] & 0xffu) > KDK_3D) {
            return 0;
        }
    }
    return 1;
}

static void test_can(void)
{
    static uint32_t desc[KD_LAYERS + 4 * KD_LAYER_WORDS];

    /* the fixed cases: the stream's 128 and the 4x cap's edges, a kind the programs do not
     * draw (KDK_3D itself is the stack's own read: allowed), and the one-screen picture's gate */
    memset(desc, 0, sizeof(desc));
    CHECK(khdays_quads2d_can(desc, 0u, 1u, 0, 0));
    CHECK(khdays_quads2d_can(desc, 128u, 4u, 0, 0));
    CHECK(!khdays_quads2d_can(desc, 129u, 4u, 0, 0));
    CHECK(!khdays_quads2d_can(desc, 128u, 5u, 0, 0));
    desc[KD_LAYERS + 2 * KD_LAYER_WORDS + KDL_KIND] = KDK_3D;
    CHECK(khdays_quads2d_can(desc, 128u, 4u, 0, 0));
    desc[KD_LAYERS + 2 * KD_LAYER_WORDS + KDL_KIND] = KDK_3D + 1u;
    CHECK(!khdays_quads2d_can(desc, 128u, 4u, 0, 0));
    desc[KD_LAYERS + 2 * KD_LAYER_WORDS + KDL_KIND] = KDK_TEXT | (2u << KDL_EXT_SLOT_SHIFT);
    CHECK(khdays_quads2d_can(desc, 128u, 4u, 0, 0)); /* a kind's flags are not the kind */
    /* the one-screen KES_PICTURE HUD picture: the frame stays on the per-pixel compose (the 9 Dec
     * corruption -- the raster path mis-renders these) while gpu2d_pics's gate is closed,
     * whatever else about it is drawable; the gate's verdict lets it in */
    desc[KD_LAYERS + 2 * KD_LAYER_WORDS + KDL_KIND] = KDK_3D;
    CHECK(!khdays_quads2d_can(desc, 128u, 4u, 1, 0));
    CHECK(!khdays_quads2d_can(desc, 0u, 1u, 1, 0));
    CHECK(khdays_quads2d_can(desc, 128u, 4u, 1, 1));
    CHECK(khdays_quads2d_can(desc, 0u, 1u, 1, 1));

    /* the fuzz: 4000 descs against the rule written out above (the gate's verdict and the
     * picture bit randomized: the picture cases are not the fixed cases' alone) */
    {
        int off = 0;
        for (int trial = 0; trial < 4000; ++trial) {
            uint32_t elements = rng() % 200u, scale = 1u + rng() % 6u;
            int picture = (int)(rng() & 1u), pics_ok = (int)(rng() & 1u);
            for (int b = 0; b < 4; ++b) {
                desc[KD_LAYERS + (uint32_t)b * KD_LAYER_WORDS + KDL_KIND] =
                    (rng() & 1u) != 0u ? (rng() & 0xffu) : (rng() & 0x3fu);
            }
            off += khdays_quads2d_can(desc, elements, scale, picture, pics_ok) !=
                   can_spec(desc, elements, scale, picture, pics_ok);
        }
        CHECK(off == 0); /* every fuzzed desc's coverage decision */
    }
}

/* ---- part 3: the element fallback ---------------------------------------------------------- */

/* the fallback rule written out here (a second spec, like can_spec: the stream's quads are
 * judged against THIS, not against the header it also uses) */
static int shown_spec(uint32_t iw, uint32_t ih, float ew, float eh)
{
    return iw != 0u && ih != 0u && ew > 0.0f && eh > 0.0f;
}

static void test_element_shown(void)
{
    /* a place with no size never shows; an unheld image (the writer zeroes its iw/ih) draws
     * transparent -- and a shown element's quad is the stream's */
    CHECK(khdays_quads2d_element_shown(8u, 8u, 8.0f, 8.0f));
    CHECK(khdays_quads2d_element_shown(8u, 8u, 2.5f, 0.5f));
    CHECK(!khdays_quads2d_element_shown(0u, 8u, 8.0f, 8.0f));
    CHECK(!khdays_quads2d_element_shown(8u, 0u, 8.0f, 8.0f));
    CHECK(!khdays_quads2d_element_shown(8u, 8u, 0.0f, 8.0f));
    CHECK(!khdays_quads2d_element_shown(8u, 8u, 8.0f, -1.0f));

    {
        int off = 0;
        for (int trial = 0; trial < 2000; ++trial) {
            uint32_t iw = (rng() & 1u) != 0u ? 0u : 8u, ih = (iw == 0u ? 0u : 8u);
            float ew = (float)(int)(rng() % 12u) - 2.0f, eh = (float)(int)(rng() % 12u) - 2.0f;
            off += khdays_quads2d_element_shown(iw, ih, ew, eh) != shown_spec(iw, ih, ew, eh);
        }
        CHECK(off == 0); /* every fuzzed element's shown decision */
    }
}

/* ---- part 4: the folds over fuzzed frames --------------------------------------------------- */

/* the frame's buffers, once: the engine A/B areas' own sizes (element_diff.c's own), the desc,
 * the HD buffer with three images (0 a direct RGBA one, 1 an indexed one, 2 an indexed extended
 * one, each 8x8 at the entry words' (first, w, h)) */
#define DESC_WORDS (0x40000u / 4u)
static uint32_t desc_mem[DESC_WORDS];
static uint8_t bg_mem[0x90000], obj_mem[0x48000], bgext_mem[0x9000], objext_mem[0x4800];
static uint8_t vram_mem[0x34000];
static uint32_t hd_mem[1024];

static void fuzz_images(void)
{
    int i;
    hd_mem[0] = 64; /* image 0: direct RGBA, at word 64 */
    hd_mem[1] = 8;
    hd_mem[2] = 8;
    hd_mem[4] = 256; /* image 1: indexed, at word 256 */
    hd_mem[5] = 8;
    hd_mem[6] = 8;
    hd_mem[8] = 512; /* image 2: indexed extended, at word 512 */
    hd_mem[9] = 8;
    hd_mem[10] = 8;
    for (i = 0; i < 64; ++i) {
        uint32_t t = rng();
        /* the direct form's alpha graded (the fold's accumulation walks) */
        hd_mem[64 + i] = ((t & 0xffu) << 24) | ((t >> 8) & 0xffffffu);
        /* the indexed forms: a fifth of the texels clear, the rest opaque */
        hd_mem[256 + i] = (t & 5u) == 0u ? 0u : (KET_OPAQUE | ((t >> 8) & 0xffu));
        hd_mem[512 + i] =
            (t & 5u) == 0u ? 0u
                           : (KET_OPAQUE | KET_EXTENDED | (((t >> 16) & 15u) << KET_EXT_PAL_SHIFT) |
                              ((t >> 24) & 0xffu));
    }
}

/* one frame's shared backdrop: the desc's head, the layers, the palettes, the params page --
 * what every frame has whatever its elements are */
static void frame_backdrop(uint32_t scale, int *engine_b, uint32_t *params)
{
    int b, i;

    memset(desc_mem, 0, sizeof(desc_mem));
    memset(bgext_mem, 0, sizeof(bgext_mem));

    *engine_b = (int)(rng() & 1u);
    desc_mem[KD_FLAGS] =
        (*engine_b ? KDF_ENGINE_B : 0u) | ((rng() & 1u) != 0u ? KDF_OBJ_ON : 0u) |
        ((rng() & 15u) << KDF_BG_ON_SHIFT) | ((rng() & 31u) == 0u ? KDF_SPLIT : 0u);
    for (b = 0; b < 4; ++b) {
        desc_mem[KD_LAYERS + (uint32_t)b * KD_LAYER_WORDS + KDL_KIND] =
            (rng() % (KDK_3D + 2u)) | (((rng() >> 4) & 7u) << KDL_EXT_SLOT_SHIFT) |
            ((rng() & 3u) == 0u ? KDL_256COLOURS : 0u);
    }
    /* the palette: the elements' indexed bank and the sprites' own at 256 up */
    for (i = 0; i < 256; ++i) {
        desc_mem[KHDAYS_DESC_WORDS + i / 2] |= (rng() & 0xffffu) << ((i & 1) * 16);
    }
    /* the extended layer palettes (kd_ext_color's own reads) */
    for (i = 0; i < (int)(sizeof(bgext_mem) / 2); ++i) {
        bgext_mem[2 * i] = (uint8_t)rng();
        bgext_mem[2 * i + 1] = (uint8_t)(rng() & 0x7fu);
    }

    memset(params, 0, 32u * sizeof(*params));
    params[0] = scale;
    params[1] = 256u * scale;
    params[2] = 192u * scale;
}

/* one fuzzed frame's desc and memories; returns the elements' count */
static uint32_t fuzz_frame(uint32_t scale, int *engine_b, uint32_t *params)
{
    uint32_t elements, e;

    frame_backdrop(scale, engine_b, params);
    elements = rng() % 13u;
    if ((rng() & 7u) == 0u) {
        elements = 13u + rng() % 19u; /* sometimes past the common case */
    }
    desc_mem[KD_ELEMENTS] = elements;
    for (e = 0; e < elements; ++e) {
        uint32_t *rec = desc_mem + KHDAYS_DESC_WORDS + 256 + e * KE_WORDS;
        uint32_t slot = (rng() & 1u) != 0u ? (KES_SPRITES | (rng() & 3u)) : (rng() & 3u);
        uint32_t iw = 8u, ih = 8u;
        float f, fw, fh;
        if ((rng() & 1u) != 0u) {
            slot |= KES_DIRECT;
        }
        if ((rng() & 3u) == 0u) {
            slot |= 1u << KES_SEMI_SHIFT; /* the sprites' semi mode */
        }
        if ((rng() & 7u) == 0u) {
            slot |= KES_PICTURE; /* the split form's early-out */
        }
        if ((rng() & 7u) == 0u) {
            slot |= KES_FINE; /* a mod's font label: the record's own flag, inert in the folds */
        }
        rec[KE_SLOT] = slot;
        f = (float)(int)(rng() % 300u) - 24.0f + ((rng() & 1u) != 0u ? 0.0f : 0.5f);
        memcpy(&rec[KE_X], &f, 4u);
        f = (float)(int)(rng() % 220u) - 24.0f + ((rng() & 1u) != 0u ? 0.0f : 0.5f);
        memcpy(&rec[KE_Y], &f, 4u);
        /* the geometry classes the 10 Dec field run broke and the first fuzz never generated:
         * a wide thin panel strip, a tall label, and w/h INDEPENDENT in the common case (was:
         * one number for both -- a w/h transposition was invisible) */
        switch (rng() % 4u) {
        case 0: /* panel strip: wide and thin (the pause menu's gray bar's class) */
            fw = (float)(40u + rng() % 160u);
            fh = (float)(1u + rng() % 4u);
            break;
        case 1: /* label: narrow and tall */
            fw = (float)(2u + rng() % 5u);
            fh = (float)(20u + rng() % 100u);
            break;
        default:
            fw = (float)(2u + rng() % 23u);
            fh = (float)(2u + rng() % 23u);
            break;
        }
        memcpy(&rec[KE_W], &fw, 4u);
        memcpy(&rec[KE_H], &fh, 4u);
        rec[KE_IMAGE] = rng() % 3u;
        /* the image's size independent of its box's (iw/ih a transposition-prone pair too),
         * within its 8x8 hold's room (the texels read as vv * iw + u) */
        if ((rng() & 7u) == 0u) {
            iw = ih = 0u; /* an unheld image: drawn transparent (the fallback) */
        } else {
            iw = 1u + rng() % 8u;
            ih = 1u + rng() % 8u;
        }
        rec[KE_IW] = iw;
        rec[KE_IH] = ih;
    }
    return elements;
}

/* the dots the sweep walks: the elements' own edges (where the folds change) and a scatter */
static uint32_t sample_dots(uint32_t dots[96][2])
{
    uint32_t n = 0, e, count = desc_mem[KD_ELEMENTS];
    for (e = 0; e < count && n < 32u; ++e) {
        const uint32_t *rec = desc_mem + KHDAYS_DESC_WORDS + 256 + e * KE_WORDS;
        float ex, ey, ew, eh;
        int x, row, dx, dy;
        memcpy(&ex, &rec[KE_X], 4u);
        memcpy(&ey, &rec[KE_Y], 4u);
        memcpy(&ew, &rec[KE_W], 4u);
        memcpy(&eh, &rec[KE_H], 4u);
        if (!(ew > 0.0f) || !(eh > 0.0f)) {
            continue;
        }
        for (dy = -1; dy <= 1; ++dy) {
            for (dx = -1; dx <= 1; ++dx) {
                x = (int)ex + dx * ((int)ew > 8 ? 8 : (int)ew);
                row = (int)ey + dy * ((int)eh > 8 ? 8 : (int)eh);
                if (x >= 0 && x < 256 && row >= 0 && row < 192 && n < 96u) {
                    dots[n][0] = (uint32_t)x;
                    dots[n][1] = (uint32_t)row;
                    ++n;
                }
            }
        }
    }
    while (n < 96u) {
        dots[n][0] = rng() % 256u;
        dots[n][1] = rng() % 192u;
        ++n;
    }
    return n;
}

/* the folds' own bases and the dots the sweep walks, shared by the fuzz and the scripted frames */
static const uint32_t base_pool[] = {0u, KD_OPAQUE | 0x03e0u, KD_OPAQUE | 0x7fffu, KD_HD | 0x112233u,
                                     KD_HD | 0x000000u, KD_OPAQUE | 0x0001fu};
static const uint32_t spr_pool[4][4] = {
    {0u, 0u, 0u, 0u},
    {KD_OPAQUE | 0x1234u, 1u, 0u, 0u},
    {KD_HD | 0x445566u, 3u, 1u, 1u},
    {KD_OPAQUE | 0x7c00u, 2u, 1u, 0u},
};
static uint32_t dots_pool[96][2];

/* the vertex stream's corner words against the flat words' invariant (part 4's placement/shear
 * surface): corner 0 (0,0), 1 (ew,0), 2 (ew,eh), 3 (0,eh) of the place scaled by N, the uv the
 * corner in the image's texels (render2d.c's own words). The folds read the flat words and never
 * the corners -- a transposed or squeezed corner (the 10 Dec field run's displaced glyphs and
 * stray lines) is invisible to them, and a mismatch here. Bitwise: the same expression in the
 * same order, -ffp-contract=off */
static uint32_t check_corners(const gl2d_element_bindings *t, uint32_t scale)
{
    uint32_t e, k, bad = 0;
    for (e = 0; e < t->elements; ++e) {
        const uint32_t *v = t->verts + (size_t)e * 4u * GL2D_EV_WORDS;
        float ex, ey, ew, eh;
        uint32_t iw, ih;
        memcpy(&ex, &v[GL2D_EV_X], 4u);
        memcpy(&ey, &v[GL2D_EV_Y], 4u);
        memcpy(&ew, &v[GL2D_EV_W], 4u);
        memcpy(&eh, &v[GL2D_EV_H], 4u);
        iw = v[GL2D_EV_IW];
        ih = v[GL2D_EV_IH];
        for (k = 0; k < 4u; ++k) {
            const uint32_t *c = v + k * GL2D_EV_WORDS;
            const float cx = (k == 1u || k == 2u) ? ew : 0.0f;
            const float cy = (k >= 2u) ? eh : 0.0f;
            float pos_x, pos_y, uv_x, uv_y;
            memcpy(&pos_x, &c[GL2D_EV_POS_X], 4u);
            memcpy(&pos_y, &c[GL2D_EV_POS_Y], 4u);
            memcpy(&uv_x, &c[GL2D_EV_U], 4u);
            memcpy(&uv_y, &c[GL2D_EV_V], 4u);
            if (pos_x != (ex + cx) * (float)scale || pos_y != (ey + cy) * (float)scale ||
                uv_x != cx * (float)iw / ew || uv_y != cy * (float)ih / eh) {
                ++bad;
            }
        }
    }
    return bad;
}

/* judge one prepared frame (desc_mem and the memories filled): the stream's quads count, the
 * corner words, and the folds pixel-exact at the sampled dots. 1: judged; 0: refused or a
 * mismatch (logged) */
static int judge_frame(int frame, uint32_t scale, int engine_b, uint32_t *params,
                       uint32_t elements)
{
    khdays_compose_host_memory memory;
    gl2d_render2d_inputs in;
    gl2d_element_bindings bind;
    gl2d_ctx ctx;
    uint32_t ndots, d, spec_shown = 0, e;

    for (e = 0; e < elements; ++e) {
        const uint32_t *rec = desc_mem + KHDAYS_DESC_WORDS + 256 + e * KE_WORDS;
        float ew, eh;
        memcpy(&ew, &rec[KE_W], 4u);
        memcpy(&eh, &rec[KE_H], 4u);
        spec_shown += (uint32_t)shown_spec(rec[KE_IW], rec[KE_IH], ew, eh);
    }

    memset(&memory, 0, sizeof(memory));
    memory.bg = bg_mem;
    memory.obj = obj_mem;
    memory.bgext = bgext_mem;
    memory.objext = objext_mem;
    memory.vram = vram_mem;
    memory.hd = hd_mem;

    memset(&in, 0, sizeof(in));
    in.desc = desc_mem;
    in.bg = bg_mem;
    in.bgext = bgext_mem;
    in.obj = obj_mem;
    in.objext = objext_mem;
    in.hd = hd_mem;
    in.hd_bytes = sizeof(hd_mem);
    in.scale = scale;
    in.engine_b = engine_b;

    gl2d_init(&ctx, NULL);
    {
        const int drawn = gl2d_render2d_elements(&ctx, &in);
        /* the stream holds exactly the shown elements: the fallback's rule, part 3, at
         * its real job (a dropped HUD element is a missing quad here -- and a quad kept
         * from the frame before, the stuck-popup class, is an extra one). A mismatch is
         * logged but the folds still run over whatever quads there are */
        if ((uint32_t)drawn != spec_shown) {
            printf("frame %d: %d quads, %u shown elements per the rule\n", frame, drawn,
                   spec_shown);
            ++failures;
        }
        if (drawn == 0) {
            return 0;
        }
    }
    if (!gl2d_eval_element_bindings(&ctx, &bind)) {
        printf("frame %d: REFUSED -- the renderer left no element bindings\n", frame);
        ++failures;
        return 0;
    }
    {
        /* logged and the folds still run: every sabotage is its own part's to catch in one run */
        const uint32_t bad = check_corners(&bind, scale);
        if (bad != 0u) {
            printf("frame %d: %u corner words off the flat words' invariant\n", frame, bad);
            ++failures;
        }
    }

    ndots = sample_dots(dots_pool);
    for (d = 0; d < ndots; ++d) {
        const int x = (int)dots_pool[d][0], row = (int)dots_pool[d][1];
        uint32_t fy, fx;
        for (fy = 0; fy < scale; ++fy) {
            for (fx = 0; fx < scale; ++fx) {
                int b;
                for (b = 0; b < 4; ++b) {
                    const uint32_t base = base_pool[(x + row + (int)fx + (int)fy + b) % 6];
                    uint32_t got, want;
                    if ((desc_mem[KD_FLAGS] & (1u << (KDF_BG_ON_SHIFT + (uint32_t)b))) == 0u) {
                        continue;
                    }
                    got = gl2d_eval_element_layer(&bind, b, x, row, fx, fy, base);
                    if (khdays_gfx_compose_host_element_fold(desc_mem, &memory, params, b, x,
                                                             row, fx, fy, base, &want) != 0) {
                        printf("frame %d: REFUSED -- the emulator refuses this params page\n",
                               frame);
                        ++failures;
                        return 0;
                    }
                    if (got != want) {
                        printf("frame %d b%d (%d,%d,%u,%u) base %08x: got %08x want %08x\n",
                               frame, b, x, row, fx, fy, base, got, want);
                        ++failures;
                        return 0;
                    }
                }
                if ((desc_mem[KD_FLAGS] & KDF_OBJ_ON) != 0u) {
                    const uint32_t *s = spr_pool[(x + row) & 3];
                    uint32_t got4[4], want4[4], k;
                    gl2d_eval_element_sprites(&bind, x, row, fx, fy, s, got4);
                    if (khdays_gfx_compose_host_element_sprites_fold(desc_mem, &memory, params,
                                                                     x, row, fx, fy, s,
                                                                     want4) != 0) {
                        printf("frame %d: REFUSED -- the emulator refuses this params page\n",
                               frame);
                        ++failures;
                        return 0;
                    }
                    for (k = 0; k < 4u; ++k) {
                        if (got4[k] != want4[k]) {
                            printf("frame %d spr (%d,%d,%u,%u): word %u got %08x want %08x\n",
                                   frame, x, row, fx, fy, k, got4[k], want4[k]);
                            ++failures;
                            return 0;
                        }
                    }
                }
            }
        }
    }
    return 1;
}

static int test_folds(void)
{
    uint32_t params[32];
    int frame, judged = 0;

    memset(bg_mem, 0, sizeof(bg_mem));  /* the folds read only the HD buffer, the palette */
    memset(obj_mem, 0, sizeof(obj_mem)); /* and the extended palettes -- the areas stay zero */
    memset(vram_mem, 0, sizeof(vram_mem));
    fuzz_images();

    for (frame = 0; frame < 240; ++frame) {
        const uint32_t scale = 1u + (uint32_t)(frame % 3); /* 1x, 2x and 3x each get their turn */
        int engine_b;
        uint32_t elements = fuzz_frame(scale, &engine_b, params);
        judged += judge_frame(frame, scale, engine_b, params, elements);
    }
    printf("folds: %d fuzzed frames exact (the stream vs the per-pixel compose's own fold)\n",
           judged);
    return judged;
}

/* ---- part 5: the popup/drop sequence --------------------------------------------------------- */

/* the10 Dec tutorial's shape, scripted: a menu's label rows and a panel strip, a popup panel
 * and its labels appearing over them, then dropping again. phase 0 the menu, 1 the popup up,
 * 2 the menu again (the stuck-popup class: anything of phase 1 kept is a count mismatch), 3 the
 * menu with one label moved (the update case). Returns the elements' count */
static uint32_t script_frame(uint32_t scale, int *engine_b, uint32_t *params, int phase)
{
    static const struct {
        float x, y, w, h;
        uint32_t iw, ih, slot;
    } menu[7] = {
        {20.0f, 8.0f, 216.0f, 3.0f, 8u, 8u, 0u | KES_DIRECT},           /* panel strip */
        {28.0f, 24.0f, 96.0f, 8.0f, 8u, 8u, 0u | KES_DIRECT},           /* label rows */
        {28.0f, 40.0f, 112.0f, 8.0f, 8u, 8u, 0u | KES_DIRECT},
        {28.0f, 56.0f, 80.0f, 8.0f, 8u, 8u, 0u | KES_DIRECT},
        {28.0f, 72.0f, 120.0f, 8.0f, 8u, 8u, 0u | KES_DIRECT},
        {28.0f, 88.0f, 88.0f, 8.0f, 8u, 8u, 0u | KES_DIRECT},
        {28.0f, 104.0f, 104.0f, 8.0f, 8u, 8u, 0u | KES_DIRECT},
    };
    static const struct {
        float x, y, w, h;
        uint32_t iw, ih, slot;
    } popup[3] = {
        {48.0f, 44.0f, 160.0f, 88.0f, 8u, 8u, 1u | KES_DIRECT}, /* the popup's panel */
        {56.0f, 56.0f, 128.0f, 8.0f, 8u, 8u, 1u | KES_DIRECT},  /* its two labels */
        {56.0f, 72.0f, 128.0f, 8.0f, 8u, 8u, 1u | KES_DIRECT},
    };
    uint32_t elements = 0, e;
    float f;

    frame_backdrop(scale, engine_b, params);
    for (e = 0; e < 7u; ++e) {
        uint32_t *rec = desc_mem + KHDAYS_DESC_WORDS + 256 + elements * KE_WORDS;
        rec[KE_SLOT] = menu[e].slot;
        memcpy(&rec[KE_X], &menu[e].x, 4u);
        memcpy(&rec[KE_Y], &menu[e].y, 4u);
        memcpy(&rec[KE_W], &menu[e].w, 4u);
        memcpy(&rec[KE_H], &menu[e].h, 4u);
        rec[KE_IMAGE] = 1u; /* indexed: the palette's own covers */
        rec[KE_IW] = menu[e].iw;
        rec[KE_IH] = menu[e].ih;
        ++elements;
    }
    if (phase == 1) {
        for (e = 0; e < 3u; ++e) {
            uint32_t *rec = desc_mem + KHDAYS_DESC_WORDS + 256 + elements * KE_WORDS;
            rec[KE_SLOT] = popup[e].slot;
            memcpy(&rec[KE_X], &popup[e].x, 4u);
            memcpy(&rec[KE_Y], &popup[e].y, 4u);
            memcpy(&rec[KE_W], &popup[e].w, 4u);
            memcpy(&rec[KE_H], &popup[e].h, 4u);
            rec[KE_IMAGE] = 1u;
            rec[KE_IW] = popup[e].iw;
            rec[KE_IH] = popup[e].ih;
            ++elements;
        }
    }
    if (phase == 3) {
        /* one label moved and resized: the frame's change, the same stream's fresh quads */
        uint32_t *rec = desc_mem + KHDAYS_DESC_WORDS + 256 + 2 * KE_WORDS;
        f = 64.5f;
        memcpy(&rec[KE_X], &f, 4u);
        f = 41.0f;
        memcpy(&rec[KE_Y], &f, 4u);
    }
    desc_mem[KD_ELEMENTS] = elements;
    return elements;
}

static void test_popup_sequence(void)
{
    uint32_t params[32];
    int phase, judged = 0;
    for (phase = 0; phase < 4; ++phase) {
        const uint32_t scale = 2u;
        int engine_b;
        uint32_t elements = script_frame(scale, &engine_b, params, phase);
        judged += judge_frame(1000 + phase, scale, engine_b, params, elements);
    }
    CHECK(judged == 4); /* every phase judged: the menu, the popup up, the drop, the update */
    printf("popup/drop: 4 scripted frames judged (menu, popup up, the drop's frame, an update)\n");
}

int main(void)
{
    int judged;
    test_lever();
    test_can();
    test_element_shown();
    judged = test_folds();
    test_popup_sequence();
    if (failures == 0) {
        printf("quads2d_test: PASS -- the lever, the coverage rule, the element fallback and "
               "%d frames of folds are exact\n",
               judged);
        return 0;
    }
    printf("quads2d_test: FAIL -- %d mismatches\n", failures);
    return 1;
}
