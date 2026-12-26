/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The three logos before the title, which the DS never lets go: START or A fades out the one that shows and passes
 * the others in the dark (the Switch's). Each logo's own first frame still runs -- it hands over its picture, the
 * third's also a part of the title's -- and the saves are read after them as always. */
#ifndef KHDAYS_LOGO_SKIP_H
#define KHDAYS_LOGO_SKIP_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* A logo's frame counter for its next frame: what the game has, or on to its fade-out from the same brightness.
 * `first`: the logo the press came at; the ones after it are not lit at all. */
int khdays_logo_skip_counter(int counter, int first);

/* The game's thread, each game frame (input.c). `logo`: 1..3 while one shows (khdays_link_title_logo), else 0;
 * `counter`: its frame counter; `buttons`: the DS's, as the game gets them. */
void khdays_logo_skip_frame(int logo, volatile int32_t *counter, uint16_t buttons);

/* The setting skip_logos (host/switch/profile_switch.c): 1 always, 0 at a press. */
int khdays_settings_skip_logos(void);

#ifdef __cplusplus
}
#endif

#endif
