#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
"""Name the callers in a stderr log's "ledger:" lines (port/host/switch/alloc_ledger.c): who holds the memory.

Usage: scripts/decode-ledger.py <stderr.log> <khdays.elf of the same build>
"""
from __future__ import annotations

import importlib.util
import re
import sys
from pathlib import Path

HEAD = re.compile(r"^(ledger: .*), anchor ([0-9a-f]+)")
LINE = re.compile(r"^ledger\[(\d+)\] ([0-9a-f]+) (.*)")


def main(argv: list[str]) -> int:
    if len(argv) != 3:
        sys.exit(__doc__)
    spec = importlib.util.spec_from_file_location("stall", Path(__file__).with_name("decode-stall.py"))
    stall = importlib.util.module_from_spec(spec)
    sys.modules["stall"] = stall
    spec.loader.exec_module(stall)
    addresses, names, sizes, anchor = stall.symbols(Path(argv[2]).resolve())
    slide = 0
    for line in Path(argv[1]).read_text(errors="replace").splitlines():
        if m := HEAD.match(line):
            slide = int(m[2], 16) - anchor
            print(m[1])
        elif m := LINE.match(line):
            caller = int(m[2], 16)
            print(f"  {m[3]:34} {stall.name_at(caller - slide, addresses, names, sizes) or 'every other caller' if caller else 'every other caller'}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
