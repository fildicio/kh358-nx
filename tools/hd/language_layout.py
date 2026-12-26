#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
"""The title's language list's small layout (runtime/menus/language_menu.c, host/screens/mod_screen.c), cut from the
player's own HD PACK's room list: language_layout.py <HD PACK>/layouts/rooms/en <HD PACK>/layouts/language

The room list's font holds 1212 letters in a 40 MB picture; this keeps the European ones, packed, and the pieces a list
draws. Needs Pillow."""
import os
import sys

from PIL import Image

PIECES = ("veil", "help_bar", "row", "row_selected", "square", "glove")
PLACES = ("help_bar", "row", "row_selected", "square", "rule", "glove")
TEXTS = ("heading", "message", "help", "single", "players")
FAMILIES = ("pad:", "xbox:", "playstation:")
FACES = ("east", "south", "north", "west")
CODES = set(range(0x20, 0x7F)) | set(range(0xA0, 0x180)) | {0x2019, 0x2026}
WIDTH = 1376
MESSAGE = "text message 160 330 1.4375 left 255"  # the note, larger: it is read on the handheld


def pack(boxes, width):
    """{key: (w, h)} -> {key: (x, y)}, height: rows, tallest first, two clear texels between."""
    x = y = row = 0
    out = {}
    for key, (w, h) in sorted(boxes.items(), key=lambda b: (-b[1][1], str(b[0]))):
        if x + w > width:
            x, y, row = 0, y + row + 2, 0
        out[key] = (x, y)
        x, row = x + w + 2, max(row, h)
    return out, y + row


def main(source, target):
    with open(os.path.join(source, "rooms.txt"), encoding="utf-8") as f:
        lines = [line.split() for line in f if line.strip() and not line.startswith("#")]
    first = {line[0]: line for line in lines if line[0] in ("atlas", "font")}
    atlas = Image.open(os.path.join(source, first["atlas"][1])).convert("RGBA")
    letters = Image.open(os.path.join(source, first["font"][1])).convert("RGBA")
    cell = int(first["font"][2])
    pieces, glyphs, kept = {}, {}, []
    for line in lines:
        if line[0] == "piece" and line[1] in PIECES or (
                line[0] == "icon" and line[1].startswith(FAMILIES) and line[1].split(":")[1] in FACES):
            pieces[line[0], line[1]] = tuple(int(float(v)) for v in line[2:6])
        elif line[0] == "place" and line[1] in PLACES or line[0] == "text" and line[1] in TEXTS:
            kept.append(" ".join(line) if line[1] != "message" else MESSAGE)
        elif line[0] == "glyph" and int(line[1]) in CODES:
            glyphs[int(line[1])] = [float(v) for v in line[2:]]
    missing = set(PIECES) - {name for kind, name in pieces if kind == "piece"}
    if missing or not glyphs:
        raise SystemExit("not the room list this knows: %s missing" % (", ".join(sorted(missing)) or "letters"))
    os.makedirs(target, exist_ok=True)
    out = ["# The title's language list, cut by tools/hd/language_layout.py from the room list's layout (docs/HD_SCREENS.md).",
           "picture 1920 1080", "over", "atlas language_atlas.png", "rows 250 100 6"]
    at, height = pack({k: v[2:] for k, v in pieces.items()}, WIDTH)
    sheet = Image.new("RGBA", (WIDTH, height))
    for (kind, name), (u, v, w, h) in pieces.items():
        x, y = at[kind, name]
        sheet.paste(atlas.crop((u, v, u + w, v + h)), (x, y))
        out.append("%s %s %d %d %d %d" % (kind, name, x, y, w, h))
    out += kept
    at, height = pack({c: (int(-(-g[2] // 1)), cell) for c, g in glyphs.items()}, 1024)
    font = Image.new("RGBA", (1024, height))
    out.append("font language_font.png %s" % " ".join(first["font"][2:]))
    for code, (x0, y0, w, left, advance) in sorted(glyphs.items()):
        x, y = at[code]
        if w > 0:
            font.paste(letters.crop((int(x0), int(y0), int(x0) + int(-(-w // 1)), int(y0) + cell)), (x, y))
        out.append("glyph %d %d %d %g %g %g" % (code, x, y, w, left, advance))
    sheet.save(os.path.join(target, "language_atlas.png"), optimize=True)
    font.save(os.path.join(target, "language_font.png"), optimize=True)
    with open(os.path.join(target, "language.txt"), "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(out) + "\n")
    print("%d pieces, %d letters; %.1f MB in memory" % (
        len(pieces), len(glyphs), (sheet.width * sheet.height + font.width * font.height) * 4 / 1e6))


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit(__doc__)
    main(sys.argv[1], sys.argv[2])
