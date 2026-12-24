#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# SAVELIST's host test (tools/tests/savelist_test.c): the port's save list state machine driven
# against a scripted button stream, bit for bit vs the expected slot sequence (the cursor and its
# wrap, the game's own lists in pages when hd_save_list is off, the slot choose on both lists, the
# delete with X, the guest's row, the camp's save and its return to the slots) -- and the plain
# build must PASS its own run while the sabotage builds must be CAUGHT (FAIL, exit 1):
# -DSAVELIST_SABOTAGE (savelist.c puts the file next to the cursor's under the game's slot 1: load
# and save would write the wrong slot) and -DTITLELOAD_SABOTAGE (khdays_savelist_title_load_page
# names the wrong list: the title's load page would not draw over the present) and -DFLASH_SABOTAGE
# (khdays_savelist_frame_done a no-op: the view a game frame late, the game's own DS list flashes
# before the page -- docs/ai-tasks/title-load-flash.md) and -DFLASH2_SABOTAGE
# (khdays_savelist_title_load_cover's cover gone: the game's own DS list shows whenever the port's
# page is not ready -- docs/ai-tasks/title-load-flash2.md). Expects nothing of
# the environment but cc.     tools/tests/savelist_test.sh
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
out="$root/build/tests/savelist"
mkdir -p "$out/include"
cat > "$out/include/khdays_ds_symbols.h" <<'EOF'
/* the test fixture's DS addresses (port/tools/prepare.py generates the real header from the
 * decomp; the test's fake game owns these two words) */
#ifndef KHDAYS_DS_SYMBOLS_H
#define KHDAYS_DS_SYMBOLS_H
#define KHDAYS_DS_data_ov000_0205ac24 0x02001020u
#define KHDAYS_DS_gSceneCtl 0x02001000u
#endif
EOF
cflags="-O2 -std=c11 -DKHDAYS_SWITCH -I $root/port/host/switch/include -I $out/include"
cc $cflags -o "$out/test" "$root/tools/tests/savelist_test.c" "$root/port/runtime/menus/savelist.c" || exit 1
cc $cflags -DSAVELIST_SABOTAGE -o "$out/sab" "$root/tools/tests/savelist_test.c" \
    "$root/port/runtime/menus/savelist.c" || exit 1
cc $cflags -DTITLELOAD_SABOTAGE -o "$out/sab-title" "$root/tools/tests/savelist_test.c" \
    "$root/port/runtime/menus/savelist.c" || exit 1
cc $cflags -DFLASH_SABOTAGE -o "$out/sab-flash" "$root/tools/tests/savelist_test.c" \
    "$root/port/runtime/menus/savelist.c" || exit 1
cc $cflags -DFLASH2_SABOTAGE -o "$out/sab-flash2" "$root/tools/tests/savelist_test.c" \
    "$root/port/runtime/menus/savelist.c" || exit 1
cc $cflags -DONCE_SABOTAGE -o "$out/sab-once" "$root/tools/tests/savelist_test.c" \
    "$root/port/runtime/menus/savelist.c" || exit 1
cc $cflags -DVBLANK_SABOTAGE -o "$out/sab-vblank" "$root/tools/tests/savelist_test.c" \
    "$root/port/runtime/menus/savelist.c" || exit 1
if ! "$out/test"; then
    echo "savelist_test.sh: the plain build FAILED (it must PASS)"
    exit 1
fi
if "$out/sab"; then
    echo "savelist_test.sh: the SAVELIST_SABOTAGE build PASSED (the test must catch it)"
    exit 1
fi
if "$out/sab-title"; then
    echo "savelist_test.sh: the TITLELOAD_SABOTAGE build PASSED (the test must catch it)"
    exit 1
fi
if "$out/sab-flash"; then
    echo "savelist_test.sh: the FLASH_SABOTAGE build PASSED (the test must catch it)"
    exit 1
fi
if "$out/sab-flash2"; then
    echo "savelist_test.sh: the FLASH2_SABOTAGE build PASSED (the test must catch it)"
    exit 1
fi
if "$out/sab-once"; then
    echo "savelist_test.sh: the ONCE_SABOTAGE build PASSED (the test must catch it)"
    exit 1
fi
if "$out/sab-vblank"; then
    echo "savelist_test.sh: the VBLANK_SABOTAGE build PASSED (the test must catch it)"
    exit 1
fi
echo "savelist_test.sh: PASS (plain passes, all six sabotages caught)"
