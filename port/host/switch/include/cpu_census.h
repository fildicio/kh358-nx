/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
#ifndef KHDAYS_CPU_CENSUS_H
#define KHDAYS_CPU_CENSUS_H
#include <stdint.h>

/* CPU2's census math (switch_sys.c's cpu_census), pure so the host can test it exactly
 * (tools/tests/cpu_census_test.c). The tick unit is the OS thread CPU clock's on the Switch:
 * svcGetInfo InfoType_ThreadTickCount counts the 19.2 MHz system tick (the same unit the
 * cpu: line's armGetSystemTick span uses, whose shares match the independent estimates). */

#define KHDAYS_CPU_CENSUS_TICKS_PER_MS 19200.0
#define KHDAYS_CPU_CENSUS_FRAME_MS 33.3 /* 30 fps at stock 460 MHz */

/* busy ms per frame over `frames` frames between two thread CPU clock readings */
static inline double khdays_cpu_census_ms_per_frame(uint64_t ticks_before, uint64_t ticks_now,
                                                    uint32_t frames)
{
#ifdef CPU_CENSUS_SABOTAGE
    return (double)(ticks_now - ticks_before) / KHDAYS_CPU_CENSUS_TICKS_PER_MS / (double)(frames + 1u);
#else
    return (double)(ticks_now - ticks_before) / KHDAYS_CPU_CENSUS_TICKS_PER_MS / (double)frames;
#endif
}

/* what share of the 33.3 ms frame that busy time is (percent) */
static inline double khdays_cpu_census_share(double ms_per_frame)
{
#ifdef CPU_CENSUS_SABOTAGE
    return ms_per_frame / 33.0 * 100.0;
#else
    return ms_per_frame / KHDAYS_CPU_CENSUS_FRAME_MS * 100.0;
#endif
}

#endif
