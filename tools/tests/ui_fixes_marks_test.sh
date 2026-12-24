#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# UIFIXES problem 2 host test: the mark gates mark exactly what the picture changes with ui_fixes on
# (every frame with it off), and the sabotage build (each gate's motion clause dropped) is caught.
set -e
root=$(cd "$(dirname "$0")/../.." && pwd)
out=${TMPDIR:-/tmp}/khdays-ui-fixes-marks-test
rm -rf "$out"
mkdir -p "$out"
cxx=${CXX:-c++}
cc=${CC:-cc}

srcs="
port/ui/kh2_portrait_hud.cpp
port/ui/kh2_party_hud.cpp
port/ui/kh2_hud_labels.cpp
port/ui/kh2_portrait.cpp
port/ui/kh2_hp_gauge.cpp
port/ui/kh2_enemy_hud.cpp
port/ui/kh2_enemy_gauge.cpp
port/ui/kh2_hp_config.cpp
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
        extra=
        case $mode:$f in
        sabotage:port/ui/kh2_portrait_hud.cpp | sabotage:port/ui/kh2_hud_labels.cpp | sabotage:port/ui/kh2_enemy_hud.cpp)
            extra=-DUI_FIXES_SABOTAGE
            ;;
        esac
        $cxx -std=c++20 -O1 -Iport -Iassets/include -Itools/tests/stb_stub -I/opt/homebrew/include $extra -c "$root/$f" -o "$dir/${f//\//_}.o" 2> "$dir/${f//\//_}.err" || {
            head -20 "$dir/${f//\//_}.err"
            exit 1
        }
    done
    for f in $cs; do
        extra=
        case $f in
        port/ui/parts.c) extra=-Dkhdays_ui_part_mark=khdays_ui_part_mark_registry ;;
        esac
        $cc -std=c11 -O1 -Iport -I/opt/homebrew/include $extra -c "$root/$f" -o "$dir/${f//\//_}.o" 2> "$dir/${f//\//_}.err" || {
            head -20 "$dir/${f//\//_}.err"
            exit 1
        }
    done
    $cxx -std=c++20 -O1 -Iport -Iassets/include -Itools/tests/stb_stub -I/opt/homebrew/include -c "$root/tools/tests/ui_fixes_marks_test.cpp" -o "$dir/test.o" 2> "$dir/test.err" || {
        head -20 "$dir/test.err"
        exit 1
    }
    $cxx "$dir"/*.o -L/opt/homebrew/lib -lSDL3 -lpng -o "$dir/marks" 2> "$dir/link.err" || {
        head -30 "$dir/link.err"
        exit 1
    }
}

build plain
if "$out/plain/marks" > "$out/plain.log" 2>&1; then
    tail -2 "$out/plain.log"
    echo "ui_fixes marks test: PASS (plain build behaves)"
else
    tail -12 "$out/plain.log"
    echo "ui_fixes marks test: FAIL (plain build broke)"
    exit 1
fi

build sabotage
if "$out/sabotage/marks" > "$out/sabotage.log" 2>&1; then
    grep "^marks:" "$out/sabotage.log" | tail -4
    echo "ui_fixes marks test: FAIL (sabotage build was not caught)"
    exit 1
fi
grep "^marks:" "$out/sabotage.log" | tail -4
echo "ui_fixes marks test: PASS (sabotage caught)"
