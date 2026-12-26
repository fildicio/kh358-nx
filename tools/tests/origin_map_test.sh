#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# tools/tests/origin_map_test.c: origin.c's answers against commit 13d8aaa5's, byte for byte; the sabotage must FAIL.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/origin_map"; mkdir -p "$out"
git -C "$root" show 13d8aaa5:port/runtime/core/origin.c 2>/dev/null |
    sed "s#\"\.\./mods/#\"$root/port/runtime/mods/#" > "$out/old.c"
[ -s "$out/old.c" ] || { echo "origin_map_test.sh: SKIP (no commit 13d8aaa5)"; exit 0; }
build() { ${CC:-cc} -std=gnu11 -O2 -w $3 -I"$root/port/runtime/core" -I"$root/port" "-DORIGIN=\"$2\"" -o "$out/$1" "$root/tools/tests/origin_map_test.c" \
    || { echo "origin_map_test.sh: FAIL ($1 did not compile)"; exit 1; }; }
new="$root/port/runtime/core/origin.c"
build old "$out/old.c" ""; build new "$new" ""; build san "$new" "-g -fsanitize=address,bounds"; build sab "$new" -DORIGIN_SABOTAGE
for b in old new san sab; do "$out/$b" > "$out/$b.txt" 2> "$out/$b.ms" || { tail -20 "$out/$b.ms"; echo "origin_map_test.sh: FAIL ($b)"; exit 1; }; done
cmp "$out/old.txt" "$out/new.txt" && cmp "$out/old.txt" "$out/san.txt" || { echo "origin_map_test.sh: FAIL"; exit 1; }
cmp -s "$out/old.txt" "$out/sab.txt" && { echo "origin_map_test.sh: the sabotage PASSED (it must FAIL)"; exit 1; }
echo "$(wc -l < "$out/old.txt") answers the same; before: $(cat "$out/old.ms"); now: $(cat "$out/new.ms")"; rm -f "$out"/*.txt
echo "origin_map_test.sh: PASS (sanitizers clean, sabotage caught)"
