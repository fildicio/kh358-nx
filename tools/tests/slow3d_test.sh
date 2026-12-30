#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# The camp's Roxas in the DS's dots (30 Dec): slow3d.h's rule, the old one caught, and the code that must use it.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/slow3d"; mkdir -p "$out"
nx="$root/port/host/switch"
fail() { echo "slow3d_test.sh: FAIL -- $1"; exit 1; }
cc -std=c11 -Wall -Wextra -Werror -I "$nx" "$root/tools/tests/slow3d_test.c" -o "$out/t" || fail "does not build"
"$out/t" || fail "a menu's 3D falls to the DS's dots, or a heavy scene does not"
cc -std=c11 -DKHDAYS_SLOW3D_SABOTAGE -I "$nx" "$root/tools/tests/slow3d_test.c" -o "$out/s" || fail "the sabotage does not build"
"$out/s" >"$out/s.txt" && fail "the old rule PASSED"
grep -q "Roxas never in the DS's dots" "$out/s.txt" || fail "the old rule fails, but not for the menu's Roxas"
grep -q 'hd_3d ? khdays_raster3d_nx_scale(&p->list3d, scale) : 1;' "$nx/onescreen_switch.c" || fail "the picture does not ask the rule"
grep -q 'khdays_switch_sys_load_boost_since(inflight_began_ms)' "$nx/raster3d_deko3d.c" || fail "the boost is not asked for"
f=load_boost_test
cc -std=c11 -O2 -Wall -Wextra -Werror -I "$nx" "$root/tools/tests/$f.c" "$nx/load_boost.c" -o "$out/$f" || fail "$f does not build"
"$out/$f" || fail "$f"
echo "slow3d_test.sh: PASS (a menu's 3D always at N; the old rule caught)"
