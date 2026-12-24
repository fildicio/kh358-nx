/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* thread_prio.h -- render_prio's policy (pure, host-tested: tools/tests/thread_prio_test.c). Lower number = runs
 * first (Horizon: 0x00..0x3F, an application may take 0x2C..0x3B). switch_sys.c's khdays_switch_sys_pin applies it
 * to each thread right after pinning it.
 *   the window thread (present + compose): 0x2C;
 *   sound / music / video / voice / log / the game's own thread: untouched;
 *   any other pinned helper: no better than 0x3B (a helper already lower is left). */
#ifndef KHDAYS_THREAD_PRIO_H
#define KHDAYS_THREAD_PRIO_H

#include <string.h>

#define KH_PRIO_RENDER 0x2C
#define KH_PRIO_HELPER 0x3B

static inline int kh_thread_prio_target(const char *who, int current)
{
    if (strstr(who, "window thread") != NULL) {
        return current > KH_PRIO_RENDER ? KH_PRIO_RENDER : current;
    }
    if (strstr(who, "sound") != NULL || strstr(who, "music") != NULL || strstr(who, "video") != NULL ||
        strstr(who, "voice") != NULL || strstr(who, "log") != NULL || strstr(who, "game's thread") != NULL) {
        return current;
    }
#ifdef KH_PRIO_SABOTAGE /* the test's sabotage: helpers are also raised to 0x2C */
    return KH_PRIO_RENDER;
#else
    return current < KH_PRIO_HELPER ? KH_PRIO_HELPER : current;
#endif
}

#endif
