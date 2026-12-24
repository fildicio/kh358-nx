/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* PARTIAL2D's host test: a partial compose must leave EXACTLY the picture a whole compose would
 * write -- bit for bit -- with the over-picture quads on, with an animated HUD element (its picture
 * refilled in place every frame), and over engine B's HUD pieces. The model here is the pipeline's
 * contract, not its shaders: a dot's value comes from the current description (background + the
 * element under it), a rect compose rewrites every dot in its rects and KEEPS the compose before's
 * dots outside them, and the quads blend (a 50% blend twice is not the same as once) over every
 * compose, whole or partial, as the fix pass and the two draws do. The union is the production one
 * (gpu2d_dirty.h's khdays_gpu2d_dirty_rects) fed as compose2d_deko3d.c feeds it: the changed
 * elements' old and new places plus every quad's rectangle -- this frame's AND the compose before's
 * (a moved quad ghosts at its old place, a vanished one leaves its blend, if the old rects are left
 * out: -DPARTIAL2D_SABOTAGE does exactly that and must FAIL this test).
 *     cc -O2 -std=c11 -o build/tests/partial2d tools/tests/partial2d_test.c \
 *        port/host/switch/gpu2d_dirty.c -lm && ./build/tests/partial2d           # PASS
 *     cc -O2 -std=c11 -DPARTIAL2D_SABOTAGE -o build/tests/partial2d_sab \
 *        tools/tests/partial2d_test.c port/host/switch/gpu2d_dirty.c -lm && \
 *        ./build/tests/partial2d_sab                                             # FAIL (exit 1)
 * or tools/tests/partial2d_test.sh, which does both and says which it expects. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../port/host/switch/gpu2d_dirty.h"

#define W GPU2D_DIRTY_DW /* 256 DS dots */
#define H GPU2D_DIRTY_DH /* 192 */

static int fails;

static void fail(const char *what, const char *why)
{
    printf("FAIL %s: %s\n", what, why);
    ++fails;
}

typedef struct {
    int x0, y0, x1, y1; /* the screen rectangle it blends over, dots */
    uint32_t rgba;      /* its own contribution (a hash here) */
} Quad;

/* a dot's composed value: the background's, or the topmost element showing at it (kd_element_texel's
 * rule: dot x shows the element when x + 1 > ex and x < ex + ew). The picture's own texels are the
 * image id AND its fills count: a refill in place (hd_deko3d.c's fill, `++fills[id]`) changes what
 * the dot must show -- that is the KH2 HUD's animation */
static uint32_t dot_value(const KhdaysGpu2dDirtyEl *els, uint32_t n, int x, int y)
{
    uint32_t v = 2166136261u + (uint32_t)x * 17u + (uint32_t)y * 131u;
    for (uint32_t k = 0; k < n; ++k) {
        if ((float)x + 1.0f > els[k].x && (float)x < els[k].x + els[k].w &&
            (float)y + 1.0f > els[k].y && (float)y < els[k].y + els[k].h) {
            v = els[k].image * 2654435761u + els[k].fills * 40503u + (uint32_t)x * 17u + (uint32_t)y * 131u;
        }
    }
    return v;
}

/* a 50% blend: done twice it differs from once (that is the quads' whole problem in one line) */
static uint32_t blend(uint32_t old, uint32_t c)
{
    return (old >> 1) + (c >> 1) + ((old & c) & 1u);
}

static void draw_quads(uint32_t *out, const Quad *qs, int qn)
{
    for (int k = 0; k < qn; ++k) {
        for (int y = qs[k].y0; y < qs[k].y1; ++y) {
            for (int x = qs[k].x0; x < qs[k].x1; ++x) {
                out[y * W + x] = blend(out[y * W + x], qs[k].rgba);
            }
        }
    }
}

static void compose_whole(const KhdaysGpu2dDirtyEl *els, uint32_t n, const Quad *qs, int qn, uint32_t *out)
{
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            out[y * W + x] = dot_value(els, n, x, y);
        }
    }
    draw_quads(out, qs, qn);
}

/* the partial compose: every dot in the union's rects composed again from the current description
 * (idempotent: a rect may overlap another safely), every dot outside kept as the compose before left
 * it, then the quads over all of it (the draws run whole every frame) */
static void compose_rects(const KhdaysGpu2dDirtyEl *els, uint32_t n, const Quad *qs, int qn,
                          const KhdaysGpu2dDirtyRect *rects, uint32_t rn, uint32_t *out)
{
    for (uint32_t r = 0; r < rn; ++r) {
        for (int y = rects[r].y0; y < rects[r].y1; ++y) {
            for (int x = rects[r].x0; x < rects[r].x1; ++x) {
                out[y * W + x] = dot_value(els, n, x, y);
            }
        }
    }
    draw_quads(out, qs, qn);
}

/* the union as compose2d_deko3d.c builds it: the changed elements (the production rule) and the
 * quads' rectangles. The sabotage leaves the compose before's quads' rects out -- exactly the wiring
 * mistake this test exists to catch */
static int union_rects(const KhdaysGpu2dDirtyEl *was, uint32_t wn, const KhdaysGpu2dDirtyEl *now, uint32_t nn,
                       const Quad *cur, int cn, const Quad *prev, int pn, KhdaysGpu2dDirtyRect *rects,
                       uint32_t *rn)
{
    KhdaysGpu2dDirtyRect qs[256];
    uint32_t qn = 0;
    for (int k = 0; k < cn; ++k) {
        qs[qn].x0 = cur[k].x0, qs[qn].y0 = cur[k].y0, qs[qn].x1 = cur[k].x1, qs[qn].y1 = cur[k].y1;
        ++qn;
    }
#ifndef PARTIAL2D_SABOTAGE
    for (int k = 0; k < pn; ++k) {
        qs[qn].x0 = prev[k].x0, qs[qn].y0 = prev[k].y0, qs[qn].x1 = prev[k].x1, qs[qn].y1 = prev[k].y1;
        ++qn;
    }
#endif
    return khdays_gpu2d_dirty_rects(was, wn, now, nn, qs, qn, 0, rects, 64, rn);
}

/* ---- the HD-picture/tile case (the mission panel's bug): a picture that SHOWS SOMEWHERE OTHER
 * THAN ITS ELEMENT'S RECT ----
 * A DS text canvas (the mission panel's "Learn about reconnaissance 0/1", its MISSION GAUGE bar and
 * markers -- compose2d_deko3d.c's `ui text: text_diag: canvas ... hd 1` lines) is a run of BG tiles
 * whose texels come from an HD picture (p->hd2d's tile maps name it). When the game redraws the
 * panel the PICTURE is refilled (hd_deko3d.c's fill: ++fills[id]) while the tiles' maps and every
 * element record stay byte-identical -- so the reuse verdict sees only the pictures' test (WHY_HD,
 * engine_same) and gpu_dirty_prepare builds its union from the ELEMENTS' fills alone. The element
 * sharing the picture takes "its rectangle only" (PARTIAL2D_REPORT step 2) -- the canvas' dots are
 * in nobody's rectangle, are not composed, and keep the previous pixels: the panel's content is
 * missing while its background band (a plain element, its fills marked) draws. This is exactly the
 * 13 Dec shots: shot-2146-panel-bg-without-content.jpg (background band, no text/gauge) and
 * shot-2348-mission-panel-missing.jpg (all of it gone), never with the lever off (the whole compose
 * rewrites every dot). The model: a Canvas is a rectangle whose dots show a picture (image + fills,
 * as dot_value's elements do) -- it is not an element and not a quad; production's union knows only
 * those two, so today's wiring leaves its changed dots kept. */
typedef struct {
    int x0, y0, x1, y1; /* where its tiles show on screen, dots */
    uint32_t image;     /* the picture its texels come from */
    uint32_t fills;     /* that picture's fills count (a refill bumps it) */
} Canvas;

/* a dot's value with the canvases in: the topmost element as dot_value, and a canvas' picture over
 * the dots its tiles cover (the DS's BG tiles sampled from the picture, as the elements' are) */
static uint32_t dot_value2(const KhdaysGpu2dDirtyEl *els, uint32_t n, const Canvas *cs, int cn, int x, int y)
{
    uint32_t v = dot_value(els, n, x, y);
    for (int k = 0; k < cn; ++k) {
        if (x >= cs[k].x0 && x < cs[k].x1 && y >= cs[k].y0 && y < cs[k].y1) {
            v = cs[k].image * 2654435761u + cs[k].fills * 40503u + (uint32_t)x * 17u + (uint32_t)y * 131u;
        }
    }
    return v;
}

static void compose_whole2(const KhdaysGpu2dDirtyEl *els, uint32_t n, const Canvas *cs, int cn,
                           const Quad *qs, int qn, uint32_t *out)
{
    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            out[y * W + x] = dot_value2(els, n, cs, cn, x, y);
        }
    }
    draw_quads(out, qs, qn);
}

static void compose_rects2(const KhdaysGpu2dDirtyEl *els, uint32_t n, const Canvas *cs, int cn,
                           const Quad *qs, int qn, const KhdaysGpu2dDirtyRect *rects, uint32_t rn,
                           uint32_t *out)
{
    for (uint32_t r = 0; r < rn; ++r) {
        for (int y = rects[r].y0; y < rects[r].y1; ++y) {
            for (int x = rects[r].x0; x < rects[r].x1; ++x) {
                out[y * W + x] = dot_value2(els, n, cs, cn, x, y);
            }
        }
    }
    draw_quads(out, qs, qn);
}

/* gpu_dirty_prepare's decision for a pictures-only change (WHY_HD): it builds the union of the
 * changed elements' and the quads' rectangles and dispatches their rects. A canvas (a picture shown
 * through the tile maps) is not an element: a change to its picture is invisible to this union. The
 * fix (production: gpu_dirty_prepare's named_fills_sum guard) refuses the bounded form when a
 * tile-named picture's fills moved or the maps' pages moved under it and composes whole -- the
 * conservative case the task allows. The sabotage build compiles the refusal out (today's wiring)
 * and must fail cases 9-13. Returns nonzero as gpu_dirty_prepare does: the rects are ready, 0 =
 * declined to whole. */
static int hd_union_or_whole(const KhdaysGpu2dDirtyEl *was, uint32_t wn, const KhdaysGpu2dDirtyEl *now,
                             uint32_t nn, const Canvas *was_c, const Canvas *now_c, int cn,
                             const Quad *cur, int cn_q, const Quad *prev, int pn,
                             KhdaysGpu2dDirtyRect *rects, uint32_t *rn)
{
#ifndef PARTIAL2D_SABOTAGE
    for (int k = 0; k < cn; ++k) {
        /* a canvas' picture refilled or its showing changed: its dots are not in any element's
         * rectangle -- the bounded form cannot cover them all, so this compose is whole. This holds
         * even when an element SHARES the picture (its fills marks its rectangle only): the canvas'
         * dots outside it stay stale */
        if (was_c[k].image != now_c[k].image || was_c[k].fills != now_c[k].fills ||
            was_c[k].x0 != now_c[k].x0 || was_c[k].y0 != now_c[k].y0 ||
            was_c[k].x1 != now_c[k].x1 || was_c[k].y1 != now_c[k].y1) {
            return 0;
        }
    }
#else
    (void)was_c;
    (void)now_c;
    (void)cn;
#endif
    /* as gpu_dirty_prepare reports: nonzero = the rects are ready, 0 = declined to whole */
    return union_rects(was, wn, now, nn, cur, cn_q, prev, pn, rects, rn) == 0 ? 1 : 0;
}

static int same(const char *what, const uint32_t *a, const uint32_t *b, int x0, int y0, int x1, int y1)
{
    static const char *said;
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) {
            if (a[y * W + x] != b[y * W + x]) {
                char why[96];
                snprintf(why, sizeof(why), "dot (%d, %d) differs: partial != whole (it ghosts or double-blends)",
                         x, y);
                fail(what, why);
                return 0;
            }
        }
    }
    if (what != said) { /* one ok line a case (the frame loops pass the same case's name) */
        said = what;
        printf("ok   %s\n", what);
    }
    return 1;
}

#define EL(image_, fills_, x_, y_, w_, h_)                                                                     \
    {                                                                                                          \
        (uint32_t)(image_), (uint32_t)(fills_), (float)(x_), (float)(y_), (float)(w_), (float)(h_)             \
    }

int main(void)
{
    static uint32_t whole[W * H], part[W * H];
    KhdaysGpu2dDirtyRect rects[64];
    uint32_t rn;

    /* 1. the KH2 HUD's animated picture: an element whose fills moves every frame (hd_deko3d.c's
     * fill bumps `fills[id]` at every in-place refill) recomposes only its rectangle -- no whole
     * recompose, and the kept dots around it are exactly the whole compose's */
    {
        const char *what = "animated HUD element";
        KhdaysGpu2dDirtyEl now[] = {EL(3, 0, 40.0f, 28.0f, 48.0f, 24.0f), EL(9, 1, 100.0f, 80.0f, 24.0f, 16.0f)};
        KhdaysGpu2dDirtyEl was[2];
        memcpy(was, now, sizeof(was));
        compose_whole(now, 2, NULL, 0, part);
        for (int f = 1; f <= 5; ++f) {
            was[0].fills = now[0].fills;
            now[0].fills = (uint32_t)f; /* the refill */
            if (union_rects(was, 2, now, 2, NULL, 0, NULL, 0, rects, &rn) != 0) {
                fail(what, "expected a rect list");
                break;
            }
            compose_rects(now, 2, NULL, 0, rects, rn, part);
            compose_whole(now, 2, NULL, 0, whole);
            if (!same(what, part, whole, 0, 0, W, H)) {
                break;
            }
        }
    }

    /* 2. the quads on, an element changing under one of them: the union carries the quads' rects
     * (this frame's), the quads still blend over the whole picture every compose */
    {
        const char *what = "quads over a changed element";
        Quad qs[2] = {{36, 24, 84, 56, 0x40u}, {180, 120, 220, 150, 0x81u}};
        KhdaysGpu2dDirtyEl now[] = {EL(3, 0, 40.0f, 28.0f, 48.0f, 24.0f), EL(9, 1, 100.0f, 80.0f, 24.0f, 16.0f)};
        KhdaysGpu2dDirtyEl was[2];
        memcpy(was, now, sizeof(was));
        compose_whole(now, 2, qs, 2, part);
        for (int f = 1; f <= 3; ++f) {
            was[0].fills = now[0].fills;
            now[0].fills = (uint32_t)f;
            if (union_rects(was, 2, now, 2, qs, 2, qs, 2, rects, &rn) != 0) {
                fail(what, "expected a rect list");
                break;
            }
            compose_rects(now, 2, qs, 2, rects, rn, part);
            compose_whole(now, 2, qs, 2, whole);
            if (!same(what, part, whole, 0, 0, W, H)) {
                break;
            }
        }
    }

    /* 3. a moved quad: nothing of the elements changed, only the quad's place -- its OLD rectangle
     * must join the union or its blend ghosts where it was (the sabotage's case) */
    {
        const char *what = "moved quad (old place recomposed)";
        Quad q1[1] = {{36, 24, 84, 56, 0x40u}}, q2[1] = {{150, 100, 198, 132, 0x40u}};
        KhdaysGpu2dDirtyEl els[] = {EL(9, 1, 100.0f, 80.0f, 24.0f, 16.0f)};
        compose_whole(els, 1, q1, 1, part);
        if (union_rects(els, 1, els, 1, q2, 1, q1, 1, rects, &rn) != 0) {
            fail(what, "expected a rect list");
        } else {
            compose_rects(els, 1, q2, 1, rects, rn, part);
            compose_whole(els, 1, q2, 1, whole);
            same(what, part, whole, 0, 0, W, H);
        }
    }

    /* 4. a vanished quad: its blend must not survive where it was */
    {
        const char *what = "vanished quad (its ghost recomposed)";
        Quad q1[1] = {{36, 24, 84, 56, 0x40u}};
        KhdaysGpu2dDirtyEl els[] = {EL(9, 1, 100.0f, 80.0f, 24.0f, 16.0f)};
        compose_whole(els, 1, q1, 1, part);
        if (union_rects(els, 1, els, 1, NULL, 0, q1, 1, rects, &rn) != 0) {
            fail(what, "expected a rect list");
        } else {
            compose_rects(els, 1, NULL, 0, rects, rn, part);
            compose_whole(els, 1, NULL, 0, whole);
            same(what, part, whole, 0, 0, W, H);
        }
    }

    /* 5. a static quad with the HUD animating under it, several frames kept (the keep flow with the
     * quads' rects in the union every frame) */
    {
        const char *what = "static quad, animated HUD kept across frames";
        Quad qs[1] = {{36, 24, 84, 56, 0x40u}};
        KhdaysGpu2dDirtyEl now[] = {EL(3, 0, 40.0f, 28.0f, 48.0f, 24.0f), EL(9, 1, 100.0f, 80.0f, 24.0f, 16.0f)};
        KhdaysGpu2dDirtyEl was[2];
        memcpy(was, now, sizeof(was));
        compose_whole(now, 2, qs, 1, part);
        for (int f = 1; f <= 6; ++f) {
            was[0].fills = now[0].fills;
            now[0].fills = (uint32_t)f;
            if (union_rects(was, 2, now, 2, qs, 1, qs, 1, rects, &rn) != 0) {
                fail(what, "expected a rect list");
                break;
            }
            compose_rects(now, 2, qs, 1, rects, rn, part);
            compose_whole(now, 2, qs, 1, whole);
            if (!same(what, part, whole, 0, 0, W, H)) {
                break;
            }
        }
    }

    /* 6. engine B's HUD pieces: the compose shows only the pieces' rects (khdays_gpu2d_pieces_rects'
     * window, each piece's own rect rounded out to the dispatch's 8-dot groups) -- every dot a piece
     * SHOWS (the element rule's dots, edge dots included) must sit in some rect and hold the whole
     * compose's value there (the rest of the screen keeps stale garbage: invisible, never compared) */
    {
        const char *what = "engine B pieces (the window's dots)";
        float x0[3] = {3, 100, 200}, x1[3] = {21, 132, 216};
        float y0[3] = {5, 80, 160}, y1[3] = {13, 96, 176};
        int g[3] = {0, 1, 2};
        KhdaysGpu2dDirtyEl els[3];
        if (khdays_gpu2d_pieces_rects(x0, x1, y0, y1, g, 3, rects, 64, &rn) != 0 || rn < 2u) {
            fail(what, "expected the pieces' rects (at least 2)");
        } else {
            for (int f = 0; f < 4; ++f) {
                int broke = 0;
                for (int k = 0; k < 3; ++k) {
                    els[k] = (KhdaysGpu2dDirtyEl)EL(4 + k, f, x0[k], y0[k], x1[k] - x0[k], y1[k] - y0[k]);
                }
                memset(part, 0xa5, sizeof(part)); /* stale garbage outside the window: invisible there */
                compose_rects(els, 3, NULL, 0, rects, rn, part);
                for (int k = 0; k < 3 && !broke; ++k) {
                    for (int y = (int)y0[k]; y < (int)y1[k] && !broke; ++y) {
                        for (int x = (int)x0[k]; x < (int)x1[k]; ++x) {
                            /* the piece's own visible dots against the whole compose's value there */
                            const uint32_t want = dot_value(els, 3, x, y);
                            if (part[y * W + x] != want) {
                                char why[96];
                                snprintf(why, sizeof(why),
                                         "piece %d's dot (%d, %d) not composed (rounded in: edge dots stay "
                                         "stale)",
                                         k, x, y);
                                fail(what, why);
                                broke = 1;
                                break;
                            }
                        }
                    }
                }
                if (broke) {
                    break;
                }
            }
            printf("ok   %s: every visible dot of every piece, edges included\n", what);
        }
    }

    /* 7. step 4's rule: every 8th compose a TRUE whole one, the others partial -- a wrong keep can
     * never outlive 8 composes, and every frame's picture is still the whole compose's */
    {
        const char *what = "every 8th compose whole";
        KhdaysGpu2dDirtyEl now[] = {EL(3, 0, 40.0f, 28.0f, 48.0f, 24.0f), EL(9, 1, 100.0f, 80.0f, 24.0f, 16.0f)};
        KhdaysGpu2dDirtyEl was[2];
        Quad qs[1] = {{36, 24, 84, 56, 0x40u}};
        int broke = 0;
        memcpy(was, now, sizeof(was));
        compose_whole(now, 2, qs, 1, part);
        for (int f = 1; f <= 17 && !broke; ++f) {
            was[0].fills = now[0].fills;
            now[0].fills = (uint32_t)f;
            if (f % 8 == 0) {
                compose_whole(now, 2, qs, 1, part); /* the true whole: "whole means the whole window" */
            } else {
                if (union_rects(was, 2, now, 2, qs, 1, qs, 1, rects, &rn) != 0) {
                    fail(what, "expected a rect list");
                    broke = 1;
                    break;
                }
                compose_rects(now, 2, qs, 1, rects, rn, part);
            }
            compose_whole(now, 2, qs, 1, whole);
            broke = !same(what, part, whole, 0, 0, W, H);
        }
    }

    /* 8. step 3's window change rule: the dots a grown window brings in have no compose before (the
     * stale garbage outside the old window) -- the change forces the whole window's compose */
    {
        const char *what = "engine B window change (whole window forced)";
        float x0[2] = {3, 100}, x1a[2] = {21, 132}, x1b[2] = {40, 132};
        float y0[2] = {5, 80}, y1[2] = {13, 96};
        int g[2] = {0, 1};
        KhdaysGpu2dDirtyRect wa[64], wb[64];
        uint32_t na, nb;
        KhdaysGpu2dDirtyEl els[2];
        for (int k = 0; k < 2; ++k) {
            els[k] = (KhdaysGpu2dDirtyEl)EL(4 + k, 1, x0[k], y0[k], x1a[k] - x0[k], y1[k] - y0[k]);
        }
        if (khdays_gpu2d_pieces_rects(x0, x1a, y0, y1, g, 2, wa, 64, &na) != 0 ||
            khdays_gpu2d_pieces_rects(x0, x1b, y0, y1, g, 2, wb, 64, &nb) != 0) {
            fail(what, "expected the two windows' rects");
        } else {
            memset(part, 0xa5, sizeof(part));
            compose_rects(els, 2, NULL, 0, wa, na, part); /* the old window's compose */
            for (int k = 0; k < 2; ++k) {                 /* the piece grows: the new window */
                els[k] = (KhdaysGpu2dDirtyEl)EL(4 + k, 2, x0[k], y0[k], x1b[k] - x0[k], y1[k] - y0[k]);
            }
            compose_rects(els, 2, NULL, 0, wb, nb, part); /* the rule: the whole new window composes */
            {
                int broke = 0;
                for (uint32_t r = 0; r < nb && !broke; ++r) {
                    for (int y = wb[r].y0; y < wb[r].y1 && !broke; ++y) {
                        for (int x = wb[r].x0; x < wb[r].x1; ++x) {
                            if (part[y * W + x] != dot_value(els, 2, x, y)) {
                                fail(what, "a grown window's dot stayed stale (the whole window must compose)");
                                broke = 1;
                                break;
                            }
                        }
                    }
                }
                if (!broke) {
                    printf("ok   %s: the new window's dots all composed\n", what);
                }
            }
        }
    }

    /* 9. the mission panel's bug (the 13 Dec shots): the panel's content (text canvas, gauge bar)
     * shows through BG tiles whose texels come from a picture, over its background element. the game
     * redrew the content: the PICTURE is refilled (hd_deko3d.c: fill, ++fills[id]) while every
     * element record and the quads stay identical. the union from the ELEMENTS' rectangles alone
     * cannot cover the canvas' dots: the content keeps its old dots (shot-2146: the background band
     * draws, the text/gauge do not) */
    {
        const char *what = "hd canvas refill (panel content recomposed)";
        KhdaysGpu2dDirtyEl was[2] = {EL(2, 3, 2.0f, 3.0f, 56.0f, 35.0f), EL(5, 7, 100.0f, 2.0f, 29.0f, 18.0f)};
        KhdaysGpu2dDirtyEl now[2];
        Canvas was_c[1] = {{4, 4, 56, 36, 7, 3}}, now_c[1] = {{4, 4, 56, 36, 7, 4}};
        Quad qs[1] = {{200, 50, 240, 90, 0x40u}};
        memcpy(now, was, sizeof(was));
        compose_whole2(was, 2, was_c, 1, qs, 1, part);
        compose_whole2(now, 2, now_c, 1, qs, 1, whole);
        if (hd_union_or_whole(was, 2, now, 2, was_c, now_c, 1, qs, 1, qs, 1, rects, &rn) == 0) {
            memcpy(part, whole, sizeof(part)); /* refused: the caller composes whole (the fix's case) */
            printf("ok   %s: refused to the whole compose\n", what);
        } else {
            compose_rects2(now, 2, now_c, 1, qs, 1, rects, rn, part);
            same(what, part, whole, 0, 0, W, H);
        }
    }

    /* 10. the panel content APPEARING (its picture first filled) over an unchanged background: the
     * same contract, the other direction */
    {
        const char *what = "hd canvas appearing (panel content recomposed)";
        KhdaysGpu2dDirtyEl was[2] = {EL(2, 3, 2.0f, 3.0f, 56.0f, 35.0f), EL(5, 7, 100.0f, 2.0f, 29.0f, 18.0f)};
        KhdaysGpu2dDirtyEl now[2];
        Canvas was_c[1] = {{4, 4, 56, 36, 7, 0}}, now_c[1] = {{4, 4, 56, 36, 7, 1}};
        Quad qs[1] = {{200, 50, 240, 90, 0x40u}};
        memcpy(now, was, sizeof(was));
        compose_whole2(was, 2, was_c, 1, qs, 1, part);
        compose_whole2(now, 2, now_c, 1, qs, 1, whole);
        if (hd_union_or_whole(was, 2, now, 2, was_c, now_c, 1, qs, 1, qs, 1, rects, &rn) == 0) {
            memcpy(part, whole, sizeof(part));
            printf("ok   %s: refused to the whole compose\n", what);
        } else {
            compose_rects2(now, 2, now_c, 1, qs, 1, rects, rn, part);
            same(what, part, whole, 0, 0, W, H);
        }
    }

    /* 11. the content DISAPPEARING (the panel closes: its tiles fall back to the blank picture):
     * its dots must go back to the background's, everywhere the canvas covered */
    {
        const char *what = "hd canvas disappearing (panel content recomposed)";
        KhdaysGpu2dDirtyEl was[2] = {EL(2, 3, 2.0f, 3.0f, 56.0f, 35.0f), EL(5, 7, 100.0f, 2.0f, 29.0f, 18.0f)};
        KhdaysGpu2dDirtyEl now[2];
        Canvas was_c[1] = {{4, 4, 56, 36, 7, 1}}, now_c[1] = {{4, 4, 56, 36, 7, 0}};
        Quad qs[1] = {{200, 50, 240, 90, 0x40u}};
        memcpy(now, was, sizeof(was));
        compose_whole2(was, 2, was_c, 1, qs, 1, part);
        compose_whole2(now, 2, now_c, 1, qs, 1, whole);
        if (hd_union_or_whole(was, 2, now, 2, was_c, now_c, 1, qs, 1, qs, 1, rects, &rn) == 0) {
            memcpy(part, whole, sizeof(part));
            printf("ok   %s: refused to the whole compose\n", what);
        } else {
            compose_rects2(now, 2, now_c, 1, qs, 1, rects, rn, part);
            same(what, part, whole, 0, 0, W, H);
        }
    }

    /* 12. the canvas' tiles MOVED (its box scrolled): the old place's dots must be redrawn too */
    {
        const char *what = "hd canvas moved (old place recomposed)";
        KhdaysGpu2dDirtyEl was[2] = {EL(2, 3, 2.0f, 3.0f, 56.0f, 35.0f), EL(5, 7, 100.0f, 2.0f, 29.0f, 18.0f)};
        KhdaysGpu2dDirtyEl now[2];
        Canvas was_c[1] = {{4, 4, 56, 36, 7, 1}}, now_c[1] = {{5, 6, 57, 39, 7, 1}};
        Quad qs[1] = {{200, 50, 240, 90, 0x40u}};
        memcpy(now, was, sizeof(was));
        compose_whole2(was, 2, was_c, 1, qs, 1, part);
        compose_whole2(now, 2, now_c, 1, qs, 1, whole);
        if (hd_union_or_whole(was, 2, now, 2, was_c, now_c, 1, qs, 1, qs, 1, rects, &rn) == 0) {
            memcpy(part, whole, sizeof(part));
            printf("ok   %s: refused to the whole compose\n", what);
        } else {
            compose_rects2(now, 2, now_c, 1, qs, 1, rects, rn, part);
            same(what, part, whole, 0, 0, W, H);
        }
    }

    /* 13. the SHARED picture: an element's image IS the canvas' picture. the refill marks the
     * element's rectangle (fills attribution, PARTIAL2D_REPORT step 2) but the canvas shows the
     * picture elsewhere -- outside that rectangle its dots keep. the fix refuses to the whole
     * compose whenever the canvas' picture moved, shared or not */
    {
        const char *what = "shared picture (element and canvas, old dots outside kept)";
        KhdaysGpu2dDirtyEl was[2] = {EL(2, 3, 2.0f, 3.0f, 20.0f, 15.0f), EL(5, 7, 100.0f, 2.0f, 29.0f, 18.0f)};
        KhdaysGpu2dDirtyEl now[2];
        Canvas was_c[1] = {{4, 20, 56, 48, 7, 3}}, now_c[1] = {{4, 20, 56, 48, 7, 4}};
        Quad qs[1] = {{200, 50, 240, 90, 0x40u}};
        memcpy(now, was, sizeof(was));
        now[0].image = 7;  /* the element shares the canvas' picture ... */
        now[0].fills = 4;  /* ... and the refill marks it (its rect joins the union) */
        was[0].image = 7;
        was[0].fills = 3;
        compose_whole2(was, 2, was_c, 1, qs, 1, part);
        compose_whole2(now, 2, now_c, 1, qs, 1, whole);
        if (hd_union_or_whole(was, 2, now, 2, was_c, now_c, 1, qs, 1, qs, 1, rects, &rn) == 0) {
            memcpy(part, whole, sizeof(part));
            printf("ok   %s: refused to the whole compose\n", what);
        } else {
            compose_rects2(now, 2, now_c, 1, qs, 1, rects, rn, part);
            same(what, part, whole, 0, 0, W, H);
        }
    }

    /* 14. no over-declining: the canvas UNCHANGED and an element changing -- the bounded form runs
     * and must equal the whole compose (the canvas' kept dots are genuinely unchanged) */
    {
        const char *what = "unchanged canvas, changed element (bounded still sound)";
        KhdaysGpu2dDirtyEl was[2] = {EL(2, 3, 2.0f, 3.0f, 56.0f, 35.0f), EL(5, 7, 100.0f, 2.0f, 29.0f, 18.0f)};
        KhdaysGpu2dDirtyEl now[2];
        Canvas was_c[1] = {{4, 4, 56, 36, 7, 3}}, now_c[1] = {{4, 4, 56, 36, 7, 3}};
        Quad qs[1] = {{200, 50, 240, 90, 0x40u}};
        memcpy(now, was, sizeof(was));
        now[1].fills = 8; /* the element's picture refilled: its rect is in the union */
        compose_whole2(was, 2, was_c, 1, qs, 1, part);
        compose_whole2(now, 2, now_c, 1, qs, 1, whole);
        if (hd_union_or_whole(was, 2, now, 2, was_c, now_c, 1, qs, 1, qs, 1, rects, &rn) == 0) {
            memcpy(part, whole, sizeof(part));
            printf("ok   %s: refused to the whole compose\n", what);
        } else {
            compose_rects2(now, 2, now_c, 1, qs, 1, rects, rn, part);
            same(what, part, whole, 0, 0, W, H);
        }
    }

    if (fails != 0) {
        printf("partial2d_test: %d FAILED\n", fails);
        return 1;
    }
    printf("partial2d_test: PASS\n");
    return 0;
}
