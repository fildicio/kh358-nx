#!/bin/sh
# TITLELOAD's grep-check: the wiring the host test cannot execute (present_deko3d.cpp is the
# Switch's present, never built here), proven by grep alone.  tools/tests/titleload_wiring_check.sh
#  1. khdays_present_frame_side runs the overlay pass over the two screens' present behind the
#     gate (khdays_present_one_picture() && khdays_savelist_title_load_page()) -- without it the
#     title's Load list has no present to draw on and the game's own DS list shows (the bug).
#  2. the camp screen's title-load branch asks the same predicate (one source of truth for who
#     draws the title's list).
#  3. the predicate is hd_save_list's (its ab turn via khdays_switch_hd_save_list_on) and names
#     the title's LOAD list, with the TITLELOAD_SABOTAGE hook the test's third build uses.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
present="$root/port/host/switch/present_deko3d.cpp"
camp="$root/port/host/screens/overhaul_camp_screen.c"
list="$root/port/runtime/menus/savelist.c"
fail=0

if ! grep -q 'khdays_present_one_picture() && khdays_savelist_title_load_page()' "$present"; then
    echo "titleload_wiring_check.sh: FAIL -- the two-screen present's overlay gate is gone (the title's list would not draw)"
    fail=1
fi
if ! awk '/khdays_present_one_picture\(\) && khdays_savelist_title_load_page\(\)/{inside=1} inside{print} inside && /submitCommands/{exit}' "$present" |
    grep -q 'khdays_screens_overlay('; then
    echo "titleload_wiring_check.sh: FAIL -- the gate no longer wraps khdays_screens_overlay in khdays_present_frame_side"
    fail=1
fi
if ! grep -q 'if (!got && khdays_savelist_title_load_page())' "$camp"; then
    echo "titleload_wiring_check.sh: FAIL -- the camp screen's title-load branch does not ask the shared predicate"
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

if [ "$fail" -ne 0 ]; then
    exit 1
fi
echo "titleload_wiring_check.sh: PASS (the pass runs over the two-screen present behind the gate, one predicate, hd_save_list's turn)"
