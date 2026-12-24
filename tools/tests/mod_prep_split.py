#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
"""Makes a fixture for `mod_prep --merge`: every triangle-list primitive of every glTF under IN is cut in two, the
second half going to a new mesh on a new node that copies the first one's transform, skin and extras (same parent).
The rendered triangles stay the same, so `mod_prep --merge` should join the halves back and `mod_prep_test --merged`
should pass while the mesh count drops. Other files are cloned as they are. Writes only to OUT (keep it gitignored).

Usage: tools/tests/mod_prep_split.py IN OUT [Mod...]
"""
import copy
import json
import shutil
import sys
from pathlib import Path

COMPONENT_SIZE = {5121: 1, 5123: 2, 5125: 4}


def split(gltf):
    nodes = gltf.get("nodes", [])
    meshes = gltf.get("meshes", [])
    accessors = gltf.get("accessors", [])
    parent = {c: n for n, node in enumerate(nodes) for c in node.get("children", [])}
    users = {}
    for n, node in enumerate(nodes):
        if "mesh" in node:
            users.setdefault(node["mesh"], []).append(n)
    added = 0
    for m in range(len(meshes)):
        if len(users.get(m, [])) != 1:
            continue
        n = users[m][0]
        halves = []
        for prim in meshes[m]["primitives"]:
            ix = prim.get("indices")
            if prim.get("mode", 4) != 4 or ix is None or "targets" in prim:
                continue
            acc = accessors[ix]
            tris = acc["count"] // 3
            if tris < 2 or acc.get("sparse"):
                continue
            first = tris // 2
            second = copy.deepcopy(acc)
            second["count"] = (tris - first) * 3
            second["byteOffset"] = acc.get("byteOffset", 0) + first * 3 * COMPONENT_SIZE[acc["componentType"]]
            second.pop("min", None)
            second.pop("max", None)
            acc["count"] = first * 3
            acc.pop("min", None)
            acc.pop("max", None)
            new = copy.deepcopy(prim)
            new["indices"] = len(accessors)
            accessors.append(second)
            for name, a in prim["attributes"].items():  # its own copies: mod_prep only reads accessors used once
                new["attributes"][name] = len(accessors)
                accessors.append(copy.deepcopy(accessors[a]))
            halves.append(new)
        if not halves:
            continue
        meshes.append({"name": meshes[m].get("name", "") + "_split", "primitives": halves})
        node = {k: copy.deepcopy(v) for k, v in nodes[n].items() if k != "children"}
        node["name"] = nodes[n].get("name", "") + "_split"
        node["mesh"] = len(meshes) - 1
        nodes.append(node)
        if n in parent:
            nodes[parent[n]].setdefault("children", []).append(len(nodes) - 1)
        else:
            for scene in gltf.get("scenes", []):
                if n in scene.get("nodes", []):
                    scene["nodes"].append(len(nodes) - 1)
        added += 1
    return added


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    src, out = Path(sys.argv[1]), Path(sys.argv[2])
    mods = sys.argv[3:] or [p.name for p in src.iterdir() if p.is_dir()]
    for mod in mods:
        for f in sorted((src / mod).rglob("*")):
            if not f.is_file():
                continue
            dst = out / f.relative_to(src)
            dst.parent.mkdir(parents=True, exist_ok=True)
            if f.suffix == ".gltf":
                gltf = json.loads(f.read_text())
                added = split(gltf)
                dst.write_text(json.dumps(gltf, separators=(",", ":")))
                print(f"{f.relative_to(src)}: {added} meshes split")
            else:
                shutil.copyfile(f, dst)


if __name__ == "__main__":
    main()
