/* gap_split_test: the `gaps:` ledger and the `step:` residual's arithmetic, no GPU, no game data.
 *
 * The property that matters: the parts add up to the measured gap, every frame (the queue's part
 * is the residue), and the step's slices plus the game's own add up to the step. A ledger that
 * stops closing is a wrong gap report however plausible each part looks -- that is what the
 * sabotage build breaks (the residue's base wrong, one slice mislaid) and what FAIL here catches.
 *
 * Build and run, from the repository root:
 *   mkdir -p build/tests && cc -std=c11 -O2 -Wall -Wextra -I port/host/switch \
 *      -o build/tests/gap_split_test tools/tests/gap_split_test.c && build/tests/gap_split_test
 * Sabotage (must print FAIL and exit 1): the same with -DGAP_SPLIT_SABOTAGE.
 */
#include <stdio.h>
#include "gap_split.h"

static int fails;

static void check(int ok, const char *what)
{
    if (!ok) {
        ++fails;
        printf("FAIL: %s\n", what);
    }
}

static int near(double a, double b)
{
    const double d = a - b;
    return d > -1e-9 && d < 1e-9;
}

/* One frame's marks: pic end 100.00, publish 101.50, take 102.00, settle 2D 2.30, 3D 4.20, sync
 * 1.30, record 3.80, the 2D's start stamp 113.10 -- the busy run's typical frame (the log's
 * "settle wait 6.5 (2D 2.3, 3D 4.2)", "HD upload 1.3", "2D submit 3.8", "idle before 2D 13.1"). */
int main(void)
{
    KhdaysGapMarks m = {100.0, 101.5, 102.0, 2.3, 4.2, 1.3, 3.8, 113.1};
    double parts[KHDAYS_GAP_PARTS];
    const double gap = khdays_gap_parts(&m, parts);

    check(near(gap, 13.1), "the gap is the stamps' difference (13.1)");
    check(near(parts[KHDAYS_GAP_AFTER_PIC], 1.5), "pic end to publish 1.5");
    check(near(parts[KHDAYS_GAP_WAKE], 0.5), "publish to take 0.5");
    check(near(parts[KHDAYS_GAP_SETTLE_2D], 2.3), "settle 2D 2.3");
    check(near(parts[KHDAYS_GAP_SETTLE_3D], 4.2), "settle 3D 4.2");
    check(near(parts[KHDAYS_GAP_SYNC], 1.3), "sync 1.3");
    check(near(parts[KHDAYS_GAP_RECORD2D], 3.8), "record 3.8");
    check(near(parts[KHDAYS_GAP_QUEUE], 13.1 - 13.6), "the residue closes the sum (-0.5 here)");
    {
        double sum = 0.0;
        for (int i = 0; i < KHDAYS_GAP_PARTS; ++i) {
            sum += parts[i];
        }
        check(near(sum, gap), "the parts add up to the gap");
    }

    /* A frame whose marks are all in the same millisecond: the gap is zero, so is every part. */
    m.publish_ms = m.take_ms = m.first_start_ms = 100.0;
    m.settle_2d_ms = m.settle_3d_ms = m.sync_ms = m.record_2d_ms = 0.0;
    check(near(khdays_gap_parts(&m, parts), 0.0), "an instant frame: gap 0");
    check(near(parts[KHDAYS_GAP_QUEUE], 0.0), "an instant frame: residue 0");

    /* A frame out of order (the publish stamped before the picture ended): kept as it is, the sum
     * still closes -- a negative part is a stamp problem to see in the log, not to paper over. */
    m.publish_ms = 99.0;
    m.first_start_ms = 101.0;
    {
        const double gap2 = khdays_gap_parts(&m, parts);
        double sum = 0.0;
        for (int i = 0; i < KHDAYS_GAP_PARTS; ++i) {
            sum += parts[i];
        }
        check(parts[KHDAYS_GAP_AFTER_PIC] < 0.0, "an out-of-order mark is kept (negative part)");
        check(near(sum, gap2), "out of order: the sum still closes");
    }

    /* The interval helper the gap-2 split uses: one pass's part inside another's overlap window. */
    check(near(khdays_gap_inside(10.0, 14.1, 12.0, 20.0), 2.1), "the 3D's head 2.1 ms inside the 2D's tail");
    check(near(khdays_gap_inside(10.0, 14.1, 0.0, 8.0), 0.0), "a segment beside the window: 0");
    check(near(khdays_gap_inside(10.0, 14.1, 5.0, 20.0), 4.1), "a segment across the window: the window");
    check(near(khdays_gap_inside(10.0, 14.1, 11.0, 12.0), 1.0), "a segment within the window: itself");

    /* The settle's bookkeeping: a poll that found the fence signalled is not a wait. */
    {
        KhdaysGapLedger t = {{0}, 0.0, 0, 0, 0, 0, 0, {0}, 0};
        khdays_gap_settle(&t, 1, 1, 0); /* 2D's fence signalled: the 2.3 ms was census work */
        khdays_gap_settle(&t, 1, 1, 0);
        khdays_gap_settle(&t, 0, 0, 1); /* 3D's fence not yet: a real wait */
        check(t.settle_2d_fence == 2 && t.settle_2d_waits == 0, "2D: signalled twice, waited never");
        check(t.settle_3d_fence == 0 && t.settle_3d_waits == 1, "3D: waited once");
    }

    /* The median: 300 values, half 8 ms and half 50 ms (the busy run's two pacing worlds). */
    {
        double v[KHDAYS_GAP_SORT];
        for (unsigned i = 0; i < KHDAYS_GAP_SORT; ++i) {
            v[i] = i < 150 ? 8.0 : 50.0;
        }
        check(near(khdays_gap_median(v, 300), 29.0), "the median of 150 8s and 150 50s is 29 (the two middle ones averaged)");
        for (unsigned i = 0; i < 201; ++i) {
            v[i] = 8.0;
        }
        for (unsigned i = 201; i < KHDAYS_GAP_SORT; ++i) {
            v[i] = 50.0;
        }
        check(near(khdays_gap_percentile(v, 300, 95), 50.0), "p95 of 201 8s and 99 50s is 50");
        check(near(khdays_gap_percentile(v, 300, 50), 8.0), "p50 of the same is 8");
        check(near(khdays_gap_percentile(v, 0, 95), 0.0), "p95 of nothing is 0");
    }

    /* The step: the busy run's own numbers (per step): skin 14.37, capture 14.42, pose 3.31,
     * cloth 0.46 (the top-level phases) against 32.56 running: what no slice booked is the game's
     * own. */
    {
        const double slices[] = {14.37, 14.42, 3.31, 0.46};
        check(near(khdays_step_own(32.56, slices, 4), 32.56 - 32.56), "the step's residual (here 0.00)");
        check(near(khdays_step_own(33.00, slices, 4), 0.44), "the step's residual: the game's own 0.44");
    }

    if (fails) {
        printf("gap_split_test: %d FAIL\n", fails);
        return 1;
    }
    printf("gap_split_test: OK\n");
    return 0;
}
