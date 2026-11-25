/* The console's own services, behind a plain C face: this is the ONLY file beside win32_shim.c
 * that includes <switch.h>, because libnx's types.h and the port's hal.h define the same names
 * with different underlying types (u64), and the two must never meet in one translation unit.
 * The host files that need the pad, the touch screen, or the audio output include this header
 * instead. */
#ifndef KHDAYS_SWITCH_SYS_H
#define KHDAYS_SWITCH_SYS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The pad: one standard set, updated by khdays_switch_sys_pad_update. The buttons are this
 * header's own bits (libnx's own names are only seen inside the bridge's translation unit). */
enum {
    KHDAYS_SWITCH_BTN_A = 1 << 0,
    KHDAYS_SWITCH_BTN_B = 1 << 1,
    KHDAYS_SWITCH_BTN_X = 1 << 2,
    KHDAYS_SWITCH_BTN_Y = 1 << 3,
    KHDAYS_SWITCH_BTN_PLUS = 1 << 4,
    KHDAYS_SWITCH_BTN_MINUS = 1 << 5,
    KHDAYS_SWITCH_BTN_L = 1 << 6,
    KHDAYS_SWITCH_BTN_R = 1 << 7,
    KHDAYS_SWITCH_BTN_UP = 1 << 8, /* the D-pad's */
    KHDAYS_SWITCH_BTN_DOWN = 1 << 9,
    KHDAYS_SWITCH_BTN_LEFT = 1 << 10,
    KHDAYS_SWITCH_BTN_RIGHT = 1 << 11,
    KHDAYS_SWITCH_BTN_ZL = 1 << 12,
    KHDAYS_SWITCH_BTN_ZR = 1 << 13,
    KHDAYS_SWITCH_BTN_STICK_R = 1 << 14, /* the right stick's click */
    KHDAYS_SWITCH_BTN_LSTICK_UP = 1 << 15, /* the left stick pushed that way */
    KHDAYS_SWITCH_BTN_LSTICK_DOWN = 1 << 16,
    KHDAYS_SWITCH_BTN_LSTICK_LEFT = 1 << 17,
    KHDAYS_SWITCH_BTN_LSTICK_RIGHT = 1 << 18,
};
int khdays_switch_sys_pad_init(void);
void khdays_switch_sys_pad_update(void);
uint64_t khdays_switch_sys_pad_buttons(void);
void khdays_switch_sys_pad_stick(int which, int32_t *x, int32_t *y);

/* The touch screen: where the finger is, in the display's pixels (count 0 when none). */
int khdays_switch_sys_touch(int32_t *x, int32_t *y);

/* The audio output (audout: PCM16 stereo at 48 kHz). The buffers are the caller's, appended
 * whole; khdays_switch_sys_audout_wait returns how many came back (0 when none did). The
 * service is started once the queue holds its lead, and its own view of playback -- played
 * samples, buffers held, refused appends -- is read for the health line. */
int khdays_switch_sys_audout_open(void);
int khdays_switch_sys_audout_start(void);
int khdays_switch_sys_audout_append(const void *samples, size_t bytes);
int khdays_switch_sys_audout_wait(int timeout_ms);
void khdays_switch_sys_audout_health(unsigned long long *played, unsigned *in_flight,
                                     unsigned *fails);

/* One MS-style auto-reset event (win32_shim.c's, for the window's own waits). */
/* Moves the calling thread to CPU core `core` (0-2 are the application's), says so in the log under
 * `who`; the core it then runs on, or -1. */
int khdays_switch_sys_pin(int core, const char *who);
/* Raises the calling thread's priority `steps` above the one it has (a lower number is higher on
 * Horizon), said in the log under `who`. */
void khdays_switch_sys_raise(int steps, const char *who);
/* 1 when sdmc:/switch/khdays/diagnostics exists: the hang trap, the stall sampler and the script
 * traces run only then. Looked for once (the first call, from khdays_host_start, before any thread). */
int khdays_switch_sys_diagnostics(void);

void *khdays_switch_sys_event_create(void);
void khdays_switch_sys_event_set(void *event);
int khdays_switch_sys_event_wait(void *event, unsigned timeout_ms);

/* Whether the console lets the game go on: 0 once it asked the application to leave (the home
 * menu's close, the power menu's turn-off), from then on. */
int khdays_switch_sys_running(void);

/* The thread the game runs on (all its contexts switch on it): called on that thread. */
void khdays_switch_sys_mark_game_thread(void);

/* Pauses the game's thread, hands `look` its registers while it stands -- regs[0] the pc, [1] the
 * link register, [2] the frame pointer, [3] the stack pointer, [4..8] x19..x23 -- and lets it run
 * again. A thread that stalls anywhere (a lock, a loop that never touches the registers) is read
 * this way. 0 when the console would not pause or read it. */
int khdays_switch_sys_inspect_game(void (*look)(const unsigned long long *regs, void *user), void *user);

#ifdef __cplusplus
}
#endif

#endif
