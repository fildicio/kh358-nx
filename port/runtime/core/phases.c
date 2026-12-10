/* The frame's phases timed (phases.h). */
#include "phases.h"

#include "../../host/switch/gap_split.h"

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

#ifdef KHDAYS_SWITCH
void log_present(const char *format, ...);
#endif

static volatile LONG on = -1;
static LONGLONG frequency;
static volatile LONGLONG ticks[KHDAYS_PHASE_COUNT]; /* the counter's ticks spent in each, since the last report */
static volatile LONGLONG runs[KHDAYS_PHASE_COUNT];

static const char *const names[KHDAYS_PHASE_COUNT] = {
    "model load",   "model pose", "cloth",       "skin",          "HD decode",    "shadow capture", "shadow build",
    "3D finish",    "interp",     "render prep", "render submit", "capture",      "cap ui",         "cap 2d",
    "cap elements", "cap 3d",     "cap soft3d",  "cap collect",   "cap commands", "c2 describe",    "c2 track",
    "c2 wide",      "c2 hd2d",    "c3 copy",     "c3 marks",      "c3 track",     "cap same",       "p decide",
    "p compose",    "p model",    "p images",    "sk partial",    "sk records",   "sk cpu",         "sk pre",
    "sk send",      "sk sample",  "sk slim",
};

int khdays_phases_on(void)
{
    LONG v = InterlockedCompareExchange(&on, -1, -1); /* read as written: by an Interlocked call */
    if (v < 0) {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        frequency = f.QuadPart;
        v = getenv("KHDAYS_PROFILE") != NULL;
        InterlockedExchange(&on, v);
    }
    return v;
}

unsigned long long khdays_phase_start(void)
{
    LARGE_INTEGER now;
    if (!khdays_phases_on()) {
        return 0;
    }
    QueryPerformanceCounter(&now);
    return (unsigned long long)now.QuadPart;
}

void khdays_phase_end(KhdaysPhase phase, unsigned long long started)
{
    LARGE_INTEGER now;
    if (started == 0 || (unsigned)phase >= KHDAYS_PHASE_COUNT) {
        return;
    }
    QueryPerformanceCounter(&now);
    InterlockedAdd64(&ticks[phase], now.QuadPart - (LONGLONG)started);
    InterlockedIncrement64(&runs[phase]);
}

double khdays_phase_ms(unsigned long long span)
{
    return khdays_phases_on() && frequency > 0 ? (double)span * 1000.0 / (double)frequency : 0.0;
}

void khdays_phase_more(KhdaysPhase phase, unsigned long long started)
{
    LARGE_INTEGER now;
    if (started == 0 || (unsigned)phase >= KHDAYS_PHASE_COUNT) {
        return;
    }
    QueryPerformanceCounter(&now);
    InterlockedAdd64(&ticks[phase], now.QuadPart - (LONGLONG)started);
}

void khdays_phases_second(double run_ms, unsigned long long waits)
{
    char line[2048];
    double step[KHDAYS_PHASE_COUNT];
    int at = 0;
    if (!khdays_phases_on()) {
        return;
    }
    at += snprintf(line + at, sizeof line - (size_t)at, "phases:");
    for (int p = 0; p < KHDAYS_PHASE_COUNT; ++p) {
        const LONGLONG t = InterlockedExchange64(&ticks[p], 0), n = InterlockedExchange64(&runs[p], 0);
        step[p] = waits > 0 ? (double)t * 1000.0 / (double)frequency / (double)waits : 0.0;
        if (n == 0 || at >= (int)sizeof line - 64) {
            continue;
        }
        at += snprintf(line + at, sizeof line - (size_t)at, " %s %.2f ms (%lld, %.3f ms each),", names[p],
                       (double)t * 1000.0 / (double)frequency, n, (double)t * 1000.0 / (double)frequency / (double)n);
    }
    if (at > 0 && line[at - 1] == ',') {
        line[at - 1] = '\0';
    }
#ifdef KHDAYS_SWITCH
    /* stderr reaches no console there, and a log line holds 240 bytes, so the line goes out in pieces */
    for (int from = 0; from < at; from += 200) {
        log_present("%s%.200s", from == 0 ? "" : "phases+: ", line + from);
    }
#else
    fprintf(stderr, "%s\n", line);
#endif

    /* the game step's own decomposition (the `step:` line): one step's run as the top-level slices
     * its tree holds -- the leaves only (the window's P_DECIDE tree is the window thread's, and the
     * SK_ and CAP_ children sit inside their parents), each per step (a phase's second's total over
     * the second's waits). gap_split.h takes the step's own (the run minus the slices, the sign
     * kept) and writes the line; it goes out in pieces as the phases line does. */
    {
        double top[12];
        char sl[512];
        int len;
        top[0] = step[KHDAYS_PHASE_MODEL_SKIN];
        top[1] = step[KHDAYS_PHASE_CAPTURE];
        top[2] = step[KHDAYS_PHASE_MODEL_POSE];
        top[3] = step[KHDAYS_PHASE_MODEL_CLOTH];
        top[4] = step[KHDAYS_PHASE_MODEL_LOAD];
        top[5] = step[KHDAYS_PHASE_HD_DECODE];
        top[6] = step[KHDAYS_PHASE_SHADOW_RECORD] + step[KHDAYS_PHASE_SHADOW_FINISH];
        top[7] = step[KHDAYS_PHASE_G3D_FINISH];
        top[8] = step[KHDAYS_PHASE_INTERP];
        top[9] = step[KHDAYS_PHASE_RENDER_PREP];
        top[10] = step[KHDAYS_PHASE_RENDER_SUBMIT];
        top[11] = step[KHDAYS_PHASE_CAP_SAME];
        len = khdays_step_line(sl, sizeof sl, run_ms, top, khdays_step_own(run_ms, top, 12), waits);
#ifdef KHDAYS_SWITCH
        for (int from = 0; from < len; from += 200) {
            log_present("%s%.200s", from == 0 ? "" : "step+: ", sl + from);
        }
#else
        fprintf(stderr, "%s\n", sl);
#endif
    }
}
