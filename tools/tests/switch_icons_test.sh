#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# ICONS's host test for the Switch's button icons (tools/tests/switch_icons_test.c,
# port/host/switch/devices_switch.c): the family `button_icons` resolves to, the Kenney names by
# position and the prompt bindings naming the physical buttons must PASS their own build, and the
# -DSWITCH_ICONS_SABOTAGE build (automatic shows the generic pad; the DS's A bound to the bottom
# button) must be caught by it -- FAIL, exit 1. Expects nothing of the environment but cc and the
# SDL3 headers (devices.h names the pad's type; nothing of SDL is linked).
#     tools/tests/switch_icons_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
cc=${CC:-cc}
out=${TMPDIR:-/tmp}/switch_icons_test.$$
plain=$out.plain
sab=$out.sab
trap 'rm -f "$plain" "$sab"' EXIT
sdl_cflags=$(pkg-config --cflags sdl3 2>/dev/null || echo -I/opt/homebrew/include)

if ! $cc -std=c11 -O2 $sdl_cflags -I"$root/port/host/switch/include" -o "$plain" \
    "$root/tools/tests/switch_icons_test.c" "$root/port/host/switch/devices_switch.c"; then
    echo "switch_icons_test.sh: FAIL -- the plain build did not compile"
    exit 1
fi
if ! "$plain"; then
    echo "switch_icons_test.sh: FAIL -- the plain run (the fix's own path)"
    exit 1
fi

if ! $cc -std=c11 -O2 -DSWITCH_ICONS_SABOTAGE $sdl_cflags -I"$root/port/host/switch/include" -o "$sab" \
    "$root/tools/tests/switch_icons_test.c" "$root/port/host/switch/devices_switch.c"; then
    echo "switch_icons_test.sh: FAIL -- the sabotage build did not compile"
    exit 1
fi
if "$sab" >/dev/null 2>&1; then
    echo "switch_icons_test.sh: FAIL -- the sabotage (automatic shows the generic pad, the DS's A on the bottom button) was not caught"
    exit 1
fi
echo "switch_icons_test.sh: PASS (families resolve, names are by position, prompts name the physical buttons, sabotage caught)"
