/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* hitch_text: the HD-text and KH2-art work taken off the game thread's hot path (setting hitch_text =
 * off|on|ab). Plain C, no runtime headers (they pull hal.h, which clashes with libnx). */
#ifndef KHDAYS_HITCH_TEXT_H
#define KHDAYS_HITCH_TEXT_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* 0 = off, 1 = on. profile_switch.c sets it (ab: compose2d's turn flips it). */
extern volatile int khdays_hitch_text;

enum { KHT_TILE_HIT, KHT_TILE_MISS, KHT_FONT_HIT, KHT_FONT_MISS, KHT_ART_PRELOADED, KHT_ART_SYNC, KHT_LETTERS, KHT_SHOP, KHT_COUNTERS };
/* LETTERS: the letters the game drew, taken for the HD text; SHOP: the Moogle Shop's list drawn again (its rows, the
 * description under them, all of it), a run each frame it is open (runtime/menus/shop.c) */
enum { KHT_MS_GLYPH, KHT_MS_FONT, KHT_MS_ART, KHT_MS_LETTERS, KHT_MS_SHOP_ROWS, KHT_MS_SHOP_ABOUT, KHT_MS_SHOP, KHT_TIMERS };

uint64_t khdays_hitch_now_us(void);
/* A canvas's HD image that took 8 ms or more to bring up to date: what of (the first 200 are logged). */
typedef struct KhdaysSlowLetters {
    int width, height, tiles, letters, art; /* the image, the tiles drawn again, the canvas's letters, tiles with art under */
    int uncached, buttons; /* tiles painted, not taken from the kept ones; button icons painted in them */
    uint64_t image_us, check_us, paint_us, art_us, end_us; /* got; the tiles looked at; painted; masked and art; handed over */
} KhdaysSlowLetters;
void khdays_hitch_slow_letters(const KhdaysSlowLetters *s, uint64_t total_us);
void khdays_hitch_count(int which);
void khdays_hitch_add_us(int which, uint64_t us);
/* Once a frame (game thread): every 300 frames one log line, then the counts restart. */
void khdays_hitch_text_frame(void);

/* Painted 8 x 8 tiles (n x n pixels at `scale`), keyed by every input the painting read. Exact: the
 * key's bytes are compared whole. Bounded: least recently used goes first. */
int khdays_tile_cache_get(const void *key, size_t len, uint32_t *dst, int stride, int n);
void khdays_tile_cache_put(const void *key, size_t len, const uint32_t *src, int stride, int n);
void khdays_tile_cache_clear(void);
/* the cache's bounds (tests shrink them) */
void khdays_tile_cache_limits(size_t max_bytes, int max_entries);
#ifdef __cplusplus
}
#endif
#endif
