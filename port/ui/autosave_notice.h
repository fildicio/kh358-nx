/* The notice of an autosave: a port addition (runtime/menus/autosave.h). */
#ifndef KHDAYS_UI_AUTOSAVE_NOTICE_H
#define KHDAYS_UI_AUTOSAVE_NOTICE_H

#ifdef __cplusplus
extern "C" {
#endif

/* Called by the HUD's emit at every VBlank: for three seconds after an autosave is written or fails,
 * the element "hud.autosave": its words (the file's number in them) at the upper screen's top left, in
 * the game's 8-dot font, white with a black edge. */
void khdays_ui_autosave_notice_emit(void);
/* Called once per VBlank beside the HUD's other frame hooks: takes the notices as they are written,
 * and marks the HUD part when the notice comes up or has been up its three seconds (its emit can be
 * replayed unchanged while it shows, so the going must be told apart). */
void khdays_ui_autosave_notice_frame(unsigned frame);

#ifdef __cplusplus
}
#endif

#endif
