#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# fsr3d's host tests (FSR3D):
#  (1) tools/tests/fsr3d_test.c: the size math of both modes (3D 768x576 -> 960x720 handheld, 1024x768 -> 1440x1080 docked).
#  (2) the wiring: fsr3d appended last in the struct and the initializer, parsed (ab too), the ini template line, the
#      settings log, fsr3d == 2 in the ++lever_turn gate, the window line, the ab reader.
#  (3) the 2D never goes through EASU: the present's own EASU stays upscale = fsr's alone, the pack's EASU is raster3d's
#      (3D targets), the onescreen shaders carry no EASU, and fsr3d feeds EASU only through frame.dyn_fsr.
#  (4) a sabotage (the gate line removed from a copy of the tree) must FAIL the checks.
#     tools/tests/fsr3d_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/fsr3d"
mkdir -p "$out"
cc -O1 -Wall -o "$out/fsr3d_test" "$root/tools/tests/fsr3d_test.c" || { echo "fsr3d_test.sh: build failed"; exit 1; }
"$out/fsr3d_test" || exit 1

# check_tree <root>: the structural checks; prints the first failure and returns 1
check_tree() {
    r=$1
    sw="$r/port/host/switch"
    fail() { echo "fsr3d_test.sh: $1"; return 1; }
    # the struct's last field and the initializer's last line
    last=$(awk '/^typedef struct/{s=1} s&&/^    int [a-z0-9_]+;/{l=$2} /^} KhdaysSwitchSettings;/{print l; exit}' "$sw/include/switch_sys.h")
    # later levers' fields may follow fsr3d (pic_piece_lean): it must be present, appended after pic_overlay
    grep -qE '^    int fsr3d;' "$sw/include/switch_sys.h" || fail "fsr3d is not in the struct ($last)" || return 1
    tail=$(awk '/^static KhdaysSwitchSettings settings|^static .*settings = \{/{f=1} f&&/^    [0-9]/{l=$0} f&&/^};/{print l; exit}' "$sw/profile_switch.c")
    grep -qF '0,   /* fsr3d:' "$sw/profile_switch.c" || fail "fsr3d's initializer line is missing ($tail)" || return 1
    grep -q 'strcasecmp(key, "fsr3d")' "$sw/profile_switch.c" || fail "fsr3d is not parsed" || return 1
    grep -A3 'strcasecmp(key, "fsr3d")' "$sw/profile_switch.c" | grep -q 'settings.fsr3d = 2' || fail "fsr3d ab is not parsed" || return 1
    grep -q '"fsr3d = off ' "$sw/profile_switch.c" || fail "no ini template line" || return 1
    grep -q 'settings: fsr3d=%s' "$sw/profile_switch.c" || fail "no settings log line" || return 1
    # the ab gate
    grep -qF 'khdays_switch_settings()->fsr3d == 2 ||' "$sw/compose2d_deko3d.c" || fail "fsr3d == 2 is not in the lever_turn gate" || return 1
    awk '/fsr3d == 2 \|\|/{g=1} g&&/\+\+lever_turn/{ok=1} END{exit !ok}' "$sw/compose2d_deko3d.c" || fail "the gate does not reach ++lever_turn" || return 1
    grep -A4 'int khdays_switch_fsr3d_on' "$sw/compose2d_deko3d.c" | grep -q 'lever_turn & 1u' || fail "ab does not flip on lever_turn & 1" || return 1
    # the log line
    grep -q 'fsr3d: %s window, 3D %ux%u -> %ux%u (%s), EASU ms mean %.2f, picture ms mean %.2f (on) vs %.2f (off)' "$sw/onescreen_switch.c" || fail "the window line's format changed" || return 1
    # (3) the 2D path: the present's EASU is upscale's, guarded by the setting; the onescreen shaders have none
    grep -q 'upscale == 1' "$sw/present_deko3d.cpp" || fail "present's EASU lost its upscale guard" || return 1
    if grep -il 'easu' "$r"/port/switch/shaders/onescreen*.glsl "$r"/port/switch/shaders/compose2d*.glsl "$r"/port/switch/shaders/gl2d*.glsl 2>/dev/null | grep -q .; then fail "a 2D or picture shader carries EASU" || return 1; fi
    if grep -q 'fsr3d' "$sw/present_deko3d.cpp" "$sw/screens_deko3d.cpp" 2>/dev/null; then fail "the present (the 2D's stretch) knows fsr3d" || return 1; fi
    grep -q 'frame.dyn_fsr = fsr_light ? 0u : 1u' "$sw/raster3d_deko3d.c" || fail "the 3D's EASU is not through dyn_fsr" || return 1
    grep -q 'khdays_raster3d_nx_fsr3d(fsr_cached' "$sw/onescreen_switch.c" || fail "the picture does not hand the draw N to raster3d" || return 1
    grep -q 'counts\[1\]' "$sw/raster3d_deko3d.c" && grep -q 'bilinear' "$sw/raster3d_deko3d.c" || fail "the bilinear fallback is not counted" || return 1
    return 0
}
check_tree "$root" || exit 1
echo "fsr3d_test.sh: wiring ok"
# (4) sabotage: the gate removed in a copy must fail
sab="$out/sab"
rm -rf "$sab"; mkdir -p "$sab/port/host/switch/include" "$sab/port/switch/shaders"
cp "$root"/port/host/switch/*.c "$root"/port/host/switch/*.cpp "$sab/port/host/switch/"
cp "$root"/port/host/switch/include/switch_sys.h "$sab/port/host/switch/include/"
cp "$root"/port/switch/shaders/*.glsl "$sab/port/switch/shaders/"
sed -i.bak '/khdays_switch_settings()->fsr3d == 2 ||/d' "$sab/port/host/switch/compose2d_deko3d.c"
if check_tree "$sab" >/dev/null 2>&1; then echo "fsr3d_test.sh: SABOTAGE (gate removed) NOT caught"; exit 1; fi
cp "$root/port/host/switch/compose2d_deko3d.c" "$sab/port/host/switch/"
sed -i.bak 's/lever_turn & 1u/lever_turn \& 2u/' "$sab/port/host/switch/compose2d_deko3d.c"
if check_tree "$sab" >/dev/null 2>&1; then echo "fsr3d_test.sh: SABOTAGE (ab bit) NOT caught"; exit 1; fi
cp "$root/port/host/switch/compose2d_deko3d.c" "$sab/port/host/switch/"
echo "EASU" >> "$sab/port/switch/shaders/onescreen.comp.glsl"
if check_tree "$sab" >/dev/null 2>&1; then echo "fsr3d_test.sh: SABOTAGE (EASU in a picture shader) NOT caught"; exit 1; fi
echo "fsr3d_test.sh: sabotages caught"
echo "fsr3d_test.sh: PASS"
