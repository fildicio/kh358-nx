/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* hd_bench (settings.ini): every test in one run. Each test is a row of bench_switch.c's steps; it runs as pairs of
 * slices, a slice SLICE frames with the test's switches, one with its base's ("old" unless said), so the two show the
 * same scene; a pair whose scene counts (BENCH_* markers) differ is left out. The log gets a line a step and a table
 * a cycle (all cycles averaged), so one stand in a field answers them all. A new test: a row in steps, its switch read
 * through khdays_bench_step(). */
#ifndef KHDAYS_BENCH_SWITCH_H
#define KHDAYS_BENCH_SWITCH_H

typedef struct KhdaysBenchStep {
    const char *name;
    int base;      /* the step (row) it is measured against: its slices run beside this one's; -1: never a test itself */
    int ds_decode; /* hd_3d_ds_decode */
    int ds_probe;  /* hd_3d_ds_probe's kind: 0 real, 1 one texel, 2 no texel read, 3 opaque */
    int split;     /* hd_3d_split's kind: 0 real, 1 HD plain, 2 DS slim plain, 3 the rest plain, 4 no second draws, 5 all */
    int probe2d;   /* hd_2d_probe's kind: 0 real, 1 no elements, 2 no HD tiles, 3 no sprites */
    int lean;      /* hd_3d_ds_lean, -1: the setting's */
    int cache;     /* hd_3d_ds_cache, -1: the setting's */
    int cutout;    /* hd_3d_cutout, -1: the setting's */
    int quads;     /* hd_2d_quads (fix 4): the elements drawn as the GPU's quads over the composed picture */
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

/* what a frame's scene holds, each a count a frame: a pair of slices that differ here is left out (another scene) */
enum {
    BENCH_POLYS,   /* the 3D list's polygons */
    BENCH_NATIVE,  /* those the native 3D draws */
    BENCH_REST,    /* those after them, raster3d.comp's */
    BENCH_TILES,   /* the tile entries raster3d.comp visits */
    BENCH_SEQS,    /* the polygons after the sequences */
    BENCH_ELEMS,   /* the 2D's elements, both engines */
    BENCH_SPRITES, /* the sprites it shows, both engines */
    BENCH_MARKERS
};

/* the step now, NULL with hd_bench off (each test's own setting then) */
const KhdaysBenchStep *khdays_bench_step(void);
/* once a frame, on the window thread: the frame timed, the slices moved on */
void khdays_bench_frame(void);
/* a frame's `metric`, on the window thread */
void khdays_bench_add(int metric, double ms);
/* a frame's scene `marker`, any thread (its count that frame) */
void khdays_bench_scene(int marker, double per_frame);

#endif
