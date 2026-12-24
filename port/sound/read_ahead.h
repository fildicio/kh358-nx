/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* A stream's file read in large pieces: the decode asks for a block's few hundred bytes at a time, and each read of the SD waits its turn
 * behind the game's own loading (21 Dec, hardware: the short music at a save's loading ran dry, its 512-byte reads 5-45 ms each, and the
 * channel repeated its old ring). One read of KHDAYS_READ_AHEAD costs about the same wait and lasts seconds. One thread's (the stream feeder's). */
#ifndef KHDAYS_READ_AHEAD_H
#define KHDAYS_READ_AHEAD_H

#include <stdint.h>
#include <string.h>

#define KHDAYS_READ_AHEAD 65536u

typedef struct KhdaysReadAhead {
    uint32_t from, size; /* the file's bytes held: from .. from + size */
    uint8_t data[KHDAYS_READ_AHEAD];
} KhdaysReadAhead;

/* `size` bytes at `from` into `destination`; `end` is one past the last byte that may be read (from + size <= end) */
static inline void khdays_read_ahead(KhdaysReadAhead *a, void (*read)(void *, uint32_t, uint8_t *, uint32_t), void *context, uint32_t from,
                                     uint32_t end, uint8_t *destination, uint32_t size)
{
    while (size > 0u) {
        uint32_t n;
        if (from < a->from || from - a->from >= a->size) {
            const uint32_t left = end - from;
            a->size = 0u;
            a->from = from;
            n = left < KHDAYS_READ_AHEAD ? left : KHDAYS_READ_AHEAD;
            read(context, from, a->data, n);
            a->size = n;
        }
        n = a->size - (from - a->from);
        n = n < size ? n : size;
        memcpy(destination, a->data + (from - a->from), n);
        destination += n;
        from += n;
        size -= n;
    }
}

#endif /* KHDAYS_READ_AHEAD_H */
