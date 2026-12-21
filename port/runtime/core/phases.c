/* The frame's phases timed (phases.h). */
#include "phases.h"

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

#ifdef KHDAYS_SWITCH
void log_present(const char *format, ...);
#endif

static volatile LONG on = -1;
static LONGLONG frequency;
static volatile LONGLONG ticks[KHDAYS_PHASE_COUNT]; /* the counter's ticks spent in each, since the last report */
static volatile LONGLONG total[KHDAYS_PHASE_COUNT]; /* the same since the start (khdays_phases_since) */
static volatile LONGLONG runs[KHDAYS_PHASE_COUNT];

static const char *const names[KHDAYS_PHASE_COUNT] = {
    "model load",   "model pose", "cloth",  "skin",        "HD decode",     "shadow capture",
    "shadow build", "3D finish",  "interp", "render prep", "render submit", "capture",
    "cap ui", "cap 2d", "cap elements", "cap 3d", "cap soft3d", "cap collect", "cap commands",
    "c2 describe",  "c2 track",   "c2 wide", "c2 hd2d",     "c3 copy",       "c3 marks",
    "c3 track",     "cap same",   "p decide", "p compose", "p model", "p images", "sk partial", "sk records", "sk cpu",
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
    InterlockedAdd64(&total[phase], now.QuadPart - (LONGLONG)started);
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
    InterlockedAdd64(&total[phase], now.QuadPart - (LONGLONG)started);
}

void khdays_phases_since(char *line, int size)
{
    static LONGLONG before[KHDAYS_PHASE_COUNT];
    double ms[KHDAYS_PHASE_COUNT];
    int at = 0;
    if (line != NULL && size > 0) {
        line[0] = '\0';
    }
    if (!khdays_phases_on() || frequency <= 0) {
        return;
    }
    for (int p = 0; p < KHDAYS_PHASE_COUNT; ++p) {
        const LONGLONG t = InterlockedAdd64(&total[p], 0);
        ms[p] = (double)(t - before[p]) * 1000.0 / (double)frequency;
        before[p] = t;
    }
    for (int n = 0; line != NULL && n < 6; ++n) {
        int most = 0;
        for (int p = 1; p < KHDAYS_PHASE_COUNT; ++p) {
            if (ms[p] > ms[most]) {
                most = p;
            }
        }
        if (ms[most] < 1.0 || at >= size - 32) {
            break;
        }
        at += snprintf(line + at, (size_t)(size - at), "%s%s %.1f", at ? ", " : "", names[most], ms[most]);
        ms[most] = 0.0;
    }
}

void khdays_phases_second(void)
{
    char line[2048];
    int at = 0;
    if (!khdays_phases_on()) {
        return;
    }
    at += snprintf(line + at, sizeof line - (size_t)at, "phases:");
    for (int p = 0; p < KHDAYS_PHASE_COUNT; ++p) {
        const LONGLONG t = InterlockedExchange64(&ticks[p], 0), n = InterlockedExchange64(&runs[p], 0);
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
}
