/* DECODE_AHEAD: the 3D's HD replacement pictures (a mod's PNGs drawn instead of the game's textures,
 * textures.c) decoded when the game file's textures load into a bank (texture_banks.c close), on a
 * worker thread -- not at each texture's first draw, where their 17-52 ms decodes were the 30 fps
 * tail's bursts (docs/ai-tasks/decode-bursts.md). The draw path is unchanged: png_io.c's
 * kept-picture list answers its khdays_png_read with the bytes decoded here (the same stb_image
 * decode of the same file, byte for byte). decode_ahead = off: none of this runs. */
#ifndef KHDAYS_DECODE_AHEAD_H
#define KHDAYS_DECODE_AHEAD_H

#ifdef __cplusplus
extern "C" {
#endif

/* The texture bank's file's textures just loaded (the game's thread): the mod's replacement PNGs
 * for them decoded on a worker of its own, at most decode_ahead_mb of them (past the cap the
 * texture decodes at its first draw as before). `file` is the bank's upload's origin name; NULL or
 * a file already taken does nothing. */
void khdays_decode_ahead_file(const char *file);

/* What it did in the window that just ran (compose2d_deko3d.c's 300-frame line), under its ab
 * `label`: the pictures decoded ahead, their bytes, and the ones the cap left to first draw. */
void khdays_decode_ahead_stats_log(const char *label);

/* Wait until every queued decode has run (the host tests' own; nothing in the game waits). */
void khdays_decode_ahead_flush(void);

#ifdef __cplusplus
}
#endif

#endif
