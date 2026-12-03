#!/usr/bin/env python3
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
- The HD PACK itself (data/mods/HD PACK): its layouts/ (the HD menus), fonts/ (the NFTR replacements)
  and graphics/ (the KH2 models and textures) now that the Switch draws the port's overlay screens on
  deko3d (screens_deko3d.cpp) and the 2D/3D paths are HD. The PRIZES are left out on purpose
  (days-mods/kh2-prizes.txt and graphics/mo/prize.pak.z): the user asked for everything but them, and
  the prize models' composer (khdays_gfx_render_shop's own kind) is a later task of its own. Its
  menu_sounds stay out too (the PC settings menu's only), and its animations/walk are the Walk mod's.

Left out until they are drawn: the prizes above. The KH2 prizes' days-mods marker and models stay
in the pack's folder untouched.

Usage: scripts/stage-switch-mods.py [--sd "/Volumes/SWITCH SD"]   (--sd also copies them to the card)
Needs `flac` and `7zz` (or `7z`) on PATH."""
import argparse
import shutil
import struct
import subprocess
import sys
from pathlib import Path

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


def main():
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--sd", type=Path, help="the SD card's root: copy the staged mods to switch/khdays/mods")
    args = p.parse_args()
    if shutil.which("flac") is None:
        sys.exit("error: flac not found (brew install flac)")
    stage_music()
    stage_sound_packs()
    stage_walk()
    stage_copy_mods()
    stage_hd_pack()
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
