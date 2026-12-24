#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
"""List the game thread's stalls (LOADFREEZE): every one over 40 ms with its scene, its cost
split and the top frames of its nearest hitch/stall stack sample, then grouped by cause.

The stalls are events.c's "game: N ms without a wait" lines (the Switch session log's "stall:
N ms without a wait" form is read too). The sampler only says one over 50 ms (events.c's
KHDAYS_CLOCK_HZ / 20 gate) and at most one in three seconds, so "over 40 ms" here is every
stall the log carries; a stall's samples are taken during it (events.c's hitch/profile
samplers), so the nearest sample block before the stall's line is the frame it died in.

The samples are symbolized like scripts/decode-stall.py (the same ELF and anchor rule: a
frame's address is where it RETURNS to). Without an ELF the raw addresses still cluster one
run's stalls (its slide is fixed), so the grouping works unnamed. --named takes a kept
scripts/decode-stall.py run instead: a log's frames belong to the exact build that made it
(see HANDOFF.md), and that ELF is often rebuilt away before the log is analysed.

Usage: tools/analysis/load_freeze.py [log] [elf] [--named decode-stall.out] [--min-ms 40] [--top 3]
"""
from __future__ import annotations

import argparse
import importlib.util
import re
import sys
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

# events.c's two spellings of the same line (the session log and the Switch's present log)
GAME_STALL = re.compile(
    r"^(?:game|stall): (\d+) ms without a wait, scene (\d+)(?:, \d+ MB of memory free)?"
    r"; of it PNG decode ([\d.]+) ms, mod textures ([\d.]+) ms \(PNG included\), "
    r"DS texture decode ([\d.]+) ms"
)
SAMPLE = re.compile(r"^stall: sample (\d+), (\d+) frames, the game's frame (\d+), vblank (\d+), anchor ([0-9a-f]+)")
FRAME = re.compile(r"^stall\[(\d+)\] ((?:[0-9a-f]+ ?){6})$")
INTO = re.compile(r"^(hitch|profile): ([\d.]+) ms into the game's frame")
GAP = re.compile(r"^present60: .*longest gap ([\d.]+) ms")
NAMED_SAMPLE = re.compile(r"^stall sample (\d+):")
NAMED_FRAME = re.compile(r"^  \[(\d+)\] (.*?) +<- returns into")


def load_symbols(elf: Path):
    """decode-stall.py's own ELF reading, shared rather than copied (importlib: its name has a dash)."""
    spec = importlib.util.spec_from_file_location("decode_stall", ROOT / "scripts" / "decode-stall.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module, module.symbols(elf)


class Sample:
    """One stall sample block: its header, frames (first word = where the frame returns to)."""

    def __init__(self, at: int, number: str, frames: int, game_frame: str, vblank: str, anchor: str, into: str):
        self.at, self.number, self.frames = at, number, frames
        self.game_frame, self.vblank, self.anchor, self.into = game_frame, vblank, anchor, into
        self.words: list[list[int]] = []
        self.named: list[str] | None = None  # kept names (a decode-stall.py run) when given

    def names(self, module, elf_symbols) -> list[str]:
        """The function each frame belongs to, innermost first ('' where the ELF says nothing)."""
        if self.named is not None:
            return self.named
        if module is None:
            return [f"0x{words[0]:x}" for words in self.words]
        addresses, names, sizes, anchor_link = elf_symbols
        slide = int(self.anchor, 16) - anchor_link
        return [module.name_at(words[0] - slide, addresses, names, sizes) or "not in this ELF" for words in self.words]


# The causes the frames name, as the innermost frame that carries one says it (a stall's
# innermost frames are often helpers -- memmove, a mutex, a syscall -- so each frame is tried
# in turn from the inside out and the first one that names a cause wins). The strong keys name
# whole jobs; the weak keys name only the work a job does, tried last, or a room set-up's
# texture upload would read as bare DMA and lose what it belongs to.
CAUSES = (
    ("the save/room list menus' SD directory scans (list_folder, switch_mods_find)", ("switch_mods_find", "list_folder", "folder_key", "mods_find", "switch_sys_list", "savelist_available", "savelist_buttons", "roomlist_buttons")),
    ("the save system's attach and its SD reads (CARD_IdentifyBackup, slots)", ("finish_save", "slots_attach", "CARD_IdentifyBackup", "InitSaveSystem", "CARDi_Request")),
    ("panel opening and refresh (labels, the enemies' mod checks)", ("BuildPanelLabels", "OpenPanelScreen", "PanelRefresh", "RefreshPanelDisplay", "RestorePanel", "ShopList", "mission_panel", "kh2_enemies", "Ov026_", "Panel")),
    ("room and scene set-up (the seq archives' VRAM set-up)", ("SeqArchive", "G3dRes_DefaultSetup", "Tex_LoadVram", "Gfd_LoadTexB", "RebindSlotToCell", "Scene_AdvanceToPending", "Scene_Step", "phase_start", "phase_end", "RunClassConstructor")),
    ("the UI's text rows (fonts, glyphs, labels)", ("hd_fonts", "draw_glyph", "load_glyph", "text_rows", "_svfprintf", "kh2_labels", "labels_frame")),
    ("the game's overlay and function lookup", ("overlay_at", "function_lookup", "khdays_function+")),
    ("DS texture decode (textures.c)", ("textures_decode", "tex_decode", "textures_load")),
)
WEAK = (
    ("the SD's file service (fs calls on the game thread)", ("fsFs", "fsdev", "fsCmd", "fsFileRead", "FSi_", "CARDi", "host_read_file", "read_file+")),
    ("the game's own 3D draws and DMA (its frames' work)", ("g3d", "dma_run", "NNSi", "model_parts", "models_draw", "draw_polygon", "finish_polygon", "finish_mod_polygon", "vertex", "clip_plane", "textures_shown", "vram_", "io_write", "io_read", "io_load", "memmove", "memset", "memcmp")),
)
NO_SAMPLE = "no stack sample near (the run's samples ran out)"


def cause_of(names: list[str], png: float, mod: float, dstex: float, rest: float) -> str:
    """A stall's cause: the cost split where it names one, else its sample's frames."""
    if mod >= 3.0 and mod >= 0.25 * (mod + dstex + rest):
        return "mod textures' PNG decode on the game thread"
    if dstex >= 3.0:
        return "DS texture decode on the game thread"
    if not names:
        return NO_SAMPLE
    for table in (CAUSES, WEAK):
        for name in names:
            for label, keys in table:
                if any(key in name for key in keys):
                    return label
    return "the game's own code (unnamed here)"


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description="list the game thread's stalls and group them by cause")
    parser.add_argument("log", nargs="?", default="present.log", type=Path)
    parser.add_argument("elf", nargs="?", default=ROOT / "build-switch" / "khdays.elf", type=Path)
    parser.add_argument("--min-ms", type=float, default=40.0)
    parser.add_argument("--top", type=int, default=3)
    parser.add_argument("--named", type=Path, default=None,
                        help="a kept scripts/decode-stall.py run whose frames name the samples")
    args = parser.parse_args(argv[1:])

    lines = args.log.read_text(errors="replace").splitlines()
    module, elf_symbols = (None, None)
    if args.named is None and args.elf.is_file():
        module, elf_symbols = load_symbols(args.elf)
    elif args.named is None:
        print(f"note: {args.elf} is not built: the frames stay raw addresses (scripts/build-switch.sh)")

    samples: list[Sample] = []
    into = ""
    for index, line in enumerate(lines):
        match = INTO.match(line)
        if match:
            into = f"{match.group(1)} {match.group(2)} ms into the game's frame"
            continue
        match = SAMPLE.match(line)
        if match:
            samples.append(Sample(index, *match.groups(), into))
            continue
        match = FRAME.match(line)
        if match and samples:
            samples[-1].words.append([int(v, 16) for v in match.group(2).split()])

    named_from = ""
    if args.named is not None:
        # A kept decode-stall.py run, block by block in the log's order (its sample numbers are
        # checked, since the hitch and stall samplers number theirs separately).
        blocks: list[list[str]] = []
        numbers: list[str] = []
        for line in args.named.read_text(errors="replace").splitlines():
            if match := NAMED_SAMPLE.match(line):
                numbers.append(match.group(1))
                blocks.append([])
            elif blocks and (match := NAMED_FRAME.match(line)):
                blocks[-1].append(match.group(2).strip())
        if len(blocks) != len(samples) or numbers != [s.number for s in samples]:
            sys.exit(f"error: {args.named} does not name this log's {len(samples)} samples")
        for sample, names in zip(samples, blocks):
            sample.named = names
        named_from = f"named by {args.named} (scripts/decode-stall.py, the run's own build)"
    elif module is not None:
        named_from = f"named from {args.elf.name}"

    stalls = []
    for index, line in enumerate(lines):
        match = GAME_STALL.match(line)
        if match is None:
            continue
        ms, scene, png, mod, dstex = match.groups()
        if float(ms) < args.min_ms:
            continue
        stalls.append((index, line, float(ms), int(scene), float(png), float(mod), float(dstex)))

    print(
        f"{args.log}: {len(stalls)} game-thread stalls over {args.min_ms:.0f} ms "
        f"(events.c says one over 50 ms, at most one in three seconds); "
        f"{len(samples)} stack samples, {named_from or 'frames unnamed (raw addresses)'}"
    )
    gaps = sum(1 for line in lines if (m := GAP.match(line)) and float(m.group(1)) > args.min_ms)
    print(f"present60 windows with a longest display gap over {args.min_ms:.0f} ms: {gaps}")
    print()

    rows = []
    for index, line, ms, scene, png, mod, dstex in stalls:
        rest = ms - mod - dstex  # "mod textures" counts the PNG decode already (events.c's line)
        nearest = min(samples, key=lambda s: (abs(s.at - index), s.at >= index)) if samples else None
        # A sample names a stall only when it is near: samples are taken during the stall itself
        # (hitch: 30 ms into its frame, its game: line printed at the stall's end), so a stall and
        # its sample sit within tens of log lines. A nearest one further away belongs to another
        # hitch -- or the run's 120 hitch + 300 profile samples have run out.
        near = nearest is not None and abs(nearest.at - index) <= 100
        names = nearest.names(module, elf_symbols) if (nearest and near) else []
        cause = cause_of(names, png, mod, dstex, rest)
        rows.append((index, ms, scene, png, mod, dstex, rest, nearest, names, cause, near))

    for index, ms, scene, png, mod, dstex, rest, nearest, names, cause, near in rows:
        print(f"line {index + 1}: {ms:.0f} ms, scene {scene}, "
              f"PNG {png:.1f} + mod {mod:.1f} (PNG in), DS tex {dstex:.1f}, the game's own {rest:.1f}")
        if nearest is None:
            print("      no stack sample in the log")
        else:
            frames = " <- ".join(name or "?" for name in (names or nearest.names(module, elf_symbols))[: args.top])
            where = (f"{nearest.into or 'the game thread paused'}; game's frame {nearest.game_frame}, "
                     f"vblank {nearest.vblank}, {abs(nearest.at - index)} lines away")
            if not near:
                where += ", not this stall's"
            print(f"      sample {nearest.number} ({where}): {frames}")
        print(f"      cause: {cause}")

    print()
    print("grouped by cause:")
    groups = defaultdict(list)
    for row in rows:
        groups[row[9]].append(row)
    for cause, members in sorted(groups.items(), key=lambda kv: -sum(row[1] for row in kv[1])):
        total = sum(row[1] for row in members)
        worst = max(row[1] for row in members)
        scenes = ",".join(str(scene) for scene in sorted({row[2] for row in members}))
        tops = []
        for row in members:
            for name in row[8][:2]:
                short = name.split("+")[0]
                if short and short not in tops:
                    tops.append(short)
        print(f"  {cause}")
        print(f"      {len(members)} stall{'s' if len(members) != 1 else ''}, {total:.0f} ms together, "
              f"worst {worst:.0f} ms, {100.0 * total / sum(r[1] for r in rows):.0f}% of the stall ms, scenes {scenes}")
        if tops:
            print(f"      frames: {' <- '.join(tops[:4])}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
