#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# dual_ds_models: in a memory (3D on both screens) the DS's own shape of a model a mod replaces is for the second
# screen's capture alone, never in the window's 3D over the HD model (25 Dec 2026: both Roxases drawn in one place).
# The flag's way into the lists (mod_polygon_test.c) and display.c's own filter; without the flag both must FAIL.
#     tools/tests/dual_ds_models_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/dual_ds_models"; mkdir -p "$out"
g="$root/port/gfx"
fail() { echo "dual_ds_models_test.sh: $1"; exit 1; }
awk '/^static int drop_capture_only\(KhdaysG3dList \*l\)$/{f=1} f{print} f&&/^}/{exit}' \
    "$root/port/runtime/display/display.c" >"$out/drop_capture_only.inc"
[ -s "$out/drop_capture_only.inc" ] || fail "display.c's drop_capture_only not found"
cat >"$out/stubs.c" <<'S'
int khdays_character_shadows_enabled(void) { return 0; }
unsigned long long khdays_phase_start(void) { return 0; }
void khdays_phase_end(int phase, unsigned long long since) { (void)phase; (void)since; }
S
sed '/p->flags = in->flags & (KHDAYS_G3D_HUD/,/;/s/KHDAYS_G3D_CAPTURE_ONLY/0/' \
    "$g/g3d_geometry.c" >"$out/lost.c"
cmp -s "$g/g3d_geometry.c" "$out/lost.c" && fail "the sabotage changed nothing"
build() { # name, geometry, test
    cc -std=gnu11 -O2 -I "$g" -I "$out" -o "$out/$1" "$3" "$2" "$g/character_shadow.c" "$g/g3d_interp.c" \
        "$out/stubs.c" -lm || fail "build $1"
}
t="$root/tools/tests/dual_ds_models_list.c"; m="$root/port/tests/mod_polygon_test.c"
build list "$g/g3d_geometry.c" "$t"
build polygons "$g/g3d_geometry.c" "$m"
build list_lost "$out/lost.c" "$t"
build polygons_lost "$out/lost.c" "$m"
"$out/list" || fail "the DS's model reaches the window"
"$out/polygons" || fail "mod_polygon_test FAILED"
"$out/list_lost" 2>/dev/null && fail "the lost flag not caught (list)"
"$out/polygons_lost" 2>/dev/null && fail "the lost flag not caught (polygons)"
echo "dual_ds_models_test.sh: PASS (the lost flag caught twice)"
