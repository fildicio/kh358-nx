/* skin_sample (models.cpp's every-300th draw diagnostic): how much of one mesh the throwaway CPU
 * skin+clip places when it runs to measure what the kernel saves. Its work is timed and discarded:
 * its only product is the gpu_skinning: line's "CPU saved" estimate (skin_deko3d.c
 * khdays_skin_nx_collect divides the sampled time by the sampled vertices), so placing part of a
 * mesh answers the estimate as well while the draw it lands on pays only part of the cost. That
 * draw has paid a whole extra skin of itself -- 11 ms measured -- one frame in every three hundred:
 * the worst step of every ten seconds, over the 33.3 ms budget by itself. Thin the sample and the
 * step keeps its budget. Plain C, so tools/tests/skin_sample_test.c runs the very policy the Switch
 * build does.
 *
 * The setting's way (settings.ini): 0 off (every vertex, as the diagnostic has always run), 1 on
 * (at most KHDAYS_SKIN_SAMPLE_MAX of them, evenly spread), 2 ab (the turn's own: 1 on). A turn is
 * one sample event (300 model draws): it flips each event, so the gpu_skinning: beats compare the
 * two ways side by side.
 *
 * Build and run (the host's cc; no game data, no GPU), from the repository root:
 *   mkdir -p build/tests && cc -std=c11 -O2 -Wall -Wextra -I port/host/switch \
 *      -o build/tests/skin_sample_test tools/tests/skin_sample_test.c && build/tests/skin_sample_test
 * Sabotage (must print FAIL and exit 1): the same with -DSKIN_SAMPLE_SABOTAGE.
 */
#ifndef KHDAYS_SKIN_SAMPLE_H
#define KHDAYS_SKIN_SAMPLE_H

#define KHDAYS_SKIN_SAMPLE_MAX 384 /* a thinned sample's ceiling: its estimate's noise and its cost's */

/* Whether this sample event's is thinned: 0 off, 1 on, 2 ab (`turn` this event's: 1 on). */
static inline int khdays_skin_sample_thin(int setting, int turn)
{
#ifdef SKIN_SAMPLE_SABOTAGE
    (void)turn;
    return setting != 0; /* ab collapses to always on: the beats no longer compare two ways */
#else
    return setting == 1 || (setting == 2 && turn != 0);
#endif
}

/* The stride a sample of `vertices` vertices steps through the mesh: 1 (every vertex, as the
 * diagnostic has always run) while the sample is whole -- not thinned, or a small mesh taken whole
 * -- else evenly spread, so at most KHDAYS_SKIN_SAMPLE_MAX of its vertices are placed and the
 * estimate scales from them (its per-vertex average is the same estimate either way). */
static inline int khdays_skin_sample_stride(int vertices, int setting, int turn)
{
    if (!khdays_skin_sample_thin(setting, turn) || vertices <= KHDAYS_SKIN_SAMPLE_MAX) {
        return 1;
    }
    return (vertices + KHDAYS_SKIN_SAMPLE_MAX - 1) / KHDAYS_SKIN_SAMPLE_MAX;
}

/* The turn of the sample `draws` model draws from the model's first: one turn is 300 draws (the
 * sample's own window: every 300th draw of a model samples it), so a turn's samples all share one
 * way and consecutive gpu_skinning: beats hold one way each. */
static inline int khdays_skin_sample_turn(unsigned long long draws)
{
    return (int)((draws / 300ull) & 1ull);
}

#endif
