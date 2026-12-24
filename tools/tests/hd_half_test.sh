#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
set -u
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/hd_half"; mkdir -p "$out"
b() { cc -std=gnu11 -O2 -ffp-contract=off -w $2 -I "$root/port" -I "$root/port/host/switch/gl2d" -o "$out/$1" "$root/tools/tests/hd_half_test.c" "$root/port/gfx/mips.c" -lm || exit 1; }
b t ""; b s -DHALF_SABOTAGE
"$out/t" || { echo "hd_half_test.sh: FAIL"; exit 1; }
"$out/s" >/dev/null && { echo "hd_half_test.sh: the sabotage PASSED"; exit 1; }
echo "hd_half_test.sh: PASS (sabotage caught)"
