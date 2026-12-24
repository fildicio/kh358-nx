#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# CPU2 part 2 host test: the mission panel's mark gate keeps the picture bit-for-bit the always-mark
# run (baseline vs gated dumps diffed every frame), marks exactly the frames the picture moves on,
# and the sabotage build (the status compare dropped) is caught both in-test and by the dump diff.
#  1. plain build: baseline (cpu2 off, mark every frame) and gated (cpu2 on, emit only on marked
#     frames -- the text collect's replay) must print identical per-frame picture hashes.
#  2. the gated run's own assertions: a moved picture must be marked, changed inputs must mark,
#     and a long still stretch must stay unmarked (the win).
#  3. -DCPU2_SABOTAGE build (mark.status overwritten with the previous frame's): a changed counter
#     never marks and the replay goes stale -- the run or the dump diff must fail.
set -e
root=$(cd "$(dirname "$0")/../.." && pwd)
out=${TMPDIR:-/tmp}/khdays-cpu2-marks-test
rm -rf "$out"
mkdir -p "$out"
cxx=${CXX:-c++}
cc=${CC:-cc}

srcs="
port/ui/kh2_hp_gauge.cpp
port/ui/kh2_hp_config.cpp
port/ui/kh2_enemy_gauge.cpp
port/ui/kh2_font.cpp
port/ui/flat_json.cpp
port/host/render/kh2_sequence_asset.cpp
port/gfx/kh2_sequence.cpp
assets/src/dds.cpp
assets/src/image.cpp
assets/src/kh2_bar.cpp
assets/src/kh2_effect.cpp
assets/src/kh2_sequence.cpp
"
cs="port/host/app/hud_settings.c"

build() {
    mode=$1 # "" plain, sabotage
    dir=$out/$mode
    mkdir -p "$dir"
    for f in $srcs; do
        $cxx -std=c++20 -O1 -Iport -Iassets/include -Itools/tests/stb_stub -I/opt/homebrew/include -c "$root/$f" \
            -o "$dir/${f//\//_}.o" 2> "$dir/${f//\//_}.err" || {
            head -20 "$dir/${f//\//_}.err"
            exit 1
        }
    done
    for f in $cs; do
        $cc -std=c11 -O1 -Iport -I/opt/homebrew/include -c "$root/$f" -o "$dir/${f//\//_}.o" 2> "$dir/${f//\//_}.err" || {
            head -20 "$dir/${f//\//_}.err"
            exit 1
        }
    done
    extra=
    [ "$mode" = sabotage ] && extra=-DCPU2_SABOTAGE
    # the sabotage flag lands here: the panel is compiled inside this test's translation unit
    $cxx -std=c++20 -O1 $extra -Iport -Iassets/include -Itools/tests/stb_stub -I/opt/homebrew/include \
        -c "$root/tools/tests/cpu2_marks_test.cpp" -o "$dir/test.o" 2> "$dir/test.err" || {
        head -20 "$dir/test.err"
        exit 1
    }
    $cxx "$dir"/*.o -L/opt/homebrew/lib -lSDL3 -lpng -o "$dir/marks" 2> "$dir/link.err" || {
        head -30 "$dir/link.err"
        exit 1
    }
}

build plain
"$out/plain/marks" baseline > "$out/baseline.log" 2> "$out/baseline.err" || {
    tail -8 "$out/baseline.err"
    echo "cpu2 marks test: FAIL (the always-mark baseline broke)"
    exit 1
}
if "$out/plain/marks" gated > "$out/gated.log" 2> "$out/gated.err"; then
    tail -2 "$out/gated.err"
else
    tail -8 "$out/gated.err"
    echo "cpu2 marks test: FAIL (the gated run's assertions)"
    exit 1
fi
if diff -q "$out/baseline.log" "$out/gated.log" > /dev/null; then
    echo "cpu2 marks test: PASS (gated pictures bit-for-bit the always-mark run)"
else
    diff "$out/baseline.log" "$out/gated.log" | head -8
    echo "cpu2 marks test: FAIL (the gate left a stale frame)"
    exit 1
fi

build sabotage
if "$out/sabotage/marks" gated > "$out/sabotage.log" 2> "$out/sabotage.err" &&
    diff -q "$out/baseline.log" "$out/sabotage.log" > /dev/null; then
    echo "cpu2 marks test: FAIL (sabotage build was not caught)"
    exit 1
fi
tail -3 "$out/sabotage.err"
echo "cpu2 marks test: PASS (sabotage caught)"
