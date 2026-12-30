#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# A new sheet's smaller copies and summary are byte for byte the plain loops'; three sabotages must be caught.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/sheet_fill"; rm -rf "$out"; mkdir -p "$out"
b() { # name, folder of the changed file first, flags
    m="$root/port/gfx/mips.c"; [ -f "$2/mips.c" ] && m="$2/mips.c"
    cc -std=c11 -O2 -Wall -Wextra -Werror $3 -I "$2" -I "$root/port" -I "$root/port/gfx" -I "$root/port/host/switch" \
        "$root/tools/tests/sheet_fill_test.c" "$m" -o "$out/$1"; }
b safe "$out" "-g -fsanitize=address,undefined"; "$out/safe" > /dev/null
b fast "$out" ""; "$out/fast"
n=0
sab() { n=$((n + 1)); d="$out/s$n"; mkdir -p "$d"; sed "$2" "$root/$1" > "$d/$(basename "$1")"
    cmp -s "$root/$1" "$d/$(basename "$1")" && { echo "sabotage $n changed nothing"; exit 1; }
    b "t$n" "$d" ""; if "$out/t$n" > /dev/null; then echo "sabotage $n not caught"; exit 1; fi; }
sab port/gfx/mips.c 's/ | (t\[0\] ^ t\[3\])//'
sab port/gfx/mips.c 's/0x00020002u;/0x00010001u;/'
sab port/host/switch/hd_empty.h 's/0xffu : 0xff000000u/0xffu : 0x80000000u/'
echo "sheet_fill_test.sh: PASS ($n sabotages caught)"
