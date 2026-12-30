/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* khdays_textures_mend (runtime/mods/textures.c): a compressed picture written over in memory is the file's again before
 * it is uploaded, a whole one is left as it is, and a file gone since leaves what there is. */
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
    khdays_kbc_bc3_agree(file + 5, n / 4); /* what is kept of it: its alphas for both readers (kbc_adapt.h) */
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
    /* a model built again brings the texels it read: they take the place of freed ones the GPU lost too */
    {
        char big_kbc[600], big_png[600];
        const uint32_t words = khdays_bc_words(2048, 2048, 4);
        uint32_t *big = malloc((5 + (size_t)words) * 4);
        snprintf(big_kbc, sizeof big_kbc, "%s/big.kbc", argv[argc - 1]);
        snprintf(big_png, sizeof big_png, "%s/big.png", argv[argc - 1]);
        memcpy(big, "KBC1", 4);
        big[1] = big[2] = 2048; big[3] = 3; big[4] = 0;
        for (uint32_t i = 0; i < words; ++i) big[5 + i] = i * 2654435761u;
        f = fopen(big_kbc, "wb");
        CHECK(f != NULL && fwrite(big, 4, 5 + words, f) == 5 + words);
        fclose(f);
        khdays_kbc_bc3_agree(big + 5, words / 4);
        khdays_textures_set_cpu_cap_mb(1);
        const int b = khdays_textures_add_kbc("big", big_png, 2048, 2048, 0, 0);
        CHECK(b >= 0 && !khdays_textures_evicted(b));
        khdays_textures_gpu_has(b);
        CHECK(khdays_textures_evicted(b));
        CHECK(khdays_textures_add_kbc("big", big_png, 2048, 2048, 0, 0) == b);
        CHECK(khdays_textures_evicted(b)); /* the GPU has it: not kept twice */
        khdays_textures_gpu_lost(b);
        CHECK(khdays_textures_add_kbc("big", big_png, 2048, 2048, 0, 0) == b);
        CHECK(!khdays_textures_evicted(b));
        CHECK(memcmp(khdays_textures_replacement(b)->rgba, big + 5, (size_t)words * 4) == 0);
        khdays_textures_gpu_has(b);
        khdays_textures_gpu_lost(b);
        CHECK(khdays_textures_evicted(b));
        big[5] ^= 1; /* another file under the name: never its texels */
        f = fopen(big_kbc, "wb");
        CHECK(f != NULL && fwrite(big, 4, 5 + words, f) == 5 + words);
        fclose(f);
        CHECK(khdays_textures_add_kbc("big", big_png, 2048, 2048, 0, 0) == b);
        CHECK(khdays_textures_evicted(b));
        khdays_textures_set_cpu_cap_mb(0);
        remove(big_kbc);
        free(big);
    }
    remove(kbc);
    ((uint32_t *)r->rgba)[0] ^= 1;
    first = r->rgba;
    CHECK(khdays_textures_mend(id) == 1 && r->rgba == first); /* no file: not NULL, not a crash */
    CHECK(khdays_textures_mend(-1) == 0 && khdays_textures_mend(id + 1) == 0);
    if (failures == 0) puts("mend ok");
    return failures != 0;
}
