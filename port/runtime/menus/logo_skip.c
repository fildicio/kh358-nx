/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The logos before the title passed at a press (logo_skip.h). */
#include "logo_skip.h"

#include "../../host/app/host.h"
#include "../core/session_log.h"
#include "../scripts/screens.h"
#include "language_menu.h"

#include <stddef.h>

int khdays_rom_language(int language); /* core/rom.cpp: the one the card has for it */

#define BUTTON_A 0x0001u
#define BUTTON_START 0x0008u

/* Ov000_LogoFadeState (2 and 3 alike), by its counter: 0 its picture handed over; below FULL the master brightness
 * comes up, 16 - counter / 2; to LAST_FULL it stays; then (counter - LAST_FULL) / 2 down, and past DARK the next. */
#define FULL 0x20
#define LAST_FULL 0x3a
#define DARK 0x5a
#define FASTER 2 /* the fade-out's frames passed over at each one, besides its own */

/* by the language, the game's order; the Switch's + is START */
static const char *const PRESS[6] = {"",
                                     "Press + to skip",
                                     "Appuyez sur + pour passer",
                                     "+ drücken zum Überspringen",
                                     "Premi + per saltare",
                                     "Pulsa + para omitir"};

int khdays_logo_skip_counter(int counter, int first)
{
    if (counter <= 0 || counter > DARK) {
        return counter; /* its first frame, or over already */
    }
    if (!first) {
        return DARK + 1;
    }
    if (counter < FULL) {
        counter = LAST_FULL + (FULL - counter); /* as bright on the way down as it was on the way up */
    } else if (counter < LAST_FULL) {
        counter = LAST_FULL;
    }
    counter += FASTER;
    return counter > DARK + 1 ? DARK + 1 : counter;
}

void khdays_logo_skip_frame(int logo, volatile int32_t *counter, uint16_t buttons)
{
    static uint16_t held = 0xffff; /* a button held since before the game is no press */
    static int from;               /* the logo the press came at, 0 before */
    static int asked;
    const uint16_t pressed = (uint16_t)(buttons & ~held);
    held = buttons;
    if (logo < 1 || logo > 3 || counter == NULL) {
        if (asked) {
            asked = 0;
            khdays_screens_notice(NULL, NULL);
        }
        from = 0;
        return;
    }
    if (from == 0) {
        if (khdays_settings_skip_logos()) {
            from = -1; /* none is lit */
        } else if (pressed & (BUTTON_A | BUTTON_START)) {
            from = logo;
            khdays_log("logos: passed at logo %d, its frame %d", logo, (int)*counter);
        }
    }
    if (from == 0) {
        if (!asked) {
            int language = khdays_rom_language(khdays_settings_game_language());
            if (language < 1 || language > 5) {
                language = 1;
            }
            asked = 1;
            khdays_screens_notice(PRESS[language], khdays_language_layout());
        }
        return;
    }
    if (asked) {
        asked = 0;
        khdays_screens_notice(NULL, NULL);
    }
    {
        /* the fade-out goes on from where the last frame left it, not again from the way up */
        const int now = (int)*counter, next = khdays_logo_skip_counter(now, logo == from);
        if (next != now) {
            *counter = next;
        }
    }
}
