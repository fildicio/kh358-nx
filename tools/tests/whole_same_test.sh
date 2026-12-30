#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# whole_same.h (the results' two screens kept while nothing they read changed); two sabotages must be caught.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd); h="$root/port/host/switch"; out="$root/build/tests/whole_same"; mkdir -p "$out"
b() { cc -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -I "$2" -I "$h" "$root/tools/tests/whole_same_test.c" -o "$out/$1"; }
b test "$h"; "$out/test"
n=0
for s in 's/moved |= khdays_whole_put(k->layer3d/(void)khdays_whole_put(k->layer3d/' 's/page < KHDAYS_2D_VRAM)/page < KHDAYS_2D_BOBJEXT)/'; do
    n=$((n + 1)); mkdir -p "$out/s$n"
    sed -e "$s" -e "s,\"\.\./\.\./,\"$root/port/," "$h/whole_same.h" > "$out/s$n/whole_same.h"
    sed -e "s,\"\.\./\.\./,\"$root/port/," "$h/whole_same.h" | cmp -s - "$out/s$n/whole_same.h" && { echo "sabotage $n changed nothing"; exit 1; }
    b "t$n" "$out/s$n"
    if "$out/t$n" > /dev/null; then echo "sabotage $n not caught"; exit 1; fi
done
echo "whole_same_test.sh: PASS (2 sabotages caught)"
