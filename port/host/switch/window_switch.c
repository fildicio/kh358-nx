/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* host.h on the Switch: the window is the console's display, drawn by present_deko3d.cpp, and
 * the input is the pad and the touch screen (switch_sys.c's bridge to libnx). The shape mirrors
 * the PC's window.c: the game's thread hands finished frames over and reads the input through a
 * lock, a thread of its own polls the pad and the touch screen, publishes each snapshot, and
 * presents each newest frame at the display's refresh. */
#include "../app/host.h"
#include "../app/press_edges.h"
#include "../render/two_screens.h"
#include "../movies/movie_hd.h"
#include "../movies/theater_music.h"
#include "../settings/settings_sample.h"
#include "present_deko3d.h"
#include "raster3d_deko3d.h"
#include "skin_deko3d.h"
#include "switch_sys.h"
#include "../../runtime/input/input.h"
#include "../../runtime/core/events.h"
#include "../../runtime/core/session_log.h"
#include "../../runtime/display/frame_package.h"
#include "../../runtime/movies/movie_hd.h"
#include "../../runtime/movies/scene_trace.h"
#include "../../runtime/menus/savelist.h"
#include "../../runtime/mods/sheets_ahead.h"
#include "../../runtime/mods/textures.h"

#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* present_deko3d.cpp's channel to the SD (extern "C" there): the window thread's own health,
 * its waits against its presents -- whose cost the present itself reports in the same log. */
void log_present(const char *format, ...);

/* The one-screen composer (onescreen_switch.c): takes a finished package and presents it -- one
 * widescreen picture of the frame, or the two screens the composition lays out. */
void khdays_onescreen_switch_frame(const KhdaysFramePackage *package);
void khdays_onescreen_switch_flush(void);
int khdays_onescreen_switch_hd_scale(void);
int khdays_onescreen_switch_lower_whole(void);

/* The static profile the ported screens read (devices_switch.c): filled once, at host start. */
void khdays_devices_switch_init(void);

#define W 256
#define H 192

/* The latest snapshot and the presses since it, as the PC's window keeps them. */
static pthread_mutex_t input_lock = PTHREAD_MUTEX_INITIALIZER;
static KhdaysInputSnapshot input;
static KhdaysPressEdges edges, edges_field;
static uint16_t movie_taps; /* pressed since the movie's last look, let go or not (media_host_presses) */

/* The plain two-screen frames of khdays_host_present (the packages' fallback, and all there is
 * before khdays_host_start has run): three deep, the game fills the next one and never waits (a
 * frame the window never got to is dropped); the window takes the newest under the same lock, into
 * a buffer of its own so the game never waits on the present. */
static pthread_mutex_t frame_lock = PTHREAD_MUTEX_INITIALIZER;
static uint32_t mail[3][2 * W * H];
static int mail_read, mail_write;
static atomic_int frame_new;
static void *frame_ready; /* switch_sys.h's event */
static atomic_int closing;

/* The frame packages the game's thread fills instead (the PC window.c's mailbox): three, so
 * neither thread ever waits for the other -- the game fills one, the newest finished one waits
 * in `package_mailbox`, and the window shows the third. `package_mailbox` holds the waiting
 * package's index, with PACKAGE_FRESH set until the window takes it; only the window clears
 * PACKAGE_FRESH, so a swap never loses a package either thread holds. */
enum { PACKAGE_FRESH = 4 };
static KhdaysFramePackage *frame_packages[3];
static int package_game;           /* the game thread's */
static int package_host = 1;       /* the window thread's */
static atomic_int package_mailbox; /* = 2 at the start */
static atomic_int host_started;    /* the host is up, and not closed */

/* The frame_skip lever's question (events.c's khdays_host_frame_in_flight): has the window finished
 * drawing and presenting the game's newest frame? Each package travels with its number (the game's
 * count at publish, written before the slot goes into the mailbox), and the window answers with the
 * number of the frame it finished -- one it never got to is dropped with its number, so the answer
 * catches up whenever the newest is dealt with. */
static unsigned frame_seq;              /* the game thread's: frames published */
static unsigned package_seq_of[3];      /* each package's frame number (the slot's owner writes it) */
static atomic_uint frame_finished_seq;  /* the window thread's: the newest frame finished with */

/* The DS's buttons from the pad's: the Switch's diamond is the DS's, button for button
 * (A east, B south, X north, Y west). */
/* The pad's layout. The default is the PC's Kingdom Hearts II preset (profile.c's kh2_gamepad) by
 * position, with attack/confirm on A and jump/cancel on B as KH 1.5's Switch release has them
 * (the PC's preset has them the other way), guard on the left (Y), DS X on the top (X), L for the shortcuts, R lock-on, ZR/ZL the next/previous target, the right stick's click the
 * DS's R (the camera's reset), the D-pad the command menu in the field, the left stick to move and the
 * right stick the camera. The DS's own layout by position (A right, B bottom, R the DS's R, as
 * the PC's default gamepad) is asked of settings.ini (pad_layout = ds, profile_switch.c), or of
 * the old flag sdmc:/switch/khdays/dslayout, which wins. */
static int ds_layout(void)
{
    static int checked = -1;
    if (checked < 0) {
        FILE *const flag = fopen("sdmc:/switch/khdays/dslayout", "rb");
        if (flag != NULL) {
            fclose(flag);
            checked = 1; /* the flag wins over the file */
            log_present("window: the DS's own pad layout asked of the SD flag");
        } else {
            checked = khdays_switch_settings()->ds_layout;
            if (checked) {
                log_present("window: the DS's own pad layout asked of settings.ini");
            }
        }
    }
    return checked;
}

typedef struct PadMap {
    uint64_t switch_bit;
    uint16_t key;
} PadMap;

static uint16_t keys_of(uint64_t down, const PadMap *map, size_t count)
{
    uint16_t keys = 0;
    for (size_t i = 0; i < count; ++i) {
        if (down & map[i].switch_bit) {
            keys |= map[i].key;
        }
    }
    return keys;
}

static const PadMap DPAD[] = {
    {KHDAYS_SWITCH_BTN_UP, KHDAYS_KEY_UP},
    {KHDAYS_SWITCH_BTN_DOWN, KHDAYS_KEY_DOWN},
    {KHDAYS_SWITCH_BTN_LEFT, KHDAYS_KEY_LEFT},
    {KHDAYS_SWITCH_BTN_RIGHT, KHDAYS_KEY_RIGHT},
};
static const PadMap LEFT_STICK[] = {
    {KHDAYS_SWITCH_BTN_LSTICK_UP, KHDAYS_KEY_UP},
    {KHDAYS_SWITCH_BTN_LSTICK_DOWN, KHDAYS_KEY_DOWN},
    {KHDAYS_SWITCH_BTN_LSTICK_LEFT, KHDAYS_KEY_LEFT},
    {KHDAYS_SWITCH_BTN_LSTICK_RIGHT, KHDAYS_KEY_RIGHT},
};
static const PadMap KH2_BUTTONS[] = {
    {KHDAYS_SWITCH_BTN_A, KHDAYS_KEY_A},       {KHDAYS_SWITCH_BTN_B, KHDAYS_KEY_B},
    {KHDAYS_SWITCH_BTN_Y, KHDAYS_KEY_Y},       {KHDAYS_SWITCH_BTN_X, KHDAYS_KEY_X},
    {KHDAYS_SWITCH_BTN_L, KHDAYS_KEY_L},       {KHDAYS_SWITCH_BTN_STICK_R, KHDAYS_KEY_R},
    {KHDAYS_SWITCH_BTN_PLUS, KHDAYS_KEY_START}, {KHDAYS_SWITCH_BTN_MINUS, KHDAYS_KEY_SELECT},
};
static const PadMap DS_BUTTONS[] = {
    {KHDAYS_SWITCH_BTN_A, KHDAYS_KEY_A},       {KHDAYS_SWITCH_BTN_B, KHDAYS_KEY_B},
    {KHDAYS_SWITCH_BTN_X, KHDAYS_KEY_X},       {KHDAYS_SWITCH_BTN_Y, KHDAYS_KEY_Y},
    {KHDAYS_SWITCH_BTN_L, KHDAYS_KEY_L},       {KHDAYS_SWITCH_BTN_R, KHDAYS_KEY_R},
    {KHDAYS_SWITCH_BTN_PLUS, KHDAYS_KEY_START}, {KHDAYS_SWITCH_BTN_MINUS, KHDAYS_KEY_SELECT},
};
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

/* the settings' own enhancements, whatever the layout */
static uint32_t chosen_enhancements(void)
{
    const KhdaysSwitchSettings *s = khdays_switch_settings();
    return (s->kh2_camera ? KHDAYS_ENH_KH2_CAMERA : 0u) | (s->auto_lock ? KHDAYS_ENH_AUTO_LOCK : 0u);
}

/* The snapshot's buttons, actions and enhancements for the pad's buttons held (`down`). */
static void pad_state(uint64_t down, KhdaysInputSnapshot *snapshot)
{
    const uint16_t stick = keys_of(down, LEFT_STICK, COUNT(LEFT_STICK));
    const uint16_t dpad = keys_of(down, DPAD, COUNT(DPAD));
    if (ds_layout()) {
        snapshot->ds_buttons = (uint16_t)(keys_of(down, DS_BUTTONS, COUNT(DS_BUTTONS)) | stick | dpad);
        snapshot->ds_buttons_field = snapshot->ds_buttons;
        snapshot->enhancements = KHDAYS_ENH_ANALOG_CAMERA | chosen_enhancements();
        return;
    }
    {
        const uint16_t buttons = keys_of(down, KH2_BUTTONS, COUNT(KH2_BUTTONS));
        snapshot->ds_buttons = (uint16_t)(buttons | stick | dpad);
        snapshot->ds_buttons_field = (uint16_t)(buttons | stick); /* the D-pad is the command menu's there */
    }
    snapshot->actions = ((down & KHDAYS_SWITCH_BTN_R) ? KHDAYS_ACTION_LOCK_ON : 0u) |
                        ((down & KHDAYS_SWITCH_BTN_ZR) ? KHDAYS_ACTION_TARGET_NEXT : 0u) |
                        ((down & KHDAYS_SWITCH_BTN_ZL) ? KHDAYS_ACTION_TARGET_PREV : 0u) |
                        ((down & KHDAYS_SWITCH_BTN_UP) ? KHDAYS_ACTION_MENU_UP : 0u) |
                        ((down & KHDAYS_SWITCH_BTN_DOWN) ? KHDAYS_ACTION_MENU_DOWN : 0u) |
                        ((down & KHDAYS_SWITCH_BTN_LEFT) ? KHDAYS_ACTION_MENU_LEFT : 0u) |
                        ((down & KHDAYS_SWITCH_BTN_RIGHT) ? KHDAYS_ACTION_MENU_RIGHT : 0u);
    snapshot->enhancements =
        KHDAYS_ENH_ANALOG_CAMERA | KHDAYS_ENH_SEPARATE_LOCK_ON | KHDAYS_ENH_DPAD_COMMAND_MENU |
        chosen_enhancements();
}

/* The stylus on the lower screen: the touch panel's pixels mapped into the screen's rectangle. */
static void touch_state(uint16_t *x, uint16_t *y, uint8_t *touching)
{
    static uint8_t was_touching; /* the press the next block's own line reports */
    int32_t touch_x, touch_y;
    int rx, ry, rw, rh;
    *touching = 0;
    *x = *y = 0;
    if (!khdays_switch_sys_touch(&touch_x, &touch_y)) {
        was_touching = 0;
        return;
    }
    khdays_present_screen_rect(1, &rx, &ry, &rw, &rh);
    if (rw <= 0 || rh <= 0) {
        was_touching = 0;
        return;
    }
    *x = (uint16_t)((int)touch_x - rx) * W / (uint16_t)rw;
    *y = (uint16_t)((int)touch_y - ry) * H / (uint16_t)rh;
    if (*x >= W || *y >= H) {
        *x = *y = 0;
        if (!was_touching) {
            /* a press on the glass that is not on the game's lower screen: where it landed,
             * so "the tap did nothing" says whether it missed the drawn screen or died deeper */
            log_present("touch: the pad's raw %d,%d is outside the rect %d,%d %dx%d, ignored",
                        (int)touch_x, (int)touch_y, rx, ry, rw, rh);
        }
        was_touching = 0;
        return;
    }
    *touching = 1;
    if (!was_touching) {
        /* each press's own line: the raw place on the glass and the dot it maps to, so a tap
         * that never selects says which step lost it -- the pad, the rect, or the game itself */
        log_present("touch: the pad's raw %d,%d in the rect %d,%d %dx%d is dot %u,%u",
                    (int)touch_x, (int)touch_y, rx, ry, rw, rh, *x, *y);
    }
    was_touching = 1;
}

/* The right stick as the PC's analog camera takes it (bindings.c's stick_axes): 0 inside the dead
 * zone (settings.ini's camera_dead_zone, the PC's own default 30 percent), the rest rescaled to
 * the full range; right and up positive, as libnx's sticks already are. */
static void camera_axes(int32_t x, int32_t y, int16_t *out_x, int16_t *out_y)
{
    const int dead_zone = khdays_switch_settings()->camera_dead_zone;
    const double pushed = sqrt((double)x * x + (double)y * y) * 100.0 / 32767.0;
    double scale;
    *out_x = *out_y = 0;
    if (pushed < dead_zone || pushed == 0.0) {
        return;
    }
    scale = ((pushed > 100.0 ? 100.0 : pushed) - dead_zone) / (100.0 - dead_zone) * 100.0 / pushed;
    *out_x = (int16_t)fmax(-32767.0, fmin(32767.0, x * scale));
    *out_y = (int16_t)fmax(-32767.0, fmin(32767.0, y * scale));
}

/* Polls the pad and the touch screen, publishes the snapshot. */
static void poll_input(void)
{
    KhdaysInputSnapshot snapshot;
    int32_t sticks[2][2];
    khdays_switch_sys_pad_update();
    memset(&snapshot, 0, sizeof(snapshot));
    pad_state(khdays_switch_sys_pad_buttons(), &snapshot);
    khdays_switch_sys_pad_stick(0, &sticks[0][0], &sticks[0][1]);
    khdays_switch_sys_pad_stick(1, &sticks[1][0], &sticks[1][1]);
    for (int s = 0; s < 2; ++s) {
        snapshot.sticks[s][0] = (int16_t)sticks[s][0];
        snapshot.sticks[s][1] = (int16_t)-sticks[s][1]; /* SDL's way, y growing downwards (host.h) */
    }
    /* the analog camera on the right stick, as the PC's profile takes it (bindings.c): the
     * settings' dead zone (camera_axes above) and rate, the inversions last of all */
    camera_axes(sticks[1][0], sticks[1][1], &snapshot.camera_x, &snapshot.camera_y);
    if (khdays_switch_settings()->camera_invert_x) {
        snapshot.camera_x = (int16_t)-snapshot.camera_x;
    }
    if (khdays_switch_settings()->camera_invert_y) {
        snapshot.camera_y = (int16_t)-snapshot.camera_y;
    }
    snapshot.camera_speed = (uint16_t)khdays_switch_settings()->camera_speed;
    touch_state(&snapshot.touch_x, &snapshot.touch_y, &snapshot.touching);
    {
        static uint16_t was_held; /* each new press's own line: what the player actually pressed */
        const uint16_t pressed_now = (uint16_t)(snapshot.ds_buttons & (uint16_t)~was_held);
        if (pressed_now != 0) {
            log_present("pad: %04x pressed, %04x held", pressed_now, snapshot.ds_buttons);
        }
        was_held = snapshot.ds_buttons;
        pthread_mutex_lock(&input_lock);
        movie_taps |= pressed_now; /* a press let go between two of the movie's looks must not be lost */
        pthread_mutex_unlock(&input_lock);
    }
    pthread_mutex_lock(&input_lock);
    khdays_press_edges_note(&edges, input.ds_buttons, snapshot.ds_buttons);
    /* the field word's own edges: while the player has field control it is the buttons WITHOUT the
     * D-pad (pad_state's ds_buttons_field -- the D-pad is the command menu's there), and it must
     * reach the game without the full word's D-pad ever mixed back in */
    khdays_press_edges_note(&edges_field, input.ds_buttons_field, snapshot.ds_buttons_field);
    input = snapshot;
    pthread_mutex_unlock(&input_lock);
}

/* The menu sounds of the HD movies' pause panel (settings_sample.h's cues, mixed by the sound thread:
 * menu_cue_switch.cpp), as the PC's window.c: opening, the cursor moving, a choice made, backing out.
 * Looked at once a pass of the loop. */
static void pause_panel_sounds(void)
{
    static int was_open, was_row;
    int row = 0, can_skip = 0;
    const int open = khdays_movie_pause_menu(&row, &can_skip);
    const int by_choice = khdays_movie_pause_closed_by_choice();
    if (open && !was_open) {
        khdays_menu_cue(KHDAYS_SETTINGS_CUE_OPEN);
    } else if (!open && was_open) {
        khdays_menu_cue(by_choice ? KHDAYS_SETTINGS_CUE_ACCEPT : KHDAYS_SETTINGS_CUE_BACK);
    } else if (open && row != was_row) {
        khdays_menu_cue(KHDAYS_SETTINGS_CUE_CURSOR);
    }
    was_open = open;
    was_row = row;
}

/* The movie's presses (khdays_media_host_presses' `taps`): the buttons pressed since the last take,
 * even those let go again between two of its looks -- the pad is polled far less often than the
 * video's pause samples. */
static uint16_t take_movie_taps(void)
{
    uint16_t taps;
    pthread_mutex_lock(&input_lock);
    taps = movie_taps;
    movie_taps = 0;
    pthread_mutex_unlock(&input_lock);
    return taps;
}

/* The window's thread: presents each newest frame at the display's refresh, and keeps the pad
 * and the touch screen read even when the game sends none. */
static double seconds_now(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)now.tv_sec + (double)now.tv_nsec / 1.0e9;
}

/* HITCHSPLIT (13 Dec, the architect's): a gap over 50 ms between two composed frames on the window's thread,
 * split by who held it: the window itself (the frame before's compose and present took the most of it: the GPU
 * fences, the prepare) or the game (the window sat waiting for the next package: the game's thread was late --
 * its logic, a file read, a scene's load). The game's own publish times say how late. One `hitch split` line
 * each 300 composed frames; counted only. */
static double hs_prev_cost, hs_prev_end, hs_last_at, hs_worst, hs_game_ms, hs_window_ms;
static double hs_publish_prev, hs_publish_gap_worst;
static unsigned hs_frames, hs_n, hs_window, hs_game, hs_game_slow;
static void hitch_split(double now)
{
    if (hs_last_at > 0.0) {
        const double gap = (now - hs_last_at) * 1000.0;
        if (gap > 50.0) {
            const double idle = hs_prev_end > 0.0 ? (now - hs_prev_end) * 1000.0 : 0.0;
            ++hs_n;
            if (gap > hs_worst) {
                hs_worst = gap;
            }
            if (hs_prev_cost >= idle) {
                ++hs_window;
                hs_window_ms += hs_prev_cost;
            } else {
                ++hs_game;
                hs_game_ms += idle;
                if (hs_publish_gap_worst > 50.0) {
                    ++hs_game_slow; /* the game's own frame interval over 50 ms since the last split */
                }
            }
        }
    }
    hs_publish_gap_worst = 0.0;
    hs_last_at = now;
    if (++hs_frames >= 300u) {
        log_present("hitch split: of 300 composed frames, %u gaps over 50 ms (worst %.0f ms): window-led %u (its own "
                    "compose+present %.0f ms each), game-led %u (waiting %.0f ms each for the package; %u with the "
                    "game's own frame over 50 ms)",
                    hs_n, hs_worst, hs_window, hs_window ? hs_window_ms / hs_window : 0.0, hs_game,
                    hs_game ? hs_game_ms / hs_game : 0.0, hs_game_slow);
        hs_frames = hs_n = hs_window = hs_game = hs_game_slow = 0u;
        hs_worst = hs_game_ms = hs_window_ms = 0.0;
    }
}


/* The game's thread sampled between its waits (runtime/core/events.c): the scene it is in, the
 * alarm timer's IRQs, the movie's decoded and blitted frames, the card's reads -- this thread's
 * own heartbeat, printed whether or not a frame came, so a game stuck loading or a cutscene that
 * never begins says which of its pieces stood still. */
void khdays_beat_line(char *line, int size);
void khdays_beat_threads(char *line, int size);

/* present.log's lines reach the card here and only here: a line waits in a ring
 * (present_deko3d.cpp's log_present) and this thread writes the waiting ones to the file, telling
 * the card at most twice a second (khdays_present_log_commit) -- the console keeps what was written
 * in its cache until something commits the file system, and a game that freezes and is switched
 * off by its button takes the whole session's log with it otherwise. Off the window's thread and
 * the game's: a line written where it was asked was a wait as long as the card takes, there with
 * no pad polled, here mid-frame. */
static void *log_committer(void *unused)
{
    (void)unused;
    khdays_switch_sys_pin_spare(1, "the log's thread"); /* off core 0: the game's thread has it alone */
    while (!atomic_load(&closing)) {
        struct timespec tenth = {0, 100 * 1000 * 1000};
        nanosleep(&tenth, NULL);
        khdays_present_log_commit(0);
        khdays_switch_sys_cores_report();
        khdays_switch_sys_census(khdays_input_game_frames()); /* CPU2: every 300 frames, beside the cpu: line */
    }
    return NULL;
}

/* The console asked the game to leave -- the home menu's close, the power menu's turn-off: libnx's
 * AppletMsg_Exit, which nothing pumped before, so a game hung in a loop of its own could be
 * switched off only by holding the power button down (24 Nov: the new game's difficulty, frozen).
 * The game's thread is not waited for: one still in its frame loop ends the frame it is on in the
 * half second the log's last lines take to the card (a save is written whole, a file at a time:
 * one cut short leaves the old file), and a stalled one (events.c's stall) needs none. */
void khdays_save_sync(void); /* runtime/core/savequeue.c */
static void leave_when_asked(void)
{
    struct timespec moment = {0, 500 * 1000 * 1000};

    log_present("window: the console asks to leave, the game's frame %u", khdays_input_game_frames());
    khdays_save_sync(); /* HITCH_IO: a save still queued reaches the card first */
    nanosleep(&moment, NULL);
    khdays_present_log_commit(1); /* the card before hbmenu's */
    exit(0);
}

/* A game thread whose VBlanks stopped for good (24 Nov: the field's start, twice) is in no frame
 * loop the stall sampler can ask, and the console would not pause it for a look: the window
 * crashes the app on purpose instead, so Atmosphère's crash report (atmosphere/crash_reports)
 * holds every thread's call stack -- the stuck game's too. A loop of the window's that slept
 * more than a second (the home menu suspends the whole app) restarts the count. */
static void hang_trap(double now)
{
    static double looked_at, moved_at;
    static u32 vblanks;
    const u32 count = khdays_events_vblank_count();

    if (count == 0u || looked_at == 0.0 || now - looked_at > 1.0 || count != vblanks) {
        moved_at = now;
        vblanks = count;
    }
    looked_at = now;
    if (now - moved_at >= 15.0) {
        volatile u32 *volatile nowhere = (u32 *)(uintptr_t)8u;

        log_present("hang: no VBlank for 15 s at vblank %u: crashing for the crash report's stacks", count);
        khdays_present_log_commit(1);
        *nowhere = 0u;
    }
}

/* The theater's music's lines (movies/theater_music.c) in the session log, as the PC's window.c's. */
static void theater_music_line(const char *line)
{
    log_present("theater music: %s", line);
}

static void *window_thread(void *unused)
{
    unsigned waits = 0, presents = 0;
    double beat_at = seconds_now();
    double composed_ms = 0.0, composed_worst = 0.0; /* each composed frame's cost, this beat's */
    unsigned composed = 0;
    double package_at = seconds_now(); /* the last package's, or the last flush's */
    (void)unused;
    khdays_switch_sys_pin(1, "the window thread"); /* the game's thread keeps core 0 */
    for (;;) {
        double now;
        if (atomic_load_explicit(&closing, memory_order_relaxed)) {
            break;
        }
        if (!khdays_switch_sys_running()) {
            leave_when_asked();
        }
        now = seconds_now();
        { /* the theater's music's log lines (movies/theater_music.c), as the PC's window.c sets at
             its first redraw -- but NOT the Menu Overhaul's ways here: khdays_mod_installed caches
             its first answer and this thread starts before the game's khdays_mods_scan, so it is
             asked where a video opens (movie_hd_switch.c's khdays_hd_open_part) */
            static int logging;
            if (!logging) {
                logging = 1;
                khdays_theater_music_log_to(theater_music_line);
            }
        }
        khdays_theater_music_poll(); /* the theater's music kept for a next scene's video, or let go */
        if (now - beat_at >= 5.0) {
            char line[512];
            beat_at = now;
            khdays_beat_line(line, (int)sizeof(line));
            log_present("beat: %s", line);
            khdays_beat_threads(line, (int)sizeof(line));
            log_present("beat2: %s", line);
            /* where the window's own time went since its last word: each frame it composed (the
             * one-screen picture made of the package and shown: onescreen_switch.c,
             * present_deko3d.cpp) against all it showed and the loops that found nothing to show */
            log_present("window: %u frames composed, %.1f ms each (worst %.1f), %u presents, %u waits",
                        composed, composed != 0 ? composed_ms / (double)composed : 0.0, composed_worst,
                        presents, waits);
            composed = 0;
            composed_ms = composed_worst = 0.0;
        }
        khdays_switch_sys_load_boost_poll(); /* load_boost: nothing unless settings.ini asks */
        if (khdays_switch_sys_diagnostics()) {
            khdays_events_stall(now);
            hang_trap(now);
        } else if (khdays_switch_settings()->session_log && khdays_switch_settings()->probe_log) {
            khdays_events_hitch(); /* it stops the game's thread to look at it: only when asked for */
        }
        poll_input();
        { /* MODO CINE's chapters, the port's list (the PC's event loop feeds it every pass): the
           * buttons the game held back while the list was up */
            extern void khdays_cine_screen_buttons(uint16_t buttons);
            extern int khdays_cinelist_seen(void);
            khdays_cine_screen_buttons((uint16_t)khdays_cinelist_seen());
        }
        { /* the HD video in a movie's place (runtime/movies/movie_hd.h), as the PC's event loop:
           * its end watched for and START passed on (the game is held and reads no pad), its
           * picture shown at the display's refresh whether or not the game sends frames */
            const int movie = khdays_movie_hd_running();
            const int monologue = !movie && khdays_monologue_running();
            if (movie) {
                khdays_movie_hd_poll();
            }
            if (movie || monologue) {
                khdays_media_host_presses(khdays_host_buttons(), take_movie_taps(), monologue);
            } else {
                (void)take_movie_taps(); /* the presses kept only for a video: an old START must not pause the next */
            }
            pause_panel_sounds();
            if (khdays_movie_hd_showing()) {
                KhdaysHdPicture picture;
                /* the newest picture due, or the kept one drawn again (its overlays on time) */
                if (khdays_hd_picture_begin(&picture)) {
                    khdays_present_movie(picture.luma, picture.chroma, picture.width, picture.height,
                                         picture.pitch, picture.level, picture.time, picture.fps);
                    khdays_hd_picture_done();
                } else {
                    khdays_present_movie(NULL, NULL, 0, 0, 0, 0.0f, 0.0, 0.0);
                }
                /* the game is held behind the video: its frames pass by uncomposed, and its wake
                 * is answered at once (the next pass is the next video picture's draw) */
                if (atomic_load(&package_mailbox) & PACKAGE_FRESH) {
                    package_host = atomic_exchange(&package_mailbox, package_host) & 3;
                    khdays_skin_nx_hold(frame_packages[package_host]->list3d_serial); /* its rows stay */
                    atomic_store(&frame_finished_seq, package_seq_of[package_host]); /* never composed */
                }
                atomic_exchange(&frame_new, 0);
                ++presents;
                continue;
            }
        }
        if (atomic_load(&package_mailbox) & PACKAGE_FRESH) {
            /* the newest finished package: the swap hands the one the window held back to the
             * game, which fills it next (a package the window never got to is dropped) */
            const KhdaysFramePackage *package;
            package_host = atomic_exchange(&package_mailbox, package_host) & 3;
            khdays_skin_nx_hold(frame_packages[package_host]->list3d_serial); /* its rows stay */
            package = frame_packages[package_host];
            package_at = seconds_now();
            {
                /* what one composed frame costs the window's thread: said with the beat */
                const double at = seconds_now();
                double cost;
                hitch_split(at); /* HITCHSPLIT: counted only */
                khdays_onescreen_switch_frame(package);
                cost = (seconds_now() - at) * 1000.0;
                hs_prev_cost = cost;
                hs_prev_end = seconds_now();
                ++composed;
                composed_ms += cost;
                if (cost > composed_worst) {
                    composed_worst = cost;
                }
            }
            atomic_store(&frame_finished_seq, package_seq_of[package_host]); /* drawn and presented */
            /* with present60 the picture just made waits for a VBlank: shown now only if one has come */
            if (!khdays_switch_settings()->present60 || khdays_present_again()) {
                ++presents;
            }
        } else if (atomic_exchange(&frame_new, 0)) {
            static uint32_t shown[2 * W * H]; /* the window thread's own, never the game's */
            pthread_mutex_lock(&frame_lock);
            if (mail_write != mail_read) {
                mail_read = mail_write;
                memcpy(shown, mail[mail_read], sizeof(shown));
            }
            pthread_mutex_unlock(&frame_lock);
            khdays_present_frame(shown, shown + W * H);
            ++presents;
        } else {
            /* a tenth of a second; 5 ms while the hitch sampler watches, a frame stuck past 30 ms
             * is one no package wakes this thread for */
            /* present60 looks every 4 ms, so a display VBlank no picture went out for is caught early in it */
            khdays_switch_sys_event_wait(frame_ready, khdays_switch_settings()->present60 ? 4
                                                      : khdays_switch_settings()->session_log &&
                                                                !khdays_switch_sys_diagnostics()
                                                            ? 5
                                                            : 100);
            if (khdays_switch_settings()->present60 && khdays_present_again()) {
                ++presents; /* job 8: this VBlank's one picture, the pending new one or the last again */
            }
            if (!(atomic_load(&package_mailbox) & PACKAGE_FRESH) && seconds_now() - package_at >= 0.1) {
                package_at = seconds_now();
                /* no package for that long (a load, a pause): the picture the pipeline holds
                 * back for the next package's overlap shown now (onescreen_switch.c) */
                khdays_onescreen_switch_flush();
            }
            /* the game mails about sixty frames a second: waits that keep coming with few
             * presents between them are the mails not reaching this thread (starved), while
             * a few of them with the present's stages slow is the present itself blocking */
            if (++waits % 300 == 0) {
                log_present("window: %u waits, %u presents", waits, presents);
            }
        }
    }
    khdays_present_stop();
    khdays_present_log_commit(1); /* the present's last lines, on the card before hbmenu's */
    return NULL;
}

int khdays_host_start(void)
{
    pthread_t thread;
    if (!khdays_switch_sys_pad_init()) {
        fprintf(stderr, "host: the pad would not open\n");
        return 0;
    }
    khdays_switch_settings_load(); /* the port's own settings (profile_switch.c): read from the
     * card before any thread asks -- the window's, the pad's and the diagnostics' first reads, and the
     * present's (hd_picture: its framebuffers' size) */
    khdays_devices_switch_init(); /* the static profile (devices_switch.c) the ported screens
     * read: the language and the one-screen present, no bindings. Here, complete before the
     * game thread (reaction_command) or the window thread (the screens) first asks */
    khdays_boot_step("the graphics");
    if (!khdays_present_init()) {
        khdays_boot_step("the graphics did not start");
        return 0;
    }
    khdays_boot_step("the frame packages and the threads");
    if (khdays_switch_settings()->fast_clocks) {
        khdays_switch_sys_fast_clocks();
    }
    khdays_switch_sys_load_boost_init(); /* settings.ini load_boost (never with fast_clocks) */
    if (khdays_switch_settings()->session_log) {
        khdays_log_want(1);
        /* the game thread's second (`wait:` running against waiting, `phases:` where it went) in
         * present.log: events.c, phases.c */
        setenv("KHDAYS_PROFILE", "1", 1);
        if (khdays_switch_settings()->probe_log) {
            setenv("KHDAYS_PROFILE_TEXT", "1", 1); /* text_probe: why the unchanged-frame replay is defeated */
            setenv("KHDAYS_PROFILE_HUD", "1", 1);  /* hud_probe: the same question for the field's HUD */
        }
        setenv("KHDAYS_SECONDARY_PROFILE", "1", 1); /* the cloth's cost by step, every ten seconds */
    }
    /* the frame packages (the PC window.c's three, so neither thread waits for the other); the
     * plain two-screen mail above stays as the path before they are up, and the host's fallback */
    for (int n = 0; n < 3; ++n) {
        frame_packages[n] = (KhdaysFramePackage *)calloc(1, sizeof(KhdaysFramePackage));
        if (frame_packages[n] == NULL) {
            fprintf(stderr, "host: no memory for the frame packages\n");
            return 0;
        }
    }
    atomic_store(&package_mailbox, 2);
    atomic_store(&host_started, 1);
    log_present("window: the frame packages are up, %lu bytes each",
                (unsigned long)sizeof(KhdaysFramePackage));
    frame_ready = khdays_switch_sys_event_create();
    if (frame_ready == NULL) {
        fprintf(stderr, "host: the window's event would not be made\n");
        return 0;
    }
    khdays_switch_sys_pin(0, "the game's thread");
    khdays_switch_sys_mark_game_thread(); /* this thread runs the game's contexts: the stall sampler pauses it */
    if (khdays_switch_sys_diagnostics()) {
        void khdays_switch_trace_loads(void); /* diag_stub.c: the field scripts' loads in the log */
        khdays_switch_trace_loads();
    }
    if (pthread_create(&thread, NULL, window_thread, NULL) != 0) {
        fprintf(stderr, "host: no window thread\n");
        return 0;
    }
    pthread_detach(thread);
    if (pthread_create(&thread, NULL, log_committer, NULL) == 0) {
        pthread_detach(thread);
        khdays_boot_step("the host is up");
        khdays_present_log_async(1); /* from now a line waits for that thread, not the card */
    } else {
        log_present("host: no thread to put present.log on the card: a freeze loses its lines");
    }
    return 1;
}

void khdays_host_tell_no_data(const char *where, const char *broken)
{
    /* the missing-asset check (PORTING_PLAN.md): the game's data cannot be used, and the player
     * is told -- a TV has no console, so the display shows the same black as the PC's box does,
     * and the reason goes to the log and the session log */
    fprintf(stderr, "khdays-native: the game's data cannot be used: %s%s%s\n", where,
            broken != NULL ? ": " : "", broken != NULL ? broken : "");
    log_present("no data: the game's files cannot be used: %s%s%s", where, broken != NULL ? ": " : "", broken != NULL ? broken : "");
    khdays_present_log_commit(1); /* the game ends here with nothing on the screen */
    khdays_log("no data: %s%s%s", where, broken != NULL ? ": " : "", broken != NULL ? broken : "");
    khdays_log_close();
}

void khdays_host_close(void)
{
    khdays_textures_reload_stop(); /* hd_tex_ram_mb: the reload worker joined */
    khdays_sheets_ahead_stop();    /* sheets_ahead: its worker joined */
    atomic_store(&closing, 1);
    atomic_store(&host_started, 0); /* accept no more frames */
    khdays_switch_sys_event_set(frame_ready);
}

void khdays_host_wake(void)
{
    /* nothing is drawn but the frames themselves (no HD video of its own, no settings menu) */
}

void khdays_host_trace(const char *format, ...)
{
    /* one line, made whole first: log_present takes arguments of its own */
    char line[512];
    va_list args;

    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    log_present("%s", line);
}

void khdays_host_present(const uint32_t *upper, const uint32_t *lower)
{
    const int slot = (mail_write + 1) % 3;
    memcpy(mail[slot], upper, W * H * 4);
    memcpy(mail[slot] + W * H, lower, W * H * 4);
    pthread_mutex_lock(&frame_lock);
    mail_write = slot; /* the newest finished frame; one never taken is dropped */
    pthread_mutex_unlock(&frame_lock);
    atomic_store(&frame_new, 1);
    khdays_switch_sys_event_set(frame_ready);
}

/* The one-screen present, on unless the settings say two (see khdays_host_frame_wants). */
static int one_screen_on(void)
{
    static int checked = -1;
    if (checked < 0) {
        FILE *const flag = fopen("sdmc:/switch/khdays/twoscreens", "rb");
        if (flag != NULL) {
            fclose(flag);
            checked = 0; /* the flag wins over the file */
            log_present("window: the two-screen present asked of the SD flag");
        } else {
            checked = !khdays_switch_settings()->two_screens;
            if (!checked) {
                log_present("window: the two-screen present asked of settings.ini");
            }
        }
    }
    return checked;
}

int khdays_host_frame_wants(void)
{
    /* The one-screen composer is in (onescreen_switch.c, the window thread's stage): the wants are
     * the PC's one-screen set (host/render/gpu_present.c's khdays_present_wants with one screen
     * on: the records, the 3D list, the situation's inputs), and with them set the reference 2D
     * stops composing the screens itself -- the window composes them from the package's own
     * records instead, the same code (compose_cpu.c) the PC's GPU runs. A package the composer
     * cannot take (the fallback mail before the host is up, a want not filled) is presented the
     * reference's way by khdays_onescreen_switch_frame itself.
     *
     * The old flag sdmc:/switch/khdays/twoscreens, asked once, keeps the reference's own
     * two-screen present (the wants 0 the port ran before the composer) over what settings.ini
     * says (screens = two): a console that shows the composer wrong needs no rebuild, and no file
     * edit either, to go back. */
    /* KHDAYS_WANT_LAYER3D: the last composition showed the lower screen whole with its 3D in it (the story's
     * Panels page's card), so the software 3D draws layer3d for the compose as well (display.c's
     * draw_3d_for_next): the page lasts many frames, the first without its icons. */
    return one_screen_on() ? (KHDAYS_WANT_2D | KHDAYS_WANT_3D | KHDAYS_WANT_COMPOSITION | KHDAYS_WANT_SITUATION |
                              (khdays_onescreen_switch_lower_whole() ? KHDAYS_WANT_LAYER3D : 0))
                           : 0;
}

float khdays_host_frame_widen(void)
{
    /* 342 columns at the widescreen 16:9: the game's thread clips its 3D lists to this and the
     * window composes the picture as wide (onescreen_switch.c, gpu3d.c's target). Without the
     * one-screen present the lists stay the DS's 256, as the two screens are. */
    return one_screen_on() ? 342.0f / 256.0f : 1.0f;
}

int khdays_host_frame_scale(void)
{
    /* the game's own pictures (the mods' HD text, the KH2 HUD's) drawn at the 2D's N, as the PC's window
     * does: at 1 they were the DS's size, blurred however sharply the 2D was composed */
    const KhdaysSwitchSettings *settings = khdays_switch_settings();
    if (one_screen_on() && settings->hd_picture && settings->hd_2d) {
        return khdays_onescreen_switch_hd_scale();
    }
    return 1;
}

/* GPU skinning (host.h): the kernel's work, skin_deko3d.c. The calls are the game thread's (models.cpp
 * and its model loads); 0 tells the caller to skin on the CPU as always. */
int khdays_host_gpu_skinning(void)
{
    return khdays_switch_settings()->gpu_skinning;
}

int khdays_host_gpu_skin_translucent(void)
{
    return khdays_switch_settings()->gpu_skin_translucent;
}

int khdays_host_gpu_skin_partial(void)
{
    return khdays_switch_settings()->gpu_skin_partial;
}

int khdays_host_gpu_skin_guard(void)
{
    return khdays_switch_settings()->gpu_skin_guard;
}

int khdays_host_gpu_skin_chunks(void)
{
    return khdays_switch_settings()->gpu_skin_chunks;
}

int khdays_host_gpu_skin_runs(void)
{
    return khdays_switch_settings()->gpu_skin_runs;
}

int khdays_host_near_clip(void)
{
    return khdays_switch_settings()->near_clip;
}

int khdays_host_cull_frustum(void)
{
    return khdays_switch_settings()->cull_frustum;
}

int khdays_host_gpu_skin_mesh(const void *mesh, const void *neutral, int32_t vertices, const void *indices,
                              int32_t triangles)
{
    return khdays_skin_nx_register(mesh, neutral, vertices, indices, triangles);
}

void khdays_host_gpu_skin_forget(const void *mesh)
{
    khdays_skin_nx_forget(mesh);
}

uint32_t khdays_host_gpu_skin_room(void)
{
    return khdays_host_gpu_skinning() ? khdays_skin_nx_room() : UINT32_MAX;
}

int32_t khdays_host_gpu_skin(const void *mesh, const void *palette, int32_t joints, const void *unskinned,
                             const void *proj, const void *material, const void *lights, float side_x, float side_y,
                             float offset_x, float offset_y, float tex_w, float tex_h, int lit, int cull, int sky,
                             int vertex_alpha_blended, const float unlit_rgb[3], const void *reference,
                             int32_t vertices, int32_t triangles, const float viewport[4], uint32_t draw_attr)
{
    return khdays_skin_nx_request(mesh, palette, joints, unskinned, proj, material, lights, side_x, side_y, offset_x,
                                  offset_y, tex_w, tex_h, lit, cull, sky, vertex_alpha_blended, unlit_rgb, reference,
                                  vertices, triangles, viewport, draw_attr);
}

void khdays_host_gpu_skin_saved(double cpu_ms, int32_t vertices)
{
    khdays_skin_nx_cpu_sample(cpu_ms, vertices);
}

void khdays_host_models_shown(void)
{
    khdays_skin_nx_shown();
}

int khdays_host_graphics_flags(void)
{
    /* movies = hd (settings.ini): the HD videos play in the movies' places (movie_hd.c's state machine
     * over movie_hd_switch.c's decoder); ds keeps the game's own pictures. One screen: the composer is in,
     * and the game's one-screen fallback pages (newgame.c's language, charselect.c's DS pages) are
     * left to the window -- the composition's rules place them (onescreen.c's shapes). */
    int flags = khdays_switch_settings()->movies ? KHDAYS_HOST_MOVIES_HD : KHDAYS_HOST_MOVIES_DS;
    if (one_screen_on()) {
        flags |= KHDAYS_HOST_ONE_SCREEN;
    }
    /* the mods' models and textures: only raster3d_deko3d.c draws them (gpu3d.c leaves a mod's model
     * out), so only while the one-screen picture's 3D is the GPU's */
    const KhdaysSwitchSettings *settings = khdays_switch_settings();
    if (settings->dump_graphics) {
        flags |= KHDAYS_HOST_DUMP_GRAPHICS; /* TEXDUMP: textures.c writes each named texture once */
    }
    if (one_screen_on() && settings->hd_graphics && settings->gpu3d && !khdays_raster3d_nx_given_up()) {
        flags |= KHDAYS_HOST_HD_GRAPHICS;
    }
    /* hd_bc: the mod textures' BC blocks (.kbc) read instead of their PNGs (textures.c): only the GPU's
     * replacement path decodes them, so only while HD graphics are in */
    if ((flags & KHDAYS_HOST_HD_GRAPHICS) != 0 && settings->hd_bc) {
        flags |= KHDAYS_HOST_HD_BC;
        if (settings->hd_bc_more) {
            flags |= KHDAYS_HOST_HD_BC_MORE; /* textures.c / model_load.cpp: the refused .kbc adapted */
        }
    }
    return flags;
}

/* The one-picture mode as the overlay screens ask it (the PC's gpu_present.c answers the same
 * question): whether the window holds one composed picture. Their whole-window layouts draw
 * only then -- the two-screen present has no window of the picture's own to cover. */
int khdays_present_one_picture(void)
{
    return one_screen_on();
}

KhdaysFramePackage *khdays_host_frame_begin(void)
{
    return atomic_load(&host_started) && frame_packages[0] != NULL ? frame_packages[package_game] : NULL;
}

void khdays_host_frame_publish(KhdaysFramePackage *package)
{
    if (package != frame_packages[package_game]) {
        return;
    }
    khdays_savelist_frame_done(); /* the view as this picture shows it (docs/ai-tasks/title-load-flash.md) */
    package_seq_of[package_game] = ++frame_seq; /* the number travels with the slot to the window */
    {
        /* HITCHSPLIT: the game's own frame interval (its thread), the worst since the window's last split */
        const double now = seconds_now();
        if (hs_publish_prev > 0.0 && (now - hs_publish_prev) * 1000.0 > hs_publish_gap_worst) {
            hs_publish_gap_worst = (now - hs_publish_prev) * 1000.0;
        }
        hs_publish_prev = now;
    }
    package_game = atomic_exchange(&package_mailbox, package_game | PACKAGE_FRESH) & 3;
    khdays_switch_sys_event_set(frame_ready);
}

int khdays_host_frame_in_flight(void)
{
    return atomic_load(&frame_finished_seq) < frame_seq;
}

void khdays_host_input_take(KhdaysInputSnapshot *out)
{
    pthread_mutex_lock(&input_lock);
    *out = input;
    out->ds_buttons = khdays_press_edges_take(&edges, input.ds_buttons);
    out->ds_buttons_field = khdays_press_edges_take(&edges_field, input.ds_buttons_field);
    pthread_mutex_unlock(&input_lock);
    {
        /* each new press as the game's frame takes it: a press logged by the pad and not here never
         * reached the game; one here that the menu ignores, the game's own */
        static uint16_t taken_before;
        const uint16_t taken = (uint16_t)(out->ds_buttons & (uint16_t)~taken_before);
        if (taken != 0) {
            log_present("pad: the game takes %04x", taken);
        }
        taken_before = out->ds_buttons;
    }
}

uint16_t khdays_host_buttons(void)
{
    uint16_t held;
    pthread_mutex_lock(&input_lock);
    held = input.ds_buttons;
    pthread_mutex_unlock(&input_lock);
    return held;
}

void khdays_host_movement(int *x, int *y)
{
    pthread_mutex_lock(&input_lock);
    *x = input.move_x;
    *y = input.move_y;
    pthread_mutex_unlock(&input_lock);
}

void khdays_host_shot_soon(void)
{
    /* KHDAYS_SHOTS_HD's pictures are the PC window's; the Switch has the Capture button */
}

void khdays_host_latency_sampled(uint32_t vblank)
{
    (void)vblank; /* KHDAYS_TRACE_LATENCY's report is the PC's */
}

int khdays_host_touch(int *x, int *y)
{
    /* The touch panel reads the snapshot alone. khdays_host_input_take would take the button
     * edges too, and the panel's sampling runs many times between the pad's once-a-frame read:
     * every edge it took was a press the game's pad never saw -- the stylus turned on and the
     * buttons went dead together, the new game's difficulty select the first victim. */
    static uint32_t asks, told_at;
    uint8_t touching;
    uint16_t tx, ty;
    pthread_mutex_lock(&input_lock);
    touching = input.touching;
    tx = input.touch_x;
    ty = input.touch_y;
    pthread_mutex_unlock(&input_lock);
    if (asks == 0) {
        log_present("touch: the game's first stylus ask");
    }
    ++asks;
    if (touching && asks - told_at > 60) {
        /* the first sample of a press, and at most one a second of asks while it holds */
        told_at = asks;
        log_present("touch: the game sees the stylus at dot %u,%u (ask %u)", tx, ty, asks);
    }
    if (!touching) {
        return 0;
    }
    *x = tx;
    *y = ty;
    return 1;
}
