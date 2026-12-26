/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The title's language list (the Switch's: the PC has it in its settings menu): the title's prompt
 * (scripts/screens.h) opens it with Y, and the language chosen is kept for the game's next start. Nothing
 * changes while the game runs: its text, the HD pictures and the voices' files are read in one language. */
#ifndef KHDAYS_LANGUAGE_MENU_H
#define KHDAYS_LANGUAGE_MENU_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The game's thread, each game frame before khdays_scripts_buttons (input.c). `title_idle`: the title's
 * menu waits for the player. */
void khdays_language_menu_frame(int title_idle);

/* Its layout's file, "" without (the plain look): looked for at the first call. */
const char *khdays_language_layout(void);

/* The host's (host/switch/profile_switch.c). The one kept: 0 the console's, 1..5. */
int khdays_settings_language_kept(void);
/* The console's own, 1..5 (English when the game has not got it). */
int khdays_settings_language_console(void);
/* Kept for the next start; 0 when the card could not take it. */
int khdays_settings_language_keep(int language);

#ifdef __cplusplus
}
#endif

#endif
