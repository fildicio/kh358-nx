/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* load_boost's decision (load_boost.h): pure C, host-tested by tools/tests/load_boost_test.c. */
#include "load_boost.h"

#include <string.h>

void khdays_load_boost_init(KhdaysLoadBoost *b, int enabled)
{
    memset(b, 0, sizeof(*b));
    b->enabled = enabled;
}

void khdays_load_boost_enter(KhdaysLoadBoost *b, uint64_t now_ms, const char *reason)
{
    if (b->depth++ == 0) {
        b->scope_since = now_ms;
        b->scope_reason = reason;
    }
}

void khdays_load_boost_leave(KhdaysLoadBoost *b)
{
    if (b->depth > 0) {
        --b->depth;
    }
}

static void ended(KhdaysLoadBoost *b, uint64_t now_ms)
{
    b->boosted = 0;
    b->last_ms = now_ms - b->boosted_at;
    b->total_ms += b->last_ms;
    ++b->count;
}

int khdays_load_boost_step(KhdaysLoadBoost *b, uint64_t now_ms, double game_busy_ms)
{
    const char *want = NULL;
#ifdef KHDAYS_LOAD_BOOST_SABOTAGE
    if (b->depth > 0) { /* sabotage: any scope boosts at once, even a room ready in 3 ms */
#else
    if (b->depth > 0 && now_ms - b->scope_since >= KHDAYS_LOAD_BOOST_SCOPE_MS) {
#endif
        want = b->scope_reason;
    } else if (game_busy_ms >= KHDAYS_LOAD_BOOST_STALL_MS) {
        want = "game_stall";
    }
    if (want == NULL) {
        b->latched = 0;
    }
    if (b->boosted) {
        if (want == NULL) {
            ended(b, now_ms);
            return KHDAYS_LOAD_BOOST_OFF;
        }
        if (now_ms - b->boosted_at >= KHDAYS_LOAD_BOOST_LIMIT_MS) {
            ended(b, now_ms);
            b->latched = 1;
            return KHDAYS_LOAD_BOOST_TIMEOUT;
        }
        return KHDAYS_LOAD_BOOST_KEEP;
    }
    if (want != NULL && b->enabled && !b->latched) {
        b->boosted = 1;
        b->boosted_at = now_ms;
        b->reason = want;
        return KHDAYS_LOAD_BOOST_ON;
    }
    return KHDAYS_LOAD_BOOST_KEEP;
}

int khdays_load_boost_since(const KhdaysLoadBoost *b, uint64_t since_ms)
{
    return b->boosted || (b->count != 0u && b->boosted_at + b->last_ms + KHDAYS_LOAD_BOOST_CLOCK_MS >= since_ms);
}

int khdays_load_boost_say_on(const KhdaysLoadBoost *b)
{
    return b->count < KHDAYS_LOAD_BOOST_LOG_ALL;
}

int khdays_load_boost_say_off(const KhdaysLoadBoost *b, uint64_t ms)
{
    return b->count <= KHDAYS_LOAD_BOOST_LOG_ALL || ms >= KHDAYS_LOAD_BOOST_LOG_LONG_MS;
}

int khdays_load_boost_say_summary(const KhdaysLoadBoost *b)
{
    return b->count != 0u && b->count % KHDAYS_LOAD_BOOST_SUMMARY == 0u;
}
