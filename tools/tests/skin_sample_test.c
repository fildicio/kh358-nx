/* skin_sample's proof (port/host/switch/skin_sample.h): the every-300th draw's diagnostic sample is
 * either the whole mesh (off, exactly the diagnostic as it has always run) or an evenly spread part
 * of it (on), and ab hands out one way per sample event so the gpu_skinning: beats compare them.
 * What the test pins down:
 *
 * - off is the old sample, every vertex, for every mesh size (the default keeps today's behaviour);
 * - on leaves a small mesh whole (its estimate is free at that size) and thins a big one to at most
 *   KHDAYS_SKIN_SAMPLE_MAX vertices -- evenly spread (the first vertex at 0, the last below the
 *   count, the whole mesh covered by the stride's stops), so no run of one kind of vertex alone
 *   answers for the mesh;
 * - ab is off on a turn 0 sample and on on a turn 1 one, nothing else;
 * - a turn is 300 model draws and flips there alone (the sample's own window).
 *
 * Built with -DSKIN_SAMPLE_SABOTAGE (ab collapsed to always on: the beats would compare one way
 * against itself) this must fail.
 *   cc -std=c11 -O2 -Wall -Wextra -I port/host/switch -o build/tests/skin_sample_test \
 *      tools/tests/skin_sample_test.c && build/tests/skin_sample_test */
#include <stdio.h>

#include "skin_sample.h"

int main(void) {
    int bad = 0, said = 0, vertices;
    for (vertices = 1; vertices <= 8192; ++vertices) {
        /* off: the whole mesh, always -- the sample as it has always run */
        if (khdays_skin_sample_stride(vertices, 0, 0) != 1 || khdays_skin_sample_stride(vertices, 0, 1) != 1) {
            if (said++ < 8)
                printf("FAIL off thinned a %d-vertex mesh\n", vertices);
            bad = 1;
        }
        /* on: a small mesh whole, a big one thinned to the ceiling, evenly spread */
        const int stride = khdays_skin_sample_stride(vertices, 1, 1);
        if (vertices <= KHDAYS_SKIN_SAMPLE_MAX) {
            if (stride != 1) {
                if (said++ < 8)
                    printf("FAIL on thinned a %d-vertex mesh (stride %d)\n", vertices, stride);
                bad = 1;
            }
        } else {
            if (stride <= 1) {
                if (said++ < 8)
                    printf("FAIL on did not thin a %d-vertex mesh\n", vertices);
                bad = 1;
            }
            int stops = 0, last = -1;
            for (int i = 0; i < vertices; i += stride) { /* the sample's own walk */
                ++stops;
                last = i;
            }
            if (stops > KHDAYS_SKIN_SAMPLE_MAX || stops < 1 || last < 0 || last >= vertices) {
                if (said++ < 8)
                    printf("FAIL on sampled %d stops (last %d) of %d\n", stops, last, vertices);
                bad = 1;
            }
        }
    }
    for (vertices = 1; vertices <= 2048; vertices += 7) {
        /* ab: a turn 0 sample is off's, a turn 1 sample on's */
        const int full = khdays_skin_sample_stride(vertices, 0, 0);
        const int thin = khdays_skin_sample_stride(vertices, 1, 1);
        if (khdays_skin_sample_stride(vertices, 2, 0) != full) {
            if (said++ < 8)
                printf("FAIL ab turn 0 of a %d-vertex mesh is not off\n", vertices);
            bad = 1;
        }
        if (khdays_skin_sample_stride(vertices, 2, 1) != thin) {
            if (said++ < 8)
                printf("FAIL ab turn 1 of a %d-vertex mesh is not on\n", vertices);
            bad = 1;
        }
    }
    /* a turn is 300 model draws and flips there alone */
    int turn = khdays_skin_sample_turn(0);
    unsigned long long draws;
    for (draws = 0; draws < 2400; ++draws) {
        const int want = (int)((draws / 300ull) & 1ull);
        if (khdays_skin_sample_turn(draws) != want) {
            printf("FAIL turn of draw %llu is %d, wanted %d\n", (unsigned long long)draws,
                   khdays_skin_sample_turn(draws), want);
            bad = 1;
        }
    }
    for (draws = 1; draws < 300; ++draws) {
        if (khdays_skin_sample_turn(draws) != turn) {
            printf("FAIL turn flipped %d draws into its 300-draw window\n", (int)draws);
            bad = 1;
            break;
        }
    }
    if (bad) {
        return 1;
    }
    printf("PASS skin_sample: off whole, on thinned to %d, ab one way a turn\n", KHDAYS_SKIN_SAMPLE_MAX);
    return 0;
}
