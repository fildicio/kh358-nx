#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# cutblack2's host test (tools/tests/cutblack2_test.c): a palette fade then restore, and a blank replacement.
# The -DTEXTURES_CUTBLACK2_SABOTAGE build must be caught (FAIL). Needs nothing but cc.
#     tools/tests/cutblack2_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/cutblack2"
mkdir -p "$out"
src="$root/tools/tests/cutblack2_test.c $root/port/runtime/mods/textures.c $root/port/gfx/mips.c"
incs="-I$root/port/host/switch/include -I$root/port/host/switch -I$root/port"
defs="-D_strdup=strdup"
libs="-lpthread -lm"
cc -O2 -std=c11 $defs -o "$out/test" $src $incs $libs || exit 1
cc -O2 -std=c11 $defs -DTEXTURES_CUTBLACK2_SABOTAGE -o "$out/sab" $src $incs $libs || exit 1
if ! "$out/test"; then echo "cutblack2_test.sh: the plain build FAILED (it must PASS)"; exit 1; fi
if "$out/sab" >/dev/null; then echo "cutblack2_test.sh: the sabotage build PASSED (the test must catch it)"; exit 1; fi
echo "cutblack2_test.sh: PASS (plain passes, the no-restore/no-guard sabotage caught)"
