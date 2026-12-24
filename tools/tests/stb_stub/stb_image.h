/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
#ifndef STB_IMAGE_STUB_H
#define STB_IMAGE_STUB_H
/* A minimal stb_image over libpng: enough for the tests' generated PNG fixtures (tools/tests).
 * stb_image decodes by content, not extension -- the fixtures rely on that (portrait.any-extension). */
#include <png.h>
#include <stdlib.h>
#include <string.h>
typedef unsigned char stbi_uc;
static inline stbi_uc *stbi_load_from_memory(const stbi_uc *b, int s, int *x, int *y, int *c, int r)
{
    (void)r;
    png_image image;
    memset(&image, 0, sizeof image);
    image.version = PNG_IMAGE_VERSION;
    if (!png_image_begin_read_from_memory(&image, b, (size_t)s))
        return 0;
    *x = (int)image.width;
    *y = (int)image.height;
    *c = 4;
    const size_t size = PNG_IMAGE_SIZE(image);
    stbi_uc *out = (stbi_uc *)malloc(size);
    if (!out || !png_image_finish_read(&image, 0, out, PNG_IMAGE_ROW_STRIDE(image), 0)) {
        free(out);
        png_image_free(&image);
        return 0;
    }
    png_image_free(&image);
    return out;
}
static inline const char *stbi_failure_reason(void)
{
    return "stb stub (libpng)";
}
static inline void stbi_image_free(void *p)
{
    free(p);
}
#endif
