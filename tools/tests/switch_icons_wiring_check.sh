#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# ICONS's wiring grep-check (the pattern of tools/tests/file_cache_ab_check.sh): the parts that
# only the Switch build links must still fit together --
#   1. port/switch/CMakeLists.txt lists the files the shims live in (RULE: a new .c must be listed),
#   2. every "switch_" icon name the prompts can ask for (devices_switch.c's table, button_icons.c's
#      built stick/dpad names) is embedded in the NRO's Kenney set (KHDAYS_PAD_ICONS),
#   3. the prompt bindings name the physical buttons window_switch.c maps the DS's own to
#      (its KH2_BUTTONS/DS_BUTTONS and the actions maps; A is east, B south, X north, Y west on the
#      Switch's diamond, plus is Start, minus is Select).
#     tools/tests/switch_icons_wiring_check.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
cmake_file="$root/port/switch/CMakeLists.txt"
devices="$root/port/host/switch/devices_switch.c"
stubs="$root/port/host/switch/host_stubs.c"
window="$root/port/host/switch/window_switch.c"
fail=0
say() { echo "switch_icons_wiring_check.sh: $1"; }

# 1. the Switch target lists the files with the shims and the embedded icon lookup
for f in host/switch/devices_switch.c host/switch/host_stubs.c; do
    if ! grep -q "$f" "$cmake_file"; then
        say "FAIL -- port/switch/CMakeLists.txt does not list $f"
        fail=1
    fi
done

# 2. every switch_ name the prompts can ask for is in the embedded set (KHDAYS_PAD_ICONS)
for name in $(grep -o '"[a-z0-9_]*"' "$devices" | tr -d '"' | grep '^switch_' | sort -u); do
    if ! grep -q "Nintendo Switch:$name\"" "$cmake_file"; then
        say "FAIL -- $name is not in KHDAYS_PAD_ICONS (the prompts would draw no icon)"
        fail=1
    fi
done
# button_icons.c builds the stick's ways and the D-pad's whole/ways itself ("switch_stick_l_up"...):
# they come from the CMake foreach over the same names
for name in switch_dpad_none switch_dpad_horizontal switch_dpad_vertical; do
    if ! grep -q "Nintendo Switch:$name\"" "$cmake_file"; then
        say "FAIL -- $name is not in KHDAYS_PAD_ICONS (button_icons.c builds its name)"
        fail=1
    fi
done
if ! grep -q 'switch_stick_l_${way}" "Nintendo Switch:switch_stick_r_${way}"' "$cmake_file"; then
    say "FAIL -- the sticks' ways are not embedded (button_icons.c stick_icon)"
    fail=1
fi
if ! grep -q 'foreach(way up down left right horizontal vertical)' "$cmake_file"; then
    say "FAIL -- the sticks' ways list is not the one button_icons.c asks for"
    fail=1
fi

# 3. the bindings name the physical buttons window_switch.c maps the DS's keys to.
# "the switch <button>: <what it plays>" rows: window_switch.c's pair/action, devices_switch.c's row.
check_row() { # <window_switch grep> <devices_switch grep> <what>
    if ! grep -q "$2" "$window"; then
        say "FAIL -- window_switch.c no longer maps $3 ($1)"
        fail=1
    fi
    if ! grep -q "$3" "$devices"; then
        say "FAIL -- devices_switch.c no longer binds $3 ($1)"
        fail=1
    fi
}
check_row "the DS's A (east)" "{KHDAYS_SWITCH_BTN_A, KHDAYS_KEY_A}" "KHDAYS_ACT_A, KHDAYS_PAD_EAST"
check_row "the DS's B (south)" "{KHDAYS_SWITCH_BTN_B, KHDAYS_KEY_B}" "KHDAYS_ACT_B, KHDAYS_PAD_SOUTH"
check_row "the DS's X (north)" "{KHDAYS_SWITCH_BTN_X, KHDAYS_KEY_X}" "KHDAYS_ACT_X, KHDAYS_PAD_NORTH"
check_row "the DS's Y (west)" "{KHDAYS_SWITCH_BTN_Y, KHDAYS_KEY_Y}" "KHDAYS_ACT_Y, KHDAYS_PAD_WEST"
check_row "the DS's L" "{KHDAYS_SWITCH_BTN_L, KHDAYS_KEY_L}" "KHDAYS_ACT_L, KHDAYS_PAD_LEFTSHOULDER"
check_row "Start (plus)" "{KHDAYS_SWITCH_BTN_PLUS, KHDAYS_KEY_START}" "KHDAYS_ACT_START, KHDAYS_PAD_START"
check_row "Select (minus)" "{KHDAYS_SWITCH_BTN_MINUS, KHDAYS_KEY_SELECT}" "KHDAYS_ACT_SELECT, KHDAYS_PAD_BACK"
check_row "the DS's up" "{KHDAYS_SWITCH_BTN_UP, KHDAYS_KEY_UP}" "KHDAYS_ACT_UP, KHDAYS_PAD_DPUP"
# the KH2 preset's own: R3 the DS's R, R lock-on, ZR/ZL the next/previous target
check_row "R3 the DS's R (KH2)" "{KHDAYS_SWITCH_BTN_STICK_R, KHDAYS_KEY_R}" "KHDAYS_ACT_R, KHDAYS_PAD_RIGHTSTICK"
check_row "R lock-on (KH2)" "KHDAYS_SWITCH_BTN_R) ? KHDAYS_ACTION_LOCK_ON" "KHDAYS_ACT_LOCK_ON, KHDAYS_PAD_RIGHTSHOULDER"
check_row "ZR the next target (KH2)" "KHDAYS_SWITCH_BTN_ZR) ? KHDAYS_ACTION_TARGET_NEXT" "KHDAYS_ACT_TARGET_NEXT, KHDAYS_PAD_RIGHTTRIGGER"
check_row "ZL the previous target (KH2)" "KHDAYS_SWITCH_BTN_ZL) ? KHDAYS_ACTION_TARGET_PREV" "KHDAYS_ACT_TARGET_PREV, KHDAYS_PAD_LEFTTRIGGER"
# the DS layout's own: R is R
check_row "the DS's R (ds layout)" "{KHDAYS_SWITCH_BTN_R, KHDAYS_KEY_R}" "KHDAYS_ACT_R, KHDAYS_PAD_RIGHTSHOULDER"

if [ "$fail" -ne 0 ]; then
    exit 1
fi
say "PASS (the files are listed, every prompt's icon is embedded, the bindings name window_switch.c's buttons)"
