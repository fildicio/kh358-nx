#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
"""An integer multiply-add (IMAD) or multiply (IMUL) takes a varying time on Maxwell: the instruction must raise a write barrier (its result)
that a reader waits for. uam leaves the one it makes for a non-constant integer division without any (21 Dec: raster2d.comp's pixel places).
    scripts/check-dksh-imad.py <dir or .dksh ...>      lists the shaders with such an instruction; exit 1 when a file of MUST_BE_CLEAN has one"""
import os
import struct
import sys

MUST_BE_CLEAN = ("raster2d.comp", "raster2d_gather.comp")
OPS = {0x5A00: "IMAD", 0x4A00: "IMAD", 0x5200: "IMAD", 0x3400: "IMAD", 0x5C38: "IMUL", 0x4C38: "IMUL", 0x3838: "IMUL"}


def unguarded(data):
    """The code section's offsets of IMAD / IMUL with neither a write barrier nor a read one."""
    # DKSH: magic, header_sz, control_sz, code_sz
    magic, _header, control, code = struct.unpack_from("<4I", data, 0)
    assert magic == 0x48534B44, "not a DKSH"
    out = []
    for at in range(control, min(control + code, len(data)) - 31, 32):
        words = struct.unpack_from("<4Q", data, at)
        if words[0] >> 63:
            continue
        for k in range(3):
            top = words[k + 1] >> 48
            name = OPS.get(top & 0xFF80) if top & 0xFF80 in (0x5A00, 0x4A00, 0x5200) or top >> 9 == 0x34 >> 1 else OPS.get(top & 0xFFF8)
            sched = words[0] >> (21 * k) & 0x1FFFFF
            if name and sched >> 5 & 7 == 7:
                out.append((at - control + 8 + 8 * k, name))
    return out


def main():
    files = []
    for arg in sys.argv[1:]:
        if os.path.isdir(arg):
            for root, _dirs, names in os.walk(arg):
                files += [os.path.join(root, n) for n in names if n.endswith(".dksh")]
        else:
            files.append(arg)
    bad = 0
    for path in sorted(files):
        with open(path, "rb") as f:
            found = unguarded(f.read())
        name = os.path.basename(path)[:-5]
        clean = any(name in (m, m.split(".")[0]) for m in MUST_BE_CLEAN)
        if found:
            print("%s%s: %d unguarded (%s)" % ("FAIL " if clean else "", name, len(found), ", ".join("%s at 0x%x" % (n, a) for a, n in found[:4])))
            bad += clean
    print("dksh-imad-check: %s, %d shaders read" % ("FAIL" if bad or not files else "PASS", len(files)))
    return 1 if bad or not files else 0


if __name__ == "__main__":
    sys.exit(main())
