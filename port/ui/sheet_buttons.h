/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* A mod's HUD sheet with another console's buttons baked in: the player's own button icons drawn over them
 * when the sheet is read (sheet_buttons.c; runtime/mods/tiles2d.c calls it on the Switch). */
#ifndef KHDAYS_UI_SHEET_BUTTONS_H
#define KHDAYS_UI_SHEET_BUTTONS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* `texels`: the tile sheet `name` ("<file>[#<entry>]/chr/<n>") in colour, `width` x `height`, one RGBA word
 * a texel (R in the low byte). On the known sheet, each disc's coloured symbol is painted out in the disc's
 * colour and `icon_of(button)`'s icon (RGBA rows) drawn there. Returns the discs replaced (0: not that sheet,
 * or no disc found). */
int khdays_sheet_buttons_apply(const char *name, uint32_t *texels, int width, int height,
                               const uint8_t *(*icon_of)(int button, int *width, int *height));

#ifdef __cplusplus
}
#endif

#endif
