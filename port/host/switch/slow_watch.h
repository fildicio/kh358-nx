/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The two log gates of the 15 Dec hardware session's diagnostics (pure C, tools/tests/slow_watch_test.sh):
 *  - khdays_absent_step: models.cpp's absent_note. A model draw in which no mesh was drawn is "absent"; `after`
 *    of them in a row say it once (ABSENT_SAY), the next drawn one says it is back (ABSENT_BACK) -- a model
 *    that merely flickers for a draw or two says nothing.
 *  - khdays_slow_say: onescreen_switch.c's slow window frame line. A frame over `threshold_ms` says its split,
 *    at most once every `gap_s` seconds and `cap` times a session, so a slideshow of 450 ms frames costs the
 *    log a line every few seconds, never a line a frame.
 * Nothing here touches the game or the picture. */
#ifndef KHDAYS_SLOW_WATCH_H
#define KHDAYS_SLOW_WATCH_H

#ifdef __cplusplus
extern "C" {
#endif

enum { KHDAYS_ABSENT_NONE = 0, KHDAYS_ABSENT_SAY = 1, KHDAYS_ABSENT_BACK = 2 };

typedef struct KhdaysAbsentRun {
    unsigned run; /* absent draws in a row, now */
    int said;     /* the line for this run was said */
} KhdaysAbsentRun;

static inline int khdays_absent_step(KhdaysAbsentRun *r, int absent, unsigned after)
{
    if (absent) {
        if (r->run < 0xffffffffu) {
            ++r->run;
        }
#ifdef SLOW_WATCH_SABOTAGE_EARLY
        after = 1; /* a flicker of one draw is said */
#endif
        if (r->run >= after && !r->said) {
            r->said = 1;
            return KHDAYS_ABSENT_SAY;
        }
        return KHDAYS_ABSENT_NONE;
    }
    {
        const int back = r->said;
        r->run = 0;
        r->said = 0;
#ifdef SLOW_WATCH_SABOTAGE_NOBACK
        return KHDAYS_ABSENT_NONE; /* the return never said */
#else
        return back ? KHDAYS_ABSENT_BACK : KHDAYS_ABSENT_NONE;
#endif
    }
}

typedef struct KhdaysSlowLimiter {
    double last_at; /* seconds of the last line said (0: none yet) */
    unsigned said;  /* lines said so far */
} KhdaysSlowLimiter;

/* 1: say the line for a frame that cost `cost_ms` at `now` (seconds). */
static inline int khdays_slow_say(KhdaysSlowLimiter *l, double now, double cost_ms, double threshold_ms, double gap_s,
                                  unsigned cap)
{
    if (cost_ms < threshold_ms) {
        return 0;
    }
#ifndef SLOW_WATCH_SABOTAGE_NOCAP
    if (l->said >= cap) {
        return 0;
    }
#endif
#ifndef SLOW_WATCH_SABOTAGE_NOGAP
    if (l->said != 0 && now - l->last_at < gap_s) {
        return 0;
    }
#endif
    l->last_at = now;
    ++l->said;
    return 1;
}

#ifdef __cplusplus
}
#endif

#endif
