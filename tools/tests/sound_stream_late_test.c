/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* A music stream whose reader is late (21 Dec, 1221q: the title's music). The channel must play its own ring's samples
 * until the reader is there, and then the stream's: one miss used to let the stream go until the song's end, so the game
 * played its old ring, filled by its own small reads of the SD (the crackle), and never the mod's file. A stream another
 * one replaced is still let go. The real channel (port/sound/channels.c) over the real reader, fed by hand. */
#include "../../port/sound/channels.h"
#include "../../port/sound/stream_reader.h"

#include <stdio.h>
#include <string.h>

#define RING 0x1000u
#define RING_BYTES 0x800u
#define TIMER 0xfe00u

static uint8_t ring[RING_BYTES];
static const uint8_t *memory_of(uint32_t address, int channel)
{
    (void)channel;
    return address >= RING && address < RING + RING_BYTES ? ring + (address - RING) : NULL;
}

static void none(void *c) { (void)c; }

/* the file: every sample 1000; the ring: every sample 7 */
static uint32_t read_file(void *context, uint32_t offset, void *destination, uint32_t size)
{
    uint8_t *out = destination;
    (void)context;
    for (uint32_t i = 0; i < size; ++i) {
        out[i] = (uint8_t)((offset + i) % 2 ? 1000 >> 8 : 1000 & 0xff);
    }
    return size;
}

static int failed;
static void check(int ok, const char *what)
{
    if (!ok) {
        printf("sound_stream_late_test: %s: FAIL\n", what);
        failed = 1;
    }
}

static int32_t step(KhdaysSoundHw *hw, int samples)
{
    khdays_sound_hw_step(hw, (uint32_t)samples * 2u * (0x10000u - TIMER));
    return hw->channels[0].sample;
}

static void feed(KhdaysStreams *streams)
{
    while (khdays_streams_feed(streams)) {
    }
}

int main(void)
{
    static int8_t index_table[16];
    static int16_t step_table[89];
    static KhdaysSoundHw hw;
    KhdaysStreams *streams = khdays_streams_new(index_table, step_table);
    KhdaysSoundSource source = {streams, khdays_streams_bind, khdays_streams_sample};
    KhdaysStreamPrepared p;
    int handle;
    int32_t s;
    memset(&p, 0, sizeof(p));
    for (unsigned i = 0; i < RING_BYTES; i += 2) {
        ring[i] = 7;
    }
    p.channels = 1;
    p.ring = RING;
    p.ring_bytes = RING_BYTES;
    p.header[0x18] = 1; /* PCM16 */
    p.header[0x1a] = 1;
    p.header[0x28] = 0x40;
    p.header[0x2c] = 100;  /* blocks */
    p.header[0x31] = 0x40; /* block_size 0x4000 */
    p.header[0x35] = 0x20; /* block_samples 0x2000 */
    p.header[0x39] = 0x40;
    p.header[0x3d] = 0x20;
    khdays_streams_set_async(streams, none, none, NULL);
    khdays_streams_prepared(streams, &p, (KhdaysStreamFile){NULL, read_file});
    khdays_sound_hw_reset(&hw, memory_of);
    hw.source = &source;
    khdays_sound_hw_write(&hw, 4, 4, RING);
    khdays_sound_hw_write(&hw, 8, 2, TIMER);
    khdays_sound_hw_write(&hw, 0xa, 2, 0);
    khdays_sound_hw_write(&hw, 0xc, 4, RING_BYTES / 4);
    khdays_sound_hw_write(&hw, 0, 4, 127u | 1u << 27 | 1u << 29 | 1u << 31); /* looped PCM16 */
    handle = hw.channels[0].source;
    check(handle >= 0, "bound at its start");
    check(khdays_streams_sample(streams, handle, 0, &s) == KHDAYS_STREAM_LATE, "nothing made yet is late");
    check(step(&hw, 5000) == 7, "the ring while the reader is late");
    check(hw.channels[0].source == handle, "still on its stream after a late start");
    feed(streams);
    check(step(&hw, 50) == 1000, "the stream once the reader is there");
    check(step(&hw, 40000) == 7, "the ring again when the reader falls behind");
    feed(streams);
    check(step(&hw, 50) == 1000, "the stream again after it caught up");
    khdays_streams_prepared(streams, &p, (KhdaysStreamFile){NULL, read_file}); /* another stream on the player */
    check(khdays_streams_sample(streams, handle, 0, &s) == 0, "a replaced stream is not the channel's");
    step(&hw, 1);
    check(hw.channels[0].source == -1, "let go when replaced");
    if (!failed) {
        printf("sound_stream_late_test: ok\n");
    }
    return failed;
}
