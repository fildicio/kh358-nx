/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The implementations behind include/switch_sys.h -- this and win32_shim.c are the only files
 * that include <switch.h> (see that header for why). */
#include "include/switch_sys.h"
#include "include/cpu_census.h" /* CPU2: the census's ticks -> ms/frame math (host-tested) */
#include "include/windows.h"
#include "load_boost.h"

/* present_deko3d.cpp: on the Switch stderr reaches no console, this reaches the SD card. */
void log_present(const char *format, ...);

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "thread_prio.h"

static PadState pad;

/* The clocks khdays_switch_sys_fast_clocks raised, with their rates before, for the exit. */
static const struct {
    PcvModuleId id;
    PcvModule old_id;
    u32 hz;
    const char *name;
} fast[] = {
    {PcvModuleId_CpuBus, PcvModule_CpuBus, 1785000000u, "cpu"},
    {PcvModuleId_GPU, PcvModule_GPU, 384000000u, "gpu"},
    {PcvModuleId_EMC, PcvModule_EMC, 1600000000u, "memory"},
};
static u32 fast_before[3];
static int fast_raised;

static int clock_rate(int i, u32 *hz, int set)
{
    if (hosversionAtLeast(8, 0, 0)) {
        ClkrstSession session;
        Result rc = clkrstOpenSession(&session, fast[i].id, 3);
        if (R_SUCCEEDED(rc)) {
            rc = set ? clkrstSetClockRate(&session, *hz) : clkrstGetClockRate(&session, hz);
            clkrstCloseSession(&session);
        }
        return R_SUCCEEDED(rc);
    }
    return R_SUCCEEDED(set ? pcvSetClockRate(fast[i].old_id, *hz) : pcvGetClockRate(fast[i].old_id, hz));
}

static void fast_clocks_back(void)
{
    for (int i = 0; fast_raised && i < 3; ++i) {
        if (fast_before[i] != 0) {
            clock_rate(i, &fast_before[i], 1);
        }
    }
    if (fast_raised) {
        hosversionAtLeast(8, 0, 0) ? clkrstExit() : pcvExit();
        fast_raised = 0;
    }
}

int khdays_switch_sys_fast_clocks(void)
{
    const Result rc = hosversionAtLeast(8, 0, 0) ? clkrstInitialize() : pcvInitialize();
    if (R_FAILED(rc)) {
        log_present("clocks: the clock service would not open (0x%x)", (unsigned)rc);
        return 0;
    }
    fast_raised = 1;
    for (int i = 0; i < 3; ++i) {
        u32 hz = fast[i].hz, now = 0;
        if (!clock_rate(i, &fast_before[i], 0)) {
            fast_before[i] = 0;
        }
        if (fast_before[i] < hz) { /* never lowered (a docked default, sys-clk's) */
            clock_rate(i, &hz, 1);
        }
        clock_rate(i, &now, 0);
        log_present("clocks: %s %u MHz (was %u)", fast[i].name, (unsigned)(now / 1000000u),
                    (unsigned)(fast_before[i] / 1000000u));
    }
    atexit(fast_clocks_back);
    return 1;
}

void khdays_switch_sys_log_clocks(void)
{
    static int open; /* 1 open, -1 the service refused */
    if (open == 0) {
        open = fast_raised || R_SUCCEEDED(hosversionAtLeast(8, 0, 0) ? clkrstInitialize() : pcvInitialize()) ? 1 : -1;
    }
    if (open < 0) {
        return;
    }
    u32 hz[3] = {0};
    for (int i = 0; i < 3; ++i) {
        clock_rate(i, &hz[i], 0);
    }
    log_present("clocks: now cpu %u gpu %u memory %u MHz", (unsigned)(hz[0] / 1000000u),
                (unsigned)(hz[1] / 1000000u), (unsigned)(hz[2] / 1000000u));
}

/* load_boost (load_boost.h): the decision there, the console's boost here. Both threads ask under the lock. */
static KhdaysLoadBoost boost;
static Mutex boost_lock;
static int boost_ready; /* set once at start, before the threads that ask */

static uint64_t boost_now_ms(void)
{
    return armTicksToNs(armGetSystemTick()) / 1000000u;
}

static void boost_apply(int action)
{
    const Result rc =
        appletSetCpuBoostMode(action == KHDAYS_LOAD_BOOST_ON ? ApmCpuBoostMode_FastLoad : ApmCpuBoostMode_Normal);
    if (R_FAILED(rc)) {
        log_present("load_boost: appletSetCpuBoostMode failed (0x%x); load_boost off from now on", (unsigned)rc);
        boost.enabled = 0;
        if (action == KHDAYS_LOAD_BOOST_ON) {
            boost.boosted = 0;
        }
        return;
    }
    if (action == KHDAYS_LOAD_BOOST_ON) {
        if (khdays_load_boost_say_on(&boost)) {
            log_present("load_boost: on (%s)", boost.reason);
        }
        return;
    }
    if (action == KHDAYS_LOAD_BOOST_TIMEOUT) {
        log_present("load_boost: off after %llu ms (%s): boosted too long, normal until this load ends",
                    (unsigned long long)boost.last_ms, boost.reason);
    } else if (khdays_load_boost_say_off(&boost, boost.last_ms)) {
        log_present("load_boost: off after %llu ms (%s)", (unsigned long long)boost.last_ms, boost.reason);
    }
    if (khdays_load_boost_say_summary(&boost)) {
        log_present("load_boost: %u boosts, %llu ms boosted in all", boost.count,
                    (unsigned long long)boost.total_ms);
    }
}

/* events.c: how long the game's thread has run without a wait (0 while it waits) */
double khdays_events_game_busy_ms(void);

static void boost_step(double busy_ms)
{
    const int action = khdays_load_boost_step(&boost, boost_now_ms(), busy_ms);
    if (action != KHDAYS_LOAD_BOOST_KEEP) {
        boost_apply(action);
    }
}

static void load_boost_back(void)
{
    if (!boost_ready) {
        return;
    }
    mutexLock(&boost_lock);
    boost.enabled = 0;
    if (boost.boosted) {
        boost.boosted = 0;
        log_present("load_boost: off at exit");
    }
    appletSetCpuBoostMode(ApmCpuBoostMode_Normal); /* always: never leave the GPU at 76.8 MHz */
    mutexUnlock(&boost_lock);
}

void khdays_switch_sys_load_boost_init(void)
{
    const KhdaysSwitchSettings *s = khdays_switch_settings();
    if (!s->load_boost || s->fast_clocks) {
        return;
    }
    mutexInit(&boost_lock);
    khdays_load_boost_init(&boost, 1);
    boost_ready = 1;
    atexit(load_boost_back);
    log_present("load_boost: armed (a room waited for %u ms, the game's thread %.0f ms without a frame; at most %u ms)",
                KHDAYS_LOAD_BOOST_SCOPE_MS, KHDAYS_LOAD_BOOST_STALL_MS, KHDAYS_LOAD_BOOST_LIMIT_MS);
}

void khdays_switch_sys_load_boost_poll(void)
{
    if (!boost_ready) {
        return;
    }
    mutexLock(&boost_lock);
    boost_step(khdays_events_game_busy_ms());
    mutexUnlock(&boost_lock);
}

int khdays_switch_sys_load_boost_since(uint64_t since_ms)
{
    int slow;
    if (!boost_ready) {
        return 0;
    }
    mutexLock(&boost_lock);
    slow = khdays_load_boost_since(&boost, since_ms);
    mutexUnlock(&boost_lock);
    return slow;
}

/* models.cpp's room_wait (the runtime does not include switch_sys.h): a blocking load on the game's thread */
void khdays_switch_load_boost_enter(const char *reason)
{
    if (!boost_ready) {
        return;
    }
    mutexLock(&boost_lock);
    khdays_load_boost_enter(&boost, boost_now_ms(), reason);
    mutexUnlock(&boost_lock);
}

void khdays_switch_load_boost_poll(void)
{
    khdays_switch_sys_load_boost_poll();
}

void khdays_switch_load_boost_leave(void)
{
    if (!boost_ready) {
        return;
    }
    mutexLock(&boost_lock);
    khdays_load_boost_leave(&boost);
    boost_step(khdays_events_game_busy_ms()); /* back to normal now, not at the window's next loop */
    mutexUnlock(&boost_lock);
}

int khdays_switch_sys_pad_init(void)
{
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    /* The touch screen's shared memory is not active until this is asked for, and the npad
     * path (padUpdate and its padGetButtons) never asks: only hidScanInput does, which this
     * port does not use. Without it every hidGetTouchScreenStates read returns nothing --
     * the taps were dead here, below every layer the last session hunted through. */
    hidInitializeTouchScreen();
    padUpdate(&pad);
    return 1;
}

void khdays_switch_sys_pad_update(void)
{
    padUpdate(&pad);
}

uint64_t khdays_switch_sys_pad_buttons(void)
{
    const u64 down = padGetButtons(&pad);
    uint64_t keys = 0;
    if (down & HidNpadButton_A) {
        keys |= KHDAYS_SWITCH_BTN_A;
    }
    if (down & HidNpadButton_B) {
        keys |= KHDAYS_SWITCH_BTN_B;
    }
    if (down & HidNpadButton_X) {
        keys |= KHDAYS_SWITCH_BTN_X;
    }
    if (down & HidNpadButton_Y) {
        keys |= KHDAYS_SWITCH_BTN_Y;
    }
    if (down & HidNpadButton_Plus) {
        keys |= KHDAYS_SWITCH_BTN_PLUS;
    }
    if (down & HidNpadButton_Minus) {
        keys |= KHDAYS_SWITCH_BTN_MINUS;
    }
    if (down & HidNpadButton_L) {
        keys |= KHDAYS_SWITCH_BTN_L;
    }
    if (down & HidNpadButton_R) {
        keys |= KHDAYS_SWITCH_BTN_R;
    }
    /* the D-pad and the left stick apart (HidNpadButton_AnyUp would count the right stick, the camera's) */
    static const struct {
        u64 hid;
        uint64_t key;
    } more[] = {
        {HidNpadButton_Up, KHDAYS_SWITCH_BTN_UP},
        {HidNpadButton_Down, KHDAYS_SWITCH_BTN_DOWN},
        {HidNpadButton_Left, KHDAYS_SWITCH_BTN_LEFT},
        {HidNpadButton_Right, KHDAYS_SWITCH_BTN_RIGHT},
        {HidNpadButton_ZL, KHDAYS_SWITCH_BTN_ZL},
        {HidNpadButton_ZR, KHDAYS_SWITCH_BTN_ZR},
        {HidNpadButton_StickR, KHDAYS_SWITCH_BTN_STICK_R},
        {HidNpadButton_StickLUp, KHDAYS_SWITCH_BTN_LSTICK_UP},
        {HidNpadButton_StickLDown, KHDAYS_SWITCH_BTN_LSTICK_DOWN},
        {HidNpadButton_StickLLeft, KHDAYS_SWITCH_BTN_LSTICK_LEFT},
        {HidNpadButton_StickLRight, KHDAYS_SWITCH_BTN_LSTICK_RIGHT},
    };
    for (size_t i = 0; i < sizeof(more) / sizeof(more[0]); ++i) {
        if (down & more[i].hid) {
            keys |= more[i].key;
        }
    }
    return keys;
}

void khdays_switch_sys_pad_stick(int which, int32_t *x, int32_t *y)
{
    const HidAnalogStickState stick = padGetStickPos(&pad, (unsigned)which);
    *x = stick.x;
    *y = stick.y;
}

int khdays_switch_sys_touch(int32_t *x, int32_t *y)
{
    HidTouchScreenState screen;
    if (hidGetTouchScreenStates(&screen, 1) == 0 || screen.count <= 0) {
        return 0;
    }
    *x = (int32_t)screen.touches[0].x;
    *y = (int32_t)screen.touches[0].y;
    return 1;
}

int khdays_switch_sys_audout_open(void)
{
    static char names[4 * 0x40];
    u32 count = 0;
    if (R_FAILED(audoutInitialize())) {
        return 0;
    }
    /* audoutInitialize has already opened the device: with an empty name the service takes its
     * default, and libnx binds the buffer-released event to THAT session. A second
     * audoutOpenAudioOut -- as this once did, trying each listed name -- would replace the
     * session the appends go to while the event stayed bound to the first, whose queue is
     * never touched; the one device this console lists is 'DeviceOut' either way, so the names
     * are only counted, to say what the service offered. What the default open negotiated
     * goes with them: the rate, the channels and the format the service actually chose. */
    (void)audoutListAudioOuts(names, 4, &count);
    audoutSetAudioOutVolume(1.0f); /* [6.0.0+]; the service's own default is not assumed */
    {
        float volume = -1.0f;
        audoutGetAudioOutVolume(&volume);
        log_present("audout: %u listed, the default opened at %u Hz, %u channels, format %d, "
                    "volume %.2f",
                    count, audoutGetSampleRate(), audoutGetChannelCount(),
                    (int)audoutGetPcmFormat(), volume);
    }
    return 1;
}

/* The service is started only after the queue holds its lead (the official order, and the one
 * every working audout user keeps): khdays_switch_sys_audout_start from the sound thread. */
int khdays_switch_sys_audout_start(void)
{
    return R_SUCCEEDED(audoutStartAudioOut());
}

/* The service knows each buffer by the address of its AudioOutBuffer (the u64 BufferClientPtr
 * libnx passes along), so one struct per buffer in flight, alive until the buffer is released --
 * a struct made on the stack would die at return and give every buffer the same id. The sound
 * thread keeps no more than eight in flight, so eight describe them all. */
static AudioOutBuffer describe[8];
static unsigned describe_next;
static unsigned append_fails;

int khdays_switch_sys_audout_append(const void *samples, size_t bytes)
{
    AudioOutBuffer *const buffer = &describe[describe_next % 8];
    buffer->next = NULL;
    buffer->buffer = (void *)samples;
    /* The audout.h contract: buffer_size names the whole buffer, aligned to 0x1000 -- the pages
     * the sound thread fills are exactly that, and the service accepted the raw 960-byte span
     * while every console played silence, so the span it plays is taken as the aligned one.
     * data_size is what the pass actually made; the page's tail is zeroed with it. */
    buffer->buffer_size = (bytes + 0xfffull) & ~0xfffull;
    buffer->data_size = bytes;
    buffer->data_offset = 0;
    if (R_FAILED(audoutAppendAudioOutBuffer(buffer))) {
        ++append_fails;
        return 0;
    }
    ++describe_next;
    return 1;
}

/* How many buffers the service gave back (0 when none did in the time); the caller frees as
 * many, so a wait that returns several is not left half-counted. */
int khdays_switch_sys_audout_wait(int timeout_ms)
{
    AudioOutBuffer *released = NULL;
    u32 released_count = 0;
    if (R_FAILED(audoutWaitPlayFinish(&released, &released_count,
                                       (u64)timeout_ms * 1000000ull))) {
        return 0;
    }
    return released_count > 8 ? 8 : (int)released_count;
}

/* The health line's own look at the service (the sound thread's line, every few seconds): how
 * far playback has advanced at the service itself -- a count that stands still while the mix
 * has a peak names the session, not the route -- how many buffers it holds, and how many
 * appends it refused. */
void khdays_switch_sys_audout_health(unsigned long long *played, unsigned *in_flight,
                                     unsigned *fails)
{
    u64 count = 0;
    u32 queued = 0;
    if (played != NULL) {
        *played = R_SUCCEEDED(audoutGetAudioOutPlayedSampleCount(&count)) ? count : 0;
    }
    if (in_flight != NULL) {
        *in_flight = R_SUCCEEDED(audoutGetAudioOutBufferCount(&queued)) ? queued : 0;
    }
    if (fails != NULL) {
        *fails = append_fails;
    }
}

/* The pinned threads, for khdays_switch_sys_cores_report: a name pinned again (a model's import) takes its old row. */
#define PINNED_MAX 24
static struct {
    const char *who;
    Handle thread;
    int core;
    u64 ticks; /* at the last report */
} pinned[PINNED_MAX];
static int pinned_count;
static Mutex pinned_lock;

static u64 thread_ticks(Handle thread, int *ok, Result *rc_out)
{
    u64 ticks = 0;
    Result rc = svcGetInfo(&ticks, InfoType_ThreadTickCount, thread, TickCountInfo_Total);
    if (R_FAILED(rc)) {
        rc = svcGetInfo(&ticks, InfoType_ThreadTickCountDeprecated, thread, TickCountInfo_Total);
    }
    *ok = R_SUCCEEDED(rc);
    if (rc_out != NULL) {
        *rc_out = rc;
    }
    return ticks;
}

void khdays_switch_sys_threads_look(char *text, int size)
{
    static u64 noted[PINNED_MAX];
    int at = 0;
    if (text != NULL && size > 0) {
        text[0] = '\0';
    }
    mutexLock(&pinned_lock);
    for (int i = 0; i < pinned_count; ++i) {
        int ok = 0;
        const u64 ticks = thread_ticks(pinned[i].thread, &ok, NULL);
        if (text == NULL) {
            noted[i] = ok ? ticks : ~0ull;
        } else if (ok && ticks > noted[i] && ticks - noted[i] >= 2u * 19200u && at < size - 1) {
            at += snprintf(text + at, (size_t)(size - at), "%s%s (core %d) %.1f", at != 0 ? ", " : "", pinned[i].who,
                           pinned[i].core, (double)(ticks - noted[i]) / 19200.0);
        }
    }
    mutexUnlock(&pinned_lock);
}

double khdays_switch_sys_thread_ms(void)
{
    int ok = 0;
    const u64 ticks = thread_ticks(CUR_THREAD_HANDLE, &ok, NULL);
    return ok ? (double)ticks / 19200.0 : -1.0;
}

/* cpu_census (CPU2, docs/ai-tasks/cpu-census.md): every thread we create or know, with the OS thread
 * CPU clock's ticks (thread_ticks above: svcGetInfo InfoType_ThreadTickCount; CLOCK_THREAD_CPUTIME_ID
 * is a POSIX host clock and does not exist on the Switch). Rows come from khdays_switch_sys_pin (the
 * pinned threads) and khdays_switch_sys_thread_watch (threads we do not pin); a name registered again
 * (a model's import) takes its old row. Unlike the cpu: line above, EVERY row prints every sample --
 * a row whose clock read fails prints the kernel's rc instead of vanishing, so the next hardware run
 * settles what the kernel gives us (the cpu: line silently drops the main and window thread rows). */
#define CENSUS_MAX 32
static struct {
    const char *who;
    Handle thread;
    int core;  /* pinned core, or the core observed at watch; -1 unknown */
    u64 ticks; /* thread CPU ticks at the row's last census (or registration) */
} census[CENSUS_MAX];
static int census_count;
static Mutex census_lock;

static void remember_census(const char *who, Handle thread, int core)
{
    int i = 0, ok = 0;
    mutexLock(&census_lock);
    while (i < census_count && strcmp(census[i].who, who) != 0) {
        ++i;
    }
    if (i == census_count && census_count < CENSUS_MAX) {
        ++census_count;
    }
    if (i < census_count) {
        census[i].who = who;
        census[i].thread = thread;
        census[i].core = core;
        census[i].ticks = thread_ticks(thread, &ok, NULL); /* the row's baseline */
    }
    mutexUnlock(&census_lock);
}

void khdays_switch_sys_thread_watch(const char *who)
{
    if (!khdays_switch_settings()->cpu_census) {
        return; /* off: byte-for-byte today -- nothing registered, nothing read */
    }
    remember_census(who, threadGetCurHandle(), (int)svcGetCurrentProcessorNumber());
}

void khdays_switch_sys_census(unsigned frames)
{
    static unsigned last_frames;
    char line[1400];
    double core_ms[4] = {0.0, 0.0, 0.0, 0.0};
    double best = -1.0;
    const char *best_who = NULL;
    int at = 0;
    if (!khdays_switch_settings()->cpu_census) {
        return;
    }
    if (last_frames == 0 || frames < last_frames) {
        last_frames = frames; /* the first pass only sets the baselines */
        mutexLock(&census_lock);
        for (int i = 0; i < census_count; ++i) {
            int ok = 0;
            census[i].ticks = thread_ticks(census[i].thread, &ok, NULL);
        }
        mutexUnlock(&census_lock);
        return;
    }
    if (frames - last_frames < 300u) {
        return; /* every 300 frames (10 s at 30 fps), beside the cpu: line above */
    }
    const double per_frame = (double)(frames - last_frames);
    mutexLock(&census_lock);
    for (int i = 0; i < census_count && at < (int)sizeof(line) - 120; ++i) {
        int ok = 0;
        Result rc = 0;
        const u64 ticks = thread_ticks(census[i].thread, &ok, &rc);
        char one[160];
        int n;
        if (!ok) {
            n = snprintf(one, sizeof(one), "%s%s core %d: no thread clock (svc rc 0x%x)", at ? "; " : "",
                         census[i].who, census[i].core, (unsigned)rc);
        } else if (ticks < census[i].ticks) {
            census[i].ticks = ticks; /* the thread is gone (a model's import done): re-baseline */
            n = snprintf(one, sizeof(one), "%s%s core %d: gone since the last census", at ? "; " : "",
                         census[i].who, census[i].core);
        } else {
            const double ms_per_frame =
                khdays_cpu_census_ms_per_frame(census[i].ticks, ticks, frames - last_frames);
            const double share = khdays_cpu_census_share(ms_per_frame);
            census[i].ticks = ticks;
            core_ms[census[i].core & 3] += ms_per_frame;
            if (ms_per_frame > best) {
                best = ms_per_frame;
                best_who = census[i].who;
            }
            n = snprintf(one, sizeof(one), "%s%s core %d busy %.2f ms/frame (%.1f%% of 33.3)", at ? "; " : "",
                         census[i].who, census[i].core, ms_per_frame, share);
        }
        if (n > 0) {
            at += snprintf(line + at, sizeof(line) - (size_t)at, "%s", one);
        }
    }
    mutexUnlock(&census_lock);
    last_frames = frames;
    log_present("cpu census: %s", at ? line : "no threads registered");
    log_present("cpu census: cores 0/1/2 busy %.2f/%.2f/%.2f ms per frame of 33.3; critical path: %s at %.2f ms/frame",
                core_ms[0], core_ms[1], core_ms[2], best_who != NULL ? best_who : "none", best < 0.0 ? 0.0 : best);
}

static void remember_pinned(const char *who, int core)
{
    int i = 0, ok = 0;
    const Handle thread = threadGetCurHandle();
    mutexLock(&pinned_lock);
    while (i < pinned_count && strcmp(pinned[i].who, who) != 0) {
        ++i;
    }
    if (i == pinned_count && pinned_count < PINNED_MAX) {
        ++pinned_count;
    }
    if (i < pinned_count) {
        pinned[i].who = who;
        pinned[i].thread = thread;
        pinned[i].core = core;
        pinned[i].ticks = thread_ticks(thread, &ok, NULL);
    }
    mutexUnlock(&pinned_lock);
    if (khdays_switch_settings()->cpu_census) {
        remember_census(who, thread, core); /* cpu_census: every pinned thread is in the census too */
    }
}

void khdays_switch_sys_cores_report(void)
{
    static u64 last;
    const u64 now = armGetSystemTick();
    char line[1024];
    double busy[4] = {0.0, 0.0, 0.0, 0.0};
    int at = 0;
    if (last == 0) {
        last = now;
        return;
    }
    if (now - last < 5u * 19200000u) {
        return;
    }
    const double span = (double)(now - last);
    last = now;
    mutexLock(&pinned_lock);
    for (int i = 0; i < pinned_count && at < (int)sizeof(line) - 80; ++i) {
        int ok = 0;
        const u64 ticks = thread_ticks(pinned[i].thread, &ok, NULL);
        if (!ok || ticks < pinned[i].ticks) {
            continue; /* gone (a model's import done) */
        }
        const double share = (double)(ticks - pinned[i].ticks) / span * 100.0;
        pinned[i].ticks = ticks;
        if (share < 0.5) {
            continue;
        }
        busy[pinned[i].core & 3] += share;
        at += snprintf(line + at, sizeof(line) - (size_t)at, "%s%s (core %d) %.0f%%", at ? ", " : "",
                       pinned[i].who, pinned[i].core, share);
    }
    mutexUnlock(&pinned_lock);
    log_present("cpu: busy over 5 s: core 0 %.0f%%, core 1 %.0f%%, core 2 %.0f%%, core 3 %.0f%% (pinned threads only); %s",
                busy[0], busy[1], busy[2], busy[3], at ? line : "none above 0.5%");
}

/* Core 3 when the process has it (the 4-core NSP's main.npdm; hbmenu's NRO gets cores 0-2), else `fallback`:
 * for latency-tolerant background work (loading, the log, decoding ahead) -- never the sound, which the
 * system's own services share core 3 with. */
int khdays_switch_sys_pin_spare(int fallback, const char *who)
{
    static int have3 = -1;
    if (have3 < 0) {
        u64 mask = 0;
        have3 = R_SUCCEEDED(svcGetInfo(&mask, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0)) && (mask & (1ull << 3)) != 0;
    }
    return khdays_switch_sys_pin(have3 ? 3 : fallback, who);
}

/* Core 3, or core 2 whenever that one is idle and 3 is not (core_share, settings.ini): the kernel moves a thread that
 * waits for its core to an idle one its mask names. For work in bursts nobody waits on for a frame: the HUD's drawings
 * and the models' imports stood 0.3-1.5 s behind the cloth on core 3 with core 2 at 1% (29 Dec, the castle's hub). As
 * khdays_switch_sys_pin_spare without core 3 or with the setting off. The cores' line counts it under core 3. */
int khdays_switch_sys_pin_shared(int fallback, const char *who)
{
    const int core = khdays_switch_sys_pin_spare(fallback, who);
    if (core == 3 && khdays_switch_settings()->core_share) {
        const Result rc = svcSetThreadCoreMask(CUR_THREAD_HANDLE, 3, (1u << 2) | (1u << 3));
        if (R_FAILED(rc)) { /* stays on core 3 */
            log_present("cores: %s on cores 2 and 3: 0x%x", who, rc);
        }
    }
    return core;
}

int khdays_switch_sys_pin(int core, const char *who)
{
    const int before = (int)svcGetCurrentProcessorNumber();
    const Result rc = svcSetThreadCoreMask(CUR_THREAD_HANDLE, core, 1u << core);
    int after;
    svcSleepThread(YieldType_WithCoreMigration);
    after = (int)svcGetCurrentProcessorNumber();
    log_present("cores: %s on core %d, asked %d: 0x%x, now on %d", who, before, core, rc, after);
    if (R_SUCCEEDED(rc)) {
        remember_pinned(who, core);
    }
    {
        /* render_prio: the window thread (present + compose) first, the helpers no better than 0x3B (thread_prio.h);
         * the priority each thread ends with is logged, render_prio or not (the table of who runs ahead of whom) */
        s32 prio = 0;
        if (R_SUCCEEDED(svcGetThreadPriority(&prio, CUR_THREAD_HANDLE))) {
            if (khdays_switch_settings()->render_prio) {
                const int target = kh_thread_prio_target(who, (int)prio);
                if (target != (int)prio) {
                    const Result prc = svcSetThreadPriority(CUR_THREAD_HANDLE, (u32)target);
                    log_present("priority: %s from 0x%x to 0x%x (render_prio): 0x%x", who, (unsigned)prio,
                                (unsigned)target, prc);
                    return R_SUCCEEDED(rc) ? after : -1;
                }
            }
            log_present("priority: %s at 0x%x", who, (unsigned)prio);
        }
    }
    return R_SUCCEEDED(rc) ? after : -1;
}

int khdays_switch_sys_diagnostics(void)
{
    static int on = -1;
    if (on < 0) {
        FILE *const flag = fopen("sdmc:/switch/khdays/diagnostics", "rb");
        if (flag != NULL) {
            fclose(flag);
            on = 1; /* the flag wins over the file */
            log_present("diagnostics: on (sdmc:/switch/khdays/diagnostics)");
        } else {
            on = khdays_switch_settings()->diagnostics;
            if (on) {
                log_present("diagnostics: on (settings.ini)");
            }
        }
    }
    return on;
}

void khdays_switch_sys_raise(int steps, const char *who)
{
    s32 priority = 0;
    Result rc = svcGetThreadPriority(&priority, CUR_THREAD_HANDLE);
    if (R_SUCCEEDED(rc)) {
        rc = svcSetThreadPriority(CUR_THREAD_HANDLE, (u32)(priority - steps));
    }
    log_present("priority: %s from 0x%x to 0x%x: 0x%x", who, priority, priority - steps, rc);
}

void *khdays_switch_sys_event_create(void)
{
    return khdays_switch_event_create(0);
}

/* HITCH_IO: a save queued (runtime/core/savequeue.c) reaches the card before the console takes the
 * focus (the home menu, a sleep: the process may be closed from there and never run again). libnx
 * calls the hook on the thread of appletMainLoop (the window's) at each focus change. */
void khdays_save_sync(void);
unsigned long long khdays_clock_forgiven_ms(void); /* runtime/core/clock.h */
static AppletHookCookie save_hook;
static u64 suspended_at; /* the tick the focus was lost at, 0 while it is held */
static void save_focus_hook(AppletHookType type, void *param)
{
    (void)param;
    if (type == AppletHookType_OnFocusState && appletGetFocusState() != AppletFocusState_InFocus) {
        if (suspended_at == 0) {
            suspended_at = armGetSystemTick();
            log_present("applet: suspended (focus %d)", (int)appletGetFocusState());
        }
        khdays_save_sync();
    } else if (type == AppletHookType_OnFocusState && suspended_at != 0) {
        /* standby: the counter went on while the process slept; clock.c took the gap out of the DS's time */
        log_present("applet: resumed after %llu ms, the game's clock left out %llu ms so far",
                    (unsigned long long)(armTicksToNs(armGetSystemTick() - suspended_at) / 1000000ull),
                    khdays_clock_forgiven_ms());
        suspended_at = 0;
    }
}

void khdays_switch_sys_save_hooks(void)
{
    appletHook(&save_hook, save_focus_hook, NULL);
}

/* The console's word on whether the game goes on (libnx's appletMainLoop): 0 once it asked the
 * application to leave -- the home menu's close, the power menu's turn-off -- which is the
 * application's to honour; a thread of its own that never comes back to its frame cannot. */
int khdays_switch_sys_running(void)
{
    return appletMainLoop() ? 1 : 0;
}

static Handle game_thread = INVALID_HANDLE;

void khdays_switch_sys_mark_game_thread(void)
{
    game_thread = threadGetCurHandle();
}

int khdays_switch_sys_inspect_game(void (*look)(const unsigned long long *regs, void *user), void *user)
{
    ThreadContext context;
    Result rc = MAKERESULT(Module_Libnx, LibnxError_BadInput);

    static int told; /* the console's refusal, said once a run */

    if (game_thread == INVALID_HANDLE) {
        return 0;
    }
    rc = svcSetThreadActivity(game_thread, ThreadActivity_Paused);
    if (R_FAILED(rc)) {
        if (!told) {
            told = 1;
            log_present("stall: the console would not pause the game's thread, 0x%x", (unsigned)rc);
        }
        return 0;
    }
    /* the pause takes hold once the thread leaves its core: until then the read is refused */
    for (int tries = 0; tries < 20; ++tries) {
        rc = svcGetThreadContext3(&context, game_thread);
        if (R_SUCCEEDED(rc)) {
            break;
        }
        svcSleepThread(1000000);
    }
    if (R_SUCCEEDED(rc)) {
        unsigned long long regs[9];
        regs[0] = context.pc.x;
        regs[1] = context.lr;
        regs[2] = context.fp;
        regs[3] = context.sp;
        for (int i = 0; i < 5; ++i) {
            regs[4 + i] = context.cpu_gprs[19 + i].x;
        }
        look(regs, user); /* reads memory alone: no lock the paused thread could hold */
    } else if (!told) {
        told = 1;
        log_present("stall: the console would not read the paused thread, 0x%x", (unsigned)rc);
    }
    svcSetThreadActivity(game_thread, ThreadActivity_Runnable);
    return R_SUCCEEDED(rc) ? 1 : 0;
}

void khdays_switch_sys_event_set(void *event)
{
    khdays_switch_event_set(event);
}

int khdays_switch_sys_event_wait(void *event, unsigned timeout_ms)
{
    return khdays_switch_wait_one(event, timeout_ms) == WAIT_OBJECT_0;
}

int khdays_switch_sys_list(const char *path, void (*each)(void *ctx, const char *name, int folder, long long size), void *ctx)
{
    char fs_path[FS_MAX_PATH];
    FsFileSystem *device = NULL;
    if (path == NULL || fsdevTranslatePath(path, &device, fs_path) == -1 || device == NULL)
        return 0;
    FsDir dir;
    if (R_FAILED(fsFsOpenDirectory(device, fs_path, FsDirOpenMode_ReadDirs | FsDirOpenMode_ReadFiles, &dir)))
        return 0;
    enum { batch = 32 };
    FsDirectoryEntry *entries = (FsDirectoryEntry *)malloc(batch * sizeof *entries);
    int whole = 0; /* read to its end: a folder cut short is not taken for all there is */
    if (entries != NULL) {
        for (;;) {
            s64 got = 0;
            if (R_FAILED(fsDirRead(&dir, &got, batch, entries)))
                break;
            if (got <= 0) {
                whole = 1;
                break;
            }
            for (s64 i = 0; i < got; ++i) {
                entries[i].name[FS_MAX_PATH - 1] = '\0';
                each(ctx, entries[i].name, entries[i].type == FsDirEntryType_Dir, (long long)entries[i].file_size);
            }
        }
        free(entries);
    }
    fsDirClose(&dir);
    return whole;
}
