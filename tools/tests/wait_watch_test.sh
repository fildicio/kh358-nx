#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# wait_watch.c: the slow picture's line; two sabotages must fail.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/wait_watch"; mkdir -p "$out"
src="$root/port/host/switch/wait_watch.c"
b() { cc -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I "$root/port/host/switch" "$2" "$root/tools/tests/wait_watch_test.c" -o "$out/$1"; }
b test "$src"; "$out/test"
sed 's/w.step\[i\].ran += ran_ms - w.ran;/w.step[i].ran += wall_ms - w.wall;/' "$src" > "$out/s1.c"
sed 's/wall_ms - w.said_at < WW_GAP_S/wall_ms - w.said_at < 0 * WW_GAP_S/' "$src" > "$out/s2.c"
for s in s1 s2; do
    cmp -s "$src" "$out/$s.c" && { echo "$s changed nothing"; exit 1; }
    b $s "$out/$s.c"
    if "$out/$s" >/dev/null 2>&1; then echo "sabotage $s not caught"; exit 1; fi
done
echo "wait_watch_test.sh: PASS (2 sabotages caught)"
