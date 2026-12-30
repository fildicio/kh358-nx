#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# skin_pages.h (the skin output's room shared by the frames alive); three sabotages must be caught.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd); h="$root/port/host/switch"; out="$root/build/tests/skin_pages"; mkdir -p "$out"
b() { cc -std=c11 -O2 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I "$2" "$root/tools/tests/skin_pages_test.c" -o "$out/$1"; }
grep -q '#define SKIN_CLIP_BYTES 40u' "$h/skin_deko3d.c" || { echo "skin_pages_test.sh: the row is not skin_deko3d.c's"; exit 1; }
b test "$h"; "$out/test"
n=0
for s in 's/p->owner\[i + n\] == 0u; ++n) {/1; ++n) {/' 's/free_pages < want + SKIN_PAGES_KEPT/free_pages < want/' 's/#define SKIN_PAGES 72u /#define SKIN_PAGES 48u /'; do
    n=$((n + 1)); mkdir -p "$out/s$n"; sed "$s" "$h/skin_pages.h" > "$out/s$n/skin_pages.h"
    cmp -s "$h/skin_pages.h" "$out/s$n/skin_pages.h" && { echo "sabotage $n changed nothing"; exit 1; }
    b "t$n" "$out/s$n"; if "$out/t$n" > /dev/null; then echo "sabotage $n not caught"; exit 1; fi
done
echo "skin_pages_test.sh: PASS ($n sabotages caught)"
