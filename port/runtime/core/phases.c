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
    "po setup", "po joints", "po kh2", "po twist", "sk cull", "sk safe", "sk rest", "sk head", "sk prep",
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

/* (the steps' own clock: they run with the phases off too, so a slow frame in play is named) */
static unsigned long long steps_now(void)
{
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return (unsigned long long)now.QuadPart;
}

#ifdef KHDAYS_SWITCH
static double steps_ms(unsigned long long span)
{
    static LONGLONG rate;
    if (rate == 0) {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        rate = f.QuadPart;
    }
    return rate > 0 ? (double)span * 1000.0 / (double)rate : 0.0;
}
#endif

void khdays_steps_begin(KhdaysSteps *s)
{
    s->count = 0;
    s->began = s->at = steps_now();
}

void khdays_steps_step(KhdaysSteps *s, const char *name)
{
    int k = 0;
    if (s->began == 0) {
        return;
    }
    const unsigned long long now = steps_now();
    while (k < s->count && s->part[k].name != name) {
        ++k;
    }
    if (k == s->count) {
        if (k == (int)(sizeof(s->part) / sizeof(s->part[0]))) {
            return; /* no room: the time goes to the next part named before */
        }
        s->part[k].name = name;
        s->part[k].ticks = 0;
        ++s->count;
    }
    s->part[k].ticks += now - s->at;
    s->at = now;
}

void khdays_steps_end(KhdaysSteps *s, const char *what, double ms)
{
#ifdef KHDAYS_SWITCH
    static int said;
    char line[200];
    int n = 0;
    if (s->began == 0) {
        return;
    }
    const double whole = steps_ms(steps_now() - s->began);
    if (whole < ms || said >= 300) {
        return;
    }
    ++said;
    line[0] = '\0';
    for (int k = 0; k < 6; ++k) {
        int top = -1;
        for (int p = 0; p < s->count; ++p) {
            if (s->part[p].ticks != 0 && (top < 0 || s->part[p].ticks > s->part[top].ticks)) {
                top = p;
            }
        }
        if (top < 0 || steps_ms(s->part[top].ticks) < 0.3 || n >= (int)sizeof(line) - 1) {
            break;
        }
        n += snprintf(line + n, sizeof(line) - (size_t)n, "%s%s %.1f", k ? ", " : "", s->part[top].name,
                      steps_ms(s->part[top].ticks));
        s->part[top].ticks = 0;
    }
    log_present("slow %s: %.1f ms: %s", what, whole, line);
#else
    (void)s;
    (void)what;
    (void)ms;
#endif
}
