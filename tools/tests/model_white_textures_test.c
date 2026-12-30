/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* What a model built with the memory full asks of runtime/mods/textures.c: room made by freeing the texels the GPU holds
 * (with the cap not passed), and the picture its last build registered. tools/tests/model_white_test.sh */
#define _GNU_SOURCE
#include "../../port/gfx/mips.h"
#include "../../port/runtime/mods/kbc_adapt.h"
#define main stale_main
#define khdays_host_graphics_flags stale_flags
#include "textures_stale_test.c"
#undef main
#undef khdays_host_graphics_flags
int khdays_host_graphics_flags(void) { return KHDAYS_HOST_HD_BC; }

int main(int argc, char **argv)
{
    char kbc[600], png[600];
    const uint32_t n = khdays_bc_words(1024, 1024, 4);
    uint32_t *file = malloc((5 + (size_t)n) * 4);
    snprintf(kbc, sizeof kbc, "%s/coat.kbc", argv[argc - 1]);
    snprintf(png, sizeof png, "%s/coat.png", argv[argc - 1]);
    memcpy(file, "KBC1", 4);
    file[1] = file[2] = 1024; file[3] = 3; file[4] = 0;
    for (uint32_t i = 0; i < n; ++i) file[5 + i] = i * 2654435761u;
    FILE *f = fopen(kbc, "wb");
    CHECK(f != NULL && fwrite(file, 4, 5 + n, f) == 5 + n);
    fclose(f);
    khdays_kbc_bc3_agree(file + 5, n / 4);
    CHECK(khdays_textures_make_room(1u << 20) == 0); /* nothing kept yet */
    khdays_textures_set_cpu_cap_mb(192);
    const int coat = khdays_textures_add_kbc("coat", png, 1024, 1024, 0, 0);
    CHECK(coat >= 0);
    CHECK(khdays_textures_make_room(1u << 20) == 0 && !khdays_textures_evicted(coat)); /* the GPU has it not: kept */
    khdays_textures_gpu_has(coat);
    CHECK(!khdays_textures_evicted(coat));
    CHECK(khdays_textures_make_room(1u << 20) >= (1u << 20) && khdays_textures_evicted(coat));
    CHECK(khdays_textures_known("coat") == coat); /* freed, but the card and its file have it */
    CHECK(khdays_textures_reload(coat) && memcmp(khdays_textures_replacement(coat)->rgba, file + 5, (size_t)n * 4) == 0);

    CHECK(khdays_textures_known("head@face") == -1);
    const int head = khdays_textures_add_changing("head@face", 8, 8, 0);
    CHECK(head >= 0 && khdays_textures_known("head@face") == head);
    const uint32_t *texels = khdays_textures_replacement(head)->rgba;
    khdays_textures_change_begin(head)[5] = 0xff112233u;
    khdays_textures_change_end(head);
    CHECK(khdays_textures_add_changing("head@face", 8, 8, 0) == head); /* its model built again: the same picture */
    CHECK(khdays_textures_replacement(head)->rgba == texels && texels[5] == 0xff112233u);
    remove(kbc);
    free(file);
    if (failures == 0) puts("model_white textures ok");
    return failures != 0;
}
