/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* hitch_io (host/switch settings.ini): the save's file writes taken off the game's thread.
 *
 * The game's save is the in-memory backup (arm7.c); the SD card's file is its copy. Written at the
 * save action on the game's thread, the card's write (fsync, renames, fsdevCommitDevice) held the frame
 * for tens of ms. With hitch_io on, khdays_save_write copies the bytes and a writer thread writes them
 * with the same atomic write (host/app/files.h: temp, rename), in the order they were queued; a write
 * not yet begun for a path is replaced by a newer one for it (coalescing: the latest data wins, an
 * older one is never written after a newer). Whoever reads those files back (khdays_save_sync) waits
 * for the queue to empty first; the app's exit and the console's focus loss flush it. */
#ifndef KHDAYS_SAVEQUEUE_H
#define KHDAYS_SAVEQUEUE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 1 once the bytes are safe to forget by the caller: written (hitch_io off, or the queue could not
 * take them) or queued (hitch_io on: the file follows; a failure there is logged and retried, never
 * hidden). 0: the synchronous write failed (the game is told its save failed, as before). */
int khdays_save_write(const char *path, const void *data, size_t size);

/* Waits until every queued write is done (a write that fails then is given up, and logged). A
 * no-op when nothing is queued: cheap to call before a read of a save file. */
void khdays_save_sync(void);

/* The statistics line for the last 300 frames, counters reset: always 1 (the line filled; the caller asks
 * only when the setting is on or ab, the sync writes are counted too). The Switch's compose loop logs it every 300 frames. */
int khdays_save_stats_line(char *line, size_t room);

/* counters the Switch's host and the HD scene prefetch add to (the log line's) */
extern volatile int khdays_hitch_io;           /* 0 off, 1 on (ab sets it per window) */
extern volatile unsigned khdays_hitch_hd_waits; /* HD scene opens the game's thread waited for, or opened behind it */
extern volatile unsigned khdays_hitch_hd_hits;  /* of the opens behind it, ones open before the fade was over */
extern volatile double khdays_hitch_hd_wait_ms; /* the time those took */
extern volatile unsigned khdays_hitch_slot_cached, khdays_hitch_slot_read; /* slot files kept / read from the card */

#ifdef __cplusplus
}
#endif

#endif
