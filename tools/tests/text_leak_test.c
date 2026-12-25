/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* text.c gives back all a canvas had when it lets it go: pages made, shown with letters on a text layer and forgotten,
 * the blocks still held counted. HARNESS: hd_text_test.c with the text.c to test. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static long live;
static void *t_malloc(size_t n) { void *p = malloc(n); live += p != NULL; return p; }
static void *t_calloc(size_t a, size_t b) { void *p = calloc(a, b); live += p != NULL; return p; }
static void *t_realloc(void *o, size_t n) { void *p = realloc(o, n); live += p != NULL && o == NULL; return p; }
static void t_free(void *p) { live -= p != NULL; free(p); }
#define malloc t_malloc
#define calloc t_calloc
#define realloc t_realloc
#define free t_free
#define main hd_text_main
#include HARNESS
#undef main
int main(void)
{
    long after_first = 0;
    (void)hd_text_main;
    for (int k = 0; k < 200; ++k) {
        setup(4);
        c = canvas_of(cc, "leak");
        khdays_ui_text_clear(cc, 0);
        for (int i = 0; i < 12; ++i)
            draw_xy((i % 6) * 8, (i / 6) * 16);
        c->display_count = 0;
        c->display_ops = (GlyphOp *)realloc(c->display_ops, 8 * sizeof(GlyphOp));
        memset(c->display_ops, 0, 8 * sizeof(GlyphOp));
        c->display_room = c->display_count = 8;
        canvas_probe_take(c); /* what emit() keeps of a canvas it has shown */
        if (!c->probe_valid || !c->probe_map || !c->probe_ops) {
            puts("text_leak_test: the canvas kept no snapshot: nothing is tested");
            return 2;
        }
        while (canvas_count)
            forget(&canvases[0]);
        if (k == 0)
            after_first = live; /* the tables that stay for the next one */
    }
    printf("text_leak_test: %ld blocks held after 200 pages, %ld after one\n", live, after_first);
    return live > after_first + 8;
}
