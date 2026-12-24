#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# SPRITES2D's host test: plain build PASS, -DSPRITE_RECTS_SABOTAGE (old boxes dropped) must FAIL, and the
# ab-lever wiring greps (gate, ab line, trigger mask).
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/sprite_rects"
mkdir -p "$out"
cc -O2 -std=c11 -I"$root/port" -o "$out/test" "$root/tools/tests/sprite_rects_test.c" || exit 1
cc -O2 -std=c11 -DSPRITE_RECTS_SABOTAGE -I"$root/port" -o "$out/sab" "$root/tools/tests/sprite_rects_test.c" || exit 1
"$out/test" || { echo "sprite_rects_test.sh: plain build FAILED"; exit 1; }
if "$out/sab" >/dev/null; then echo "sprite_rects_test.sh: sabotage PASSED (must fail)"; exit 1; fi
f="$root/port/host/switch/compose2d_deko3d.c"
gate=$(grep -n '++lever_turn' "$f" | head -1 | cut -d: -f1)
awk -v to="$gate" 'NR > to - 45 && NR < to && /gpu2d_sprites == 2/' "$f" | grep -q . || { echo "gpu2d_sprites == 2 not in the ++lever_turn gate"; exit 1; }
grep -q 'gpu2d_sprites ab: %s' "$f" || { echo "no ab line"; exit 1; }
grep -q '1u << WHY_DESC_SPRITES' "$f" || { echo "trigger mask missing"; exit 1; }
echo "sprite_rects_test.sh: PASS"
