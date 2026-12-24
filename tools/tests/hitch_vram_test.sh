#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# hitch_vram's host test (tools/tests/hitch_vram_test.c): runtime/core/vram.c as it was before the lever
# (the base commit's file) and as it is now (hitch_vram on) run the same random VRAMCNT + game-write
# sequences; every window byte, store byte, page table and dirty bit must match after each step (PASS).
# Sabotage builds (see below) must be caught -- FAIL, exit 1.
# The grep checks prove the ab wiring (gate + ab line). Needs cc, git, sed.
#     tools/tests/hitch_vram_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/hitch_vram"
mkdir -p "$out"
core="$root/port/runtime/core"
# the file before the lever (khdays-port commit 2e6e2326), its includes made absolute
git -C "$root" show 2e6e2326:port/runtime/core/vram.c |
    sed "s|#include \"|#include \"$core/|" >"$out/vram_ref.c" || exit 1
sed "s|#include \"|#include \"$core/|" "$core/vram.c" >"$out/vram_new.c"
# sabotage 1: the closure ignores where a parked bank's bytes are (another bank mapped over a parked window
# does not materialise it); sabotage 2: materialise_all forgets to clear the window
perl -0pe 's/windows_overlap\(bank, home_cpu\(bank\), m, to\[m\]\.cpu\)\)\) \{/windows_overlap(bank, place[bank].cpu, m, to[m].cpu))) {/' \
    "$out/vram_new.c" >"$out/vram_sab1.c"
perl -0pe 's/memset\(\(void \*\)KHDAYS_W\(parked\[bank\]\), 0, khdays_vram_bank_size\[bank\]\);//' \
    "$out/vram_new.c" >"$out/vram_sab2.c"
# sabotage 3: a direct upload misses a bank's later pages; sabotage 4: it leaves the display's kept state alone
perl -0pe 's/pages\.page\[area\]\[\(offset \+ done\) \/ KHDAYS_VRAM_PAGE\] \+ in/pages.page[area][offset \/ KHDAYS_VRAM_PAGE] + in/' \
    "$out/vram_new.c" >"$out/vram_sab3.c"
perl -0pe 's/(two the game.s way makes \*\/\n    khdays_vram_clear_all_dirty\(\);\n)    khdays_display_vram_remapped\(\);/$1/' \
    "$out/vram_new.c" >"$out/vram_sab4.c"
for n in 1 2 3 4; do
    if cmp -s "$out/vram_new.c" "$out/vram_sab$n.c"; then
        echo "hitch_vram_test.sh: the sabotage $n edit did not apply"
        exit 1
    fi
done
incs="-I$root/port -I$core -I$root/port/runtime"
cc -O2 -std=c11 -D_POSIX_C_SOURCE=200809L -DPFX=ref_ -DBASE_FILE -DVRAM_SRC="\"$out/vram_ref.c\"" $incs -c \
    "$root/tools/tests/hitch_vram_inst.c" -o "$out/ref.o" || exit 1
cc -O2 -std=c11 -D_POSIX_C_SOURCE=200809L -DPFX=eag_ -DVRAM_SRC="\"$out/vram_new.c\"" $incs -c \
    "$root/tools/tests/hitch_vram_inst.c" -o "$out/eag.o" || exit 1
cc -O2 -std=c11 -c "$root/tools/tests/hitch_vram_test.c" -o "$out/test.o" || exit 1
for v in new sab1 sab2 sab3 sab4; do
    cc -O2 -std=c11 -D_POSIX_C_SOURCE=200809L -DPFX=new_ -DVRAM_SRC="\"$out/vram_$v.c\"" $incs -c \
        "$root/tools/tests/hitch_vram_inst.c" -o "$out/$v.o" || exit 1
    cc -O2 -o "$out/run_$v" "$out/test.o" "$out/ref.o" "$out/eag.o" "$out/$v.o" "$root/port/gpu/vram_map.c" || exit 1
done
if ! "$out/run_new" 2>/dev/null; then
    "$out/run_new" 2>&1 | tail -5
    echo "hitch_vram_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
"$out/run_new" 2>/dev/null | grep -v '^$'
for v in sab1 sab2 sab3 sab4; do
    if "$out/run_$v" >/dev/null 2>&1; then
        echo "hitch_vram_test.sh: sabotage $v PASSED (the test must catch it)"
        exit 1
    fi
done
cf="$root/port/host/switch/compose2d_deko3d.c"
gate=$(grep -n '++lever_turn' "$cf" | head -1 | cut -d: -f1)
if [ -z "$gate" ] || ! awk -v to="$gate" 'NR > to - 45 && NR < to && /hitch_vram == 2/' "$cf" | grep -q .; then
    echo "hitch_vram_test.sh: hitch_vram == 2 is not in the ++lever_turn gate (the ab turn never advances)"
    exit 1
fi
if ! grep -q 'hitch_vram ab: %s' "$cf"; then
    echo "hitch_vram_test.sh: no hitch_vram ab: line"
    exit 1
fi
echo "hitch_vram_test.sh: PASS (plain passes, the sabotages caught, the ab gate and line wired)"
