# kh358-nx

**Kingdom Hearts 358/2 Days** running natively on the **Nintendo Switch** as homebrew (`.nro`).

> **This is a fork of [Yokimitsuro](https://github.com/Yokimitsuro)'s
> [`khdays-port`](https://github.com/Yokimitsuro/khdays-port). All the credit goes to Yokimitsuro.**

## Credits

**All the credit goes to [Yokimitsuro](https://github.com/Yokimitsuro)** and the contributors of
[`khdays-port`](https://github.com/Yokimitsuro/khdays-port) and
[`khdays-decomp`](https://github.com/Yokimitsuro/khdays-decomp). The decompilation, the port,
its rendering, sound, mods, tools and almost all of the code here are their work.

**Switch port: [fildicio](https://github.com/fildicio).** This fork only adds the Switch platform
layer on top (`port/host/switch/`, `port/switch/`, `scripts/*switch*`): the deko3d renderer, the HD
picture, input, sound and settings for the Switch. Everything else is Yokimitsuro's.

If you enjoy it, support the original project: star
[`khdays-port`](https://github.com/Yokimitsuro/khdays-port) and join its
[Discord](https://discord.gg/rVeTPhPbsx). For the PC version, its features and its full
documentation, see the [upstream README](https://github.com/Yokimitsuro/khdays-port#readme).

> [!IMPORTANT]
> This repository contains no ROM, game assets, audio, video, text, SDK files or game binaries.
> You need your own legally obtained copy of the game. The project is non-commercial and
> unaffiliated with Disney, Square Enix or Nintendo.

> [!NOTE]
> Report **Switch** problems in [this fork's issues](https://github.com/fildicio/kh358-nx/issues),
> not upstream: say what happened and what you were doing, and attach
> `sdmc:/switch/khdays/present.log`.

## Status

Work in progress, tested on real hardware.

| Works | Not yet |
|---|---|
| Boot, intro, menus, Story Mode's field (Mission Mode untested) | 60 FPS: the frame is drawn on the CPU (about 13-27 FPS in the field) until the GPU path (Phase 3) lands |
| 3D on both screens, one-screen or two-screen view | HD textures, KH2 models and world mods (need the GPU path) |
| KH2-style controls, analog camera, touch screen | HD cutscenes (the DS's own movies play) |
| Sound and music, sound mods (HD music, voices, effects) | The PC's settings menu (use `settings.ini`), multiplayer |
| Saves | |

The plan and progress are in [`PORTING_PLAN.md`](PORTING_PLAN.md) and [`HANDOFF.md`](HANDOFF.md).

## Installing

You need a Switch running homebrew (hbmenu) and your own copy of the game.

1. **Extract the game's data** with upstream's tools (Python 3.11+), on your PC:

   ```sh
   python3 tools/verify_rom.py /path/to/game.nds
   python3 tools/extract_data.py /path/to/game.nds
   ```

2. **Copy to the SD card:**

   ```
   sdmc:/switch/khdays/
       khdays.nro
       data/          <- the extracted data (the PC port's data/ folder)
       mods/          <- optional mods, see below
       saves/ settings.ini present.log   <- created by the game
   ```

3. **Launch it in title takeover mode:** hold **R** while starting any game, then pick
   `khdays` in hbmenu. Never launch it from the Album (applet mode): it only gets a fraction of
   the memory there. The game checks its data at boot and says what is missing.

## Controls

| Switch | Action |
|---|---|
| Left stick / D-pad | Move (in the field the D-pad drives the command menu) |
| Right stick | Camera |
| A, B, X, Y | The DS's A, B, X, Y (A attack/confirm, B jump) |
| R | Lock on |
| ZR / ZL | Next / previous target |
| L | DS L |
| Right stick click | DS R |
| + / − | START / SELECT |
| Touch screen | The DS's stylus |

## Settings

`sdmc:/switch/khdays/settings.ini` is written with defaults the first time the game runs:

```ini
screens = one          # one: both screens in one picture; two: the DS's two screens
pad_layout = kh2       # kh2: the controls above; ds: the DS's own layout
diagnostics = off      # on: extra traces for bug reports
camera_speed = 100     # percent, 25..200
camera_invert_x = off
camera_invert_y = off
camera_dead_zone = 30  # percent of the stick, 5..90
```

## Mods

Mods go in `sdmc:/switch/khdays/mods/<Mod name>/`, in the PC port's own format. Today the
Switch plays **sound mods** (HD music, voices, sound effects as WAV, FLAC or Ogg) and the
`walk` option. Model, texture and world mods need the GPU path and are not drawn yet.
`scripts/stage-switch-mods.py` prepares the mods you own for the card.

## Building

The host needs only Docker (the `devkitpro/devkita64` image) and Python 3.10+:

```sh
scripts/build-switch.sh          # -> build-switch/khdays.nro (must print "tls-check: PASS")
scripts/package-switch.sh        # -> build-switch/package/sdmc/switch/khdays/
scripts/install-git-hooks.sh     # once: blocks pushing game data or media by mistake
```

The game's C is generated from the decompilation by `port/tools/prepare.py` into
`build/port/gen-nx` (pycparser 3+, fetched automatically). After merging upstream changes to
`prepare.py`, delete that folder so it is generated again.

## License

MIT, as upstream: see [`LICENSE`](LICENSE) (Copyright (c) 2026 Yokimitsuro and contributors) and
[`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md).
