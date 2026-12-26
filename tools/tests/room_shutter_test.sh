#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# tools/hd/room_shutter.py on a made-up room: the bars in the turned gate's box go, the wall stays, a piece of bars
# alone keeps one triangle without area (the pieces' numbers stay), and a wrong --count is refused.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests/room_shutter"; mkdir -p "$out"
python3 -I - "$out/in.gltf" <<'P'
import base64, json, struct, sys
# gate at 10 1 -5 turned 90: its x is the room's -z, its z the room's x
bar = [(9.7, 1.5, -6), (9.7, 1.5, -4), (9.7, 1.6, -4)]
wall = [(9, 1, -9), (9, 5, -9), (9, 5, 0)]
v = b"".join(struct.pack("<3f", *p) for p in bar + wall)
i = struct.pack("<9H", 0, 1, 2, 3, 4, 5, 0, 1, 2) + b"\0\0"
g = dict(asset=dict(version="2.0"), scene=0, scenes=[dict(nodes=[0])], nodes=[dict(mesh=0)],
         buffers=[dict(byteLength=len(v + i), uri="data:application/octet-stream;base64," + base64.b64encode(v + i).decode())],
         bufferViews=[dict(buffer=0, byteLength=len(v)), dict(buffer=0, byteOffset=len(v), byteLength=len(i))],
         accessors=[dict(bufferView=0, componentType=5126, type="VEC3", count=6), dict(bufferView=1, componentType=5123, type="SCALAR", count=6),
                    dict(bufferView=1, byteOffset=12, componentType=5123, type="SCALAR", count=3)],
         meshes=[dict(primitives=[dict(attributes=dict(POSITION=0), indices=1), dict(attributes=dict(POSITION=0), indices=2)])])
json.dump(g, open(sys.argv[1], "w"))
P
t="$root/tools/hd/room_shutter.py"
python3 -I "$t" "$out/in.gltf" "$out/out.gltf" 10 1 -5 90 --depth -.37 -.26 --count 2 > /dev/null
python3 -I - "$out/out.gltf" <<'P'
import base64, json, struct, sys
g = json.load(open(sys.argv[1])); d = base64.b64decode(g["buffers"][0]["uri"].split(",")[1])
assert len(g["meshes"][0]["primitives"]) == 2 and [a["count"] for a in g["accessors"]] == [6, 3, 3]
assert struct.unpack_from("<3H", d, 72) == (3, 4, 5) and struct.unpack_from("<3H", d, 84) == (0, 0, 0)
P
python3 -I "$t" "$out/in.gltf" "$out/no.gltf" 10 1 -5 90 --depth -.37 -.26 --count 3 > /dev/null 2>&1 && { echo "room_shutter_test.sh: FAIL (a wrong count was taken)"; exit 1; }
python3 -I "$t" "$out/in.gltf" "$out/no.gltf" 10 1 -5 270 --depth -.37 -.26 > /dev/null 2>&1 && { echo "room_shutter_test.sh: FAIL (the turn is not looked at)"; exit 1; }
echo "room_shutter_test.sh: PASS"
