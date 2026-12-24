/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
#ifndef STB_IMAGE_WRITE_STUB_H
#define STB_IMAGE_WRITE_STUB_H
/* stb_image_write for DECODE_AHEAD's host test: writes the test's PNG-shaped fixtures (one body
 * byte per pixel, stb_image.h's stub rule read back). */
#include "stb_image.h"

#define STBIW_FREE free

static inline unsigned char *stbi_zlib_compress(const char *data, int len, int *outlen, int quality)
{
    unsigned char *out;
    (void)quality;
    out = (unsigned char *)malloc(len > 0 ? (size_t)len : 1);
    if (out != 0) {
        memcpy(out, data, (size_t)len);
        *outlen = len;
    }
    return out;
}

static inline int stbi_write_png(const char *path, int w, int h, int comp, const void *data, int stride)
{
    const unsigned char *rgba = (const unsigned char *)data;
    unsigned char head[24];
    FILE *f;
    int ok;
    if (comp != 4)
        return 0;
    memcpy(head, "\x89PNG\r\n\x1a\n", 8);
    memset(head + 8, 0, 4);
    memcpy(head + 12, "IHDR", 4);
    head[16] = (unsigned char)((unsigned)w >> 24);
    head[17] = (unsigned char)((unsigned)w >> 16);
    head[18] = (unsigned char)((unsigned)w >> 8);
    head[19] = (unsigned char)w;
    head[20] = (unsigned char)((unsigned)h >> 24);
    head[21] = (unsigned char)((unsigned)h >> 16);
    head[22] = (unsigned char)((unsigned)h >> 8);
    head[23] = (unsigned char)h;
    f = fopen(path, "wb");
    if (f == 0)
        return 0;
    ok = fwrite(head, 1, sizeof(head), f) == sizeof(head);
    for (int y = 0; ok && y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const unsigned char body = rgba[(size_t)y * (size_t)stride + (size_t)x * 4];
            ok = ok && fwrite(&body, 1, 1, f) == 1;
        }
    }
    fclose(f);
    return ok;
}

#endif
