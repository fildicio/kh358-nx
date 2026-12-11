/* Timed hardware events (events.h): VBlank, the alarm timer, the interrupts they raise, and the
 * game's waits, in which time runs forward to the next event. */
#include "events.h"
#include "window.h"
#include "files.h"
#include "clock.h"
#include "io.h"
#include "arm7.h"
#include "../display/display.h"
#include "../input/input.h"
#include "session_log.h"
#include "phases.h"
#include "../../ui/elements.h"
#include "../movies/video.h"
#include "../mods/tiles2d.h"
#include "../net/net_session.h"
#include "../sound/sound_bridge.h"
#include "../sound/room_place.h"
#include "runtime.h"
#include "../../gfx/g3d.h"

#ifdef KHDAYS_SWITCH
#include "../../host/switch/frameskip.h" /* the frame_skip lever's decision (pure C) */
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

static u64 last_update;
static u64 alarm_at; /* the cycle timer 1 would overflow at (khdays_alarm_set_after) */
static int alarm_armed;
static u64 next_vblank = KHDAYS_VBLANK_LINE * KHDAYS_CYCLES_PER_LINE;
static u32 vblank_count;
static u32 presented;
static u32 dma_at_vblank; /* channel mask */

#ifdef KHDAYS_SWITCH
/* The Switch build has no session log on its SD: present_deko3d.cpp's log_present is the one
 * channel there, and the game's thread speaks through it here. The present's own lines say only
 * what the window's thread drew; these say whether the game's thread reached its VBlanks on
 * time at all (a VBlank taken late is merged: its picture is skipped, and the screen goes dark
 * while the game's logic runs on), how many frames it handed the window, and in which scene it
 * is. */
void log_present(const char *format, ...);
static u32 vblanks_shown;   /* the VBlanks whose picture was taken, at their own time */
static u32 switch_first_vblank;
static u64 switch_stall_reported;
/* The frame_skip lever (port/host/switch/frameskip.h): a step whose VBlank comes while the frame
 * before is still being drawn or presented steps anyway and its picture is dropped into the next
 * capture. The settings are profile_switch.c's, the in-flight question window_switch.c's. */
int khdays_switch_frame_skip(void);
int khdays_switch_frame_skip_max(void);
int khdays_host_frame_in_flight(void);
static KhdaysFrameSkip switch_frameskip;
static u32 switch_alarm_irqs; /* timer 1's IRQs the alarm timer asked for: the movies' frame alarm,
                               * whose pace a cutscene's picture and sound both hang on */
#endif

/* The next timed event on the game's side. The sound's alarms are not among them: the sound thread
 * keeps the ARM7's time, and a reply it has for the game wakes the wait. */
static u64 next_event(void)
{
    u64 next = next_vblank;
    if (alarm_armed && alarm_at < next) {
        next = alarm_at;
    }
    return next;
}

void khdays_alarm_set_after(u64 ticks)
{
    alarm_at = khdays_clock_cycles() + ticks * 64;
    alarm_armed = 1;
}

void khdays_alarm_clear(void)
{
    alarm_armed = 0;
}

void khdays_events_reset(void)
{
    alarm_armed = 0;
    dma_at_vblank = 0;
}

void khdays_events_dma_at_vblank(int channel)
{
    dma_at_vblank |= 1u << channel;
}

u32 khdays_events_vblank_count(void)
{
    return vblank_count;
}

u64 khdays_events_vblank_time(void)
{
    return next_vblank;
}

/* --- KHDAYS_TRACE_TIMING (events.h) ---------------------------------------------- */

static int timing = -1;
static u32 timing_alarms, timing_countups, timing_flips, timing_outside, timing_merged;
static u32 timing_flip_hash = 0x811c9dc5u, timing_first_flip, timing_last_flip;
static u32 timing_accesses[KHDAYS_TIMING_KINDS];

/* The instructions already named, by kind (the list grows with the game's). */
typedef struct TimingSite {
    int kind;
    khdays_uptr site; /* the instruction's native address */
} TimingSite;
static TimingSite *timing_sites;
static int timing_nsites, timing_room;

int khdays_timing_on(void)
{
    if (timing < 0) {
        timing = getenv("KHDAYS_TRACE_TIMING") != NULL;
    }
    return timing;
}

void khdays_timing_alarm(void)
{
    ++timing_alarms;
}

void khdays_timing_countup(void)
{
    ++timing_countups;
}

void khdays_timing_flip(int outside)
{
    if (outside) {
        ++timing_outside;
        return;
    }
    if (timing_flips++ == 0) {
        timing_first_flip = vblank_count;
    }
    timing_last_flip = vblank_count;
    for (int i = 0; i < 4; ++i) {
        timing_flip_hash = (timing_flip_hash ^ ((vblank_count >> (8 * i)) & 0xff)) * 0x01000193u;
    }
}

void khdays_timing_access(int kind, khdays_uptr site)
{
    static const char *const what[KHDAYS_TIMING_KINDS] = {"a timer register read", "a timer register written",
                                                          "DISPSTAT read", "VCOUNT read"};
    ++timing_accesses[kind];
    for (int i = 0; i < timing_nsites; ++i) {
        if (timing_sites[i].kind == kind && timing_sites[i].site == site) {
            return;
        }
    }
    if (timing_nsites == timing_room) {
        const int room = timing_room ? timing_room * 2 : 32;
        TimingSite *grown = (TimingSite *)realloc(timing_sites, (size_t)room * sizeof(*grown));
        if (grown == NULL) {
            return;
        }
        timing_sites = grown;
        timing_room = room;
    }
    timing_sites[timing_nsites].kind = kind;
    timing_sites[timing_nsites].site = site;
    ++timing_nsites;
    fprintf(stderr, "timing: %s by %s (%p)\n", what[kind], khdays_diag_function_at((const void *)site),
            (const void *)site);
}

static void timing_report(void)
{
    fprintf(stderr,
            "timing: %u vblanks, %u logic frames, %u alarm interrupts, %u tick count-ups; %u movie flips (hash %08x, "
            "vblanks %u-%u), %u outside the line window; accesses: %u timer reads, %u timer writes, %u DISPSTAT, "
            "%u VCOUNT; %u vblanks merged into the one before (its interrupt not taken yet)\n",
            vblank_count, khdays_g3d_swap_count(), timing_alarms, timing_countups, timing_flips, timing_flip_hash,
            timing_first_flip, timing_last_flip, timing_outside, timing_accesses[KHDAYS_TIMING_TIMER_READ],
            timing_accesses[KHDAYS_TIMING_TIMER_WRITE], timing_accesses[KHDAYS_TIMING_DISPSTAT_READ],
            timing_accesses[KHDAYS_TIMING_VCOUNT_READ], timing_merged);
    fflush(stderr);
}

void khdays_events_update(void)
{
    const u64 now = khdays_clock_cycles();
    if (alarm_armed && now >= alarm_at) {
        alarm_armed = 0;
#ifdef KHDAYS_SWITCH
        ++switch_alarm_irqs;
#endif
        khdays_io_request_irq(1u << 4); /* timer 1: the SDK's alarm handler */
    }
    if (khdays_g3d_fifo_irq()) {
        khdays_io_request_irq(1u << 21); /* GXFIFO: raised for as long as the condition holds */
    }
    while (now >= next_vblank) {
        /* VBlank: the frame the game prepared is shown (only the last when several VBlanks passed at once),
         * then the next frame's input is read. */
        int take = now < next_vblank + KHDAYS_CYCLES_PER_FRAME;
#ifdef KHDAYS_SWITCH
        /* frame_skip: the step goes on whatever the picture costs -- while the frame before is still being
         * drawn or presented this step's picture is dropped (the next capture shows its state too). Off
         * (or ab's off turn) drops only a late VBlank's picture, as ever. */
        take = !khdays_frameskip_step(&switch_frameskip, khdays_switch_frame_skip(), (vblank_count / 300u) & 1u,
                                      khdays_host_frame_in_flight(), !take, khdays_switch_frame_skip_max());
#endif
        if (take) {
            const unsigned long long capture_at = khdays_phase_start();
            khdays_display_vblank(vblank_count);
            khdays_phase_end(KHDAYS_PHASE_CAPTURE, capture_at);
#ifdef KHDAYS_SWITCH
            ++vblanks_shown;
#endif
        }
        khdays_input_frame(vblank_count + 1);
        khdays_room_place_frame(); /* a room's music: where the player is */
        if (IO16(0x004) & 0x0008) { /* DISPSTAT: VBlank IRQ enabled */
            if (IO32(0x214) & 1u) {
                ++timing_merged; /* the last VBlank's interrupt is not taken yet: one handler serves both */
            }
            khdays_io_request_irq(1u << 0);
        }
        for (int channel = 0; channel < 4; ++channel) {
            if (dma_at_vblank & (1u << channel)) {
                khdays_dma_run(channel);
                /* a repeating channel stays armed for the next VBlank */
                if (!(IO32(0x0b8 + 12 * channel) & 0x80000000u)) {
                    dma_at_vblank &= ~(1u << channel);
                }
            }
        }
        khdays_arm7_frame();
        khdays_clock_vblank(next_vblank); /* the screen's lock */
        ++vblank_count;
        next_vblank += KHDAYS_CYCLES_PER_FRAME;
#ifdef KHDAYS_SWITCH
        if (!switch_first_vblank) {
            switch_first_vblank = 1;
            log_present("game: the first VBlank came, scene %u", *(const volatile u32 *)KHDAYS_W(0x0204bdb0));
        }
        if (vblank_count % 300 == 0) {
            /* the game thread's pulse: VBlanks whose picture was taken against all that passed,
             * frames handed the window, VBlanks merged into the one before, the game's scene, and
             * how fast its time runs against the console's */
            log_present("game: vblank %u, shown %u, host %u, merged %u, scene %u, rate %.4f",
                        vblank_count, vblanks_shown, presented, timing_merged,
                        *(const volatile u32 *)KHDAYS_W(0x0204bdb0), khdays_clock_rate());
            if (khdays_switch_frame_skip() != 0) {
                /* the frame_skip lever's own count: the steps, whose pictures were taken and whose
                 * were dropped (the lever's and the late merges'), and the longest drop run */
                log_present("frameskip: %u steps, %u shown, %u skipped, longest run %u",
                            switch_frameskip.steps, switch_frameskip.shown, switch_frameskip.skipped,
                            switch_frameskip.longest);
            }
        }
#endif
        if (vblank_count % 600 == 0 && khdays_timing_on()) {
            timing_report();
        }
    }
    khdays_sound_bridge_event(now);
    last_update = now;
}

static int irq_line(void)
{
    return IO32(0x208) != 0 && (IO32(0x210) & IO32(0x214)) != 0;
}

/* An unmask point (interrupts enabled again): takes what is pending, as the
 * CPU would the moment the mask lifts. */
void khdays_irq_poll(void)
{
    khdays_events_update();
    while (khdays_irq_deliver()) {
    }
}

/* KHDAYS_PROFILE: once a second, how long the game ran between its waits and how long it waited (a
 * game that never waits starves its lower-priority threads), and its longest run without a wait. */
static int profile = -1;
static u64 wait_end, busy, waited, waits, report_at, longest;

static void profile_wait(u64 enter)
{
    if (profile < 0) {
        profile = getenv("KHDAYS_PROFILE") != NULL;
    }
    if (!profile) {
        return;
    }
    if (wait_end != 0) {
        busy += enter - wait_end;
        if (enter - wait_end > longest) {
            longest = enter - wait_end;
        }
    }
    ++waits;
    if (enter >= report_at) {
#ifdef KHDAYS_SWITCH
        log_present("wait: %llu waits, %.1f ms running, %.1f ms waiting in the last second, longest %.1f ms",
#else
        fprintf(stderr, "wait: %llu waits, %.1f ms running, %.1f ms waiting in the last second, longest %.1f ms\n",
#endif
                waits, busy * 1000.0 / KHDAYS_CLOCK_HZ, waited * 1000.0 / KHDAYS_CLOCK_HZ,
                longest * 1000.0 / KHDAYS_CLOCK_HZ);
        busy = waited = waits = longest = 0;
        khdays_files_second();  /* the file reads of that second */
        khdays_video_second();  /* the movie frames of that second */
        khdays_phases_second(); /* the frame's phases in that second */
#ifdef KHDAYS_SWITCH
        {
            char parts[200];
            khdays_ui_collect_report(parts, (int)sizeof(parts));
            if (parts[0] != '\0') {
                log_present("collect: %s", parts); /* cap collect's time by part */
            }
        }
        {
            unsigned pages, windows;
            khdays_tiles2d_second(&pages, &windows);
            if (pages + windows != 0)
                log_present("hd2d: %u pages mapped whole, %u windows alone", pages, windows);
        }
#endif
        report_at = enter + KHDAYS_CLOCK_HZ;
    }
}

int khdays_events_in_vblank_period(void)
{
    const u64 began = next_vblank - KHDAYS_CYCLES_PER_FRAME;
    return khdays_events_in_vblank() || khdays_clock_cycles() - began < KHDAYS_VBLANK_CYCLES;
}

void khdays_wait_point(void)
{
    khdays_runtime_wait();
}

/* In a multiplayer session, how evenly the frames come: the time between two frames handed to the
 * picture, counted in five spans and logged every 5 s. */
static void frame_pace(void)
{
    static u64 last, reported;
    static unsigned int spans[5];
    static u32 pictures3d;
    const u64 now = khdays_clock_cycles();
    if (last != 0) {
        const double ms = (double)(now - last) * 1000.0 / KHDAYS_CLOCK_HZ;
        ++spans[ms < 18.0 ? 0 : ms < 25.0 ? 1 : ms < 34.0 ? 2 : ms < 50.0 ? 3 : 4];
    }
    last = now;
    if (reported == 0) {
        reported = now;
        pictures3d = khdays_display_3d_serial();
    }
    if (now - reported >= 5ull * KHDAYS_CLOCK_HZ) {
        if (khdays_log_on() && khdays_net_in_session()) {
            /* the game's frame-rate mode (gObjSystem, main.c's frame loop): 1 means a
             * step every two VBlanks, other values no pace of its own */
            khdays_log("frames: %u under 18 ms, %u 18-25 ms, %u 25-34 ms, %u 34-50 ms, %u over 50 ms; %u new 3D "
                       "pictures; frame mode %u",
                       spans[0], spans[1], spans[2], spans[3], spans[4], khdays_display_3d_serial() - pictures3d,
                       (unsigned)*(const volatile u8 *)KHDAYS_W(0x0204c058));
        }
        memset(spans, 0, sizeof(spans));
        pictures3d = khdays_display_3d_serial();
        reported = now;
    }
}

/* The CPU halted until an interrupt (OS_Halt, SWI Halt, the RTC busy-wait): runs time forward to the
 * next event, presents finished frames, and returns once the interrupt line is up -- or, with `stop`,
 * once it says so (another thread woke the wait: khdays_clock_wake). */
static void wait_for_interrupt(int (*stop)(void));

void khdays_runtime_wait(void)
{
    wait_for_interrupt(NULL);
}

void khdays_runtime_wait_or(int (*stop)(void))
{
    wait_for_interrupt(stop);
}

#ifdef KHDAYS_SWITCH
static u64 game_busy_since; /* the cycles the game's thread last left a wait at; 0 while it waits */
#endif

static void wait_for_interrupt(int (*stop)(void))
{
    static u64 log_wait_end;
    const u64 enter = khdays_clock_cycles();
#ifdef KHDAYS_SWITCH
    __atomic_store_n(&game_busy_since, 0ull, __ATOMIC_RELEASE);
#endif
    profile_wait(enter);
    if (log_wait_end != 0 && enter - log_wait_end > KHDAYS_CLOCK_HZ / 20 && khdays_log_on()) {
        /* the session log: over 50 ms without a wait (so without a frame), and in which scene */
        /* the memory free then: a PC short of it pages, and the game's thread waits on the disk */
        MEMORYSTATUSEX memory;
        memory.dwLength = sizeof(memory);
        if (!GlobalMemoryStatusEx(&memory)) {
            memory.ullAvailPhys = 0;
        }
        khdays_files_log_reads();
        khdays_log("stall: %.0f ms without a wait, scene %u, %llu MB of memory free",
                   (enter - log_wait_end) * 1000.0 / KHDAYS_CLOCK_HZ, *(const volatile u32 *)KHDAYS_W(0x0204bdb0),
                   (unsigned long long)(memory.ullAvailPhys >> 20));
    }
#ifdef KHDAYS_SWITCH
    /* The same stall said on the SD whether or not a session log is wanted: the game's thread
     * busy this long without a wait is a frame its VBlanks were not taken in, and every one it
     * takes late is a picture the screen never shows. Rate-limited to one line in three
     * seconds: a game that only waits after long work would say it once per wait. */
    if (log_wait_end != 0 && enter - log_wait_end > KHDAYS_CLOCK_HZ / 20 &&
        enter - switch_stall_reported > 3ull * KHDAYS_CLOCK_HZ) {
        switch_stall_reported = enter;
        log_present("game: %.0f ms without a wait, scene %u", (enter - log_wait_end) * 1000.0 / KHDAYS_CLOCK_HZ,
                    *(const volatile u32 *)KHDAYS_W(0x0204bdb0));
    }
#endif
    for (;;) {
        khdays_events_update();
        if (presented != vblank_count) {
            presented = vblank_count;
            khdays_host_frame();
            frame_pace();
        }
        if (irq_line()) {
            if (profile) {
                wait_end = khdays_clock_cycles();
                waited += wait_end - enter;
            }
            log_wait_end = khdays_clock_cycles();
#ifdef KHDAYS_SWITCH
            __atomic_store_n(&game_busy_since, log_wait_end, __ATOMIC_RELEASE);
#endif
            khdays_irq_deliver();
            return;
        }
        if (stop != NULL && stop()) {
            return;
        }
        khdays_clock_sleep_until_or_woken(next_event());
    }
}

#ifdef KHDAYS_SWITCH
/* The window thread's heartbeat (window_switch.c's beat lines), between the game's waits: what the
 * game's thread has been doing. The scene it is in; the alarm timer's IRQs, which pace a movie's
 * frames and its sound (a cutscene black and silent with these standing still is the alarm never
 * firing, not a slow one); the movie frames its decoder took and its blit drew, all told; and the
 * card's reads the port answered, all told -- a load that hangs has them standing still, a slow
 * one keeps them moving. The counts are plain words: the game's thread writes them, this reads
 * them between two of its instructions, as it does the scene itself. */
void khdays_beat_line(char *line, int size)
{
    void khdays_video_counters(unsigned *decoded, unsigned *blitted); /* movies/video.h */
    unsigned long long khdays_rom_reads(unsigned long long *bytes);   /* core/rom.h */
    unsigned decoded = 0, blitted = 0;
    unsigned long long bytes = 0;
    const unsigned long long reads = khdays_rom_reads(&bytes);
    if (khdays_window == NULL) {
        snprintf(line, (size_t)size, "the game's memory is not up");
        return;
    }
    khdays_video_counters(&decoded, &blitted);
    {
        /* the touch panel's asks since the start: none says the game never samples the stylus,
         * asks with no `touched' says the taps die before the game's thread, a `movie' count
         * says the HD video's gate holds them (input/input.c) */
        extern unsigned khdays_input_touch_asks, khdays_input_touch_movie, khdays_input_touch_host,
            khdays_input_touch_touched; /* input/input.c */
        snprintf(line, (size_t)size, "scene %u, alarms %u, video %u+%u, rom %llu reads %.1f MB, "
                 "touch asks %u (movie %u, host %u, touched %u)",
                 *(const volatile u32 *)KHDAYS_W(0x0204bdb0), switch_alarm_irqs, decoded, blitted, reads,
                 (double)bytes / (1024.0 * 1024.0), khdays_input_touch_asks, khdays_input_touch_movie,
                 khdays_input_touch_host, khdays_input_touch_touched);
    }
}

/* The heartbeat's second line, for a load that stops mid-way: the scene the controller means to
 * load next (its pending id, +0xc while the current one, +8, still reads the old); the last
 * overlay FS_StartOverlay began and how many began before it; the last engine load origin named
 * (its serial beside it -- a name that stands still is the load that hung); and the SDK's own
 * thread list, each thread's id, state (0 waiting, 1 ready) and the entry its image was made with
 * (pc: where a thread was made, never where it sleeps, for OS_SaveContext keeps no pc), beside
 * its last park -- the offsets from OS_LoadContext (khdays_thread_park_anchor) of the SDK wait
 * function it sleeps in and the code that called it, both read in the built ELF's symbols. */
void khdays_beat_threads(char *line, int size)
{
    extern unsigned khdays_beat_overlay_id, khdays_beat_overlay_loads; /* overlays.c */
    extern char khdays_beat_last_file[128];                          /* origin.c */
    extern unsigned khdays_beat_last_file_serial;
    int khdays_thread_park_offsets(unsigned int context, long *wait, long *caller); /* threads.h */
    int at = 0;
    if (khdays_window == NULL) {
        snprintf(line, (size_t)size, "the game's memory is not up");
        return;
    }
    at += snprintf(line + at, (size_t)(size - at), "pending %u, overlay %u (#%u), file %u %.100s",
                   *(const volatile u32 *)KHDAYS_W(0x0204bdb4), khdays_beat_overlay_id,
                   khdays_beat_overlay_loads, khdays_beat_last_file_serial, khdays_beat_last_file);
    {
        const u32 list = *(const volatile u32 *)KHDAYS_W(0x02044338); /* OSi_ThreadInfo.list */
        u32 t = list;
        for (int n = 0; t != 0 && n < 8 && size - at > 64; ++n) {
            const volatile u32 *image = (const volatile u32 *)KHDAYS_W(t); /* OSThread's OSContext */
            long wait = 0, caller = 0;
            if (khdays_thread_park_offsets(t, &wait, &caller)) {
                at += snprintf(line + at, (size_t)(size - at), " | t%u s%u pc %08x park %+ld,%+ld",
                               image[0x6c / 4], image[0x64 / 4], image[0x40 / 4] - 4u, wait, caller);
            } else {
                at += snprintf(line + at, (size_t)(size - at), " | t%u s%u pc %08x park -",
                               image[0x6c / 4], image[0x64 / 4], image[0x40 / 4] - 4u);
            }
            t = *(const volatile u32 *)KHDAYS_W(t + 0x68);
        }
    }
    line[size - 1] = '\0';
}

/* The stall sampler (events.h), the window's thread's each loop. The game's thread has stalled
 * when the count of its pad samples (Pad_Sample's, input.c) stands still for half a second while
 * its VBlanks go on: it is in a loop that never comes back to its frame (24 Nov: the new game's
 * difficulty, its A taken and no frame after). It is then asked for the chain of calls it is in
 * (io.h), which it answers at its next access to the registers -- the accesses that keep its
 * VBlanks going -- and each answer is printed as it comes: raw addresses beside the anchor's,
 * since the console's slide comes off them on the Mac (scripts/decode-stall.py). A long load is a
 * stall too, and says where its time goes: three samples at most each time, nine a run, one and a
 * half seconds apart. */
int khdays_events_stall(double now)
{
    static double checked_at, sampled_at;
    static u32 checked_frames, checked_vblanks;
    static unsigned samples, episode; /* a run's samples, this stall's */
    const u32 have = __atomic_load_n(&khdays_stall_have, __ATOMIC_ACQUIRE);

    if (have != 0u) {
        log_present("stall: sample %u, %u frames, the game's frame %u, vblank %u, anchor %llx", samples, have,
                    khdays_input_game_frames(), vblank_count, (unsigned long long)khdays_stall_anchor);
        for (u32 i = 0; i < have && i < KHDAYS_STALL_FRAMES; ++i) {
            log_present("stall[%u] %llx %llx %llx %llx %llx %llx", (unsigned)i,
                        (unsigned long long)khdays_stall[i][0], (unsigned long long)khdays_stall[i][1],
                        (unsigned long long)khdays_stall[i][2], (unsigned long long)khdays_stall[i][3],
                        (unsigned long long)khdays_stall[i][4], (unsigned long long)khdays_stall[i][5]);
        }
        __atomic_store_n(&khdays_stall_have, 0u, __ATOMIC_RELEASE);
        sampled_at = now;
        return 1;
    }
    if (checked_at == 0.0) {
        checked_at = now;
        checked_frames = khdays_input_game_frames();
        checked_vblanks = vblank_count;
        return 0;
    }
    if (now - checked_at < 0.5) {
        return 0;
    }
    {
        const u32 frames = khdays_input_game_frames();

        if (frames != checked_frames) {
            episode = 0; /* back in its frame loop: the next stall asks anew */
        } else if (frames != 0u && samples < 9u && episode < 3u && now - sampled_at >= 1.5 &&
                   __atomic_load_n(&khdays_stall_want, __ATOMIC_RELAXED) == 0u) {
            /* paused and read from here first: that reaches a stall whose VBlanks stopped too (a
             * lock, a loop that never touches the registers -- 24 Nov: the field's start). The
             * game's own answer only when the console would not pause it, and then only while its
             * VBlanks go on, the register accesses that answer come with */
            ++episode;
            ++samples;
            if (khdays_stall_take_paused()) {
                log_present("stall: the game's thread paused where it stands ([0] its pc, [1] its link register)");
            } else if (vblank_count - checked_vblanks >= 24u) {
                __atomic_store_n(&khdays_stall_want, 1u, __ATOMIC_RELEASE);
            }
        }
        checked_at = now;
        checked_frames = frames;
        checked_vblanks = vblank_count;
    }
    return 0;
}

/* load_boost (switch_sys.c, the window's thread): how long the game's thread has run without a wait, 0 while it
 * waits. The game's time: it stands while held (room_wait, the settings, a movie), so a hold never counts. */
double khdays_events_game_busy_ms(void)
{
    const u64 since = __atomic_load_n(&game_busy_since, __ATOMIC_ACQUIRE);
    const u64 now = since != 0 ? khdays_clock_cycles() : 0;
    return since == 0 || now < since ? 0.0 : (double)(now - since) * 1000.0 / KHDAYS_CLOCK_HZ;
}

/* The hitch sampler, the window's thread's each loop: the game's thread over 30 ms in a frame without a wait (its
 * frames take ~20) is paused where it stands and that printed as a stall's sample (scripts/decode-stall.py names
 * it), up to four times 10 ms apart in one long frame, 120 a run. */
int khdays_events_hitch(void)
{
    static u64 hitch, last_at, profiled_at;
    static unsigned in_hitch, taken, profiled;
    const u64 since = __atomic_load_n(&game_busy_since, __ATOMIC_ACQUIRE);
    const char *why = "hitch";
    u64 now;
    u32 have;
    if (since == 0 || __atomic_load_n(&khdays_stall_have, __ATOMIC_ACQUIRE) != 0u) {
        return 0;
    }
    now = khdays_clock_cycles();
    if (now < since) {
        return 0;
    }
    if (now - since < KHDAYS_CLOCK_HZ / 33u || taken >= 120u) {
        /* the profile: the game's busy thread taken every tenth of a second, whatever it does (the
         * functions a frame's time goes to, counted over the run) */
        if (profiled >= 300u || now - profiled_at < KHDAYS_CLOCK_HZ / 10u) {
            return 0;
        }
        profiled_at = now;
        if (!khdays_stall_take_paused()) {
            return 0;
        }
        ++profiled;
        why = "profile";
        goto said;
    }
    if (since != hitch) {
        hitch = since;
        in_hitch = 0;
    }
    if (in_hitch >= 4u || (in_hitch != 0u && now - last_at < KHDAYS_CLOCK_HZ / 100u)) {
        return 0;
    }
    ++in_hitch;
    last_at = now;
    if (!khdays_stall_take_paused()) {
        return 0;
    }
    ++taken;
said:
    have = __atomic_load_n(&khdays_stall_have, __ATOMIC_ACQUIRE);
    log_present("%s: %.0f ms into the game's frame", why, (double)(now - since) * 1000.0 / KHDAYS_CLOCK_HZ);
    log_present("stall: sample %u, %u frames, the game's frame %u, vblank %u, anchor %llx", taken + profiled, have,
                khdays_input_game_frames(), vblank_count, (unsigned long long)khdays_stall_anchor);
    for (u32 i = 0; i < have && i < KHDAYS_STALL_FRAMES; ++i) {
        log_present("stall[%u] %llx %llx %llx %llx %llx %llx", (unsigned)i, (unsigned long long)khdays_stall[i][0],
                    (unsigned long long)khdays_stall[i][1], (unsigned long long)khdays_stall[i][2],
                    (unsigned long long)khdays_stall[i][3], (unsigned long long)khdays_stall[i][4],
                    (unsigned long long)khdays_stall[i][5]);
    }
    __atomic_store_n(&khdays_stall_have, 0u, __ATOMIC_RELEASE);
    return 1;
}
#endif
