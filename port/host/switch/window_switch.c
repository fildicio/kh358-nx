/* host.h on the Switch: the window is the console's display, drawn by present_deko3d.cpp, and
 * the input is the pad and the touch screen (switch_sys.c's bridge to libnx). The shape mirrors
 * the PC's window.c: the game's thread hands finished frames over and reads the input through a
 * lock, a thread of its own polls the pad and the touch screen, publishes each snapshot, and
 * presents each newest frame at the display's refresh. */
#include "../app/host.h"
#include "../app/press_edges.h"
#include "../render/two_screens.h"
#include "present_deko3d.h"
#include "switch_sys.h"
#include "../../runtime/input/input.h"
#include "../../runtime/core/session_log.h"
#include "../../runtime/display/frame_package.h"

#include <pthread.h>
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

#define W 256
#define H 192

/* The latest snapshot and the presses since it, as the PC's window keeps them. */
static pthread_mutex_t input_lock = PTHREAD_MUTEX_INITIALIZER;
static KhdaysInputSnapshot input;
static KhdaysPressEdges edges;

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

/* The DS's buttons from the pad's: the Switch's diamond is the DS's, button for button
 * (A east, B south, X north, Y west). */
static uint16_t pad_buttons(uint64_t down)
{
    uint16_t keys = 0;
    if (down & KHDAYS_SWITCH_BTN_A) {
        keys |= KHDAYS_KEY_A;
    }
    if (down & KHDAYS_SWITCH_BTN_B) {
        keys |= KHDAYS_KEY_B;
    }
    if (down & KHDAYS_SWITCH_BTN_X) {
        keys |= KHDAYS_KEY_X;
    }
    if (down & KHDAYS_SWITCH_BTN_Y) {
        keys |= KHDAYS_KEY_Y;
    }
    if (down & KHDAYS_SWITCH_BTN_PLUS) {
        keys |= KHDAYS_KEY_START;
    }
    if (down & KHDAYS_SWITCH_BTN_MINUS) {
        keys |= KHDAYS_KEY_SELECT;
    }
    if (down & KHDAYS_SWITCH_BTN_R) {
        keys |= KHDAYS_KEY_R;
    }
    if (down & KHDAYS_SWITCH_BTN_L) {
        keys |= KHDAYS_KEY_L;
    }
    if (down & KHDAYS_SWITCH_BTN_RIGHT) {
        keys |= KHDAYS_KEY_RIGHT;
    }
    if (down & KHDAYS_SWITCH_BTN_LEFT) {
        keys |= KHDAYS_KEY_LEFT;
    }
    if (down & KHDAYS_SWITCH_BTN_UP) {
        keys |= KHDAYS_KEY_UP;
    }
    if (down & KHDAYS_SWITCH_BTN_DOWN) {
        keys |= KHDAYS_KEY_DOWN;
    }
    return keys;
}

/* The stylus on the lower screen: the touch panel's pixels mapped into the screen's rectangle. */
static void touch_state(uint16_t *x, uint16_t *y, uint8_t *touching)
{
    int32_t touch_x, touch_y;
    int rx, ry, rw, rh;
    *touching = 0;
    *x = *y = 0;
    if (!khdays_switch_sys_touch(&touch_x, &touch_y)) {
        return;
    }
    khdays_present_screen_rect(1, &rx, &ry, &rw, &rh);
    if (rw <= 0 || rh <= 0) {
        return;
    }
    *x = (uint16_t)((int)touch_x - rx) * W / (uint16_t)rw;
    *y = (uint16_t)((int)touch_y - ry) * H / (uint16_t)rh;
    if (*x >= W || *y >= H) {
        *x = *y = 0;
        return;
    }
    *touching = 1;
}

/* Polls the pad and the touch screen, publishes the snapshot. */
static void poll_input(void)
{
    KhdaysInputSnapshot snapshot;
    int32_t sticks[2][2];
    khdays_switch_sys_pad_update();
    memset(&snapshot, 0, sizeof(snapshot));
    snapshot.ds_buttons = pad_buttons(khdays_switch_sys_pad_buttons());
    snapshot.ds_buttons_field = snapshot.ds_buttons; /* no field bindings of its own here */
    khdays_switch_sys_pad_stick(0, &sticks[0][0], &sticks[0][1]);
    khdays_switch_sys_pad_stick(1, &sticks[1][0], &sticks[1][1]);
    for (int s = 0; s < 2; ++s) {
        snapshot.sticks[s][0] = (int16_t)sticks[s][0];
        snapshot.sticks[s][1] = (int16_t)sticks[s][1];
    }
    touch_state(&snapshot.touch_x, &snapshot.touch_y, &snapshot.touching);
    pthread_mutex_lock(&input_lock);
    khdays_press_edges_note(&edges, input.ds_buttons, snapshot.ds_buttons);
    input = snapshot;
    pthread_mutex_unlock(&input_lock);
}

/* The window's thread: presents each newest frame at the display's refresh, and keeps the pad
 * and the touch screen read even when the game sends none. */
static double seconds_now(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (double)now.tv_sec + (double)now.tv_nsec / 1.0e9;
}

/* The game's thread sampled between its waits (runtime/core/events.c): the scene it is in, the
 * alarm timer's IRQs, the movie's decoded and blitted frames, the card's reads -- this thread's
 * own heartbeat, printed whether or not a frame came, so a game stuck loading or a cutscene that
 * never begins says which of its pieces stood still. */
void khdays_beat_line(char *line, int size);
void khdays_beat_threads(char *line, int size);

static void *window_thread(void *unused)
{
    unsigned waits = 0, presents = 0;
    double beat_at = seconds_now();
    (void)unused;
    for (;;) {
        if (atomic_load_explicit(&closing, memory_order_relaxed)) {
            break;
        }
        {
            const double now = seconds_now();
            if (now - beat_at >= 5.0) {
                char line[512];
                beat_at = now;
                khdays_beat_line(line, (int)sizeof(line));
                log_present("beat: %s", line);
                khdays_beat_threads(line, (int)sizeof(line));
                log_present("beat2: %s", line);
            }
        }
        poll_input();
        if (atomic_load(&package_mailbox) & PACKAGE_FRESH) {
            /* the newest finished package: the swap hands the one the window held back to the
             * game, which fills it next (a package the window never got to is dropped) */
            const KhdaysFramePackage *package;
            package_host = atomic_exchange(&package_mailbox, package_host) & 3;
            package = frame_packages[package_host];
            khdays_onescreen_switch_frame(package);
            ++presents;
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
            khdays_switch_sys_event_wait(frame_ready, 100); /* a tenth of the DS's frames */
            /* the game mails about sixty frames a second: waits that keep coming with few
             * presents between them are the mails not reaching this thread (starved), while
             * a few of them with the present's stages slow is the present itself blocking */
            if (++waits % 300 == 0) {
                log_present("window: %u waits, %u presents", waits, presents);
            }
        }
    }
    khdays_present_stop();
    return NULL;
}

int khdays_host_start(void)
{
    pthread_t thread;
    if (!khdays_switch_sys_pad_init()) {
        fprintf(stderr, "host: the pad would not open\n");
        return 0;
    }
    if (!khdays_present_init()) {
        return 0;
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
    if (pthread_create(&thread, NULL, window_thread, NULL) != 0) {
        fprintf(stderr, "host: no window thread\n");
        return 0;
    }
    pthread_detach(thread);
    return 1;
}

void khdays_host_tell_no_data(const char *where, const char *broken)
{
    /* the missing-asset check (PORTING_PLAN.md): the game's data cannot be used, and the player
     * is told -- a TV has no console, so the display shows the same black as the PC's box does,
     * and the reason goes to the log and the session log */
    fprintf(stderr, "khdays-native: the game's data cannot be used: %s%s%s\n", where,
            broken != NULL ? ": " : "", broken != NULL ? broken : "");
    khdays_log("no data: %s%s%s", where, broken != NULL ? ": " : "", broken != NULL ? broken : "");
    khdays_log_close();
}

void khdays_host_close(void)
{
    atomic_store(&closing, 1);
    atomic_store(&host_started, 0); /* accept no more frames */
    khdays_switch_sys_event_set(frame_ready);
}

void khdays_host_wake(void)
{
    /* nothing is drawn but the frames themselves (no HD video of its own, no settings menu) */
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

/* The one-screen present, on unless the SD flag says no (see khdays_host_frame_wants). */
static int one_screen_on(void)
{
    static int checked = -1;
    if (checked < 0) {
        checked = fopen("sdmc:/switch/khdays/twoscreens", "rb") == NULL;
        if (!checked) {
            log_present("window: the two-screen present asked of the SD flag");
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
     * sdmc:/switch/khdays/twoscreens, asked once, keeps the reference's own two-screen present
     * (the wants 0 the port ran before the composer): a console that shows the composer wrong
     * needs no rebuild to go back. */
    return one_screen_on() ? (KHDAYS_WANT_2D | KHDAYS_WANT_3D | KHDAYS_WANT_COMPOSITION | KHDAYS_WANT_SITUATION)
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
    return 1;
}

int khdays_host_graphics_flags(void)
{
    /* the DS's own movies; the HD videos' decoder is not the PC's. One screen: the composer is in,
     * and the game's one-screen fallback pages (newgame.c's language, charselect.c's DS pages) are
     * left to the window -- the composition's rules place them (onescreen.c's shapes). */
    return one_screen_on() ? (KHDAYS_HOST_MOVIES_DS | KHDAYS_HOST_ONE_SCREEN) : KHDAYS_HOST_MOVIES_DS;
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
    package_game = atomic_exchange(&package_mailbox, package_game | PACKAGE_FRESH) & 3;
    khdays_switch_sys_event_set(frame_ready);
}

void khdays_host_input_take(KhdaysInputSnapshot *out)
{
    pthread_mutex_lock(&input_lock);
    *out = input;
    out->ds_buttons = khdays_press_edges_take(&edges, input.ds_buttons);
    out->ds_buttons_field = out->ds_buttons;
    pthread_mutex_unlock(&input_lock);
}

uint16_t khdays_host_buttons(void)
{
    uint16_t held;
    pthread_mutex_lock(&input_lock);
    held = input.ds_buttons;
    pthread_mutex_unlock(&input_lock);
    return held;
}

void khdays_host_latency_sampled(uint32_t vblank)
{
    (void)vblank; /* KHDAYS_TRACE_LATENCY's report is the PC's */
}

int khdays_host_touch(int *x, int *y)
{
    KhdaysInputSnapshot snapshot;
    khdays_host_input_take(&snapshot);
    if (!snapshot.touching) {
        return 0;
    }
    *x = snapshot.touch_x;
    *y = snapshot.touch_y;
    return 1;
}
