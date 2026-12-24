#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# hd_3d_once_skin's gate (port/host/switch/native3d_once.h): the host test passes, and each sabotage
# (trust all, in-between-alpha texture drawn once, translucent mesh drawn once) is caught.
#     tools/tests/native3d_once_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
src="$root/tools/tests/native3d_once_test.c"
work=$(mktemp -d) || exit 1
trap 'rm -rf "$work"' EXIT
cc -std=c11 -O2 -Wall -Wextra -Werror -o "$work/ok" "$src" || { echo "native3d_once_test.sh: FAIL (build)"; exit 1; }
"$work/ok" >"$work/out" 2>&1 || { cat "$work/out"; echo "native3d_once_test.sh: FAIL (clean gate)"; exit 1; }
grep -q '^PASS' "$work/out" || { echo "native3d_once_test.sh: FAIL (no PASS)"; exit 1; }
bad=0
for n in 1 2 3; do
    cc -std=c11 -O2 -DKHDAYS_ONCE_SKIN_SABOTAGE=$n -o "$work/s$n" "$src" || { echo "sabotage $n does not build"; bad=1; continue; }
    if "$work/s$n" >"$work/o$n" 2>&1; then
        echo "native3d_once_test.sh: sabotage $n was NOT caught"; bad=1
    else
        echo "native3d_once_test.sh: sabotage $n FAILS as required"
    fi
done
[ "$bad" -eq 0 ] || { echo "native3d_once_test.sh: FAIL"; exit 1; }
echo "native3d_once_test.sh: PASS (gate holds, every sabotage caught)"
