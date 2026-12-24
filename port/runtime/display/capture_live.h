/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* capture_live (the Switch's): a scene that shows its own display capture is shown live.
 * The game blends its camera shots by capturing engine A's picture into a VRAM bank at every frame and showing that
 * bank (the VRAM display mode) in place of its layers. The bank is written by the software 3D: the DS's width, 40 ms
 * a picture, and without any model a mod draws (gpu3d.c leaves KHDAYS_G3D_MOD out) -- with an HD world, black: the
 * Darkside's cutscene (15-21 Dec). The PC's window takes the capture again at its own size (gfx_render.c); here
 * engine A's layers and its 3D are shown themselves while the captures go on: the shot is right, its blend with the
 * shot before is a cut.
 * Pure: display.c gives the registers. */
#ifndef KHDAYS_CAPTURE_LIVE_H
#define KHDAYS_CAPTURE_LIVE_H

#include <stdint.h>

#define CAPTURE_LIVE_RECENT 8u /* VBlanks a bank's last capture counts as going on (the game's 30 or 20 a second) */

typedef struct KhdaysCaptureLive {
    uint32_t armed_at[4]; /* the VBlank of each bank's last whole capture of engine A's layers, + 1 (0: none) */
    uint8_t stale;        /* banks whose last capture was not written (a bit each) */
} KhdaysCaptureLive;

/* Whether `cnt` (DISPCAPCNT) takes engine A's whole picture, layers and 3D, into a bank at its start. */
static inline int khdays_capture_live_whole(uint32_t cnt)
{
    return (cnt & 0x80000000u) != 0u && ((cnt >> 20) & 3u) == 3u && ((cnt >> 18) & 3u) == 0u &&
           (cnt & (1u << 24)) == 0u && ((cnt >> 29) & 3u) != 1u && (cnt & 31u) != 0u;
}

/* The VRAM display's bank with engine A's 3D there to show instead; -1: not such a frame. */
static inline int khdays_capture_live_bank(uint32_t dispcnt)
{
    return ((dispcnt >> 16) & 3u) == 2u && (dispcnt & 0x108u) == 0x108u && (dispcnt & 0x80u) == 0u
               ? (int)((dispcnt >> 18) & 3u)
               : -1;
}

/* At VBlank `now`, before anything is drawn: 1 when engine A's layers are to be shown instead of the bank.
 * `intact`: the bank still holds what its last written capture put there (nothing else was loaded into it). */
static inline int khdays_capture_live_step(KhdaysCaptureLive *s, uint32_t now, uint32_t dispcnt, uint32_t cnt, int intact)
{
    const int bank = khdays_capture_live_bank(dispcnt);
    int live = 0;
    if (bank >= 0) {
        if (!intact) {
            s->stale &= (uint8_t)~(1u << bank);
        }
        live = intact && ((s->stale >> bank & 1u) != 0u ||
                          (s->armed_at[bank] != 0u && now + 1u - s->armed_at[bank] <= CAPTURE_LIVE_RECENT));
    }
    if (khdays_capture_live_whole(cnt)) {
        s->armed_at[(cnt >> 16) & 3u] = now + 1u;
    }
    return live;
}

/* Whether this VBlank's capture need not be written: it goes into the bank shown, and that is shown live. */
static inline int khdays_capture_live_skip(KhdaysCaptureLive *s, int live, uint32_t dispcnt, uint32_t cnt)
{
    const int bank = khdays_capture_live_bank(dispcnt);
    if (!live || !khdays_capture_live_whole(cnt) || (int)((cnt >> 16) & 3u) != bank) {
        return 0;
    }
    s->stale |= (uint8_t)(1u << bank);
    return 1;
}

static inline void khdays_capture_live_written(KhdaysCaptureLive *s, int bank)
{
    s->stale &= (uint8_t)~(1u << bank);
}

#endif
