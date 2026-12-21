/* A room entered while a message is still on the screen.
 *
 * The field's room change keeps its black wipe closed until Ov022_StateWaitForAction has posted the room's own
 * line, and Ov002_PostCrawlScoreLine posts nothing while a message panel is open: an objective cleared at a door
 * kept the next room black for the whole message (21 Dec hardware: 7.6 s). Here the room opens at once and its
 * line is posted from the field's own state when the panel is idle again: the same text, later. */
#ifndef KHDAYS_ROOM_LINE_H
#define KHDAYS_ROOM_LINE_H

#ifdef __cplusplus
extern "C" {
#endif

/* Ov022_StateWaitForAction, each frame: which of its waits holds the room (counted, logged past a second). */
void khdays_room_line_wait(unsigned flags);
/* In Ov002_PostCrawlScoreLine's place there: 1 when the room may open (its line posted, or kept for later). */
int khdays_room_line_post(int index);
/* Ov022_StateGameplayHub, each frame it runs: a kept line posted once the panel is idle. */
void khdays_room_line_tick(unsigned flags);

#ifdef __cplusplus
}
#endif
#endif
