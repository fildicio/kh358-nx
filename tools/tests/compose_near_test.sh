#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# compose_cpu.c's near walk gives every pixel the whole walk gives; two broken copies of it are caught.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/compose_near"; mkdir -p "$out"
fail() { echo "compose_near_test.sh: FAIL -- $1"; exit 1; }
make() { cc -std=c11 -O2 -ffp-contract=off -I "$root/port/gfx" $3 "$root/tools/tests/compose_near_test.c" "$root/port/gfx/describe.c" "$1" -lm -o "$2" 2>"$2.log" || { head -20 "$2.log"; fail "does not build"; }; }
src="$root/port/gfx/compose_cpu.c"
make "$src" "$out/t" "" ; make "$src" "$out/san" "-fsanitize=address,undefined -fno-sanitize-recover=undefined"
sed 's/at < x1 \&\& at + width > x0/at < x1 \&\& at + width > x1/' "$src" > "$out/s1.c"; sed 's/(float)x0 >= ex + ew/(float)x0 + 1.0f >= ex + ew/' "$src" > "$out/s2.c"
cmp -s "$src" "$out/s1.c" && fail "sabotage 1 changed nothing"; cmp -s "$src" "$out/s2.c" && fail "sabotage 2 changed nothing"
make "$out/s1.c" "$out/s1" ""; make "$out/s2.c" "$out/s2" ""
"$out/t" 400 & a=$!; "$out/san" 40 > "$out/san.txt" 2>&1 & b=$!
"$out/s1" 40 > /dev/null & c=$!; "$out/s2" 40 > /dev/null & d=$!
wait $a || fail "a pixel differs"; wait $b || { head -20 "$out/san.txt"; fail "the sanitizers"; }
wait $c && fail "sabotage 1 PASSED"; wait $d && fail "sabotage 2 PASSED"
echo "compose_near_test.sh: PASS (the same pixels; the sanitizers clean; both sabotages caught)"
