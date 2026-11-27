/* hd_bench: bench_switch.h */
#include "bench_switch.h"

#include <switch.h>

#include <stdint.h>
#include <string.h>

#include "switch_sys.h"

void log_present(const char *format, ...);

#define BENCH_FRAMES 240 /* a step: ~8 s at 30 fps */
#define BENCH_SETTLE 40  /* its first frames not timed: the step before's still in flight, kept images made again */

/* the tests: the 3D's slim DS pixels (decode on unless said), its other parts, the 2D's parts */
static const KhdaysBenchStep steps[] = {
    /* name                 decode probe split 2d  lean cache cutout */
    {"old (no lean/cache)", 1, 0, 0, 0, 0, 0, 0},
    {"lean", 1, 0, 0, 0, 1, 0, 0},
    {"cache", 1, 0, 0, 0, 0, 1, 0},
    {"cutout", 1, 0, 0, 0, 0, 0, 1},
    {"lean+cache+cutout", 1, 0, 0, 0, 1, 1, 1},
    {"decode off", 0, 0, 0, 0, 0, 0, 0},
    {"DS slim plain", 1, 0, 2, 0, 1, 1, 1},
    {"no second draws", 1, 0, 4, 0, 1, 1, 1},
    {"3D all plain", 1, 0, 5, 0, 1, 1, 1},
    {"2D no elements", 1, 0, 0, 1, 1, 1, 1},
    {"2D no sprites", 1, 0, 0, 3, 1, 1, 1},
};
#define STEPS (int)(sizeof(steps) / sizeof(steps[0]))

static int step, frame_in_step, cycles;
static uint64_t last_tick;
static double sum[STEPS][BENCH_METRICS];
static unsigned count[STEPS][BENCH_METRICS];

const KhdaysBenchStep *khdays_bench_step(void)
{
    return khdays_switch_settings()->hd_bench ? &steps[step] : NULL;
}

void khdays_bench_add(int metric, double ms)
{
    if (!khdays_switch_settings()->hd_bench || frame_in_step < BENCH_SETTLE || metric < 0 || metric >= BENCH_METRICS) {
        return;
    }
    sum[step][metric] += ms;
    ++count[step][metric];
}

static double mean(int s, int m)
{
    return count[s][m] != 0u ? sum[s][m] / (double)count[s][m] : 0.0;
}

static void log_step(int s)
{
    const double frame = mean(s, BENCH_FRAME);
    log_present("bench: %-17s fps %5.1f frame %5.2f | GPU 2D %5.2f 3D %5.2f pic %5.2f span %5.2f | draws %5.2f "
                "decode %4.2f ms (%u frames) | saves: frame %+5.2f 2D %+5.2f 3D %+5.2f draws %+5.2f",
                steps[s].name, frame > 0.0 ? 1000.0 / frame : 0.0, frame, mean(s, BENCH_2D), mean(s, BENCH_3D),
                mean(s, BENCH_PIC), mean(s, BENCH_SPAN), mean(s, BENCH_DRAWS), mean(s, BENCH_DECODE),
                count[s][BENCH_FRAME], mean(0, BENCH_FRAME) - frame, mean(0, BENCH_2D) - mean(s, BENCH_2D),
                mean(0, BENCH_3D) - mean(s, BENCH_3D), mean(0, BENCH_DRAWS) - mean(s, BENCH_DRAWS));
}

void khdays_bench_frame(void)
{
    const uint64_t now = armGetSystemTick();
    if (!khdays_switch_settings()->hd_bench) {
        return;
    }
    if (last_tick != 0u && now - last_tick < 19200000u / 5u) { /* a pause (a load, a menu) left out */
        khdays_bench_add(BENCH_FRAME, (double)(now - last_tick) * 1000.0 / 19200000.0);
    }
    last_tick = now;
    if (++frame_in_step < BENCH_FRAMES) {
        return;
    }
    log_step(step);
    frame_in_step = 0;
    if (++step == STEPS) {
        step = 0;
        ++cycles;
        log_present("bench: ---- cycle %d done, every cycle so far averaged (ms each; against \"%s\") ----", cycles,
                    steps[0].name);
        for (int s = 0; s < STEPS; ++s) {
            log_step(s);
        }
    }
}
