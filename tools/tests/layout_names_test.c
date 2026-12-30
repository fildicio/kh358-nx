/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* layout.c keeps no asker's name: a name freed, or written over, between two lookups (the crash of 30 Dec) */
#include "../../port/ui/layout.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int bad;
#define CHECK(x) ((x) ? (void)0 : (void)(bad = 1, printf("FAIL line %d: %s\n", __LINE__, #x)))

static int placed(const char *id, float *x)
{
    int screen = 0, order = 0;
    float y = 0, w = 8, h = 8;
    uint32_t slot = 0;
    *x = 100.0f;
    return khdays_ui_layout_place(id, &screen, 0, 0, NULL, x, &y, &w, &h, &slot, &order);
}

int main(void)
{
    float x;
    khdays_ui_layout_read("test", "text.a1.0.0 move 5 0\n");
    for (int i = 0; i < 200; ++i) { /* more names than the cache has, each gone at once */
        char *id = (char *)malloc(48);
        snprintf(id, 48, "text.a1.%d.0", i);
        CHECK(placed(id, &x) == (i == 0));
        memset(id, 0x5a, 48);
        free(id);
    }
    char same[48] = "text.a1.0.0"; /* one buffer, another name in it */
    CHECK(placed(same, &x) == 1 && x == 105.0f);
    snprintf(same, sizeof(same), "text.a1.9.9");
    CHECK(placed(same, &x) == 0 && x == 100.0f);
    snprintf(same, sizeof(same), "text.a1.0.0");
    CHECK(placed(same, &x) == 1 && khdays_ui_layout_names(same));
    char longer[200]; /* a name longer than the cache keeps */
    memset(longer, 'a', sizeof(longer) - 1);
    longer[199] = '\0';
    CHECK(placed(longer, &x) == 0 && placed(longer, &x) == 0);
    /* a section applies while its element is there, and not after */
    khdays_ui_layout_read("test", "[when hud.top]\nhud.x move 7 0\n");
    const char *there[1] = {"hud.top"};
    khdays_ui_layout_frame(there, 1);
    CHECK(placed("hud.x", &x) == 1 && x == 107.0f);
    khdays_ui_layout_frame(NULL, 0);
    CHECK(placed("hud.x", &x) == 0);
    khdays_ui_layout_frame(there, 1);
    CHECK(placed("hud.x", &x) == 1);
    /* a file read later counts at once */
    CHECK(placed("text.b0.1.1", &x) == 0);
    khdays_ui_layout_read("test", "text.b0.1.1 move 1 0\n");
    CHECK(placed("text.b0.1.1", &x) == 1);
    puts(bad ? "layout names: FAIL" : "layout names: PASS");
    return bad;
}
