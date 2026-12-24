#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
"""The game hooks that live in the PC's diag.c, against the Switch's diag_stub.c.

prepare.py injects calls to khdays_trace_script (Game_RunActionScript) and khdays_check_update
(Obj_UpdateAll) into the game. On the PC they are in port/runtime/core/diag.c; the Switch builds
port/host/switch/diag_stub.c instead. Besides their diagnostics they hand the game the port's own work
(the scene skips, the menus' watches): a call the stub lacks links fine and fails silently in play --
8 Dec: khdays_scene_step was missing, every scene replaced by an HD video never ended (black screen).

So every khdays_* call in the PC hooks must also be in the stub's, unless it is listed below as
diagnostics only. Fails the build otherwise.
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PC = ROOT / "port/runtime/core/diag.c"
NX = ROOT / "port/host/switch/diag_stub.c"

# hook -> the functions whose bodies make it up, on each side
HOOKS = {
    "khdays_trace_script": (["khdays_trace_script"], ["khdays_trace_script"]),
    "khdays_check_update": (["khdays_check_update", "check_update"], ["khdays_check_update"]),
}

# PC calls that only trace or name things (no effect on the game)
DIAGNOSTIC_ONLY = {"khdays_function_lookup", "khdays_debugf", "khdays_log",
                   "khdays_events_vblank_count"}  # KHDAYS_TRACE_UPDATES's frame sets


def body(text, name):
    m = re.search(r"^[a-z][^;\n]*\b%s\s*\([^;{]*\)\s*\{" % re.escape(name), text, re.M)
    if m is None:
        return None
    depth, i = 1, m.end()
    while depth and i < len(text):
        depth += {"{": 1, "}": -1}.get(text[i], 0)
        i += 1
    return re.sub(r"/\*.*?\*/|//[^\n]*", "", text[m.end():i], flags=re.S)


def calls(text, names):
    found = set()
    for name in names:
        b = body(text, name)
        if b is None:
            sys.exit("diag-hooks-check: FAIL: %s not found" % name)
        found |= set(re.findall(r"\b(khdays_\w+)\s*\(", b))
    return found


def main():
    pc, nx = PC.read_text(), NX.read_text()
    bad = []
    for hook, (pc_names, nx_names) in HOOKS.items():
        missing = calls(pc, pc_names) - calls(nx, nx_names) - DIAGNOSTIC_ONLY
        bad += ["%s: the PC calls %s, the Switch stub does not" % (hook, c) for c in sorted(missing)]
    if bad:
        print("diag-hooks-check: FAIL\n  " + "\n  ".join(bad), file=sys.stderr)
        sys.exit(1)
    print("diag-hooks-check: PASS")


if __name__ == "__main__":
    main()
