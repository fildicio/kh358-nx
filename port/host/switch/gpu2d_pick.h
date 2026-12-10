/* gpu2d_pick.h: the 2D compose's variant pick, its ab turns and its window accounting (wip-perf,
 * PERF_REPORT.md). Plain C so tools/tests/perf_pick_test.c runs the very policy the Switch build
 * does. No behavior of its own: the pick is today's chain from compose2d_deko3d.c's submit, moved
 * here so the host test can hold it still and the gpu2d: line can say what RAN, not what was asked.
 *
 * The family exclusivity (why this header exists): the proven .dksh set has no combined variant, so
 * one pick replaces another wholesale --
 *   compose2d_split_empty(_hw)  = gpu2d_empty's clear-dot summaries + hd_hw_tex2d's textureLod
 *   compose2d_split_hoists(*)  = gpu2d_hoists' per-dot plans
 *   compose2d_split_rows(*)    = gpu2d_screen_rows' element row masks
 * and `empty` is only picked with hoists and screen rows off (compose2d_deko3d.c's chain). Turning
 * gpu2d_hoists or gpu2d_screen_rows on therefore SILENTLY drops gpu2d_empty and hd_hw_tex2d --
 * the gpu2d: line used to echo the levers ("gpu2d_empty on") while the empty variant never ran.
 * The picks tally is the truth; the lever echoes are the asks.
 *
 * The ab turns (lever_turn, compose2d_deko3d.c): bit 0 is shared by gpu2d_split / gpu2d_screen_rows
 * / gpu2d_empty / hd_2d_gl (they turn together), bit 1 hd_2d_texcache's, bit 2 gpu2d_hoists',
 * bit 3 hd_hw_tex2d's (bit N flips every 2^N windows: bit 3 is 8 on / 8 off per 16, the A/B pairs
 * eight apart). The turn only advances
 * when a flag is ab -- KHDAYS_GPU2D_TURN_TRIGGERS below is that list and it MUST include
 * hd_hw_tex2d, or its ab never turns (the sd-1210-1034 log: hd_hw_tex2d=ab in the settings echo,
 * "the lever off or ab's off turn all window" eight windows running).
 *
 * Build and run (the host's cc; no game data, no GPU), from the repository root:
 *   mkdir -p build/tests && cc -std=c11 -O2 -Wall -Wextra -I port/host/switch \
 *      -o build/tests/perf_pick_test tools/tests/perf_pick_test.c && build/tests/perf_pick_test
 * Sabotage (must print FAIL and exit 1): the same with -DPERF_PICK_SABOTAGE.
 */
#ifndef KHDAYS_GPU2D_PICK_H
#define KHDAYS_GPU2D_PICK_H

#include <stdint.h>

/* The lever_turn bits (one per ab pair; 0 shared by the family that turns together). */
enum {
    KHDAYS_GPU2D_TURN_SHARED = 0, /* gpu2d_split / gpu2d_screen_rows / gpu2d_empty / hd_2d_gl */
    KHDAYS_GPU2D_TURN_TEXCACHE = 1,
    KHDAYS_GPU2D_TURN_HOISTS = 2,
    KHDAYS_GPU2D_TURN_HW = 3
};

/* What the submit's main (non-noel, non-raster) dispatch ran -- the picks tally's words. The
 * noel/plain and raster picks are per-engine and keep their own "said once" lines. */
enum {
    KHDAYS_GPU2D_PICK_OTHER = 0, /* not the split family (compose2d[_tex]) */
    KHDAYS_GPU2D_PICK_SPLIT,     /* compose2d_split[_tex] */
    KHDAYS_GPU2D_PICK_ROWS,      /* compose2d_split_rows[_tex] */
    KHDAYS_GPU2D_PICK_HOISTS,    /* compose2d_split_hoists[_tex] */
    KHDAYS_GPU2D_PICK_HOISTS_ROWS, /* compose2d_split_hoists_rows[_tex] */
    KHDAYS_GPU2D_PICK_EMPTY,     /* compose2d_split_empty */
    KHDAYS_GPU2D_PICK_HW,        /* compose2d_split_empty_hw */
    KHDAYS_GPU2D_PICK_COUNT
};

/* One compose's inputs to the pick: the levers' states (already resolved through their ab turns)
 * and the variants' load flags (open_nx's psplit_*). */
typedef struct KhdaysGpu2dPick {
    int dot;         /* the split compose may run at all (psplit && gpu2d_split && no dump/probe) */
    int hoists;      /* gpu2d_hoists' lever state this compose */
    int scr;         /* gpu2d_screen_rows' lever state this compose */
    int empty;       /* gpu2d_empty's lever state this compose */
    int hw;          /* hd_hw_tex2d's lever state this compose */
    int have_hoists; /* compose2d_split_hoists(_rows) loaded */
    int have_rows;   /* compose2d_split_rows loaded */
    int have_hoists_rows; /* compose2d_split_hoists_rows loaded */
    int have_empty;  /* compose2d_split_empty loaded */
    int have_hw;     /* compose2d_split_empty_hw loaded */
    int texels;      /* hd_2d_texcache's buffer-texture path (its own variant family) */
    int hw_ready;    /* khdays_hwtex_ask answered: the images' table is current */
} KhdaysGpu2dPick;

/* One ab setting's state this turn: 0 off, 1 on, 2 ab (`turn` this turn's bit). */
static inline int khdays_gpu2d_lever(int setting, unsigned turn, unsigned bit)
{
#ifdef PERF_PICK_SABOTAGE
    (void)turn;
    (void)bit;
    return setting != 0;
#else
    return setting == 2 ? (int)((turn >> bit) & 1u) : setting;
#endif
}

/* Whether this flag being ab advances lever_turn at the window's end -- compose2d_deko3d.c's window
 * close, the list that keeps every ab pair measurable. hd_hw_tex2d is in the list (the bug this
 * header exists to keep fixed: without it its ab never turns and the log runs one state all session,
 * the sd-1210-1034 fingerprint). The order is that of the settings (fast, texcache, split, gl,
 * quads, split's family, hw). */
static inline int khdays_gpu2d_turn_triggers(int fast, int texcache, int split, int gl, int quads, int pics,
                                             int gsplit, int rows, int hoists, int empty, int hw)
{
#ifdef PERF_PICK_SABOTAGE
    (void)fast;
    (void)texcache;
    (void)split;
    (void)gl;
    (void)quads;
    (void)pics;
    (void)gsplit;
    (void)rows;
    (void)hoists;
    (void)empty;
    return hw != 2 && (fast == 2 || texcache == 2 || split == 2 || gl == 2 || quads == 2 || gsplit == 2 ||
                       rows == 2 || hoists == 2 || empty == 2);
#else
    return fast == 2 || texcache == 2 || split == 2 || gl == 2 || quads == 2 || pics == 2 || gsplit == 2 ||
           rows == 2 || hoists == 2 || empty == 2 || hw == 2;
#endif
}

/* The pick: today's chain, word for word. gpu2d_hoists and gpu2d_screen_rows each REPLACE the
 * empty variant (no combined .dksh), and hd_hw_tex2d only rides the empty variant -- so hoists or
 * rows on, or the texcache path, or a failed hw ask, leave the walk (or the plain split) running. */
static inline int khdays_gpu2d_pick(const KhdaysGpu2dPick *in)
{
#ifdef PERF_PICK_SABOTAGE
    /* the exclusivity ignored: hw picked without the empty variant, empty beside hoists and rows */
    if (in->dot && in->have_hw && in->hw && in->hw_ready) {
        return KHDAYS_GPU2D_PICK_HW;
    }
    if (in->dot && in->have_empty && in->empty) {
        return KHDAYS_GPU2D_PICK_EMPTY;
    }
    if (in->dot && in->have_hoists && in->hoists) {
        return KHDAYS_GPU2D_PICK_HOISTS;
    }
    return in->dot ? KHDAYS_GPU2D_PICK_SPLIT : KHDAYS_GPU2D_PICK_OTHER;
#else
    int hoist, scr, empty;
    hoist = in->dot && in->have_hoists && in->hoists;
    scr = in->dot && (hoist ? in->have_hoists_rows : in->have_rows) && in->scr;
    empty = in->dot && !hoist && !scr && !in->texels && in->have_empty && in->empty;
    if (empty && in->have_hw && in->hw && in->hw_ready) {
        return KHDAYS_GPU2D_PICK_HW;
    }
    if (empty) {
        return KHDAYS_GPU2D_PICK_EMPTY;
    }
    if (hoist) {
        return scr ? KHDAYS_GPU2D_PICK_HOISTS_ROWS : KHDAYS_GPU2D_PICK_HOISTS;
    }
    if (scr) {
        return KHDAYS_GPU2D_PICK_ROWS;
    }
    return in->dot ? KHDAYS_GPU2D_PICK_SPLIT : KHDAYS_GPU2D_PICK_OTHER;
#endif
}

/* The picks tally's drops: which ASKED variants this pick did not stage -- the family exclusivity
 * said aloud (no combined .dksh: hoists or rows on replaces the empty variant and the hw one with
 * it). The gpu2d: line prints these beside the picks, so a run never echoes "gpu2d_empty on" while
 * the empty variant sat idle. Not a drop: the hw lever on with its ask refused (no image -- the
 * empty variant is the hw one's fallback, exactly as before); pass `hw_refused` for that. */
enum {
    KHDAYS_GPU2D_DROP_NONE = 0,
    KHDAYS_GPU2D_DROP_EMPTY = 1, /* gpu2d_empty asked, another variant composed */
    KHDAYS_GPU2D_DROP_HW = 2     /* hd_hw_tex2d asked, another variant composed */
};

static inline int khdays_gpu2d_pick_drops(int pick, int empty_lever, int hw_lever, int hw_refused)
{
#ifdef PERF_PICK_SABOTAGE
    (void)pick;
    (void)empty_lever;
    (void)hw_lever;
    (void)hw_refused;
    return KHDAYS_GPU2D_DROP_NONE; /* the silent exclusivity stays silent */
#else
    int drops = KHDAYS_GPU2D_DROP_NONE;
    if (pick != KHDAYS_GPU2D_PICK_EMPTY && pick != KHDAYS_GPU2D_PICK_HW && empty_lever) {
        drops |= KHDAYS_GPU2D_DROP_EMPTY;
    }
    if (pick != KHDAYS_GPU2D_PICK_HW && hw_lever &&
        (pick != KHDAYS_GPU2D_PICK_EMPTY || !hw_refused)) {
        drops |= KHDAYS_GPU2D_DROP_HW;
    }
    return drops;
#endif
}

/* Whether write_desc writes the screen-row masks this description: the rows variant reads no `part`
 * bit for them (compose2d.hlsl's KD_SCREEN_ROW), so the masks must be written whenever the pick can
 * choose a rows variant -- and only a pick whose scr lever is on can (khdays_gpu2d_pick). */
static inline int khdays_gpu2d_rows_masks(int scr_lever)
{
#ifdef PERF_PICK_SABOTAGE
    return 0; /* the variant then reads stale mask words */
#else
    return scr_lever != 0;
#endif
}

/* hd_hw_tex2d's ab window state from the lever turn: bit 3, which flips every EIGHT windows (bit N
 * flips every 2^N: bit 0 alternates, bit 1 is 2+2, bit 2 gpu2d_hoists' 4+4) -- so its ab is eight
 * windows of one state and eight of the other per sixteen, the pairs EIGHT apart, same scene. A
 * short session's first eight windows are all "off" even with the turn fixed: the run needs sixteen
 * windows (or a paired =on / =off session each). */
static inline int khdays_gpu2d_hw_window(unsigned turn)
{
#ifdef PERF_PICK_SABOTAGE
    return 1; /* every window "on": no pair ever to compare */
#else
    return (int)((turn >> KHDAYS_GPU2D_TURN_HW) & 1u);
#endif
}

/* The window's picks tally: what RAN, counted per compose, said at the 300-compose beat. */
typedef struct KhdaysGpu2dWindow {
    uint32_t composes[KHDAYS_GPU2D_PICK_COUNT];
    uint32_t total;
} KhdaysGpu2dWindow;

static inline void khdays_gpu2d_window_add(KhdaysGpu2dWindow *w, int pick)
{
#ifdef PERF_PICK_SABOTAGE
    ++w->composes[KHDAYS_GPU2D_PICK_SPLIT]; /* every compose blamed on the plain split */
    ++w->total;
#else
    if (pick >= 0 && pick < KHDAYS_GPU2D_PICK_COUNT) {
        ++w->composes[pick];
    }
    ++w->total;
#endif
}

static inline void khdays_gpu2d_window_reset(KhdaysGpu2dWindow *w)
{
    int i;
    for (i = 0; i < KHDAYS_GPU2D_PICK_COUNT; ++i) {
        w->composes[i] = 0;
    }
    w->total = 0;
}

#endif
