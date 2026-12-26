#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
"""Take the bars of a gate out of a room's glTF, so the game's own shutter part (wd_tt#7) shows and hides them.

KH2's Twilight Town rooms hold the barred shutter as fixed geometry: in Days the gate opens, the bars stayed, and the
player walked through them. The bars are the triangles wholly inside a thin box in the gate's own space.

    room_shutter.py <in.gltf> <out.gltf> x y z turn --depth z0 z1 [--count N]    # the gate part's place and turn in degrees (wd entry 1)

The index lists alone are written again, shorter; everything else stays as it is. --count refuses another number of triangles than expected."""

import argparse
import base64
import json
import math
import struct
import sys

WIDE, LOW, HIGH = 2.05, -0.15, 3.7  # the bars in the gate's space; how deep they stand is the room's (--depth)


def bars_out(g, place, turn, depth):
    """The glTF `g` (its one buffer embedded) without the gate's bars: how many triangles were cut."""
    box = ((-WIDE, LOW, depth[0]), (WIDE, HIGH, depth[1]))
    head, data = g["buffers"][0]["uri"].split(",", 1)
    raw = bytearray(base64.b64decode(data))
    c, s = math.cos(math.radians(turn)), math.sin(math.radians(turn))

    def fixed(i, out):
        n = g["nodes"][i]
        if "matrix" in n or "rotation" in n or "scale" in n or any(n.get("translation", ())):
            return  # a turned or moved node: not a room's fixed geometry
        if "mesh" in n:
            out.append(n["mesh"])
        for k in n.get("children", ()):
            fixed(k, out)

    meshes = []
    for i in g["scenes"][g.get("scene", 0)]["nodes"]:
        fixed(i, meshes)
    cut = 0
    for m in sorted(set(meshes)):
        for q in g["meshes"][m]["primitives"]:
            if "indices" not in q or q.get("mode", 4) != 4:
                continue
            a, b = g["accessors"][q["indices"]], g["accessors"][q["attributes"]["POSITION"]]
            va, vb = g["bufferViews"][a["bufferView"]], g["bufferViews"][b["bufferView"]]
            kind, size = {5121: ("B", 1), 5123: ("H", 2), 5125: ("I", 4)}[a["componentType"]]
            at = va.get("byteOffset", 0) + a.get("byteOffset", 0)
            index = struct.unpack_from("<%d%s" % (a["count"], kind), raw, at)
            step, base = vb.get("byteStride") or 12, vb.get("byteOffset", 0) + b.get("byteOffset", 0)

            def inside(v):
                x, y, z = struct.unpack_from("<3f", raw, base + step * v)
                x, y, z = x - place[0], y - place[1], z - place[2]
                p = (c * x - s * z, y, s * x + c * z)
                return all(box[0][k] <= p[k] <= box[1][k] for k in range(3))

            kept = []
            for t in range(0, len(index) - 2, 3):
                if all(inside(v) for v in index[t : t + 3]):
                    cut += 1
                else:
                    kept.extend(index[t : t + 3])
            if len(kept) != len(index):
                # a piece of bars alone keeps one triangle without area: bones.txt's `hide_mesh` counts the pieces
                kept = kept or [index[0]] * 3
                struct.pack_into("<%d%s" % (len(kept), kind), raw, at, *kept)
                users = sum(p.get("indices") == q["indices"] for e in g["meshes"] for p in e["primitives"])
                if users != 1:
                    raise SystemExit("room_shutter: an index list with %d users" % users)
                a["count"] = len(kept)
                a.pop("min", None), a.pop("max", None)
    g["buffers"][0]["uri"] = head + "," + base64.b64encode(bytes(raw)).decode()
    return cut


def main():
    a = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    a.add_argument("source")
    a.add_argument("out")
    a.add_argument("gate", type=float, nargs=4, metavar=("x", "y", "z", "turn"))
    a.add_argument("--depth", type=float, nargs=2, required=True)
    a.add_argument("--count", type=int)
    a = a.parse_args()
    with open(a.source, encoding="utf-8") as f:
        g = json.load(f)
    cut = bars_out(g, a.gate[:3], a.gate[3], a.depth)
    if not cut or (a.count is not None and cut != a.count):
        raise SystemExit("room_shutter: %d triangles in the gate's box, expected %s" % (cut, a.count or "some"))
    with open(a.out, "w", encoding="utf-8") as f:
        json.dump(g, f, separators=(",", ":"), ensure_ascii=False)
    print("%s: %d triangles of bars taken out" % (a.out, cut))


if __name__ == "__main__":
    sys.exit(main())
