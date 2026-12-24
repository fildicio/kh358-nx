/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* khdays_textures_mend (runtime/mods/textures.c): a compressed picture written over in memory is the file's again before
 * it is uploaded, a whole one is left as it is, and a file gone since leaves what there is. */
#define _GNU_SOURCE
#include "../../port/gfx/mips.h"
#define main stale_main
#define khdays_host_graphics_flags stale_flags
#include "textures_stale_test.c"
#undef main
#undef khdays_host_graphics_flags
int khdays_host_graphics_flags(void) { return KHDAYS_HOST_HD_BC; }

int main(int argc, char **argv)
{
    char kbc[600], png[600];
    static uint32_t file[5 + 4096];
    const uint32_t n = khdays_bc_words(32, 32, 4);
    snprintf(kbc, sizeof kbc, "%s/smog.kbc", argv[argc - 1]);
    snprintf(png, sizeof png, "%s/smog.png", argv[argc - 1]);
    memcpy(file, "KBC1", 4);
    file[1] = file[2] = 32; file[3] = 3; file[4] = 0;
    for (uint32_t i = 0; i < n; ++i) file[5 + i] = i * 2654435761u;
    FILE *f = fopen(kbc, "wb");
    CHECK(f != NULL && fwrite(file, 4, 5 + n, f) == 5 + n);
    fclose(f);
    const int id = khdays_textures_add_kbc("smog", png, 32, 32, 0, 0);
    CHECK(id >= 0);
    const KhdaysTextureReplacement *r = khdays_textures_replacement(id);
    const uint32_t *first = r->rgba;
    CHECK(khdays_textures_mend(id) == 0 && r->rgba == first);
    memset((void *)r->rgba, 0xff, 224); /* the portal's damage */
    CHECK(khdays_textures_mend(id) == 1);
    CHECK(r->rgba != first && memcmp(r->rgba, file + 5, n * 4) == 0);
    CHECK(khdays_textures_mend(id) == 0);
    ((uint32_t *)r->rgba)[n - 1] ^= 1; /* the last word counts too */
    CHECK(khdays_textures_mend(id) == 1 && memcmp(r->rgba, file + 5, n * 4) == 0);
    remove(kbc);
    ((uint32_t *)r->rgba)[0] ^= 1;
    first = r->rgba;
    CHECK(khdays_textures_mend(id) == 1 && r->rgba == first); /* no file: not NULL, not a crash */
    CHECK(khdays_textures_mend(-1) == 0 && khdays_textures_mend(id + 1) == 0);
    if (failures == 0) puts("mend ok");
    return failures != 0;
}
