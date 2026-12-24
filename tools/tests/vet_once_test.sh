#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# replacement_vet.h split in two (the replacement looked at once, with an early stop): the same verdict as the one
# function it was (git 65bdbd89), on random pictures of every kind. The sabotage must FAIL.
#     tools/tests/vet_once_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/vet_once"; mkdir -p "$out"
git -C "$root" show 65bdbd89:port/runtime/mods/replacement_vet.h | sed 's/khdays_vet_replacement/old_vet/; s/KHDAYS_REPLACEMENT_VET_H/OLD_VET_H/' | grep -v '^#define KHDAYS_VET' > "$out/old.h"
cat > "$out/t.c" <<'C'
#include <stdio.h>
#include <stdlib.h>
#include "../../../port/runtime/mods/replacement_vet.h"
#include "old.h"
int main(void)
{
    static uint32_t hd[64 * 64], ds[32 * 32];
    static const uint32_t none[4] = {0, 0xff000000u, 0xff101010u, 0x40ffffffu};
    unsigned seen[3] = {0, 0, 0};
    srand(358);
    for (int i = 0; i < 300000; ++i) {
        const int kind = (int[]){0, 1, 3}[rand() % 3];
        const uint32_t w = 1u + rand() % 24, h = 1u + rand() % 24, n = 64;
        const int rare = 1 + rand() % 120, bright = rand() % 3 != 0;
        for (int k = 0; k < 64 * 16; ++k)
            hd[k] = rand() % rare == 0 ? (uint32_t)rand() * 2u ^ (uint32_t)rand() : kind == 0 ? none[rand() % 4] : (rand() & 1) ? 0u : 0x08210821u;
        for (uint32_t k = 0; k < n; ++k)
            ds[k] = (bright && rand() % 3 ? 0x7fffu : 0u) | (rand() % 4 ? 31u << 16 : 0u);
        const int was = old_vet(kind, hd, w, h, ds, n);
#ifdef SABOTAGE
        const int now = khdays_vet_blank(kind, hd, w, h);
#else
        const int now = khdays_vet_replacement(khdays_vet_blank(kind, hd, w, h), ds, n);
#endif
        ++seen[was];
        if (was != now) { printf("picture %d kind %d %ux%u: %d, was %d: FAIL\n", i, kind, w, h, now, was); return 1; }
    }
    printf("vet_once: 300000 pictures, %u kept, %u black, %u clear: the same\n", seen[0], seen[1], seen[2]);
    return seen[1] < 1000 || seen[2] < 1000;
}
C
cc -std=c11 -O2 -Wall -o "$out/t" "$out/t.c" && "$out/t" || { echo "vet_once_test.sh: FAIL"; exit 1; }
cc -std=c11 -O2 -DSABOTAGE -o "$out/s" "$out/t.c" || exit 1
"$out/s" > /dev/null && { echo "vet_once_test.sh: the sabotage PASSED (it must FAIL)"; exit 1; }
echo "vet_once_test.sh: PASS (sabotage caught)"
