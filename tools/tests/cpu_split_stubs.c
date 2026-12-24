/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* cpu_split_test's stubs: what core/split.c calls outside itself (switch_sys's pin/raise, waits.h's
 * spans, compose2d_deko3d.c's cpu_trim turn, host/switch's log_present) -- each recorded, none real. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "../../port/runtime/core/waits.h"

int khdays_switch_cpu_trim_on(void);
int khdays_switch_sys_pin(int core, const char *who);
void khdays_switch_sys_raise(int steps, const char *who);
unsigned long long khdays_waits_begin(void);
unsigned long long khdays_waits_ticks(void);
double khdays_waits_ms(unsigned long long ticks);
void khdays_waits_end(KhdaysWaitCause cause, unsigned long long at);
void log_present(const char *format, ...);

int stub_cpu_trim_on; /* the test sets this (0: today's yield-spin, 1: cpu_trim's condvar wait) */
char stub_log[512];   /* the last log_present line */
int stub_pinned, stub_raised;

int khdays_switch_cpu_trim_on(void)
{
    return stub_cpu_trim_on;
}

int khdays_switch_sys_pin(int core, const char *who)
{
    (void)core;
    (void)who;
    ++stub_pinned;
    return 0;
}

void khdays_switch_sys_raise(int steps, const char *who)
{
    (void)steps;
    (void)who;
    ++stub_raised;
}

unsigned long long khdays_waits_begin(void)
{
    return khdays_waits_ticks();
}

unsigned long long khdays_waits_ticks(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned long long)ts.tv_sec * 1000000000ull + (unsigned long long)ts.tv_nsec;
}

double khdays_waits_ms(unsigned long long ticks)
{
    return (double)ticks / 1000000.0;
}

void khdays_waits_end(KhdaysWaitCause cause, unsigned long long at)
{
    (void)cause;
    (void)at;
}

void log_present(const char *format, ...)
{
    va_list ap;
    va_start(ap, format);
    vsnprintf(stub_log, sizeof(stub_log), format, ap);
    va_end(ap);
}

int khdays_switch_cloth_core(void)
{
    return 2;
}

int khdays_switch_sys_pin_spare(int fallback, const char *who)
{
    (void)who;
    return fallback;
}
