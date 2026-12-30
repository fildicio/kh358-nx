/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The Moogle Shop writes its eight rows and the description again every frame the list is open, the same words or not:
 * 31 ms of each frame, the shop at 20 fps (30 Dec's log). Here a drawing is first run dry: what it would write is
 * hashed (each clear, string, number and letter with its place, colour and font) and nothing touches the canvas. When
 * the hash is the last drawing's and the canvas still holds, byte for byte, what that drawing left, it is kept;
 * otherwise it is drawn. The icons are the game's own at each pass. No list of what the words depend on to forget. */
#ifndef KHDAYS_SHOP_TEXT_H
#define KHDAYS_SHOP_TEXT_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct ShopTextKeep {
    int valid;        /* a drawing was made and its canvas copied */
    uint64_t hash;    /* what it wrote */
    const void *from; /* the canvas's bytes copied */
    uint32_t bytes, room;
    uint8_t *copy;
} ShopTextKeep;

static uint64_t shop_text_put(uint64_t hash, uint32_t word)
{
    hash = (hash ^ word) * 0x9e3779b97f4a7c15ull;
    return hash ^ (hash >> 29);
}

/* A string of 16-bit characters, its end with it. */
static uint64_t shop_text_string(uint64_t hash, const uint16_t *text, uint32_t most)
{
    uint32_t i = 0;
    for (; text != NULL && i < most && text[i] != 0; ++i)
        hash = shop_text_put(hash, text[i]);
    return shop_text_put(hash, 0x10000u + i);
}

static int shop_text_same(const ShopTextKeep *k, uint64_t hash, const void *pixels, uint32_t bytes)
{
    return k->valid && k->hash == hash && k->from == pixels && k->bytes == bytes && bytes != 0 &&
           memcmp(k->copy, pixels, bytes) == 0;
}

/* After a drawing: what the canvas holds now. */
static void shop_text_drawn(ShopTextKeep *k, uint64_t hash, const void *pixels, uint32_t bytes)
{
    k->valid = 0;
    if (pixels == NULL || bytes == 0)
        return;
    if (bytes > k->room) {
        uint8_t *grown = (uint8_t *)realloc(k->copy, bytes);
        if (grown == NULL)
            return;
        k->copy = grown;
        k->room = bytes;
    }
    memcpy(k->copy, pixels, bytes);
    k->hash = hash;
    k->from = pixels;
    k->bytes = bytes;
    k->valid = 1;
}
#endif
