/* hitch_probe: the slow picture's fence wait split into what spent the time -- the one signal in the logs
 * (`hd: the picture took over 100 ms`) that shows on screen as the one-off stutter each play session.
 * Plain C, no <switch.h>: onescreen_deko3d.c's idle measures on the console and logs what this says;
 * tools/tests/hitch_probe_test.c checks the say on the host.
 *
 * Three numbers around the wait (onescreen_deko3d.c's khdays_onescreen_nx_idle):
 *  - total_ms: the picture given to the queue -> its fence came (the whole stall the fence knew about);
 *  - gpu_ms: the picture's own GPU time (its stamps' start -> end, 614.4 MHz ticks);
 *  - the gap (total - gpu): time the GPU spent NOT on the picture -- queued behind the 2D's and the 3D's
 *    work, starved of commands, or (indistinguishable here) the waiting thread woken late.
 * The kind says which side to look at: the GPU's own slow frames (heavy picture, low clocks) live in
 * gpu_ms; the copy/present/queue feed gaps (the other agents' ground) live in the gap. */
#ifndef KHDAYS_HITCH_PROBE_H
#define KHDAYS_HITCH_PROBE_H

#define KHDAYS_HITCH_GPU_SHARE 0.7  /* the picture's own time this share of the stall or more: the GPU itself */
#define KHDAYS_HITCH_GAP_SHARE 0.5  /* the gap more than half the stall (a smaller share: mixed, both sides) */
#define KHDAYS_HITCH_GAP_MS 30.0    /* and a gap this long at least (a smaller one in a small stall is noise) */

enum {
    KHDAYS_HITCH_KIND_GPU = 0, /* the picture's own GPU time was the stall */
    KHDAYS_HITCH_KIND_GAP,     /* the picture was quick; the gap around it was not */
    KHDAYS_HITCH_KIND_MIXED,   /* both sides share it */
};

typedef struct {
    double total_ms; /* the picture given -> its fence */
    double gpu_ms;   /* the picture's own GPU time */
    double gap_ms;   /* total - gpu, never below 0 */
    int kind;
} KhdaysHitch;

static inline int khdays_hitch_kind_of(double total_ms, double gpu_ms)
{
#ifdef HITCH_PROBE_SABOTAGE
    (void)total_ms;
    (void)gpu_ms;
    return KHDAYS_HITCH_KIND_GPU;
#else
    const double gap = total_ms - gpu_ms;
    if (total_ms <= 0.0) {
        return KHDAYS_HITCH_KIND_MIXED; /* no sane stall to judge */
    }
    if (gpu_ms >= total_ms * KHDAYS_HITCH_GPU_SHARE) {
        return KHDAYS_HITCH_KIND_GPU;
    }
    if (gap >= KHDAYS_HITCH_GAP_MS && gap >= total_ms * KHDAYS_HITCH_GAP_SHARE) {
        return KHDAYS_HITCH_KIND_GAP;
    }
    return KHDAYS_HITCH_KIND_MIXED;
#endif
}

/* The stall split and said (onescreen_deko3d.c logs the words). gpu_ms past total_ms (the stamps' own
 * rounding at the fence) clamps the gap to 0: the picture's own time still stands. */
static inline KhdaysHitch khdays_hitch_split(double total_ms, double gpu_ms)
{
    KhdaysHitch h;
    if (gpu_ms < 0.0) {
        gpu_ms = 0.0;
    }
    h.total_ms = total_ms;
    h.gpu_ms = gpu_ms;
    h.gap_ms = total_ms > gpu_ms ? total_ms - gpu_ms : 0.0;
    h.kind = khdays_hitch_kind_of(total_ms, gpu_ms);
    return h;
}

static inline const char *khdays_hitch_kind_name(int kind)
{
    switch (kind) {
        case KHDAYS_HITCH_KIND_GPU:
            return "the picture's own GPU time was the stall (the GPU itself: a heavy picture or low clocks)";
        case KHDAYS_HITCH_KIND_GAP:
            return "the picture was quick, the gap around it was not (queued behind the 2D's and the 3D's,"
                   " starved, or the waiting thread woken late)";
        default:
            return "mixed: the picture's own GPU time and the gap around it both";
    }
}

#endif
