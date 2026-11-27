/* hd_bench (settings.ini): every test in one run. Each step sets the tests' switches for BENCH_FRAMES frames, and
 * every frame's times are added to its step; the log gets a line a step and a table a cycle (all cycles averaged),
 * so one stand in a field answers them all. A new test: a row in bench_switch.c's steps, its switch read through
 * khdays_bench_step(). */
#ifndef KHDAYS_BENCH_SWITCH_H
#define KHDAYS_BENCH_SWITCH_H

typedef struct KhdaysBenchStep {
    const char *name;
    int ds_decode; /* hd_3d_ds_decode */
    int ds_probe;  /* hd_3d_ds_probe's kind: 0 real, 1 one texel, 2 no texel read, 3 opaque */
    int split;     /* hd_3d_split's kind: 0 real, 1 HD plain, 2 DS slim plain, 3 the rest plain, 4 no second draws, 5 all */
    int probe2d;   /* hd_2d_probe's kind: 0 real, 1 no elements, 2 no HD tiles, 3 no sprites */
    int lean;      /* hd_3d_ds_lean, -1: the setting's */
    int cache;     /* hd_3d_ds_cache, -1: the setting's */
    int cutout;    /* hd_3d_cutout, -1: the setting's */
} KhdaysBenchStep;

/* what a frame is timed by, each in ms */
enum {
    BENCH_FRAME,  /* the window thread's frame to frame: what the player sees (1000 / it: fps) */
    BENCH_2D,     /* the GPU's own: the 2D pass */
    BENCH_3D,     /* the 3D pass, native to finish */
    BENCH_PIC,    /* the picture */
    BENCH_SPAN,   /* the 2D's start to the picture's end */
    BENCH_DRAWS,  /* the native 3D's draws (hd_3d_ds_decode's decode in them) */
    BENCH_DECODE, /* hd_3d_ds_decode's decode */
    BENCH_METRICS
};

/* the step now, NULL with hd_bench off (each test's own setting then) */
const KhdaysBenchStep *khdays_bench_step(void);
/* once a frame, on the window thread: the frame timed, the step moved on */
void khdays_bench_frame(void);
/* a frame's `metric`, on the window thread */
void khdays_bench_add(int metric, double ms);

#endif
