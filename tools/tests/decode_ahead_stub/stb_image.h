/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
#ifndef STB_IMAGE_STUB_H
#define STB_IMAGE_STUB_H
/* A minimal stb_image for DECODE_AHEAD's host test (tools/tests/decode_ahead_test.sh): a
 * deterministic decode of the test's own PNG-shaped fixtures (the real PNG signature and IHDR,
 * then one byte per pixel) -- enough for png_io.c's kept-picture list to run its real code, the
 * decode itself being exact-equal numbers the test computes the same way. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef unsigned char stbi_uc;

/* the fixture's decode: one pixel per body byte, 4 bytes of RGBA each (the test checks these
 * against its own copy of this rule) */
static inline void stbi_stub_pixel(unsigned char body, unsigned char rgba[4])
{
    rgba[0] = body;
    rgba[1] = (unsigned char)(body ^ 0x5a);
    rgba[2] = (unsigned char)(body + 7);
    rgba[3] = 255;
}

static inline stbi_uc *stbi_stub_decode(const stbi_uc *file, long size, int *x, int *y, int *c)
{
    unsigned long w, h;
    stbi_uc *out;
    if (size < 24 || memcmp(file, "\x89PNG\r\n\x1a\n", 8) != 0 || memcmp(file + 12, "IHDR", 4) != 0)
        return 0;
    w = (unsigned long)file[16] << 24 | (unsigned long)file[17] << 16 | (unsigned long)file[18] << 8 | file[19];
    h = (unsigned long)file[20] << 24 | (unsigned long)file[21] << 16 | (unsigned long)file[22] << 8 | file[23];
    if (w == 0 || h == 0 || w * h > (unsigned long)(size - 24))
        return 0;
    *x = (int)w;
    *y = (int)h;
    *c = 4;
    out = (stbi_uc *)malloc((size_t)w * h * 4);
    if (out == 0)
        return 0;
    for (unsigned long i = 0; i < w * h; ++i)
        stbi_stub_pixel(file[24 + i], out + i * 4);
    return out;
}

static inline stbi_uc *stbi_load_from_memory(const stbi_uc *b, int s, int *x, int *y, int *c, int r)
{
    (void)r;
    return stbi_stub_decode(b, s, x, y, c);
}

static inline stbi_uc *stbi_load(const char *path, int *x, int *y, int *c, int r)
{
    (void)r;
    FILE *f = fopen(path, "rb");
    long size;
    stbi_uc *file, *out;
    if (f == 0)
        return 0;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    file = (stbi_uc *)malloc(size > 0 ? (size_t)size : 1);
    if (file == 0 || fread(file, 1, (size_t)size, f) != (size_t)size) {
        free(file);
        fclose(f);
        return 0;
    }
    fclose(f);
    out = stbi_stub_decode(file, size, x, y, c);
    free(file);
    return out;
}

static inline const char *stbi_failure_reason(void)
{
    return "the decode ahead stub (not a fixture PNG)";
}

static inline void stbi_image_free(void *p)
{
    free(p);
}

static inline unsigned char *stbi_zlib_decode_malloc_guesssize_headerflag(const char *data, int len,
                                                                          int initial_size, int *outlen,
                                                                          int parse_header)
{
    unsigned char *out;
    (void)initial_size;
    (void)parse_header;
    out = (unsigned char *)malloc(len > 0 ? (size_t)len : 1);
    if (out != 0) {
        memcpy(out, data, (size_t)len);
        *outlen = len;
    }
    return out;
}

#endif
