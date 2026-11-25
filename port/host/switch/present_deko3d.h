/* The present on the Switch, on deko3d: the interface window_switch.c drives. One thread only. */
#ifndef KHDAYS_PRESENT_DEKO3D_H
#define KHDAYS_PRESENT_DEKO3D_H

#ifdef __cplusplus
extern "C" {
#endif

/* Brings the console's display up: the window's resolution (720p handheld, 1080p docked) is
 * taken as the console gives it. Returns 0 (and says why on stderr) when it cannot. */
int khdays_present_init(void);

/* Shows a finished frame: both screens, 256x192 each, 0x00RRGGBB rows, copied. Draws the whole
 * picture (the two screens over a black backdrop) and waits for the display's refresh. */
void khdays_present_frame(const void *upper, const void *lower);

/* Shows the one-screen picture instead: `columns` x 192 of 0x00RRGGBB rows, kept whole and
 * centred over the backdrop (as wide a fit as the display gives it). One thread only, as
 * khdays_present_frame. */
void khdays_present_one(const void *picture, int columns);

/* The display's size, for the input's touch mapping. */
int khdays_present_width(void);
int khdays_present_height(void);

/* Where each screen is on the display, in pixels (top-left of each). */
void khdays_present_screen_rect(int screen, int *x, int *y, int *w, int *h);

/* Waits until the display is done with everything submitted (nothing after, by design). */
void khdays_present_stop(void);

/* Puts present.log's lines on the card (log_present's): the waiting ones go to the file each call,
 * and the card is told of them when `force` is not 0, or at most twice a second otherwise. Returns
 * 1 when the card was told.
 *
 * The file itself is asked for: with sdmc:/switch/khdays/diagnostics_once on the card a session's
 * lines go to sdmc:/switch/khdays/present.log as they used to, and without it (the default) nothing
 * of this port writes to the card -- the lines reach stderr alone, and a card that holds no flag
 * is never written, so a session's freeze cannot leave half a file behind. The flag is looked for
 * once, before the first line; present.log is appended to, never emptied, and a card that keeps it
 * keeps it until the file is removed. */
int khdays_present_log_commit(int force);

/* The committer's thread is up (window_switch.c's log_committer): from this on a line of
 * log_present only waits in a ring, and that thread writes it and tells the card -- no thread
 * that runs the game or the screen waits on the card for a line. Before it, and if it never
 * comes, a line writes itself. */
void khdays_present_log_async(int on);

#ifdef __cplusplus
}
#endif

#endif
