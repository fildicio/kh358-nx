/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* dual_ds_models: a memory's list (a room's triangle, a DS body sent for the capture alone, a mod's triangle) through
 * display.c's own drop_capture_only (dual_ds_models_test.sh writes it into drop_capture_only.inc). What the window is
 * given holds the room and the HD model and nothing of the DS body, its polygons before clipping (a picture between
 * two lists is made from them) alike; the list the capture draws from still has the body. */
#include "../../port/gfx/g3d.h"

#include <stdio.h>

#include "drop_capture_only.inc"

static int bad;
#define CHECK(c) ((c) ? (void)0 : (void)(fprintf(stderr, "%d: %s\n", __LINE__, #c), ++bad))

static void triangle(unsigned id)
{
    const uint32_t attr = (31u << 16) | (id << 24) | 0xc0u, begin = 0;
    const uint32_t at[3][2] = {{0xf800f800u, 0}, {0xf8000800u, 0}, {0x08000000u, 0}};
    khdays_g3d_command(0x29, &attr);
    khdays_g3d_command(0x40, &begin);
    for (int i = 0; i < 3; ++i)
        khdays_g3d_command(0x23, at[i]);
    khdays_g3d_command(0x41, NULL);
}

static int of_body(const KhdaysG3dPolygon *p, int n)
{
    int found = 0;
    for (int i = 0; i < n; ++i)
        found += (p[i].attr >> 24 & 63u) == 2u;
    return found;
}

int main(void)
{
    const KhdaysG3dClipVertex v[3] = {{-5, -5, 9.8f, 10, 31, 31, 31, 0, 0, 1},
                                      {5, -5, 9.8f, 10, 31, 31, 31, 0, 0, 1},
                                      {0, 5, 9.8f, 10, 31, 31, 31, 0, 0, 1}};
    const uint32_t swap = 0;
    KhdaysG3dList window = {0}, between = {0};
    khdays_g3d_reset();
    triangle(1);
    khdays_g3d_set_capture_only(1);
    for (int i = 0; i < 300; ++i)
        triangle(2);
    khdays_g3d_set_capture_only(0);
    khdays_g3d_mod_polygon(v, 3, (31u << 16) | 0xc0u, 0, -1, 0, 0);
    khdays_g3d_command(0x50, &swap);
    khdays_g3d_vblank();
    CHECK(khdays_g3d_list_copy(&window, khdays_g3d_shown()));
    CHECK(drop_capture_only(&window) == 300);
    CHECK(window.npolys == 2 && of_body(window.polys, window.npolys) == 0);
    CHECK(window.npre == 2 && of_body(window.pre, window.npre) == 0);
    CHECK(khdays_g3d_finish(&window, NULL, &between));
    CHECK(between.npolys == 2 && of_body(between.polys, between.npolys) == 0);
    CHECK(of_body(khdays_g3d_shown()->polys, khdays_g3d_shown()->npolys) == 300);
    khdays_g3d_list_free(&window);
    khdays_g3d_list_free(&between);
    return bad != 0;
}
