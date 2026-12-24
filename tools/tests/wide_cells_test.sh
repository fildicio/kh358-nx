#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# The cells the HUD's layers cover, tile by tile (gfx/compose_cpu.c text_covers), against the pixel by pixel of
# before: the same description over random maps, characters, scrolls, sizes and unmapped pages. Three sabotages.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
git -C "$root" show 65bdbd89:port/gfx/compose_cpu.c >"$out/old.c"
cp "$root/port/gfx/compose_cpu.c" "$out/new.c"
sed 's/ | (above\[cx + 1u\] & ~right)//' "$out/new.c" >"$out/sab1.c"
sed 's/if (entry & 0x800u) {/if (0) {/' "$out/new.c" >"$out/sab2.c"
sed 's/v |= v >> 4;/;/' "$out/new.c" >"$out/sab3.c"
inc="-I$root/port/gfx -I$root/port/runtime/core -I$root/port/compat"
names=$(grep -hoE 'khdays_gfx_[a-z_0-9]+\(|kd_hd_none' "$out/new.c" | tr -d '(' | sort -u)
build() { # <file> <prefix>: its object, the public names prefixed
    defs=""; for n in $names; do defs="$defs -D$n=$2$n"; done
    cc -O2 -w $inc $defs -c "$out/$1.c" -o "$out/$1.o"
}
build old old_
for v in new sab1 sab2 sab3; do
    [ "$v" = new ] || ! cmp -s "$out/new.c" "$out/$v.c" || { echo "wide_cells_test: FAIL ($v changed nothing)"; exit 1; }
    build "$v" new_
    cc -O2 -w $inc "$root/tools/tests/wide_cells_test.c" "$out/old.o" "$out/$v.o" -lm -o "$out/$v"
done
"$out/new"
for v in sab1 sab2 sab3; do
    if "$out/$v" >/dev/null; then echo "wide_cells_test: FAIL ($v passed)"; exit 1; fi
done
echo "wide_cells_test.sh: PASS (the sabotages caught)"
