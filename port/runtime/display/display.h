/* The two screens at each VBlank (display.c). */
#ifndef KHDAYS_DISPLAY_H
#define KHDAYS_DISPLAY_H

#include "../../hal/hal.h"

/* Reads KHDAYS_SHOTS ("FRAME FRAME ...": save both screens of those frames
 * as KHDAYS_SHOT_DIR/frame_NNNNN.bmp, default directory "shots"). */
void khdays_display_init(void);
/* HUDSLOW: the not-live HUD pictures drawn each Nth frame (1: every frame) */
void khdays_display_set_hud_slow_every(int every);

/* F12 (the window's thread): the frame two VBlanks on saved to <saves>/marks/ with engine A's
 * layer registers and the pause's pieces in the session log. */
void khdays_display_mark(void);

/* VBlank begins: the frame just drawn, from the state the game left for it. */
void khdays_display_vblank(u32 frame);
/* Engine A's screen at this VBlank into the swap history (khdays_display_vblank does it itself); and
 * whether it swapped in the last 8 VBlanks (roxas_only.h). */
void khdays_display_note_swap(void);
int khdays_display_engine_alternating(void);

/* Moves by one with each new 3D picture shown (the game's SwapBuffers): how many the player saw in a
 * time. */
u32 khdays_display_3d_serial(void);

/* Called when VRAM is remapped: all pages must be tracked on the next frame. */
void khdays_display_vram_remapped(void);

#endif
