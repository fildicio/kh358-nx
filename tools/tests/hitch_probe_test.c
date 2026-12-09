/* hitch_probe (port/host/switch/hitch_probe.h): the slow picture's fence wait split into the picture's own GPU
 * time and the gap around it, and said which side the stall was on -- the numbers onescreen_deko3d.c logs at
 * `hd: the picture took over 100 ms` (the one-off stutter each play session).
 *
 * Build and run (the host's cc; no game data, no GPU), from the repository root:
 *   mkdir -p build/tests && cc -std=c11 -O2 -Wall -Wextra -I port/host/switch \
 *      -o build/tests/hitch_probe_test tools/tests/hitch_probe_test.c && build/tests/hitch_probe_test
 * Sabotage (must print FAIL and exit 1): the same with -DHITCH_PROBE_SABOTAGE.
 */
#include <stdio.h>
#include <string.h>

#include "hitch_probe.h"

static int failures;

#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                               \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

static int close_enough(double a, double b)
{
    const double d = a - b;
    return d > -0.001 && d < 0.001;
}

static void test_kinds(void)
{
    /* the picture's own GPU time the stall: a heavy picture (or low clocks) */
    CHECK(khdays_hitch_split(120.0, 110.0).kind == KHDAYS_HITCH_KIND_GPU);
    CHECK(khdays_hitch_split(120.0, 84.0).kind == KHDAYS_HITCH_KIND_GPU); /* exactly the 0.7 share */
    CHECK(khdays_hitch_split(132.4, 132.0).kind == KHDAYS_HITCH_KIND_GPU);
    /* the gap the stall: the picture quick, the queue / feed around it not */
    CHECK(khdays_hitch_split(132.4, 10.9).kind == KHDAYS_HITCH_KIND_GAP); /* a real hitch's shape */
    CHECK(khdays_hitch_split(120.0, 55.0).kind == KHDAYS_HITCH_KIND_GAP); /* the gap 65: over half, over 30 */
    CHECK(khdays_hitch_split(40.0, 5.0).kind == KHDAYS_HITCH_KIND_GAP);   /* a small stall's gap still named */
    CHECK(khdays_hitch_split(120.0, -5.0).kind == KHDAYS_HITCH_KIND_GAP); /* no sane gpu: the gap is all */
    /* mixed: both sides share it */
    CHECK(khdays_hitch_split(120.0, 70.0).kind == KHDAYS_HITCH_KIND_MIXED);
    CHECK(khdays_hitch_split(200.0, 130.0).kind == KHDAYS_HITCH_KIND_MIXED);
    CHECK(khdays_hitch_split(40.0, 25.0).kind == KHDAYS_HITCH_KIND_MIXED); /* the gap 15: under 30, noise */
    /* no stall at all: nothing to judge */
    CHECK(khdays_hitch_split(0.0, 0.0).kind == KHDAYS_HITCH_KIND_MIXED);
    CHECK(khdays_hitch_split(-10.0, 5.0).kind == KHDAYS_HITCH_KIND_MIXED);
}

static void test_split(void)
{
    KhdaysHitch h = khdays_hitch_split(132.4, 10.9);
    CHECK(close_enough(h.total_ms, 132.4) && close_enough(h.gpu_ms, 10.9));
    CHECK(close_enough(h.gap_ms, 121.5));
    /* the stamps' own rounding at the fence: gpu past total clamps the gap to 0, the gpu time stands */
    h = khdays_hitch_split(100.0, 105.0);
    CHECK(close_enough(h.gap_ms, 0.0) && close_enough(h.gpu_ms, 105.0));
    h = khdays_hitch_split(120.0, -5.0);
    CHECK(close_enough(h.gpu_ms, 0.0) && close_enough(h.gap_ms, 120.0));
    h = khdays_hitch_split(0.0, 0.0);
    CHECK(close_enough(h.total_ms, 0.0) && close_enough(h.gap_ms, 0.0));
}

static void test_names(void)
{
    const char *gpu = khdays_hitch_kind_name(KHDAYS_HITCH_KIND_GPU);
    const char *gap = khdays_hitch_kind_name(KHDAYS_HITCH_KIND_GAP);
    const char *mixed = khdays_hitch_kind_name(KHDAYS_HITCH_KIND_MIXED);
    CHECK(gpu != NULL && gap != NULL && mixed != NULL);
    CHECK(gpu[0] != '\0' && gap[0] != '\0' && mixed[0] != '\0');
    CHECK(strcmp(gpu, gap) != 0 && strcmp(gpu, mixed) != 0 && strcmp(gap, mixed) != 0);
    /* an unknown kind falls on the mixed side, never on a named one */
    CHECK(strcmp(khdays_hitch_kind_name(99), mixed) == 0);
}

int main(void)
{
    test_kinds();
    test_split();
    test_names();
    if (failures != 0) {
        fprintf(stderr, "FAIL: %d checks\n", failures);
        return 1;
    }
    printf("PASS: the hitch's stall split and named\n");
    return 0;
}
