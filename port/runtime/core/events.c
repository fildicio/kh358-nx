/* Timed hardware events (events.h): VBlank, the alarm timer, the interrupts they raise, and the
 * game's waits, in which time runs forward to the next event. */
#include "stall_parts.h"
#include "update_times.h"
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
#include "waits.h"
#include "../../ui/elements.h"
#include "../../ui/situation.h" /* KHDAYS_ST_MEM_ONESCREEN */
#include "../movies/video.h"
#include "../mods/tiles2d.h"
#include "../net/net_session.h"
#include "../sound/sound_bridge.h"
#include "../sound/room_place.h"
#include "runtime.h"
#include "../../gfx/g3d.h"

#ifdef KHDAYS_SWITCH
#include "../../host/switch/frameskip.h" /* the frame_skip lever's decision (pure C) */
#include "../../host/switch/roxas_only.h" /* mem_roxas_only: which memories VBlank pictures are captured (pure C) */
#include "../../host/switch/arm7_fast.h" /* arm7_fast_reply's decision and counts (pure C) */
#endif

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#ifdef KHDAYS_SWITCH
#include <pthread.h>
#endif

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
/* mem_roxas_only (roxas_only.h): settings are profile_switch.c's, the engaged state the window's
 * (onescreen.c, KHDAYS_ST_MEM_ONESCREEN as a bit mask of the states). */
int khdays_switch_mem_roxas_only(void);
unsigned khdays_onescreen_states(void);
#define KHDAYS_ROXAS_ONLY_MAX_RUN 4u /* Sora's pictures dropped in a row, at most */
static KhdaysRoxasOnly switch_roxas_only;
/* arm7_fast_reply (port/host/switch/arm7_fast.h): the sound command lists run in the driver at
 * once instead of at its periodic tick. The settings are profile_switch.c's; the resolved lever
 * is set at every VBlank (below) for snd7_command.c to read. */
int khdays_switch_arm7_fast_reply(void);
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
        const int late = !take;
        const int fs_drop = khdays_frameskip_step(&switch_frameskip, khdays_switch_frame_skip(),
                                                  (vblank_count / 300u) & 1u, khdays_host_frame_in_flight(), late,
                                                  khdays_switch_frame_skip_max());
        take = !fs_drop;
        {
            /* mem_roxas_only: in the memories (mem_onescreen engaged, engine A alternating) Sora's turns are
             * never captured and Roxas's never dropped for load (roxas_only.h). The swap history is fed from
             * here for the pictures not captured, so the situation still sees the alternation. */
            const int was = (int)switch_roxas_only.engaged;
            take = !khdays_roxas_only_step(&switch_roxas_only, khdays_switch_mem_roxas_only(),
                                           (khdays_onescreen_states() & (1u << KHDAYS_ST_MEM_ONESCREEN)) != 0u,
                                           khdays_display_engine_alternating(), (IO16(0x304) & 0x8000) != 0,
                                           fs_drop, late, KHDAYS_ROXAS_ONLY_MAX_RUN);
            static unsigned long long roxas_log_at;
            if (was != (int)switch_roxas_only.engaged && (roxas_log_at == 0u || vblank_count - roxas_log_at >= 60u)) {
                roxas_log_at = vblank_count ? vblank_count : 1u;
                log_present("mem_roxas_only: %s (Sora's VBlanks not captured, Roxas's not dropped for load; "
                            "swaps seen %d of 8, scene+state: mem_onescreen engaged)", switch_roxas_only.engaged ? "engaged" : "disengaged",
                            khdays_display_engine_alternating());
            }
            if (!take && khdays_switch_mem_roxas_only() != 0) {
                khdays_display_note_swap(); /* this picture is not captured: its screen swap still counts */
            }
        }
        /* arm7_fast_reply's resolved lever (arm7_fast.h): the sound driver reads it when the game
         * sends a command list (ab: on and off in turn every 300 frames, as frame_skip's turn) */
        khdays_arm7_fast_setting =
            khdays_arm7_fast_wants(khdays_switch_arm7_fast_reply(), (vblank_count / 300u) & 1u);
#endif
        if (take) {
            const unsigned long long capture_at = khdays_phase_start();
            const unsigned long long wait_at = khdays_waits_begin(); /* waits.h: inside a halt, its `picture' piece */
            khdays_display_vblank(vblank_count);
            khdays_waits_end(KHDAYS_WAITS_PICTURE, wait_at);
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
            if (khdays_switch_mem_roxas_only() != 0) {
                log_present("mem_roxas_only: %u Sora pictures not captured, %u Roxas pictures kept from frame_skip",
                            switch_roxas_only.sora_dropped, switch_roxas_only.roxas_kept);
            }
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

/* --- waits_by (waits.h) ------------------------------------------------------
 * The `wait:' span's time by cause: the halt's own (its interrupt), less the pieces its loop body
 * spent on the way (the picture's capture, a lock it waited on), whatever falls under
 * KHDAYS_WAITS_MIN to `other'. The causes sum to the `wait:' line's waiting, both counting whole
 * spans that ended since the last report. The pieces are measured in ticks (armGetSystemTick) and
 * scaled per span onto the cycles `waited' counts, so a held clock (room_wait) skews neither. */
static double waits_ms[KHDAYS_WAITS_COUNT];                 /* by cause, since the last report */
static double waits_all[KHDAYS_WAITS_COUNT];                /* the same since the start (late_frame) */
static unsigned long long waits_n[KHDAYS_WAITS_COUNT];
static double waits_max[KHDAYS_WAITS_COUNT];                /* the longest halt each cause ended, per report */
static u64 waits_ticks_[KHDAYS_WAITS_COUNT], waits_piece_n[KHDAYS_WAITS_COUNT]; /* the open halt's pieces */
static u64 waits_span_at;                                   /* the open halt's first tick; 0: none */
static u64 waits_span_thread;                               /* whose halt it is (the game's thread) */
static int waits_depth;                                     /* pieces open (the capture holds its split) */
static u64 waits_stack_at[4], waits_stack_children[4];      /* the open pieces */
static u64 waits_children;                                  /* the finished pieces' own ticks this halt */

unsigned long long khdays_waits_ticks(void)
{
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now); /* armGetSystemTick on the Switch */
    return (unsigned long long)now.QuadPart;
}

double khdays_waits_ms(unsigned long long ticks)
{
    static double per_tick; /* the host tick's milliseconds, read once */
    if (per_tick == 0.0) {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        per_tick = 1000.0 / (double)f.QuadPart;
    }
    return (double)ticks * per_tick;
}

static u64 waits_thread_now(void)
{
#ifdef KHDAYS_SWITCH
    return (u64)(uintptr_t)pthread_self();
#else
    return (u64)GetCurrentThreadId();
#endif
}

unsigned long long khdays_waits_begin(void)
{
    if (waits_span_at == 0 || waits_span_thread != waits_thread_now() || waits_depth >= 4) {
        return 0;
    }
    waits_stack_at[waits_depth] = khdays_waits_ticks();
    waits_stack_children[waits_depth] = waits_children;
    ++waits_depth;
    return waits_stack_at[waits_depth - 1];
}

void khdays_waits_end(KhdaysWaitCause cause, unsigned long long began)
{
    u64 at, total, self;
    if (began == 0 || waits_depth <= 0 || (unsigned)cause >= KHDAYS_WAITS_COUNT) {
        return;
    }
    --waits_depth;
    at = waits_stack_at[waits_depth];
    if (at != began) {
        return; /* not the piece begun last: out of order, its time goes to the one holding it */
    }
    total = khdays_waits_ticks() - at;
    self = total > waits_children - waits_stack_children[waits_depth] ? total - (waits_children - waits_stack_children[waits_depth]) : 0;
    waits_children += self;
    /* A piece under the floor (20 us) is not worth its own count: it folds into `other'. */
    {
        static u64 min_ticks;
        if (min_ticks == 0) {
            LARGE_INTEGER frequency;
            QueryPerformanceFrequency(&frequency);
            min_ticks = (u64)frequency.QuadPart / 50000u;
        }
        if (self < min_ticks) {
            cause = KHDAYS_WAITS_OTHER;
        }
    }
    /* The ticks now; the span's end (waits_span_halt) scales them onto the cycles `waited' counts. */
    waits_ticks_[cause] += self;
    ++waits_piece_n[cause];
}

/* The halt began: its span of `wait:' time is open, its pieces measured until it ends. */
static void waits_span_open(void)
{
    waits_span_at = khdays_waits_ticks();
    waits_span_thread = waits_thread_now();
    waits_depth = 0;
    waits_children = 0;
    memset(waits_ticks_, 0, sizeof(waits_ticks_));
    memset(waits_piece_n, 0, sizeof(waits_piece_n));
}

static void waits_span_close(void)
{
    waits_span_at = 0;
    waits_depth = 0;
}

/* The halt ended (the `wait:' line's waited, the same span): its pieces to their causes, the rest
 * to `cause' -- the interrupt that ended the halt (waits.h). */
static void waits_span_halt(u64 span_cycles, KhdaysWaitCause cause)
{
    const u64 span_ticks = waits_span_at != 0 ? khdays_waits_ticks() - waits_span_at : 0;
    const double span_ms = (double)span_cycles * 1000.0 / KHDAYS_CLOCK_HZ;
    const double per_tick = span_ticks != 0 ? span_ms / (double)span_ticks : 0.0;
    int c;
    for (c = 0; c < KHDAYS_WAITS_COUNT; ++c) {
        waits_ms[c] += (double)waits_ticks_[c] * per_tick;
        waits_all[c] += (double)waits_ticks_[c] * per_tick;
        waits_n[c] += waits_piece_n[c];
    }
    /* What the halt waited for: the span less every piece its loop body spent (in ticks). */
    {
        u64 rest = span_ticks > waits_children ? span_ticks - waits_children : 0;
        const double rest_ms = (double)rest * per_tick;
        waits_ms[cause] += rest_ms;
        waits_all[cause] += rest_ms;
        if (rest_ms > waits_max[cause]) {
            waits_max[cause] = rest_ms;
        }
        ++waits_n[cause];
    }
}

/* Which interrupt ended the halt (the wait's cause): the ones another thread raises (the sound's
 * PXI reply, a card read's completion, the GX FIFO) first, then the movie's alarm, then the
 * scheduled ones (the frame's VBlank and the timers), which are pacing. A PXI reply with the
 * VBlank beside it is pacing: the sound replies all the time, and an idle frame's 30 ms were
 * laid to it. */
static KhdaysWaitCause halt_cause(void)
{
    const u32 pend = IO32(0x210) & IO32(0x214);
    if ((pend & (1u << 18)) && !(pend & 1u)) {
        return KHDAYS_WAITS_ARM7;
    }
    if (pend & (1u << 19)) {
        return KHDAYS_WAITS_CARD;
    }
    if (pend & (1u << 21)) {
        return KHDAYS_WAITS_GXFIFO;
    }
    if (pend & (1u << 4)) {
        return KHDAYS_WAITS_MOVIE_ALARM;
    }
    if (pend & 0x7fu) { /* VBlank, HBlank, VCount and timers 0-3: the frame's and the timers' pace */
        return KHDAYS_WAITS_PACING;
    }
    return KHDAYS_WAITS_OTHER;
}

/* The `waits_by:' line: the `wait:' waiting of that second, by cause, in the same order every
 * time; only the causes that fired, `other' always (the unexplained remainder, no count). */
static void waits_report(void)
{
    static const char *const names[KHDAYS_WAITS_COUNT] = {
        "pacing (idle, fine)", "movie alarm", "arm7 reply", "card read", "gx fifo",
        "picture", "split helper", "cloth task", "skin lock", "movie open", "hand-over", "another thread", "other",
    };
    char by[512];
    int at = 0, c;
    for (c = 0; c < KHDAYS_WAITS_COUNT; ++c) {
        if (c == KHDAYS_WAITS_OTHER) {
            continue;
        }
        if (waits_ms[c] < 0.05 && waits_n[c] == 0) {
            continue;
        }
        at += snprintf(by + at, sizeof(by) - (size_t)at, "%s%s %.1f ms (%llu)", at ? ", " : "", names[c], waits_ms[c],
                       waits_n[c]);
        if (at > (int)sizeof(by) - 64) {
            break;
        }
    }
    snprintf(by + at, sizeof(by) - (size_t)at, "%sother %.1f ms", at ? ", " : "", waits_ms[KHDAYS_WAITS_OTHER]);
#ifdef KHDAYS_SWITCH
    log_present("waits_by: %s", by);
#else
    fprintf(stderr, "waits_by: %s\n", by);
#endif
    memset(waits_ms, 0, sizeof(waits_ms));
    memset(waits_n, 0, sizeof(waits_n));
    memset(waits_max, 0, sizeof(waits_max));
}

/* The `arm7:' line: the sound command lists of that second and where each ran (arm7_fast.h's
 * count: at once when arm7_fast_reply is on, at the driver's periodic tick as before), and the
 * halts a PXI reply ended (waits_by's arm7 reply) with their mean and longest. */
static void arm7_report(void)
{
    KhdaysArm7Fast stats;
    char line[224];
    const unsigned long long n = waits_n[KHDAYS_WAITS_ARM7];
    khdays_arm7_fast_stats_take(&stats);
    snprintf(line, sizeof(line), "arm7: %u lists (%u now, %u tick), %llu reply halts, mean %.2f ms, max %.2f ms",
             stats.lists, stats.now, stats.tick, n, n != 0 ? waits_ms[KHDAYS_WAITS_ARM7] / (double)n : 0.0,
             waits_max[KHDAYS_WAITS_ARM7]);
#ifdef KHDAYS_SWITCH
    log_present("arm7: %s", line);
#else
    fprintf(stderr, "arm7: %s\n", line);
#endif
}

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
        waits_report(); /* waits.h: that second's waiting, by cause (sums to the waited above) */
        arm7_report();  /* arm7_fast.h: that second's sound command lists and reply halts */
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

/* STALLPARTS: the pieces' cycles since the game's thread last waited (any thread's: a load's PNG may decode on
 * another), said with a stall and zeroed at each wait */
static u64 stall_parts[KHDAYS_STALL_PARTS];
#ifdef KHDAYS_SWITCH
static u64 late_parts[KHDAYS_STALL_PARTS]; /* the game's thread's own, since its last frame (late_frame) */
static unsigned late_runs[KHDAYS_STALL_PARTS];
static pthread_t late_thread; /* the game's thread, once it has waited */
static int late_thread_known;
#endif
unsigned long long khdays_stall_part_now(void)
{
    return khdays_clock_cycles();
}
void khdays_stall_part_add(int part, unsigned long long since)
{
    if (part >= 0 && part < KHDAYS_STALL_PARTS) {
        const u64 took = khdays_clock_cycles() - since;
        __atomic_fetch_add(&stall_parts[part], took, __ATOMIC_RELAXED);
#ifdef KHDAYS_SWITCH
        if (__atomic_load_n(&late_thread_known, __ATOMIC_ACQUIRE) && pthread_equal(pthread_self(), late_thread)) {
            late_parts[part] += took;
            ++late_runs[part];
        }
#endif
    }
}
static double stall_part_ms(int part)
{
    return __atomic_load_n(&stall_parts[part], __ATOMIC_RELAXED) * 1000.0 / KHDAYS_CLOCK_HZ;
}

#ifdef KHDAYS_SWITCH
/* The pieces of the game's frame just ended that took a millisecond or more, longest first, and the count starts again. */
static void late_parts_line(char *line, int size)
{
    static const char *const names[KHDAYS_STALL_PARTS] = {
        "PNG decode", "mod textures", "DS textures", "names", "mod folders", "rooms listed", "file reads", "unpacking",
        "HD 2D sheets", "text and HUD", "3D textures", "HD models", "heart counter",
    };
    int at = 0;
    for (int n = 0; line != NULL && n < KHDAYS_STALL_PARTS; ++n) {
        int most = 0;
        for (int p = 1; p < KHDAYS_STALL_PARTS; ++p) {
            most = late_parts[p] > late_parts[most] ? p : most;
        }
        if (late_parts[most] < KHDAYS_CLOCK_HZ / 1000 || at >= size - 48) {
            break;
        }
        at += snprintf(line + at, (size_t)(size - at), "%s%s %.1f (%u)", at ? ", " : "", names[most],
                       (double)late_parts[most] * 1000.0 / KHDAYS_CLOCK_HZ, late_runs[most]);
        late_parts[most] = 0;
    }
    memset(late_parts, 0, sizeof(late_parts));
    memset(late_runs, 0, sizeof(late_runs));
}

static KhdaysUpdateTimes update_times; /* the game's thread alone */
void khdays_updates_begin(void) /* Obj_UpdateAll begins (runtime.c) */
{
    khdays_update_times_begin(&update_times, khdays_clock_cycles());
}
void khdays_update_ended(uintptr_t fn) /* one object's update returned (diag_stub.c) */
{
    khdays_update_times_ended(&update_times, fn, khdays_clock_cycles());
}

static u64 game_busy_since; /* the cycles the game's thread last left a wait at; 0 while it waits */

/* The late frames of play, one `late:' line each (1500 a run): a frame of the game's (a pad sample to the next) that took 45 to 400 ms where
 * two VBlanks are its pace -- what its thread ran (its longest run without a wait), what it waited for, and the phases in it. Longer ones are
 * loads, the `stall:' lines'. Called as a wait begins, `ran' the cycles since the last one. */
static void late_frame(u64 now, u64 ran)
{
    static const char *const names[KHDAYS_WAITS_COUNT] = {
        "pace", "movie", "arm7", "card", "gx fifo", "picture", "split", "cloth", "skin lock", "movie open", "hand-over", "another thread", "other",
    };
    static double before[KHDAYS_WAITS_COUNT];
    static u64 began, sum, most;
    static u32 frame, runs, said, vblanks, merges;
    if (!late_thread_known) {
        late_thread = pthread_self();
        __atomic_store_n(&late_thread_known, 1, __ATOMIC_RELEASE);
    }
    const u32 game = khdays_input_game_frames();
    sum += ran;
    most = ran > most ? ran : most;
    ++runs;
    if (game == frame) {
        return;
    }
    const double ms = (double)(now - began) * 1000.0 / KHDAYS_CLOCK_HZ;
    const int late = began != 0 && ms > 45.0 && ms < 400.0 && said < 1500u;
    char phases[200], waits_line[200];
    int at = 0;
    khdays_phases_since(late ? phases : NULL, (int)sizeof(phases));
    waits_line[0] = '\0';
    for (int c = 0; c < KHDAYS_WAITS_COUNT; ++c) {
        const double w = waits_all[c] - before[c];
        before[c] = waits_all[c];
        if (late && w >= 0.5 && at < (int)sizeof(waits_line) - 32) {
            at += snprintf(waits_line + at, sizeof(waits_line) - (size_t)at, "%s%s %.1f", at ? ", " : "", names[c], w);
        }
    }
    if (late) {
        ++said;
        log_present("late: frame %u, scene %u, %.1f ms (%u frames): ran %.1f in %u runs (longest %.1f); %u VBlanks passed, %u merged; waited %s", game,
                    *(const volatile u32 *)KHDAYS_W(0x0204bdb0), ms, game - frame, (double)sum * 1000.0 / KHDAYS_CLOCK_HZ, runs,
                    (double)most * 1000.0 / KHDAYS_CLOCK_HZ, (unsigned)(vblank_count - vblanks),
                    (unsigned)(timing_merged - merges), waits_line);
        if (phases[0] != '\0') {
            log_present("late: %u's phases (ms): %s", game, phases);
        }
    }
    {
        char parts[176]; /* a log line holds 240 bytes */
        parts[0] = '\0';
        late_parts_line(late ? parts : NULL, (int)sizeof(parts));
        if (parts[0] != '\0') {
            log_present("late: %u's parts, ms (times), one may hold another: %s", game, parts);
        }
        extern char _start[]; /* the program's first byte: the addresses as the ELF has them */
        khdays_update_times_take(&update_times, late ? parts : NULL, (int)sizeof(parts), KHDAYS_CLOCK_HZ,
                                 KHDAYS_CLOCK_HZ / 1000, (uintptr_t)_start);
        if (late) {
            log_present("late: %u's object updates, ms: %s", game, parts);
        }
    }
    frame = game;
    vblanks = (u32)vblank_count;
    merges = (u32)timing_merged;
    began = now;
    sum = most = 0;
    runs = 0;
}
#endif

static void wait_for_interrupt(int (*stop)(void))
{
    static u64 log_wait_end;
    const u64 enter = khdays_clock_cycles();
#ifdef KHDAYS_SWITCH
    static u64 ran_from; /* log_wait_end, and the waits another thread ended (`stop') too */
    __atomic_store_n(&game_busy_since, 0ull, __ATOMIC_RELEASE);
    khdays_update_times_wait(&update_times, enter);
    late_frame(enter, ran_from != 0 ? enter - ran_from : 0u);
#endif
    profile_wait(enter);
#ifdef KHDAYS_SWITCH
    waits_span_open(); /* always: the `late:' lines name what a late frame waited for */
#else
    if (profile) {
        waits_span_open(); /* waits.h: the halt's span of `wait:' time, its pieces measured */
    }
#endif
    if (log_wait_end != 0 && enter - log_wait_end > KHDAYS_CLOCK_HZ / 20 && khdays_log_on()) {
        /* the session log: over 50 ms without a wait (so without a frame), and in which scene */
        /* the memory free then: a PC short of it pages, and the game's thread waits on the disk */
        MEMORYSTATUSEX memory;
        memory.dwLength = sizeof(memory);
        if (!GlobalMemoryStatusEx(&memory)) {
            memory.ullAvailPhys = 0;
        }
        khdays_files_log_reads();
        khdays_log("stall: %.0f ms without a wait, scene %u, %llu MB of memory free; PNG decode %.1f ms, mod "
                   "textures %.1f ms (PNG included), DS texture decode %.1f ms",
                   (enter - log_wait_end) * 1000.0 / KHDAYS_CLOCK_HZ, *(const volatile u32 *)KHDAYS_W(0x0204bdb0),
                   (unsigned long long)(memory.ullAvailPhys >> 20), stall_part_ms(KHDAYS_STALL_PNG),
                   stall_part_ms(KHDAYS_STALL_MOD), stall_part_ms(KHDAYS_STALL_DSTEX));
    }
#ifdef KHDAYS_SWITCH
    /* The same stall said on the SD whether or not a session log is wanted: the game's thread
     * busy this long without a wait is a frame its VBlanks were not taken in, and every one it
     * takes late is a picture the screen never shows. Rate-limited to one line in three
     * seconds: a game that only waits after long work would say it once per wait. */
    if (log_wait_end != 0 && enter - log_wait_end > KHDAYS_CLOCK_HZ / 20 &&
        enter - switch_stall_reported > 3ull * KHDAYS_CLOCK_HZ) {
        switch_stall_reported = enter;
        log_present("game: %.0f ms without a wait, scene %u; of it PNG decode %.1f ms, mod textures %.1f ms (PNG "
                    "included), DS texture decode %.1f ms, the rest the game's own (its loads' unpacking, set-up)",
                    (enter - log_wait_end) * 1000.0 / KHDAYS_CLOCK_HZ, *(const volatile u32 *)KHDAYS_W(0x0204bdb0),
                    stall_part_ms(KHDAYS_STALL_PNG), stall_part_ms(KHDAYS_STALL_MOD), stall_part_ms(KHDAYS_STALL_DSTEX));
    }
#endif
    for (int part = 0; part < KHDAYS_STALL_PARTS; ++part) { /* STALLPARTS: a new run starts */
        __atomic_store_n(&stall_parts[part], 0ull, __ATOMIC_RELAXED);
    }
    for (;;) {
        khdays_events_update();
        if (presented != vblank_count) {
            presented = vblank_count;
            {
                const unsigned long long wait_at = khdays_waits_begin(); /* waits.h: `hand-over' */
                khdays_host_frame();
                khdays_waits_end(KHDAYS_WAITS_HOST, wait_at);
            }
            frame_pace();
        }
        if (irq_line()) {
            if (profile) {
                wait_end = khdays_clock_cycles();
                waited += wait_end - enter;
                waits_span_halt(wait_end - enter, halt_cause()); /* waits.h: the span's time by cause */
            }
#ifdef KHDAYS_SWITCH
            else {
                waits_span_halt(khdays_clock_cycles() - enter, halt_cause());
            }
#endif
            waits_span_close();
            log_wait_end = khdays_clock_cycles();
#ifdef KHDAYS_SWITCH
            __atomic_store_n(&game_busy_since, log_wait_end, __ATOMIC_RELEASE);
            ran_from = log_wait_end;
            khdays_update_times_resume(&update_times, ran_from);
#endif
            khdays_irq_deliver();
            return;
        }
        if (stop != NULL && stop()) {
#ifdef KHDAYS_SWITCH
            if (!profile) { /* not in the `wait:' line's sum, which counts the halts alone */
                waits_span_halt(khdays_clock_cycles() - enter, KHDAYS_WAITS_THREAD);
            }
#endif
            waits_span_close(); /* not `wait:' waiting: the waited above counts only the halts */
#ifdef KHDAYS_SWITCH
            ran_from = khdays_clock_cycles();
            khdays_update_times_resume(&update_times, ran_from);
#endif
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

unsigned long long khdays_events_memory_free(void)
{
    MEMORYSTATUSEX memory;
    memory.dwLength = sizeof(memory);
    return GlobalMemoryStatusEx(&memory) ? (unsigned long long)memory.ullAvailPhys : ~0ull;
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
 * it), up to four times 10 ms apart in one long frame. Eight in hand and one more every two seconds, 400 a run: a
 * load takes its eight, and the late frames of play after it still have theirs. */
int khdays_events_hitch(void)
{
    static u64 hitch, last_at, profiled_at;
    static u64 filled_at;
    static unsigned in_hitch, taken, profiled, in_hand = 8u;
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
    if (filled_at == 0) {
        filled_at = now;
    }
    while (now - filled_at >= 2ull * KHDAYS_CLOCK_HZ) {
        filled_at += 2ull * KHDAYS_CLOCK_HZ;
        in_hand += in_hand < 8u ? 1u : 0u;
    }
    if (now - since < KHDAYS_CLOCK_HZ / 33u || taken >= 400u || in_hand == 0u) {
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
    --in_hand;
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
