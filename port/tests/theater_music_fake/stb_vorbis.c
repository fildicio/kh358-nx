/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* A stand-in for stb_vorbis.c, for port/tests/theater_music_test.c alone: theater_music.c includes
 * "stb_vorbis.c" with STB_VORBIS_HEADER_ONLY and the test builds the rest of it (as
 * port/sound/third_party_decoders.c does the real one). The decoder is a fixed tone of the test's
 * own shape -- `fake_channels`, `fake_rate`, `fake_length` samples of `fake_amplitude` -- and it
 * records every seek (fake_seeks), so a test can say where the theater's music put a track at
 * which of its video's frames. The signatures are the real ones' (stb_vorbis.h). */
#ifndef FAKE_STB_VORBIS_C
#define FAKE_STB_VORBIS_C

typedef struct stb_vorbis stb_vorbis;

typedef struct stb_vorbis_alloc {
    char *alloc_buffer;
    int alloc_buffer_length_in_bytes;
} stb_vorbis_alloc;

typedef struct stb_vorbis_info {
    unsigned int sample_rate;
    int channels;
    unsigned int setup_memory_required;
    unsigned int setup_temp_memory_required;
    unsigned int temp_memory_required;
    int max_frame_size;
} stb_vorbis_info;

stb_vorbis *stb_vorbis_open_memory(const unsigned char *data, int len, int *error,
                                   const stb_vorbis_alloc *alloc_buffer);
void stb_vorbis_close(stb_vorbis *f);
stb_vorbis_info stb_vorbis_get_info(stb_vorbis *f);
unsigned int stb_vorbis_stream_length_in_samples(stb_vorbis *f);
int stb_vorbis_seek(stb_vorbis *f, unsigned int sample_number);
int stb_vorbis_get_samples_float_interleaved(stb_vorbis *f, int channels, float *buffer, int num_floats);

#ifndef STB_VORBIS_HEADER_ONLY

#include <stdlib.h>
#include <string.h>

struct stb_vorbis {
    unsigned int position;
};

/* the test's own knobs and readings */
int fake_channels = 2;
unsigned int fake_rate = 44100;
unsigned int fake_length = 44100;
float fake_amplitude = 0.5f;
int fake_opened;          /* the handles it made */
stb_vorbis *fake_last;    /* the one made last (its position is where the music stands) */
unsigned int fake_seeks[64];
int fake_seek_count;

stb_vorbis *stb_vorbis_open_memory(const unsigned char *data, int len, int *error,
                                   const stb_vorbis_alloc *alloc_buffer)
{
    stb_vorbis *f;
    (void)alloc_buffer;
    if (data == NULL || len <= 0) {
        if (error != NULL) {
            *error = 1;
        }
        return NULL;
    }
    f = (stb_vorbis *)calloc(1, sizeof(*f));
    if (error != NULL) {
        *error = 0;
    }
    ++fake_opened;
    fake_last = f;
    return f;
}

void stb_vorbis_close(stb_vorbis *f)
{
    if (fake_last == f) {
        fake_last = NULL;
    }
    free(f);
}

stb_vorbis_info stb_vorbis_get_info(stb_vorbis *f)
{
    stb_vorbis_info info;
    (void)f;
    memset(&info, 0, sizeof(info));
    info.sample_rate = fake_rate;
    info.channels = fake_channels;
    return info;
}

unsigned int stb_vorbis_stream_length_in_samples(stb_vorbis *f)
{
    (void)f;
    return fake_length;
}

int stb_vorbis_seek(stb_vorbis *f, unsigned int sample_number)
{
    if (f == NULL || sample_number > fake_length || fake_seek_count >= (int)(sizeof(fake_seeks) / sizeof(fake_seeks[0]))) {
        return 0;
    }
    f->position = sample_number;
    fake_seeks[fake_seek_count++] = sample_number;
    return 1;
}

int stb_vorbis_get_samples_float_interleaved(stb_vorbis *f, int channels, float *buffer, int num_floats)
{
    int frames = num_floats / channels;
    if (f == NULL || f->position >= fake_length) {
        return 0; /* its end: the caller goes back to its loop or lets it go */
    }
    if ((unsigned int)frames > fake_length - f->position) {
        frames = (int)(fake_length - f->position);
    }
    for (int i = 0; i < frames * channels; ++i) {
        buffer[i] = fake_amplitude;
    }
    f->position += (unsigned int)frames;
    return frames;
}

#endif /* STB_VORBIS_HEADER_ONLY */

#endif /* FAKE_STB_VORBIS_C */
