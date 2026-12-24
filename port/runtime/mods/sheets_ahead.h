/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* sheets_ahead (settings.ini): the mods' HD 2D sheets (tiles2d.c) read before they are shown. A sheet was found, read
 * from the card and decoded inside the frame that first showed it, on the game's thread: some 45 ms a million pixels
 * (22 Dec: 53-60 ms at the first pause, 190 ms and more at the HUD's, 331 ms at the mission's results). It is begun
 * instead when the game loads the file that holds it, by a worker on core 2; the frame that shows it takes the
 * finished picture, or waits for one being read. Never drawn later than before: a sheet the worker has not begun is
 * read by the frame, as with the setting off. */
#ifndef KHDAYS_SHEETS_AHEAD_H
#define KHDAYS_SHEETS_AHEAD_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct KhdaysSheetPicture {
    uint32_t *texels; /* RGBA, or a palette index each when `indexed`; the taker's to free() */
    int width, height, indexed;
    char path[260];    /* the mod's file; empty: no mod has one */
    const char *error; /* why a file that is there gave no texels (NULL: it did) */
} KhdaysSheetPicture;

/* The game's thread: the game loaded `file` (as origin.c names it). Only the 2D's own files are followed. */
void khdays_sheets_ahead_loaded(const char *file);

/* The game's thread: sheet `name`'s picture from a mod, the worker's or read now. 1 with texels, else 0. */
int khdays_sheets_ahead_picture(const char *name, KhdaysSheetPicture *out);

/* The host closing: the worker joined; later asks read on the caller. */
void khdays_sheets_ahead_stop(void);

#ifdef __cplusplus
}
#endif

#endif
