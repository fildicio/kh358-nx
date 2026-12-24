#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
"""Name the frames of present.log's stall samples (a game thread that never comes back).

events.c's khdays_events_stall asks a stalled game thread for the chain of calls it is in
(io_regs.c's stall_sample, taken on that thread at its next access to the registers) and prints
each frame raw. The console loads the NRO where its own ASLR puts it, so a sample carries an
anchor, khdays_io_load's address at run time, and here the slide comes off every address:
khdays_io_load's address in the built ELF, and the difference. A frame's address is where the
frame RETURNS to, so it names the function the frame belongs to; the five words after it are
that function's saved registers in their frame's order (x19, x20, x21, x22, x23 when it keeps
them there, its own otherwise), which is where a loop keeps what it loops on.

The ELF is read with the Docker image's toolchain, as it is built with it
(scripts/build-switch.sh).

Usage: scripts/decode-stall.py [present.log] [build-switch/khdays.elf]
"""
from __future__ import annotations

import bisect
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
IMAGE = os.environ.get("DEVKIT_IMAGE", "devkitpro/devkita64:latest")
ANCHOR_SYMBOL = "khdays_io_load"

SAMPLE = re.compile(
    r"^stall: sample (\d+), (\d+) frames, the game's frame (\d+), vblank (\d+), anchor ([0-9a-f]+)"
)
FRAME = re.compile(r"^stall\[(\d+)\] ((?:[0-9a-f]+ ?){6})$")

# The DS's own addresses a saved register may hold (main RAM, the shared area, the ITCM/DTCM
# mirrors): said as what they are, not looked up.
DS_RANGES = (
    (0x01000000, 0x02000000, "itcm mirror"),
    (0x02000000, 0x02400000, "main RAM"),
    (0x027E0000, 0x027E4000, "dtcm mirror"),
    (0x04000000, 0x04001000, "IO"),
    (0x04100000, 0x04101000, "IO2"),
    (0x08000000, 0x10000000, "ROM"),
)


def symbols(elf: Path) -> tuple[list[int], list[str], list[int], int]:
    """(addresses, names, sizes), sorted, and the anchor's address: the ELF's own symbols."""
    # The toolchain is not on the image's PATH (only the build's toolchain file knows it).
    out = subprocess.run(
        [
            "docker",
            "run",
            "--rm",
            "-v",
            f"{elf}:/khdays.elf:ro",
            IMAGE,
            "/opt/devkitpro/devkitA64/bin/aarch64-none-elf-nm",
            "-n",
            "-S",
            "--defined-only",
            "/khdays.elf",
        ],
        capture_output=True,
        text=True,
        check=True,
    ).stdout
    addresses: list[int] = []
    names: list[str] = []
    sizes: list[int] = []
    anchor = None
    for line in out.splitlines():
        parts = line.split()
        if len(parts) == 4:
            address, size, kind, name = parts
        elif len(parts) == 3:
            address, kind, name = parts
            size = "0"
        else:
            continue
        if kind.lower() not in ("t", "w", "i"):  # code only: a return address lies in code
            continue
        addresses.append(int(address, 16))
        names.append(name)
        sizes.append(int(size, 16))
        if name == ANCHOR_SYMBOL:
            anchor = int(address, 16)
    if anchor is None:
        sys.exit(f"error: {ANCHOR_SYMBOL} is not in {elf}'s symbols (is it the Switch ELF?)")
    return addresses, names, sizes, anchor


def name_at(link: int, addresses: list[int], names: list[str], sizes: list[int]) -> str:
    """The function a link-time code address lies in, or '' when in none."""
    index = bisect.bisect_right(addresses, link) - 1
    if index < 0:
        return ""
    start, size = addresses[index], sizes[index]
    if size == 0 or link < start + size:
        return f"{names[index]}+0x{link - start:x}"
    return ""  # past the function's end: data, or a symbol without a size we trust


def word(value: int, slide: int, addresses: list[int], names: list[str], sizes: list[int]) -> str:
    """A saved word: a function's address, a DS address, or itself."""
    if value == 0:
        return "0"
    named = name_at(value - slide, addresses, names, sizes)
    if named:
        return f"&{named}"
    for low, high, what in DS_RANGES:
        if low <= value < high:
            return f"{what} 0x{value:08x}"
    return f"0x{value:x}"


def main(argv: list[str]) -> int:
    log = Path(argv[1]) if len(argv) > 1 else Path("/Volumes/SWITCH SD/switch/khdays/present.log")
    # docker -v takes absolute paths only: a relative one is read as a volume's name
    elf = (Path(argv[2]) if len(argv) > 2 else ROOT / "build-switch" / "khdays.elf").resolve()
    if not log.is_file():
        sys.exit(f"error: {log} is not there")
    if not elf.is_file():
        sys.exit(f"error: {elf} is not built (scripts/build-switch.sh)")
    addresses, names, sizes, anchor_link = symbols(elf)
    lines = log.read_text(errors="replace").splitlines()

    samples = 0
    index = 0
    while index < len(lines):
        match = SAMPLE.match(lines[index])
        if match is None:
            index += 1
            continue
        number, count, game_frame, vblank, anchor = match.groups()
        slide = int(anchor, 16) - anchor_link
        samples += 1
        print(
            f"stall sample {number}: {count} frames, the game's frame {game_frame}, vblank {vblank}, "
            f"slide 0x{slide:x} (anchor 0x{anchor}, {ANCHOR_SYMBOL} at 0x{anchor_link:x} in the ELF)"
        )
        if not 0 <= slide < (1 << 64):
            print("  the anchor does not match this ELF: another build's log?")
        index += 1
        frames = 0
        while index < len(lines):
            frame = FRAME.match(lines[index])
            if frame is None:
                break
            at, values = frame.groups()
            words = [int(v, 16) for v in values.split()]
            link = words[0] - slide
            named = name_at(link, addresses, names, sizes)
            print(
                f"  [{at}] {named or 'not in this ELF'}  <- returns into;  saved: "
                + " ".join(word(v, slide, addresses, names, sizes) for v in words[1:])
            )
            frames += 1
            index += 1
        if frames != int(count):
            print(f"  ({frames} frame lines of {count}: the rest never reached the card)")
    if samples == 0:
        print("no stall sample in this log")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
