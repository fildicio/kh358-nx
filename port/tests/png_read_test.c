/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* khdays_png_read reads its file in one go (host/render/png_io.c load_file): the same picture, or the same refusal, as
 * stb's own reader gives, for every PNG named. The file's reads are counted: two at most (its size is asked of the
 * system). tools/tests/png_read_test.sh. */
#include <stdio.h>
static int reads, unbuffered;
static size_t counted_fread(void *to, size_t one, size_t n, FILE *f)
{
    ++reads;
    return fread(to, one, n, f);
}
static int counted_setvbuf(FILE *f, char *buffer, int mode, size_t size)
{
    unbuffered += mode == _IONBF && buffer == NULL;
    return setvbuf(f, buffer, mode, size);
}
#define fread counted_fread
#define setvbuf counted_setvbuf
#include "../host/render/png_io.c"
#undef fread
#undef setvbuf

unsigned long long khdays_stall_part_now(void) { return 0; }
void khdays_stall_part_add(int part, unsigned long long at) { (void)part, (void)at; }

int main(int argc, char **argv)
{
    int fails = 0, same = 0, refused = 0;
    for (int i = 1; i < argc; ++i) {
        int w = 0, h = 0, w2 = 0, h2 = 0, channels;
        const char *error = NULL;
        uint8_t *a, *b;
        reads = unbuffered = 0;
        a = khdays_png_read(argv[i], &w, &h, &error);
        if (reads > 2 || (reads != 0 && unbuffered != 1)) {
            printf("FAIL %s: %d reads, %d unbuffered\n", argv[i], reads, unbuffered), ++fails;
        }
        b = stbi_load(argv[i], &w2, &h2, &channels, 4);
        if ((a == NULL) != (b == NULL) || (a != NULL && (w != w2 || h != h2 || memcmp(a, b, (size_t)w * (size_t)h * 4u) != 0)) ||
            (a == NULL && error == NULL)) {
            printf("FAIL %s: not as stb's own\n", argv[i]), ++fails;
        }
        same += a != NULL;
        refused += a == NULL;
        khdays_png_free(a);
        khdays_png_free(b);
        if (i == 1) { /* the kept one is given once, then the file again */
            khdays_png_preload(argv[i]);
            reads = 0;
            a = khdays_png_read(argv[i], &w, &h, &error);
            if (a == NULL || reads != 0) printf("FAIL: the kept picture\n"), ++fails;
            khdays_png_free(a);
        }
    }
    printf("png_read_test: %d the same, %d refused by both, %d failed\n", same, refused, fails);
    return fails != 0 || same == 0;
}
