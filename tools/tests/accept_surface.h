/* accept_surface.h -- the acceptance yardstick for the one-screen element streams: the pause
 * panel's and the tutorial's pieces as the one-screen integration places them, checked against
 * the four invariants the 10 Dec screenshots prove are violated today. No game data, no GPU:
 * the streams are rects on the VISIBLE screen (the Switch's 1280 x 720), either driven from the
 * code under test or reconstructed from the SD Album evidence (referenced by path, never
 * committed).
 *
 * The four invariants (accept_pause_test.c / accept_tutorial_test.c instantiate them):
 *   (a) BOUNDS   -- no element's rect extends beyond the visible screen, and a panel piece
 *                   (ACCEPT_PIECE) or background strip (ACCEPT_STRIP) stays inside the pause
 *                   panel's own box. The 10 Dec gray bar at the top-left corner violates this:
 *                   its rect starts at screen (0, 0)-ish, far outside the centred panel.
 *   (b) STRIP    -- a background strip where the design says a panel-width strip spans only the
 *                   panel's horizontal span (AcceptPanel.x .. x + w). The full-screen white and
 *                   grey lines through the 10 Dec pause violate this: 1280-wide strips.
 *   (c) RUNS     -- glyph runs do not overlap: glyphs of one run share one row and are laid out
 *                   left to right without rect overlap, and two runs never cover a common
 *                   pixel. The 10 Dec "PAUSE" whose E sits a row up and right of the run, and
 *                   the 9 Dec "Select from the menu." over "Page 1/1", violate this.
 *   (d) STALE    -- closing a scene leaves no element of it: a stream tagged with a scene that
 *                   closed must be empty. The 9 Dec tutorial popups stuck after closing
 *                   violate this.
 *
 * Lower-screen space: a DS piece authored on the lower screen (256 x 192, `lower` set) is only
 * correct once MAPPED to the visible surface (accept_map_lower below). A stream that hands the
 * checker raw lower-screen rects as if they were visible ones violates (a), (b) or (c) -- the
 * DS lower-screen theory both bug 1 and bug 2 share. The mapping is the contract wip-lower's
 * fix must satisfy: uniform scale, letterboxed 4:3, centred; a fix that maps differently must
 * change accept_map_lower to its rule and keep the containment invariant.
 *
 * The surface comparison: accept_surface() rasterises a stream into a coarse cell grid (the
 * "surface"), and the same invariants are re-checked on the painted cells -- a defect that hides
 * between rects (two pieces painting one cell) is caught there too.
 *
 * Build with the tests that include this header (C11); sabotage builds (-DACCEPT_SABOTAGE)
 * corrupt the checker's mapping so the yardstick's own self-check must catch it. Beware: no
 * comment may contain the sequence star-slash.
 */
#ifndef KHDAYS_ACCEPT_SURFACE_H
#define KHDAYS_ACCEPT_SURFACE_H

#include <stdio.h>
#include <string.h>

/* The visible screen the streams are placed on (the Switch's). */
#define ACCEPT_W 1280.0f
#define ACCEPT_H 720.0f

/* The DS lower screen a piece can be authored in. */
#define ACCEPT_LOWER_W 256.0f
#define ACCEPT_LOWER_H 192.0f

/* What a piece is, for the invariant that guards it. */
typedef enum AcceptKind {
    ACCEPT_STRIP, /* a background band or separator line: (b), plus (a) */
    ACCEPT_GLYPH, /* one glyph box of a text run: (c), plus (a) */
    ACCEPT_RUN,   /* a whole text run's bounds: (c), plus (a) */
    ACCEPT_PIECE  /* a panel piece (a capsule, a cursor, a title): (a) */
} AcceptKind;

typedef struct AcceptRect {
    float x, y, w, h;
} AcceptRect;

typedef struct AcceptElement {
    const char *id;   /* "<scene>.<name>", stable for the report */
    int scene;        /* the scene that owns it (0: none/global): (d) */
    int run;          /* the text run a glyph belongs to (0: none): (c) */
    int lower;        /* authored in the DS lower-screen space: map before checking */
    int full_ok;      /* a strip the design does draw full width (a backdrop): exempt from (b) */
    AcceptKind kind;
    AcceptRect rect;  /* visible-screen pixels, or lower-screen ones when `lower` */
} AcceptElement;

/* The panel's own box on the visible screen (the design's centred pause panel). */
typedef struct AcceptPanel {
    AcceptRect box;
} AcceptPanel;

/* A scene's lifecycle for (d): scenes[closed] must be empty in the stream. */
typedef struct AcceptScenes {
    unsigned closed; /* bit per scene id (1 << scene) that closed */
} AcceptScenes;

/* The contract mapping: a DS lower-screen rect to the visible screen -- uniform scale
 * (ACCEPT_H / ACCEPT_LOWER_H), 4:3 letterbox, centred. Sabotage shifts the origin so the
 * self-check must catch it. */
static AcceptRect accept_map_lower(AcceptRect r)
{
    const float s = ACCEPT_H / ACCEPT_LOWER_H;
    const float ox = (ACCEPT_W - ACCEPT_LOWER_W * s) / 2.0f;
#ifdef ACCEPT_SABOTAGE
    /* the yardstick's own bug: a half-screen shift on both axes, so no mapped piece lands where
     * it belongs -- the --selftest's design checks must catch it */
    AcceptRect out = {ox + ACCEPT_W / 2.0f + r.x * s, ACCEPT_H / 2.0f + r.y * s, r.w * s, r.h * s};
#else
    AcceptRect out = {ox + r.x * s, r.y * s, r.w * s, r.h * s};
#endif
    return out;
}

static AcceptRect accept_visible(const AcceptElement *e)
{
    return e->lower ? accept_map_lower(e->rect) : e->rect;
}

static int accept_overlap(AcceptRect a, AcceptRect b)
{
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

static int accept_inside(AcceptRect r, AcceptRect box)
{
    return r.x >= box.x - 0.5f && r.y >= box.y - 0.5f && r.x + r.w <= box.x + box.w + 0.5f &&
           r.y + r.h <= box.y + box.h + 0.5f;
}

/* The invariants over one stream. Prints one line per violation (the report's evidence) and
 * returns their count. `n` elements, the panel box for (a)/(b), the closed scenes for (d). */
static int accept_check(const AcceptElement *els, int n, const AcceptPanel *panel, const AcceptScenes *scenes)
{
    int violations = 0;
    for (int i = 0; i < n; ++i) {
        const AcceptElement *e = &els[i];
        AcceptRect r = accept_visible(e);
        if (e->scene != 0 && (scenes->closed & (1u << e->scene))) {
            printf("FAIL stale: %s belongs to closed scene %d\n", e->id, e->scene);
            ++violations;
        }
        if (r.x < -0.5f || r.y < -0.5f || r.x + r.w > ACCEPT_W + 0.5f || r.y + r.h > ACCEPT_H + 0.5f) {
            printf("FAIL bounds: %s rect %.0f,%.0f %.0fx%.0f leaves the visible screen\n", e->id, r.x, r.y, r.w,
                   r.h);
            ++violations;
        }
        if ((e->kind == ACCEPT_PIECE || e->kind == ACCEPT_STRIP) && !accept_inside(r, panel->box)) {
            printf("FAIL bounds: %s rect %.0f,%.0f %.0fx%.0f leaves the panel %.0f,%.0f %.0fx%.0f\n", e->id, r.x,
                   r.y, r.w, r.h, panel->box.x, panel->box.y, panel->box.w, panel->box.h);
            ++violations;
        }
        if (e->kind == ACCEPT_STRIP && !e->full_ok && (r.x < panel->box.x - 0.5f || r.x + r.w > panel->box.x + panel->box.w + 0.5f)) {
            printf("FAIL strip: %s spans %.0f..%.0f, wider than the panel %.0f..%.0f\n", e->id, r.x, r.x + r.w,
                   panel->box.x, panel->box.x + panel->box.w);
            ++violations;
        }
    }
    /* (c): glyphs of one run share a row and never overlap; runs never overlap */
    for (int i = 0; i < n; ++i) {
        for (int j = i + 1; j < n; ++j) {
            const AcceptElement *a = &els[i], *b = &els[j];
            AcceptRect ra = accept_visible(a), rb = accept_visible(b);
            const int same_run = a->run != 0 && a->run == b->run;
            const int runs = a->kind == ACCEPT_RUN && b->kind == ACCEPT_RUN;
            const int glyphs = a->kind == ACCEPT_GLYPH && b->kind == ACCEPT_GLYPH;
            if (!same_run && !runs && !glyphs)
                continue;
            if (accept_overlap(ra, rb)) {
                printf("FAIL runs: %s and %s overlap (rects %.0f,%.0f %.0fx%.0f and %.0f,%.0f %.0fx%.0f)\n", a->id,
                       b->id, ra.x, ra.y, ra.w, ra.h, rb.x, rb.y, rb.w, rb.h);
                ++violations;
            } else if (same_run && (ra.y != rb.y || ra.h != rb.h)) {
                printf("FAIL runs: %s and %s of one run are not on one row (tops %.0f and %.0f)\n", a->id, b->id,
                       ra.y, rb.y);
                ++violations;
            }
        }
    }
    return violations;
}

/* The surface comparison: paint the stream into a coarse grid (one cell 16 x 16 visible pixels)
 * and re-check (a)-(c) on the paint -- the composite's own proof. Reports one line per element
 * (cells outside the panel's span) or per element pair (a shared cell), never per cell. Returns
 * the number of offending elements and pairs. */
#define ACCEPT_CELL 16.0f
#define ACCEPT_CW 80 /* ACCEPT_W / ACCEPT_CELL */
#define ACCEPT_CH 45 /* ACCEPT_H / ACCEPT_CELL */

static int accept_surface(const AcceptElement *els, int n, const AcceptPanel *panel)
{
    static short glyph[ACCEPT_CH][ACCEPT_CW], run[ACCEPT_CH][ACCEPT_CW], strip[ACCEPT_CH][ACCEPT_CW];
    static unsigned char said_pair[64][64];
    int violations = 0;
    memset(glyph, 0, sizeof(glyph));
    memset(run, 0, sizeof(run));
    memset(strip, 0, sizeof(strip));
    memset(said_pair, 0, sizeof(said_pair));
    for (int i = 0; i < n && i < 64; ++i) {
        const AcceptElement *e = &els[i];
        AcceptRect r = accept_visible(e);
        const int cx0 = (int)(r.x / ACCEPT_CELL), cy0 = (int)(r.y / ACCEPT_CELL);
        const int cx1 = (int)((r.x + r.w - 0.01f) / ACCEPT_CELL), cy1 = (int)((r.y + r.h - 0.01f) / ACCEPT_CELL);
        int outside = 0;
        for (int cy = cy0; cy <= cy1; ++cy) {
            for (int cx = cx0; cx <= cx1; ++cx) {
                if (cx < 0 || cy < 0 || cx >= ACCEPT_CW || cy >= ACCEPT_CH)
                    continue;
                /* a cell is painted when its centre lies in the rect (adjacent pieces that only
                 * touch at an edge share no cell) */
                const float centre_x = (float)cx * ACCEPT_CELL + ACCEPT_CELL / 2.0f;
                const float centre_y = (float)cy * ACCEPT_CELL + ACCEPT_CELL / 2.0f;
                if (centre_x < r.x || centre_x >= r.x + r.w || centre_y < r.y || centre_y >= r.y + r.h)
                    continue;
                short (*paint)[ACCEPT_CW] = e->kind == ACCEPT_GLYPH ? glyph : e->kind == ACCEPT_RUN ? run : strip;
                const int was = paint[cy][cx];
                if (was != 0 && was != (short)(i + 1) && !said_pair[was - 1][i] && !said_pair[i][was - 1]) {
                    said_pair[was - 1][i] = 1;
                    printf("FAIL surface: %s and %s paint a common cell\n", els[was - 1].id, e->id);
                    ++violations;
                }
                paint[cy][cx] = (short)(i + 1);
                if (e->kind == ACCEPT_STRIP && !e->full_ok) {
                    const float cell_x0 = (float)cx * ACCEPT_CELL, cell_x1 = cell_x0 + ACCEPT_CELL;
                    if (cell_x1 <= panel->box.x || cell_x0 >= panel->box.x + panel->box.w)
                        ++outside;
                }
            }
        }
        if (outside != 0) {
            printf("FAIL surface: %s paints %d cells outside the panel's span\n", e->id, outside);
            ++violations;
        }
    }
    return violations;
}

#endif
