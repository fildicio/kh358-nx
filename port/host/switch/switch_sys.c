/* The implementations behind include/switch_sys.h -- this and win32_shim.c are the only files
 * that include <switch.h> (see that header for why). */
#include "include/switch_sys.h"
#include "include/windows.h"
#include "load_boost.h"

/* present_deko3d.cpp: on the Switch stderr reaches no console, this reaches the SD card. */
void log_present(const char *format, ...);
int khdays_present_log_commit(int force); /* 1: put the buffered lines on the card at once */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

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

/* The hitch probe's world (onescreen_deko3d.c's slow fence wait): is the boost on right now (FastLoad
 * puts the GPU at 76.8 MHz -- a picture's own time x6, so a hitch inside a boost needs no other cause) */
int khdays_switch_sys_load_boost_on(void)
{
    int on;
    if (!boost_ready) {
        return 0;
    }
    mutexLock(&boost_lock);
    on = boost.boosted;
    mutexUnlock(&boost_lock);
    return on;
}

/* What the console is doing with the game (libnx's appletGetFocusState, kept by appletMainLoop's pump --
 * khdays_switch_sys_running on the window's thread). The poll logs each change, so the log says when the
 * HOME menu or a sleep took the screen: every `the picture took over 100 ms` so far is its run's last
 * word but one, and this says whether the end came with the hitch or the hitch with the end. */
static int focus_was; /* the last polled state; 0 until the first poll */

static const char *focus_name(int state)
{
    switch (state) {
        case AppletFocusState_InFocus:
            return "the applet in focus";
        case AppletFocusState_OutOfFocus:
            return "a library applet open over the game";
        case AppletFocusState_Background:
            return "the HOME menu open or the console sleeping";
        default:
            return "the applet's focus unknown";
    }
}

const char *khdays_switch_sys_focus(void)
{
    return focus_name(focus_was);
}

void khdays_switch_sys_focus_poll(void)
{
    const int state = (int)appletGetFocusState();
    if (focus_was == 0) {
        focus_was = state; /* the first reading, not a change */
        return;
    }
    if (state != focus_was) {
        log_present("window: the applet's focus went to %s at %.3f s (was %s)", focus_name(state),
                    (double)armTicksToNs(armGetSystemTick()) / 1.0e9, focus_name(focus_was));
        khdays_present_log_commit(1); /* a freeze follows within the second: this line too goes to the card */
        focus_was = state;
    }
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

static u64 thread_ticks(Handle thread, int *ok)
{
    u64 ticks = 0;
    Result rc = svcGetInfo(&ticks, InfoType_ThreadTickCount, thread, TickCountInfo_Total);
    if (R_FAILED(rc)) {
        rc = svcGetInfo(&ticks, InfoType_ThreadTickCountDeprecated, thread, TickCountInfo_Total);
    }
    *ok = R_SUCCEEDED(rc);
    return ticks;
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
        pinned[i].ticks = thread_ticks(thread, &ok);
    }
    mutexUnlock(&pinned_lock);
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
        const u64 ticks = thread_ticks(pinned[i].thread, &ok);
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
    log_present("cpu: busy over 5 s: core 0 %.0f%%, core 1 %.0f%%, core 2 %.0f%% (pinned threads only); %s", busy[0],
                busy[1], busy[2], at ? line : "none above 0.5%");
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

int khdays_switch_sys_list(const char *path, void (*each)(void *ctx, const char *name, int folder), void *ctx)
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
    if (entries != NULL) {
        for (;;) {
            s64 got = 0;
            if (R_FAILED(fsDirRead(&dir, &got, batch, entries)) || got <= 0)
                break;
            for (s64 i = 0; i < got; ++i) {
                entries[i].name[FS_MAX_PATH - 1] = '\0';
                each(ctx, entries[i].name, entries[i].type == FsDirEntryType_Dir);
            }
        }
        free(entries);
    }
    fsDirClose(&dir);
    return 1;
}
