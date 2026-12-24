#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# TITLELOAD's grep-check: the wiring the host test cannot execute (present_deko3d.cpp is the
# Switch's present, never built here), proven by grep alone.  tools/tests/titleload_wiring_check.sh
#  1. khdays_present_frame_side runs the overlay pass over the two screens' present behind the
#     gate (khdays_present_one_picture() && (khdays_savelist_title_load_page() ||
#     khdays_savelist_title_load_in_picture())) -- without it the title's Load list has no present
#     to draw on and the game's own DS list shows (the bug), and while the page cannot draw the
#     cover needs the pass too (title-load-flash2).
#  2. the camp screen's title-load branch asks the picture's predicate and folds the page's answer
#     into the cover (khdays_savelist_title_load_cover: 2 the page, 1 black, never the DS list).
#  3. the predicate is hd_save_list's (its ab turn via khdays_switch_hd_save_list_on) and names
#     the title's LOAD list, with the TITLELOAD_SABOTAGE hook the test's third build uses.
#  4. khdays_host_frame_publish (the game's thread) runs khdays_savelist_frame_done before the
#     mailbox swap -- the view as the picture being mailed shows it, or the frame that opens the
#     title's list is presented with the page still off and the game's own DS list flashes
#     (docs/ai-tasks/title-load-flash.md); with the FLASH_SABOTAGE hook the test's fourth build uses.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
present="$root/port/host/switch/present_deko3d.cpp"
camp="$root/port/host/screens/overhaul_camp_screen.c"
list="$root/port/runtime/menus/savelist.c"
window="$root/port/host/switch/window_switch.c"
fail=0

if ! grep -q 'khdays_savelist_title_load_page() || khdays_savelist_title_load_in_picture()' "$present"; then
    echo "titleload_wiring_check.sh: FAIL -- the two-screen present's overlay gate is gone (the title's list and its cover would not draw)"
    fail=1
fi
if ! awk '/khdays_savelist_title_load_page\(\) \|\| khdays_savelist_title_load_in_picture\(\)/{inside=1} inside{print} inside && /submitCommands/{exit}' "$present" |
    grep -q 'khdays_screens_overlay('; then
    echo "titleload_wiring_check.sh: FAIL -- the gate no longer wraps khdays_screens_overlay in khdays_present_frame_side"
    fail=1
fi
if ! grep -q 'if (!got && khdays_savelist_title_load_in_picture())' "$camp"; then
    echo "titleload_wiring_check.sh: FAIL -- the camp screen's title-load branch does not ask the picture's predicate"
    fail=1
fi
if ! grep -q 'khdays_savelist_title_load_cover(drew)' "$camp"; then
    echo "titleload_wiring_check.sh: FAIL -- the camp screen no longer folds the page's answer into the cover (the DS list shows when the page is late)"
    fail=1
fi
if ! awk '/^int khdays_savelist_title_load_page\(void\)/{inside=1} inside{print} inside && /^}/{exit}' "$list" |
    grep -q 'khdays_switch_hd_save_list_on()'; then
    echo "titleload_wiring_check.sh: FAIL -- the predicate is not gated on hd_save_list's own turn (ab's off window would keep drawing)"
    fail=1
fi
if ! awk '/^int khdays_savelist_title_load_page\(void\)/{inside=1} inside{print} inside && /^}/{exit}' "$list" |
    grep -q 'KHDAYS_SAVELIST_LOAD'; then
    echo "titleload_wiring_check.sh: FAIL -- the predicate no longer names the title's LOAD list"
    fail=1
fi
if ! grep -q 'TITLELOAD_SABOTAGE' "$list"; then
    echo "titleload_wiring_check.sh: FAIL -- the TITLELOAD_SABOTAGE hook is gone (the test's third build proves nothing)"
    fail=1
fi
# The flash fix (docs/ai-tasks/title-load-flash.md): the view publishes at the frame's publish too,
# on the game's thread, or the frame that opens the list is presented a game frame before the page.
if ! awk '/^void khdays_host_frame_publish\(/{inside=1} inside{print} inside && /^}/{exit}' "$window" |
    grep -q 'khdays_savelist_frame_done()'; then
    echo "titleload_wiring_check.sh: FAIL -- khdays_host_frame_publish no longer runs khdays_savelist_frame_done (the DS list flashes before the page)"
    fail=1
fi
if ! awk '/^void khdays_host_frame_publish\(/{inside=1} inside{print} inside && /^}/{exit}' "$window" |
    awk '/khdays_savelist_frame_done\(\)/{seen=1} /package_mailbox/{if(!seen) exit 1}'; then
    echo "titleload_wiring_check.sh: FAIL -- the view publishes after the mailbox swap (the window can present the picture before the view is up)"
    fail=1
fi
if ! grep -q 'FLASH_SABOTAGE' "$list"; then
    echo "titleload_wiring_check.sh: FAIL -- the FLASH_SABOTAGE hook is gone (the test's fourth build proves nothing)"
    fail=1
fi
# The flash round 2 (docs/ai-tasks/title-load-flash2.md): the cover's flag is set at the
# frame-publish edge before the available() ask -- while the port's list cannot take the picture
# (no words, no pieces) the picture still holds the game's own list and the cover is all that
# hides it. With the FLASH2_SABOTAGE hook the test's fifth build uses.
if ! grep -q 'FLASH2_SABOTAGE' "$list"; then
    echo "titleload_wiring_check.sh: FAIL -- the FLASH2_SABOTAGE hook is gone (the test's fifth build proves nothing)"
    fail=1
fi
if ! awk '/^void khdays_savelist_frame_done\(/{inside=1} inside{print} inside && /^}/{exit}' "$list" |
    awk '/InterlockedExchange\(&list_in_picture/{seen=1} /khdays_savelist_available\(language\(\)\)/{if(!seen) exit 1}'; then
    echo "titleload_wiring_check.sh: FAIL -- list_in_picture sets after the available() ask (the DS list shows while the port's list cannot take the picture)"
    fail=1
fi

if [ "$fail" -ne 0 ]; then
    exit 1
fi
echo "titleload_wiring_check.sh: PASS (the pass runs over the two-screen present behind the gate, the page or its cover, one predicate, hd_save_list's turn, the view at the frame's publish)"
