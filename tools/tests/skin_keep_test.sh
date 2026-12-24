#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# The green flash at a cutscene's start: skin_keep.h's rule, the old one caught, and the code that must use it.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/skin_keep"; mkdir -p "$out"
fail() { echo "skin_keep_test.sh: FAIL -- $1"; exit 1; }
cc -std=c11 -Wall -Wextra -Werror "$root/tools/tests/skin_keep_test.c" -o "$out/t" || fail "does not build"
"$out/t" || fail "a held picture loses its room"
cc -std=c11 -DSKIN_KEEP_SABOTAGE "$root/tools/tests/skin_keep_test.c" -o "$out/s" || fail "the sabotage does not build"
"$out/s" && fail "the old rule PASSED"
grep -q 'khdays_skin_batch_done(b->serial, khdays_display_3d_serial(), skin.held)' "$root/port/host/switch/skin_deko3d.c" || fail "the rule is not used"
takes=$(grep -c 'package_host = atomic_exchange(&package_mailbox' "$root/port/host/switch/window_switch.c")
holds=$(grep -c 'khdays_skin_nx_hold(frame_packages\[package_host\]->list3d_serial);' "$root/port/host/switch/window_switch.c")
[ "$takes" -gt 0 ] && [ "$takes" = "$holds" ] || fail "the window takes a picture without holding its rows ($takes, $holds)"
echo "skin_keep_test.sh: PASS (any stall keeps the room; the old rule caught)"
