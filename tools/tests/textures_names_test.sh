#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# textures.c's own find_entry (the names' index) against one strcmp after another: the same id for every name, there
# or not, repeated or not, at counts that grow and go back, from four threads. The sabotage (an index never brought
# up to date) must FAIL.
#     tools/tests/textures_names_test.sh
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/textures_names"; mkdir -p "$out"
sed -n '/^static unsigned name_hash/,/^int khdays_textures_replacements/p' "$root/port/runtime/mods/textures.c" | sed '$d' > "$out/part.inc"
sed 's/while (indexed < n)/while (indexed < 100 \&\& indexed < n)/' "$out/part.inc" > "$out/sab.inc"
cmp -s "$out/part.inc" "$out/sab.inc" && { echo "textures_names_test.sh: FAIL (no sabotage made)"; exit 1; }
cat > "$out/test.c" <<'C'
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
typedef pthread_mutex_t SRWLOCK;
#define SRWLOCK_INIT PTHREAD_MUTEX_INITIALIZER
#define AcquireSRWLockExclusive pthread_mutex_lock
#define ReleaseSRWLockExclusive pthread_mutex_unlock
#define MOST 5000
typedef struct { const char *name; } Entry;
static Entry entries[MOST];
static Entry *entry(int i) { return &entries[i]; }
#include PART
static int linear(const char *name, int n)
{
    for (int i = 0; i < n; ++i)
        if (strcmp(entries[i].name, name) == 0) return i;
    return -1;
}
static int bad;
static void *look(void *seed)
{
    unsigned r = (unsigned)(size_t)seed;
    for (int k = 0; k < 20000; ++k) {
        char name[48];
        r = r * 1103515245u + 12345u; const int n = (int)((r >> 8) % MOST) * (k + 1) / 20000;
        r = r * 1103515245u + 12345u; snprintf(name, sizeof(name), "m%u_tex@pal%u", (r >> 8) % 5500, (r >> 8) % 7);
        if (find_entry(name, n) != linear(name, n)) __atomic_fetch_add(&bad, 1, __ATOMIC_RELAXED);
    }
    return NULL;
}
int main(void)
{
    pthread_t t[4];
    for (int i = 0; i < MOST; ++i) {
        char name[48];
        const int k = i % 50 == 49 ? i - 20 : i; /* some names twice: the first is the answer */
        snprintf(name, sizeof(name), "m%d_tex@pal%d", k, k % 7);
        entries[i].name = strdup(name);
    }
    for (int i = 0; i < 4; ++i) pthread_create(&t[i], NULL, look, (void *)(size_t)(i + 1));
    for (int i = 0; i < 4; ++i) pthread_join(t[i], NULL);
    volatile int sink = 0;
    clock_t a = clock();
    for (int k = 0; k < 20000; ++k) sink += linear("m9999_tex@pal1", 1064);
    clock_t b = clock();
    for (int k = 0; k < 20000; ++k) sink += find_entry("m9999_tex@pal1", 1064);
    clock_t c = clock();
    printf("a name not among 1064: %.2f us one by one, %.2f us now (this host); %d wrong\n",
           (b - a) * 1e6 / CLOCKS_PER_SEC / 20000, (c - b) * 1e6 / CLOCKS_PER_SEC / 20000, bad);
    return bad != 0;
}
C
cc -std=gnu11 -O2 "-DPART=\"$out/part.inc\"" -o "$out/test" "$out/test.c" -lpthread && "$out/test"
cc -std=gnu11 -O1 -g -fsanitize=thread "-DPART=\"$out/part.inc\"" -o "$out/tsan" "$out/test.c" -lpthread && "$out/tsan" > /dev/null
cc -std=gnu11 -O2 "-DPART=\"$out/sab.inc\"" -o "$out/sab" "$out/test.c" -lpthread
if "$out/sab" > /dev/null; then echo "textures_names_test.sh: FAIL (the sabotage was not caught)"; exit 1; fi
echo "textures_names_test.sh: PASS (thread sanitizer clean, sabotage caught)"
