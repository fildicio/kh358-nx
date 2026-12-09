/* gap_split (onescreen_switch.c's `gaps:` line, phases.c's `step:` line): the GPU idle gap's
 * ledger and the game step's slices, plain C so tools/tests/gap_split_test.c checks them on the
 * host.
 *
 * The gap is the GPU idle from the last picture's end to this frame's first pass's start (the
 * timeline's "the GPU idle before the 2D", gpu_overlap's measure). Between those two stamps the
 * CPU does named work -- the game thread publishes the package, the window thread wakes, settles
 * the last frame's fences, uploads the replacements and records the 2D -- and the rest is the
 * queues' own latency. The ledger names each piece so the log says WHERE the idle goes; the parts
 * are made to add up to the gap (the queue's part is the residue), so a part left out shows as a
 * queue's part too big, never as a silently wrong sum.
 *
 * The marks' clocks: the stamps are the GPU's timestamp counter at 614.4 MHz ticks
 * (HD_GPU_TICKS_PER_MS), and the CPU's marks are read from that same counter
 * (dkDeviceGetCurrentTimestamp -- the one the stamps report), so a CPU mark and a GPU stamp
 * compare directly, epoch and rate both.
 *
 * Build and run (the host's cc; no game data, no GPU), from the repository root:
 *   mkdir -p build/tests && cc -std=c11 -O2 -Wall -Wextra -I port/host/switch \
 *      -o build/tests/gap_split_test tools/tests/gap_split_test.c && build/tests/gap_split_test
 * Sabotage (must print FAIL and exit 1): the same with -DGAP_SPLIT_SABOTAGE.
 */
#ifndef KHDAYS_GAP_SPLIT_H
#define KHDAYS_GAP_SPLIT_H

#include <stdint.h>
#include <stdio.h>

#define KHDAYS_GAP_SORT 300 /* the gap's own med/p95 over this many frames, as the tally lines */

enum KhdaysGapPart {
    KHDAYS_GAP_AFTER_PIC, /* the picture before's end stamp to the game's publish: the cadence's slack */
    KHDAYS_GAP_WAKE,      /* the publish to the window thread taking the package (its loop's own work first) */
    KHDAYS_GAP_SETTLE_2D, /* hd_settle's 2D: the fence's wait, or the census's work when it was long signalled */
    KHDAYS_GAP_SETTLE_3D, /* its 3D: the collect's (the fence's wait and its readback together) */
    KHDAYS_GAP_SYNC,      /* khdays_hd_nx_sync: the replacement graphics' placement and upload */
    KHDAYS_GAP_RECORD2D,  /* the 2D's submit recorded and flushed (compose2d_deko3d.c, called from here) */
    KHDAYS_GAP_QUEUE,     /* the residue: the flush to the 2D's start stamp -- the queue's own latency */
    KHDAYS_GAP_PARTS
};

/* One frame's marks, milliseconds on the counters above (see the header's clocks note). */
typedef struct KhdaysGapMarks {
    double pic_end_ms;     /* the picture before's end stamp (the GPU's counter) */
    double publish_ms;     /* the game thread's khdays_host_frame_publish */
    double take_ms;        /* the window thread taking the package out of the mailbox */
    double settle_2d_ms;   /* hd_settle's 2D wait */
    double settle_3d_ms;   /* hd_settle's 3D wait */
    double sync_ms;        /* khdays_hd_nx_sync's call */
    double record_2d_ms;   /* khdays_compose2d_nx_submit's call (record, flush at its end) */
    double first_start_ms; /* this frame's first pass's start stamp (the 2D's, or the 3D's when no 2D) */
} KhdaysGapMarks;

/* Splits one frame's gap into the named parts (ms each, KHDAYS_GAP_PARTS of them) and returns the
 * gap itself (the stamps' difference). The parts add up to the gap: the queue's part is the
 * residue after the named ones. A mark out of order (a negative piece) is kept as it is -- the
 * log shows it, and the sum still closes. */
static inline double khdays_gap_parts(const KhdaysGapMarks *m, double *parts_ms)
{
    const double gap = m->first_start_ms - m->pic_end_ms;
#ifdef GAP_SPLIT_SABOTAGE
    const double named = m->take_ms - m->pic_end_ms; /* the residue's base wrong: the sum no longer closes */
#else
    double named = 0.0;
#endif
    parts_ms[KHDAYS_GAP_AFTER_PIC] = m->publish_ms - m->pic_end_ms;
    parts_ms[KHDAYS_GAP_WAKE] = m->take_ms - m->publish_ms;
    parts_ms[KHDAYS_GAP_SETTLE_2D] = m->settle_2d_ms;
    parts_ms[KHDAYS_GAP_SETTLE_3D] = m->settle_3d_ms;
    parts_ms[KHDAYS_GAP_SYNC] = m->sync_ms;
    parts_ms[KHDAYS_GAP_RECORD2D] = m->record_2d_ms;
#ifndef GAP_SPLIT_SABOTAGE
    for (int i = 0; i < KHDAYS_GAP_QUEUE; ++i) {
        named += parts_ms[i];
    }
#endif
    parts_ms[KHDAYS_GAP_QUEUE] = gap - named;
    return gap;
}

/* How much of [a, b] lies inside [lo, hi] (0 when they miss): the gap-2 split's one interval's
 * part in another's, as the passes' stamp ranges overlap. */
static inline double khdays_gap_inside(double lo, double hi, double a, double b)
{
#ifdef GAP_SPLIT_SABOTAGE
    (void)lo;
    (void)hi;
    return b - a; /* the whole segment: the sum no longer matches the overlap */
#else
    const double from = a > lo ? a : lo, to = b < hi ? b : hi;
    return to > from ? to - from : 0.0;
#endif
}

/* The ledger's per-second sums (onescreen_switch.c prints it with the 300-frame lines). */
typedef struct KhdaysGapLedger {
    double sum[KHDAYS_GAP_PARTS];
    double gap_sum;
    unsigned n;
    unsigned settle_2d_fence, settle_2d_waits; /* the 2D's fence: how often already signalled, how often waited */
    unsigned settle_3d_fence, settle_3d_waits;
    double gap_sorted[KHDAYS_GAP_SORT]; /* the gaps' own, sorted for med and p95 (tally's way) */
    unsigned gap_sorted_n;
} KhdaysGapLedger;

static inline void khdays_gap_add(KhdaysGapLedger *t, const double *parts_ms, double gap_ms)
{
    for (int i = 0; i < KHDAYS_GAP_PARTS; ++i) {
        t->sum[i] += parts_ms[i];
    }
    t->gap_sum += gap_ms;
    ++t->n;
    if (t->gap_sorted_n < KHDAYS_GAP_SORT) {
        t->gap_sorted[t->gap_sorted_n++] = gap_ms;
    }
}

/* The settle's fence poll: `fence` whether the fence was signalled before the wait (then the
 * wait's own time was the work beside it, not the GPU), `waited` for every settle that ran. */
static inline void khdays_gap_settle(KhdaysGapLedger *t, int which_2d, int fence, int waited)
{
    if (which_2d) {
        t->settle_2d_fence += (unsigned)(fence != 0);
        t->settle_2d_waits += (unsigned)(waited != 0);
    } else {
        t->settle_3d_fence += (unsigned)(fence != 0);
        t->settle_3d_waits += (unsigned)(waited != 0);
    }
}

/* The value at or past the p'th percent of n values (sorts them in place, tally_at's way). */
static inline double khdays_gap_percentile(double *v, unsigned n, int p)
{
    int i, j;
    int at;
    if (n == 0) {
        return 0.0;
    }
    for (i = 1; i < (int)n; ++i) { /* insertion sort: 300 once every 300 frames */
        const double x = v[i];
        for (j = i; j > 0 && v[j - 1] > x; --j) {
            v[j] = v[j - 1];
        }
        v[j] = x;
    }
    at = (p * (int)n + 99) / 100 - 1;
    if (at < 0) {
        at = 0;
    }
    if (at > (int)n - 1) {
        at = (int)n - 1;
    }
    return v[at];
}

static inline double khdays_gap_median(double *v, unsigned n)
{
    int i, j;
    if (n == 0) {
        return 0.0;
    }
    for (i = 1; i < (int)n; ++i) {
        const double x = v[i];
        for (j = i; j > 0 && v[j - 1] > x; --j) {
            v[j] = v[j - 1];
        }
        v[j] = x;
    }
    return (n & 1u) != 0 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2.0;
}

/* The game step's own time: the running milliseconds a step took minus the named slices' (the
 * phases' top-level ones), i.e. what no slice booked -- the game's own code beside our emulation
 * work. May come out slightly negative (the phases' bookkeeping sees a little more than the
 * step's own counter): the log keeps the sign, nothing is smoothed over. */
static inline double khdays_step_own(double run_ms_per_step, const double *slices, int count)
{
    double named = 0.0;
    for (int i = 0; i < count; ++i) {
        named += slices[i];
    }
#ifdef GAP_SPLIT_SABOTAGE
    return run_ms_per_step - named - 1.0; /* a slice mislaid: the pieces no longer add up */
#else
    return run_ms_per_step - named;
#endif
}

/* The `step:` line's text (phases.c's, chunked there as its phases line is): the step's run and
 * waits, its named top-level slices (the khdays_step_own order: skin, capture, pose, cloth, load,
 * decode, shadow, finish, interp, prep, submit, cap same), the step's own. Returns the length
 * written (capped). */
static inline int khdays_step_line(char *out, unsigned cap, double run_ms, const double *top, double own,
                                   unsigned long long waits)
{
    int at = snprintf(out, cap,
                      "step: run %.2f ms (waits %llu): skin %.2f, capture %.2f, pose %.2f, cloth %.2f, "
                      "load %.2f, decode %.2f, shadow %.2f, finish %.2f, interp %.2f, prep %.2f, "
                      "submit %.2f, cap same %.2f; the step's own %.2f",
                      run_ms, waits, top[0], top[1], top[2], top[3], top[4], top[5], top[6], top[7], top[8], top[9],
                      top[10], top[11], own);
    return at < (int)cap ? at : (int)cap - 1;
}

/* The marks' counter: the GPU's timestamp counter itself (deko3d's dkDeviceGetCurrentTimestamp),
 * the one the stamps report. window_switch.c takes the publish/take pair (the game thread's
 * khdays_host_frame_publish and the window thread's own take of that package); onescreen_switch.c
 * defines both. */
uint64_t khdays_gap_mark(void);
void khdays_gap_wake(uint64_t publish_ticks, uint64_t take_ticks);

#endif
