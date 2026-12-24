#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
"""Stage the mods the Switch can use today into the package (scripts/package-switch.sh's layout):
    build-switch/package/sdmc/switch/khdays/mods/<Mod>/

- HD Music (data/mods/HD Music): sounds/seq and sounds/strm WAVs re-encoded to FLAC (lossless, about half
  the size, quick to decode on the Switch), each WAV's `smpl` loop kept as the LOOPSTART/LOOPLENGTH tags
  port/sound/replace.c reads; sounds/wave/<archive>.7z unpacked to sounds/wave/<archive>/<n>.wav.
- HD Voices, HD Soundpack V1 (data/mods/<name>): voice clips and footsteps, sounds/wave and sounds/seqarc
  copied as they are (short clips, decoded ahead).
- Walk (data/mods/HD PACK: days-mods/walk.txt + animations/walk): the analog walk; it draws the game's own
  skeletons, so it needs no GPU drawing.
- Roxas Portrait, HUD (data/mods/<name>): graphics mods the Switch draws today -- the KH2 animated HUD
  portraits (docs/KH2_PORTRAITS.md) and the HD 2D sheets (tiles2d.c) -- copied as they are.
- Twilight Town (data/mods/Twilight Town): its files/ and graphics/ (never studio/, the editor's own).
  Every 3D model texture (graphics/**/mdl/*.png) is also written as BC1/BC3 blocks beside its PNG
  (<name>.kbc, bc_encode.py), which hd_bc reads instead of the PNG: about a quarter of the RGBA8
  texels' bytes in the HD buffer, decoded by the shaders (port/shaders/bc_decode.hlsli).
- KH2 models' HD pictures (the HD PACK's Roxas and keyblades: <model>/-<n>.dds beside <model>.mdlx) are
  written as <model>/-<n>.kbc too (bc_encode.encode_dds; a DXT5's own blocks kept as the base), read only
  with settings.ini hd_bc_more (model_load.cpp).
- The HD PACK itself (data/mods/HD PACK): its layouts/ (the HD menus), fonts/ (the NFTR replacements)
  and graphics/ (the KH2 models and textures) now that the Switch draws the port's overlay screens on
  deko3d (screens_deko3d.cpp) and the 2D/3D paths are HD. The PRIZES are left out on purpose
  (days-mods/kh2-prizes.txt and graphics/mo/prize.pak.z): the user asked for everything but them, and
  the prize models' composer (khdays_gfx_render_shop's own kind) is a later task of its own. Its
  menu_sounds stay out too (the PC settings menu's only), and its animations/walk are the Walk mod's.

- HD Keyblades (data/mods/HD Keyblades): the HD keyblade models, copied and then compacted (below); their
  1024x1024 textures are shrunk to KEYBLADE_TEXTURE (macOS `sips`): a keyblade is at most ~200 px tall in the
  576p picture, and the HD buffer keeps every texel as 4 bytes (4 MB per 1024x1024, 256 KB at 256).

Model compaction (lossless): many mod glTFs give every part (primitive) of a mesh the whole shared vertex list,
and the port's loader (assets/src/gltf.cpp) copies that whole list into each part, so a 7.8k-vertex keyblade in
6 parts is skinned as 47k vertices on the CPU every frame. The staged copies are rewritten so each part keeps
only the vertices its triangles use (indices remapped). The HD PACK's models are only compacted (lossless);
the HD Keyblades are also simplified (meshoptimizer, KEYBLADE_SIMPLIFY) to about the Kingdom Key's weight.

Left out until they are drawn: the prizes above. The KH2 prizes' days-mods marker and models stay
in the pack's folder untouched.

Welded models (optional, --mods-dir DIR): tools/mod_prep (build: tools/mod_prep/build.sh) writes lossless
optimised copies of the staged glTFs (vertices welded, an index buffer, vertex cache/fetch order, a .bin beside
each), about half the vertices and bytes and 2-4x faster to import. Run it on the staged package, then stage again
with --mods-dir: each staged .gltf whose bytes still match DIR/mod_prep.json's source hash is replaced by DIR's
copy and its .bin; a changed one is kept and reported as stale (run mod_prep again).
    scripts/stage-switch-mods.py && build/mod_prep/mod_prep && scripts/stage-switch-mods.py --mods-dir out-mods

Usage: scripts/stage-switch-mods.py [--mods-dir DIR] [--sd "/Volumes/SWITCH SD"]   (--sd also copies them to the card)
Needs `flac` and `7zz` (or `7z`) on PATH."""
import argparse
import base64
import json
import os
import shutil
import struct
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import bc_encode  # the .kbc writer (same folder): the 3D textures' BC1/BC3 blocks

ROOT = Path(__file__).resolve().parent.parent
MUSIC = ROOT / "data/mods/HD Music"
PACK = ROOT / "data/mods/HD PACK"
SOUND_PACKS = ("HD Voices", "HD Soundpack V1")
OUT = ROOT / "build-switch/package/sdmc/switch/khdays/mods"


def smpl_loop(wav: Path):
    """The first loop of a WAV's smpl chunk as (start, length) in frames, or None."""
    data = wav.read_bytes()
    at = 12
    while at + 8 <= len(data):
        cid, size = data[at:at + 4], struct.unpack_from("<I", data, at + 4)[0]
        body = at + 8
        if cid == b"smpl" and size >= 36 + 24 and struct.unpack_from("<I", data, body + 28)[0] >= 1:
            start, end = struct.unpack_from("<II", data, body + 36 + 8)
            return start, end + 1 - start  # smpl's end is the loop's last frame
        at = body + size + (size & 1)
    return None


def flac_of(wav: Path, out: Path):
    if out.exists() and out.stat().st_mtime >= wav.stat().st_mtime:
        return
    out.parent.mkdir(parents=True, exist_ok=True)
    cmd = ["flac", "--silent", "--force", "-8", "-o", str(out)]
    loop = smpl_loop(wav)
    if loop:
        cmd += [f"--tag=LOOPSTART={loop[0]}", f"--tag=LOOPLENGTH={loop[1]}"]
    subprocess.run(cmd + [str(wav)], check=True)
    print(f"  {out.relative_to(OUT)}" + (f" (loop {loop[0]}+{loop[1]})" if loop else " (no loop)"))


def stage_music():
    if not MUSIC.is_dir():
        print(f"skip HD Music: {MUSIC} not found")
        return
    dest = OUT / "HD Music"
    print("HD Music:")
    for wav in sorted((MUSIC / "sounds").glob("s*/*.wav")):  # seq/, strm/
        flac_of(wav, dest / wav.relative_to(MUSIC).with_suffix(".flac"))
    seven = shutil.which("7zz") or shutil.which("7z")
    for archive in sorted((MUSIC / "sounds/wave").glob("*.7z")):
        if seven is None:
            sys.exit("error: 7zz/7z not found for " + str(archive))
        subprocess.run([seven, "x", "-y", "-bso0", f"-o{dest / 'sounds/wave'}", str(archive)], check=True)
        print(f"  sounds/wave/{archive.stem}/ (unpacked)")
    for loose in sorted((MUSIC / "sounds/wave").glob("*/*.wav")):
        target = dest / loose.relative_to(MUSIC)
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(loose, target)


def stage_sound_packs():
    for name in SOUND_PACKS:
        src = ROOT / "data/mods" / name
        if not (src / "sounds").is_dir():
            print(f"skip {name}: {src}/sounds not found")
            continue
        shutil.copytree(src / "sounds", OUT / name / "sounds", dirs_exist_ok=True,
                        ignore=shutil.ignore_patterns(".DS_Store"))
        print(f"{name}: sounds/ copied")


def stage_walk():
    switch, clips = PACK / "days-mods/walk.txt", PACK / "animations/walk"
    if not switch.is_file() or not clips.is_dir():
        print(f"skip Walk: {switch} or {clips} not found")
        return
    dest = OUT / "Walk"
    (dest / "days-mods").mkdir(parents=True, exist_ok=True)
    shutil.copy2(switch, dest / "days-mods/walk.txt")
    shutil.copytree(clips, dest / "animations/walk", dirs_exist_ok=True)
    print("Walk: days-mods/walk.txt + animations/walk")


def stage_copy_mods():
    """Graphics mods the Switch build already draws: KH2 HUD portraits, HD 2D sheets."""
    for name in ("Roxas Portrait", "HUD"):
        src = ROOT / "data/mods" / name
        if not src.is_dir():
            print(f"skip {name}: {src} not found")
            continue
        shutil.copytree(src, OUT / name, dirs_exist_ok=True,
                        ignore=shutil.ignore_patterns(".DS_Store"))
        print(f"{name}: copied")


def _kbc_one(path_str):
    """One PNG's BC blocks (a staging worker): (path, size, format, flags, words kept). Deterministic:
    bc_encode's search has no randomness, so the same PNG always gives the same .kbc."""
    path = Path(path_str)
    w, h, rgba = bc_encode.read_png_rgba(path)
    fmt, flags, blocks = bc_encode.encode_rgba(bytes(rgba), w, h)
    return path_str, w, h, fmt, flags, blocks


def stage_twilight_town():
    """Twilight Town (data/mods/Twilight Town): its files/ and graphics/, never studio/ (the editor's own).
    Every graphics/**/mdl/*.png is a 3D model texture (the hd_at path): its BC1 (opaque) / BC3 (alpha)
    blocks are written beside the PNG as <name>.kbc (bc_encode.py), the PNG kept as hd_bc's fallback.
    The .kbc keeps about a quarter of the RGBA8 texels' bytes in the HD buffer and a quarter of their
    reading, the shaders decoding the blocks (port/shaders/bc_decode.hlsli). Needs numpy."""
    name = "Twilight Town"
    src = ROOT / "data/mods" / name
    if not src.is_dir():
        print(f"skip {name}: {src} not found")
        return
    dest = OUT / name
    for folder in ("files", "graphics"):
        if (src / folder).is_dir():
            shutil.copytree(src / folder, dest / folder, dirs_exist_ok=True,
                            ignore=shutil.ignore_patterns(".DS_Store", "._*"))
    print(f"{name}: files/ + graphics/ copied (studio/ left out)")
    compress_model_textures(dest, name)


def compress_model_textures(dest: Path, name: str):
    """A mod's 3D model textures (every **/mdl/*.png, the glTF models' own) as .kbc beside their PNGs:
    model_load.cpp takes a .kbc for any model material when hd_bc is on (the 2D pictures have no BC path)."""
    pngs = sorted(p for p in dest.rglob("*.png") if p.parent.name == "mdl")
    if not pngs:
        print(f"{name}: no **/mdl/*.png to compress")
        return
    from concurrent.futures import ProcessPoolExecutor

    kbc = rgba = 0
    kinds = {bc_encode.BC1: 0, bc_encode.BC3: 0}
    with ProcessPoolExecutor(max_workers=os.cpu_count() or 4) as pool:
        done = pool.map(_kbc_one, (str(p) for p in pngs), chunksize=8)
        for i, (path_str, w, h, fmt, flags, blocks) in enumerate(done):
            bc_encode.write_kbc(Path(path_str).with_suffix(".kbc"), w, h, fmt, flags, blocks)
            kbc += len(blocks) + 20  # the blocks and the .kbc header
            rgba += sum(lw * lh for lw, lh in bc_encode.levels_of(w, h)) * 4  # the texels and their smaller copies
            kinds[fmt] += 1
            if (i + 1) % 128 == 0:
                print(f"{name}: {i + 1}/{len(pngs)} textures compressed")
    print(f"{name}: {len(pngs)} 3D textures as .kbc ({kinds[bc_encode.BC1]} BC1, {kinds[bc_encode.BC3]} BC3): "
          f"{kbc / 1048576:.1f} MB against the RGBA8 texels' {rgba / 1048576:.1f} MB")


def _kbc_dds_one(path_str):
    """One KH2 model HD picture's .kbc (a staging worker): bc_encode.encode_dds's (path, w, h, fmt, flags, words)."""
    return (path_str, *bc_encode.encode_dds(Path(path_str)))


def compress_kh2_pictures(dest: Path, name: str):
    """A mod's KH2 models' HD pictures (<model>/-<n>.dds beside <model>.mdlx: Roxas, his keyblades) as .kbc
    beside them, for settings.ini hd_bc_more (model_load.cpp takes them only with it on; before, these were
    decoded to RGBA8, 4 bytes a texel read by the 3D: Roxas alone ~15 MB). A DXT5's own blocks are kept as the
    base (no second loss). Needs numpy."""
    pics = sorted(p for p in dest.rglob("-*.dds")
                  if not p.name.startswith("._") and (p.parent.parent / (p.parent.name + ".mdlx")).is_file())
    if not pics:
        print(f"{name}: no KH2 model HD pictures (<model>/-<n>.dds) to compress")
        return
    from concurrent.futures import ProcessPoolExecutor

    kbc = rgba = 0
    kinds = {bc_encode.BC1: 0, bc_encode.BC3: 0}
    with ProcessPoolExecutor(max_workers=os.cpu_count() or 4) as pool:
        for path_str, w, h, fmt, flags, blocks in pool.map(_kbc_dds_one, (str(p) for p in pics)):
            bc_encode.write_kbc(Path(path_str).with_suffix(".kbc"), w, h, fmt, flags, blocks)
            kbc += len(blocks) + 20
            rgba += sum(lw * lh for lw, lh in bc_encode.levels_of(w, h)) * 4
            kinds[fmt] += 1
    print(f"{name}: {len(pics)} KH2 model HD pictures as .kbc ({kinds[bc_encode.BC1]} BC1, "
          f"{kinds[bc_encode.BC3]} BC3): {kbc / 1048576:.1f} MB against the RGBA8 texels' {rgba / 1048576:.1f} MB")


COMPONENT = {5120: "b", 5121: "B", 5122: "h", 5123: "H", 5125: "I", 5126: "f"}
WIDTH = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT2": 4, "MAT3": 9, "MAT4": 16}


def compact_gltf(path: Path, simplify_error=None):
    """Rewrites a glTF so each primitive owns only the vertices its triangles use; returns (before, after)
    vertex counts as the loader would copy them, or None when it was left as it was. With simplify_error
    (a fraction of the model's size) the triangles are first simplified by meshoptimizer (lossy)."""
    g = json.loads(path.read_text())
    buffers = []
    for b in g.get("buffers", []):
        uri = b.get("uri", "")
        if not uri.startswith("data:"):
            return None  # an external .bin: left as it is
        buffers.append(base64.b64decode(uri.split(",", 1)[1]))

    def read(index):
        a = g["accessors"][index]
        if "sparse" in a or "bufferView" not in a:
            raise ValueError("sparse accessor")
        view = g["bufferViews"][a["bufferView"]]
        fmt, n = COMPONENT[a["componentType"]], WIDTH[a["type"]]
        size = struct.calcsize("<" + fmt)
        stride = view.get("byteStride") or size * n
        at = view.get("byteOffset", 0) + a.get("byteOffset", 0)
        data = buffers[view.get("buffer", 0)]
        return [struct.unpack_from(f"<{n}{fmt}", data, at + i * stride) for i in range(a["count"])]

    if simplify_error and sum(g["accessors"][p["attributes"]["POSITION"]]["count"] for m in g.get("meshes", [])
                              for p in m["primitives"] if "POSITION" in p["attributes"]) <= SIMPLIFY_ABOVE:
        simplify_error = None  # already light (the Kingdom Key's ~900): left as it is
    before = after = 0
    out = bytearray()
    views, accessors = [], []

    def add(rows, like):
        a = g["accessors"][like]
        fmt, n = COMPONENT[a["componentType"]], WIDTH[a["type"]]
        while len(out) % 4:
            out.append(0)
        views.append({"buffer": 0, "byteOffset": len(out), "byteLength": len(rows) * struct.calcsize(f"<{n}{fmt}")})
        for row in rows:
            out.extend(struct.pack(f"<{n}{fmt}", *row))
        acc = {k: v for k, v in a.items() if k not in ("bufferView", "byteOffset", "count", "min", "max", "sparse")}
        acc.update(bufferView=len(views) - 1, count=len(rows))
        if "min" in a or "max" in a:
            acc["min"] = [min(r[i] for r in rows) for i in range(n)]
            acc["max"] = [max(r[i] for r in rows) for i in range(n)]
        accessors.append(acc)
        return len(accessors) - 1

    try:
        new_meshes = []
        for mesh in g.get("meshes", []):
            prims = []
            for prim in mesh["primitives"]:
                attrs = prim["attributes"]
                count = g["accessors"][attrs["POSITION"]]["count"]
                before += count
                if "indices" not in prim:
                    return None  # unindexed: nothing to compact
                idx = [r[0] for r in read(prim["indices"])]
                if simplify_error:
                    idx = simplified(idx, read(attrs["POSITION"]), simplify_error)
                used = sorted(set(idx))
                after += len(used)
                remap = {old: new for new, old in enumerate(used)}
                new = dict(prim)
                new["attributes"] = {}
                for name, acc in attrs.items():
                    rows = read(acc)
                    new["attributes"][name] = add([rows[i] for i in used], acc)
                if "targets" in prim:
                    return None  # morph targets: left as they are
                kind = 5123 if len(used) < 65536 else 5125
                like = dict(g["accessors"][prim["indices"]], componentType=kind)
                g["accessors"].append(like)
                new["indices"] = add([(remap[i],) for i in idx], len(g["accessors"]) - 1)
                g["accessors"].pop()
                prims.append(new)
            new_meshes.append(dict(mesh, primitives=prims))
    except (ValueError, KeyError):
        return None
    if after >= before:
        return None
    # the accessors no primitive reads (inverse bind matrices, animations) carried over after the new ones
    keep = {}
    for i, a in enumerate(g["accessors"]):
        used_elsewhere = any(s.get("inverseBindMatrices") == i for s in g.get("skins", [])) or any(
            ch.get("input") == i or ch.get("output") == i for an in g.get("animations", []) for ch in an.get("samplers", []))
        if used_elsewhere:
            keep[i] = add(read(i), i)
    for s in g.get("skins", []):
        if "inverseBindMatrices" in s:
            s["inverseBindMatrices"] = keep[s["inverseBindMatrices"]]
    for an in g.get("animations", []):
        for sm in an.get("samplers", []):
            sm["input"], sm["output"] = keep[sm["input"]], keep[sm["output"]]
    # images held in buffer views move into the new buffer too
    for image in g.get("images", []):
        if "bufferView" in image:
            v = g["bufferViews"][image["bufferView"]]
            blob = buffers[v.get("buffer", 0)][v.get("byteOffset", 0):v.get("byteOffset", 0) + v["byteLength"]]
            while len(out) % 4:
                out.append(0)
            views.append({"buffer": 0, "byteOffset": len(out), "byteLength": len(blob)})
            out.extend(blob)
            image["bufferView"] = len(views) - 1
    g["meshes"], g["accessors"], g["bufferViews"] = new_meshes, accessors, views
    g["buffers"] = [{"byteLength": len(out),
                     "uri": "data:application/octet-stream;base64," + base64.b64encode(bytes(out)).decode()}]
    path.write_text(json.dumps(g, separators=(",", ":")))
    return before, after


def simplified(indices, positions, error):
    """meshoptimizer's edge-collapse simplifier: removes triangles while the shape moves by less than `error`
    of the model's size; open borders (where a part meets another material) stay locked so no gaps open."""
    import numpy as np
    import meshoptimizer
    idx = np.asarray(indices, dtype=np.uint32)
    out = np.zeros_like(idx)
    n = meshoptimizer.simplify(out, idx, np.asarray(positions, dtype=np.float32), target_index_count=3,
                               target_error=error, options=meshoptimizer.SIMPLIFY_LOCK_BORDER)
    return out[:n].tolist() if n else list(indices)


def compact_models(dest: Path, name: str, simplify_error=None):
    if simplify_error:
        try:
            import numpy, meshoptimizer  # noqa: F401
        except ImportError:
            print(f"{name}: meshoptimizer not installed (pip3 install meshoptimizer), models not simplified")
            simplify_error = None
    before = after = changed = 0
    for model in sorted(dest.glob("**/*.gltf")):
        got = compact_gltf(model, simplify_error)
        if got:
            before, after, changed = before + got[0], after + got[1], changed + 1
            if simplify_error:
                print(f"  {model.stem}: {got[0]} -> {got[1]}")
    if changed:
        print(f"{name}: {changed} models {'simplified' if simplify_error else 'compacted'}, "
              f"{before} -> {after} vertices per frame")


KEYBLADE_TEXTURE = 256
SIMPLIFY_ABOVE = 2000  # vertices as the loader copies them
KEYBLADE_SIMPLIFY = 0.002  # 0.2% of a keyblade's length: looks the same; 0.004+ loses the keychain links


def shrink_textures(dest: Path, name: str, size: int):
    if shutil.which("sips") is None:
        print(f"{name}: sips not found, textures left at full size")
        return
    shrunk = 0
    for png in sorted(dest.glob("**/*.png")):
        got = subprocess.run(["sips", "-g", "pixelWidth", "-g", "pixelHeight", str(png)],
                             capture_output=True, text=True, check=True).stdout.split()
        if max(int(got[-3]), int(got[-1])) > size:
            subprocess.run(["sips", "-Z", str(size), str(png)], capture_output=True, check=True)
            shrunk += 1
    print(f"{name}: {shrunk} textures shrunk to {size}px")


def stage_keyblades():
    src = ROOT / "data/mods/HD Keyblades"
    if not (src / "graphics").is_dir():
        print(f"skip HD Keyblades: {src}/graphics not found")
        return
    dest = OUT / "HD Keyblades"
    if dest.exists():
        shutil.rmtree(dest)  # compaction rewrites the copies: start from the originals each time
    shutil.copytree(src, dest, ignore=shutil.ignore_patterns(".DS_Store", "._*"))
    print("HD Keyblades: copied")
    compact_models(dest, "HD Keyblades", KEYBLADE_SIMPLIFY)
    shrink_textures(dest, "HD Keyblades", KEYBLADE_TEXTURE)
    compress_model_textures(dest, "HD Keyblades")


def stage_hd_pack():
    """The HD PACK's own data, minus the prizes: its layouts (the HD menus the overlay screens
    draw from), its fonts (the NFTR replacements, fonts.cpp's) and its graphics (the KH2 models
    and world textures, drawn by the GPU paths). The pack's days-mods markers stay out: walk.txt
    is the Walk mod's, menu-overhaul.txt is the Days - Menu Overhaul mod's (already on the card),
    and kh2-prizes.txt is the one left out with graphics/mo/prize.pak.z."""
    if not (PACK / "layouts").is_dir():
        print(f"skip HD PACK: {PACK}/layouts not found")
        return
    dest = OUT / "HD PACK"
    ignore = shutil.ignore_patterns(".DS_Store", "._*", "prize.pak.z")
    for folder in ("layouts", "fonts", "graphics"):
        if not (PACK / folder).is_dir():
            print(f"skip HD PACK's {folder}: {PACK / folder} not found")
            continue
        shutil.copytree(PACK / folder, dest / folder, dirs_exist_ok=True, ignore=ignore)
        print(f"HD PACK: {folder}/ copied")
    for prize in sorted((dest / "graphics").glob("**/prize.pak.z")):
        shutil.rmtree(prize)
        print(f"HD PACK: {prize.relative_to(dest)} left out (the prizes)")


def fnv1a64(data: bytes) -> int:
    h = 0xCBF29CE484222325
    for c in data:
        h = ((h ^ c) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return h


def overlay_prepped(prepped: Path):
    """Puts tools/mod_prep's copies (its mod_prep.json) over the staged glTFs they were made from."""
    manifest = json.loads((prepped / "mod_prep.json").read_text())
    used = stale = 0
    for rel, entry in manifest["files"].items():
        staged = OUT / rel
        if not staged.is_file():
            continue
        if f"{fnv1a64(staged.read_bytes()):016x}" != entry["source_fnv1a64"]:
            print(f"stale, kept the staged copy (run mod_prep again): {rel}")
            stale += 1
            continue
        if entry.get("bin"):
            shutil.copyfile(prepped / Path(rel).parent / entry["bin"], staged.parent / entry["bin"])
        shutil.copyfile(prepped / rel, staged)
        used += 1
    print(f"mod_prep copies: {used} used, {stale} stale")


def main():
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--mods-dir", type=Path, help="tools/mod_prep's output: use its welded glTFs where still current")
    p.add_argument("--sd", type=Path, help="the SD card's root: copy the staged mods to switch/khdays/mods")
    p.add_argument("--room-cache", type=Path, metavar="TOOL",
                   help="tools/room_cache_build.cpp built: make the glTF models' .kmc (settings.ini room_cache) "
                        "beside them, so a room's first visit reads one file too")
    args = p.parse_args()
    if shutil.which("flac") is None:
        sys.exit("error: flac not found (brew install flac)")
    stage_music()
    stage_sound_packs()
    stage_walk()
    stage_copy_mods()
    stage_twilight_town()
    stage_hd_pack()
    compact_models(OUT / "HD PACK", "HD PACK")
    compress_model_textures(OUT / "HD PACK", "HD PACK")
    compress_kh2_pictures(OUT / "HD PACK", "HD PACK")
    stage_keyblades()
    if args.mods_dir:
        overlay_prepped(args.mods_dir)
    if args.room_cache:
        mods = [str(OUT / name) for name in ("Twilight Town", "HD PACK") if (OUT / name).is_dir()]
        subprocess.run([str(args.room_cache), *mods], check=True)
    print(f"Staged in {OUT}")
    if args.sd:
        card = args.sd / "switch/khdays/mods"
        if not card.parent.is_dir():
            sys.exit(f"error: {card.parent} not found (is the card mounted?)")
        for mod in sorted(p for p in OUT.iterdir() if p.is_dir()):
            shutil.copytree(mod, card / mod.name, dirs_exist_ok=True)
            print(f"Copied {mod.name} to {card / mod.name}")


if __name__ == "__main__":
    main()
