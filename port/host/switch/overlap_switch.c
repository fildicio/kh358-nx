/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* gpu_overlap's rule: what the picture in flight reads, and the waits before writing it (overlap_switch.h). */
#include "overlap_switch.h"

#include <string.h>

#include "../../gfx/onescreen.h"

static struct {
    int armed;
    int every; /* an id past KHDAYS_OVERLAP_IDS named: every id guarded */
    int marked; /* any bit set below */
    void *fence;
    KhdaysOverlapWait wait;
    unsigned waits;
    uint32_t reads[KHDAYS_OVERLAP_IDS / 32u];
} ov;

void khdays_overlap_settled(void)
{
    ov.armed = 0;
    ov.fence = NULL;
    ov.every = 0;
    if (ov.marked) {
        memset(ov.reads, 0, sizeof(ov.reads));
        ov.marked = 0;
    }
}

void khdays_overlap_arm(const uint32_t *shapes, int shape_count, void *fence, KhdaysOverlapWait wait)
{
    khdays_overlap_settled();
    for (int i = 0; shapes != NULL && i < shape_count; ++i) {
        const uint32_t *s = shapes + (size_t)i * KO_WORDS;
#ifndef KHDAYS_OVERLAP_SABOTAGE
        if ((s[KO_FLAGS] & KOF_IMAGE) == 0u) {
            continue;
        }
#else
        /* sabotage 3: the shapes after the first not read */
        if ((s[KO_FLAGS] & KOF_IMAGE) == 0u || (KHDAYS_OVERLAP_SABOTAGE == 3 && i > 0)) {
            continue;
        }
#endif
        if (s[KO_KEYS] >= KHDAYS_OVERLAP_IDS) {
            ov.every = 1;
        } else {
            ov.reads[s[KO_KEYS] >> 5] |= 1u << (s[KO_KEYS] & 31u);
            ov.marked = 1;
        }
    }
    ov.fence = fence;
    ov.wait = wait;
    ov.armed = 1;
}

int khdays_overlap_armed(void)
{
    return ov.armed;
}

void *khdays_overlap_fence(void)
{
#if defined(KHDAYS_OVERLAP_SABOTAGE) && KHDAYS_OVERLAP_SABOTAGE == 4
    return NULL; /* sabotage 4: the 2D's and the 3D's queues do not wait the picture */
#else
    return ov.armed ? ov.fence : NULL;
#endif
}

static int wait_now(void)
{
    const KhdaysOverlapWait wait = ov.wait;
    ++ov.waits;
    khdays_overlap_settled();
    return wait != NULL ? wait() : 1;
}

int khdays_overlap_guard(uint32_t id)
{
    if (!ov.armed) {
        return 1;
    }
#if defined(KHDAYS_OVERLAP_SABOTAGE) && KHDAYS_OVERLAP_SABOTAGE == 1
    return 1; /* sabotage 1: an id the picture reads written at once */
#else
    if (ov.every || id >= KHDAYS_OVERLAP_IDS || (ov.reads[id >> 5] & (1u << (id & 31u))) != 0u) {
        return wait_now();
    }
    return 1;
#endif
}

int khdays_overlap_guard_all(void)
{
#if defined(KHDAYS_OVERLAP_SABOTAGE) && KHDAYS_OVERLAP_SABOTAGE == 2
    return 1; /* sabotage 2: the whole block changed under the picture */
#else
    return ov.armed ? wait_now() : 1;
#endif
}

unsigned khdays_overlap_waits(void)
{
    const unsigned n = ov.waits;
    ov.waits = 0;
    return n;
}
