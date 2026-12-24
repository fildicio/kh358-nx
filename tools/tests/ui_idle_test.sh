#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# elements.c's images: one given back, and an older copy of one that changed, are said idle; one a part has, or
# written again, is not. The image functions as they are in elements.c, over a fake textures.h; without the calls
# (the sabotage) the test must fail.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/ui_idle"; mkdir -p "$out"
cut() { awk '/^#define IMAGE_KEPT/{p=1} /^int khdays_ui_scale\(void\)/{p=0} p' "$root/port/ui/elements.c"; }
cat > "$out/t.c" <<'C'
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct { const uint32_t *rgba; } KhdaysTextureReplacement;
static KhdaysTextureReplacement tex[64]; static int n_tex, idle[64];
static int khdays_textures_add_changing(const char *n, int w, int h, uint32_t i) { (void)n; (void)i; tex[n_tex].rgba = calloc((size_t)w * h, 4); return n_tex++; }
static uint32_t *khdays_textures_change_begin(int id) { return (uint32_t *)tex[id].rgba; }
static void khdays_textures_change_end(int id) { (void)id; }
static const KhdaysTextureReplacement *khdays_textures_replacement(int id) { return &tex[id]; }
static void khdays_textures_set_idle(int id, int on) { idle[id] = on; }
#define khdays_log(...) ((void)0)
int khdays_ui_image_get(int w, int h); uint32_t *khdays_ui_image_begin(int i); void khdays_ui_image_end(int i);
#include "cut.c"
#define CHECK(c) do { if (!(c)) { printf("line %d: %s\n", __LINE__, #c); return 1; } } while (0)
static void write(int i, uint32_t v) { uint32_t *t = khdays_ui_image_begin(i); t[0] = v; khdays_ui_image_end(i); images[i].given = 1; }
int main(void) {
    const int a = khdays_ui_image_get(4, 4);
    for (uint32_t v = 1; v < 9; ++v) {
        write(a, v);
        CHECK(!idle[images[a].replacement] && tex[images[a].replacement].rgba[0] == v);
        for (int k = 0; k < IMAGE_KEPT; ++k) CHECK(images[a].kept[k] < 0 || idle[images[a].kept[k]]);
    }
    CHECK(n_tex == 3);
    khdays_ui_image_put(a);
    for (int i = 0; i < n_tex; ++i) CHECK(idle[i]);
    CHECK(khdays_ui_image_get(4, 4) == a && !idle[images[a].replacement]);
    write(a, 5); CHECK(!idle[images[a].replacement]);
    images[a].fixed = 1; write(a, 6); CHECK(!idle[images[a].replacement]);
    puts("ok"); return 0; }
C
cut > "$out/cut.c"; cc -std=gnu11 -w -g -fsanitize=address,undefined -o "$out/t" "$out/t.c" && "$out/t" || { echo "ui_idle_test.sh: FAIL"; exit 1; }
cut | grep -v "khdays_textures_set_idle(images" > "$out/cut.c"; cc -std=gnu11 -w -o "$out/s" "$out/t.c" && "$out/s" >/dev/null && { echo "ui_idle_test.sh: the sabotage PASSED"; exit 1; }
echo "ui_idle_test.sh: PASS (sabotage caught)"
