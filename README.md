# kh358-nx

**Kingdom Hearts 358/2 Days** on the **Nintendo Switch** as homebrew (`.nro` or `.nsp`): the game's own code,
run natively on the console, with GPU drawing (deko3d), optional HD mods, and settings in a text file.

## Credits

This is a fork of [Yokimitsuro](https://github.com/Yokimitsuro)'s
[`khdays-port`](https://github.com/Yokimitsuro/khdays-port). **All the credit goes to Yokimitsuro**
and the contributors of `khdays-port` and
[`khdays-decomp`](https://github.com/Yokimitsuro/khdays-decomp): the decompilation, the port and
almost all of the code are their work. Support the original: star it and join its
[Discord](https://discord.gg/rVeTPhPbsx).

**Switch port: [fildicio](https://github.com/fildicio)** (`port/host/switch/`, `port/switch/`).

> [!IMPORTANT]
> No ROM, game assets or binaries are included: you need your own legal copy of the game.
> Non-commercial, unaffiliated with Disney, Square Enix or Nintendo.

## Status

Work in progress, tested on real hardware (handheld is the main target).

What works:

- The game runs on the console: field, menus, sound and music, saves.
- The 3D and the 2D are drawn by the GPU (`gpu3d`, `gpu2d`) and shown as one screen (`screens = one`).
- Pad controls with a KH2-style layout, the touch screen as the DS's touch pad, button icons by pad.
- Optional HD mods (models, textures, screens, music, voices, videos) are read from `mods/`.

What does not work, or not yet:

- **Performance.** The field runs at about 30 fps at best, and drops below that in heavy scenes in
  handheld. The goal is a steady 30 fps without overclocking (`fast_clocks` is off by default).
  There is no 60 fps.
- The PC's settings menu is not ported: settings are edited in `settings.ini`.
- There is no multiplayer on the Switch (the port has no network session).
- Many speed settings are experiments and are off by default (see "Experimental settings").

## Features

Defaults below are what the first-run `settings.ini` contains. "Off" means an experiment or an
option you opt into.

### Graphics

| Feature | Setting | Default |
|---|---|---|
| One-screen picture (both DS screens in one frame), or the reference's own two screens | `screens = one \| two` | one |
| The GPU draws the 3D (deko3d); off falls back to the CPU, which is slower | `gpu3d` | on |
| The GPU composes the 2D screens; off falls back to the CPU, which is slower | `gpu2d` | on |
| The GPU's own triangles for the 3D (faster); off uses its compute shader | `native3d` | on |
| HD picture: drawn at 720p handheld and 1080p docked (needs `gpu2d` and `gpu3d`) | `hd_picture` | off |
| HD picture sharpness, 1..6 (0 picks 4 handheld, 5 docked) | `hd_scale`, `hd_scale_docked` | 0 |
| AMD FSR 1 (EASU) to grow the HD picture to the screen (for `hd_scale` 3 or less) | `upscale = fsr \| linear` | linear |
| The menus' 2D (and HD text) drawn sharp at the HD size | `hd_2d = on \| all` | off |
| Dynamic resolution for the 3D only: lowers its scale while the GPU frame runs over a target | `dyn_res` (+ `dyn_res_target`, `dyn_res_min`) | off |
| GPU skinning of the mod models (less CPU work) | `gpu_skinning` | off |

### HD textures, screens and other mods

The port reads mods from `sdmc:/switch/khdays/mods/<Mod>/`. A mod folder that starts with `.` or
holds a file named `.ignore` is skipped. No mod is bundled: they are made from your own copies of
the games (see `tools/README.md` and `docs/HD_SCREENS.md`).

| Feature | Setting | Default |
|---|---|---|
| The mods' models and textures (KH2 Roxas, Twilight Town rooms...) | `hd_graphics` | on |
| Mod textures kept as BC1/BC3 blocks (about a quarter of the memory); needs `.kbc` files beside the PNGs | `hd_bc` | off |
| Opaque mod pictures packed as RGB565 (half the memory) | `hd_rgb16` | off |
| HD videos in the movies' places, or the game's own pictures | `movies = hd \| ds` | hd |
| HD video decoder threads (1..4); the console's own NVDEC decoder (untested) | `hd_movie_threads`, `hd_movie_hw` | 2, off |
| The port's HD save/load list over the game's own | `hd_save_list` | off |
| Write every DS texture the 3D shows as a PNG to `saves/dump/graphics`, to make an HD pack (slow) | `dump_graphics` | off |

`scripts/stage-switch-mods.py` lists the mods the Switch build handles today: HD Music, HD Voices,
HD Soundpack, the analog walk, KH2 portraits and HUD, Twilight Town, HD keyblades, and the HD pack's
menus and fonts.

### Sound

- The game's sound driver runs natively; the output is 48 kHz stereo through the console's audio
  service.
- Mods can replace music and voices (`mods/<Mod>/sounds/...`). `stage-switch-mods.py` re-encodes HD
  music to FLAC, which decodes quickly.
- The HD videos' own sound is on by default (`hd_movie_sound`).
- `arm7_fast_reply` (off): a sound command list runs at once instead of at the driver's next tick.

### Controls and touch

- `pad_layout = kh2` (default) is the PC's KH2-style layout; `ds` is the DS's own buttons.
- The touch screen works as the DS's touch pad, mapped to the lower screen of the one-screen picture.
- `button_icons = auto` shows the icons of the pad in use; or `generic`, `xbox`, `playstation`, `switch`.
- Camera: `camera_speed` (100, range 25..200), `camera_invert_x`, `camera_invert_y`,
  `camera_dead_zone` (30, range 5..90).
- **+** or **A** skips the three logos before the title. `skip_logos = on` (off) never shows them.
- The game's language: Y on the title opens a list (English, French, German, Italian, Spanish, or the console's); the
  game starts in it the next time. Kept in `language.txt` beside `settings.ini`. English until one is chosen.

### Saves

- Saves go to `sdmc:/switch/khdays/saves/`. A save is written to a temporary file and put in place
  when whole; a save interrupted half way is finished at the next start.
- `autosave = on`: after a cleared mission the camp writes file 99. Off: only your own saves.
- `hitch_io` (off): saves are written by a background thread.

### Memory and loading

- The port needs the console's full memory, so start it by title takeover or from the NSP (see
  "Installing"). In applet mode it logs that there is no room for the game's memory.
- `lean_memory` (off): the game's memory window holds only what the game uses. Its description in
  `settings.ini` says about 800 MB more free memory; the log shows `memory map: lean window` when it
  is active. The default is one flat 1 GiB block.
- `file_cache` (off, `file_cache_mb = 64`): game files kept in RAM after their first load.
- `ram_preload`, `load_freeze`, `unpack_cache`, `decode_ahead` (all off): other ways to cut load
  stalls.
- `load_boost` (off): the console's own CPU boost only while the game waits for a load.
- A console sleep is taken out of the game's clock, so waking the console does not make the game
  catch up the time it slept.

### Diagnostics and logs

- `present.log` in `sdmc:/switch/khdays/` is written on every run: start-up, the memory report (at
  boot and every 5 minutes), timings and warnings.
- `session_log = on`: the game's own log (mods, models) to `logs/session-*.log`.
- `diagnostics = on`: the hang trap, the stall sampler and the script traces.
- `gpu3d_probe`, `cpu_census`, `hd_bench` and the `probe_*` settings are developer tools (all off).
  They add log lines, and some break the picture on purpose.

### Experimental settings

`settings.ini` has more than 200 keys. Most are speed experiments from the 30 fps work, written `off`
until they are proven on hardware, and several say "test" in their own description. Examples:
`frame_skip`, `hd_pipeline`, `hd_3d_slim`, `pic_fast`, `gpu2d_split`, `gpu2d_dirty`, `cpu_trim`,
`ui_fixes`. `present60` and `frame_gen` (frame doubling; `frame_gen` needs a shader cache you provide
in `sdmc:/switch/khdays/lsfg/Cache/`) are experiments too. Turn one on, play, and read the log; if
the picture breaks, turn it off. The `*_REPORT.md` files in the root folder say what each one
measured.

## Building the game

You build the game yourself: this repository has no ready-made `.nro` or `.nsp`. The compiler and
everything else it needs run inside Docker, so there is little to install, and the build itself does not
need your copy of the game. You only need that for [step 5](#5-extract-your-games-data).

### 1. What you need

- **A computer** with macOS or Linux. On Windows, use [WSL 2](https://learn.microsoft.com/windows/wsl/install)
  and run every command below in its terminal. Only macOS has been tested.
- **[Docker](https://www.docker.com/)**, installed and running.
- **git**, and **Python 3.11 or newer** for step 5.
- **About 10 GB of free disk space** (the Docker image alone is 5.5 GB) and an internet connection for the
  first build.
- **Your own copy of the game** as a `.nds` file, European or US version.
- **A Switch that runs homebrew**, and its SD card.

### 2. Download the code

```sh
git clone --recurse-submodules https://github.com/fildicio/kh358-nx.git
cd kh358-nx
```

`--recurse-submodules` matters: it also downloads the decompiled game code the build is made from. If you
forgot it, run `git submodule update --init`. GitHub's "Download ZIP" button leaves that code out, so do not
use it.

### 3. Build

```sh
KHDAYS_DKSH_CACHE="$PWD/build/dksh-cache" scripts/build-switch.sh
```

The first build is slow: it downloads the Docker image, generates the game's sources, and compiles all the
shaders, which alone can take about an hour. `KHDAYS_DKSH_CACHE` is the folder that keeps the compiled
shaders, so later builds are much faster. Use the same folder each time.

### 4. Check that it worked

The last line should be:

```text
Built /your/folder/kh358-nx/build-switch/khdays.nro
```

Before that, the script runs several checks that print `PASS`. If one fails, the build stops and no new
`.nro` is made. These two messages are harmless: `[switch] no icon at ...` and
`[switch] no nacptool in this image ...`.

### 5. Extract your game's data

```sh
python3 tools/verify_rom.py /path/to/game.nds      # is this a supported version?
python3 tools/extract_data.py /path/to/game.nds    # writes data/extracted/<a long code>/
```

Now go to [Installing](#installing).

### Optional: make an NSP

An NSP installs the game on the home screen and lets it use all four CPU cores. You need the `.elf` file from
step 3, your own console's `prod.keys`, and `hacbrewpack`, which you build once:

```sh
git clone https://github.com/rlaphoenix/hacBrewPack.git ../hacBrewPack
(cd ../hacBrewPack && cp config.mk.template config.mk && make)
```

Then, from the `kh358-nx` folder:

```sh
KEYS="$HOME/.switch/prod.keys" HACBREWPACK="$PWD/../hacBrewPack/hacbrewpack" scripts/package-nsp.sh
```

The result is `build-switch/khdays.nsp`. Never share your keys.

### If something goes wrong

| Problem | What to do |
|---|---|
| `Cannot connect to the Docker daemon` | Start Docker and try again |
| Files missing in `external/khdays-decomp` | `git submodule update --init` |
| The build is killed, or runs out of memory | Give Docker more memory in its settings, then run the build again: it goes on from where it stopped |
| `... is older than port/hal, port/tools, ...` after an update | Delete `build/port/gen-nx` and build again |
| Anything else | Open an [issue](https://github.com/fildicio/kh358-nx/issues) with the last 50 lines printed |

To update later, run `git pull --recurse-submodules`, then `git submodule update --init`, then build again.

### For developers

- The script's settings are environment variables: `BUILD_DIR` (output folder), `GEN_DIR` (generated
  sources), `DEVKIT_CPUS` (Docker's CPU limit), `DEVKIT_IMAGE` and `KHDAYS_DKSH_CACHE` (`off` for no cache).
- Host tests need only a C compiler. For example, `tools/tests/frameskip_test.sh`, or
  `python3 -m unittest discover -s tools/tests` for the ROM and extraction tools. Each script's header says
  what it checks.
- [`docs/BUILD.md`](docs/BUILD.md) explains how the sources are generated. Its commands are for the PC port.

## Installing

1. **Copy the files** to the SD card like this:

   ```text
   sdmc:/switch/khdays/
   ├── khdays.nro                    from build-switch/ (not needed if you use the NSP)
   ├── data/
   │   └── extracted/
   │       └── <a long code>/        from step 5 above (it holds system/ and nitrofs/)
   └── mods/                         optional: one folder per mod
   ```

   The game makes `saves/`, `settings.ini`, `present.log` and `logs/` itself.
2. **Start it.**
   - **NRO:** hold **R** while you start any game, then pick `khdays` in hbmenu. Do not start it from the
     Album: homebrew gets too little memory there.
   - **NSP:** install it with your usual installer and start it from the home screen. It still needs the
     `data/` folder above.
3. **Change settings** if you want to. The first start writes `settings.ini`, with a comment on every
   setting. Quit the game, edit the file, and start again.

## Most useful settings

All are in `sdmc:/switch/khdays/settings.ini`, where every key has a one-line description.

| Key | Default | What it does |
|---|---|---|
| `screens` | one | `one`: the one-screen picture; `two`: the reference's own two screens |
| `pad_layout` | kh2 | `kh2`, or `ds` for the DS's own buttons |
| `button_icons` | auto | `auto`, `generic`, `xbox`, `playstation` or `switch` |
| `camera_speed` | 100 | Camera turn rate, percent of the game's own (25..200) |
| `camera_invert_x`, `camera_invert_y` | off | Invert the camera stick |
| `camera_dead_zone` | 30 | Percent of the stick range the camera ignores (5..90) |
| `autosave` | on | Write file 99 after a cleared mission |
| `fast_clocks` | off | On: CPU 1785, GPU 384, memory 1600 MHz (an overclock) |
| `hd_graphics` | on | Use the mods' models and textures |
| `hd_picture` | off | HD picture: 720p handheld, 1080p docked (more GPU work) |
| `upscale` | linear | `fsr` for FSR 1 on the HD picture |
| `movies` | hd | HD videos if present; `ds` for the game's own |
| `lean_memory` | off | About 800 MB more free memory |
| `file_cache` | off | Keep game files in RAM after the first load (`file_cache_mb`, 64) |
| `session_log` | off | The game's own log to `logs/session-*.log` |
| `diagnostics` | off | Hang trap, stall sampler, script traces |

The old flag files `twoscreens`, `dslayout` and `diagnostics` in the same folder still work, and
win over `settings.ini`.

## Reporting problems

Open an [issue](https://github.com/fildicio/kh358-nx/issues). Say what you did and which settings you
changed, and attach `sdmc:/switch/khdays/present.log`. For a crash also set `diagnostics = on` and
`session_log = on` and attach the new files in `logs/`. Never attach a ROM, extracted game data or
anything else that is not yours to share (see [`CONTRIBUTING.md`](CONTRIBUTING.md)).

## Project layout

| Path | What is there |
|---|---|
| `port/host/switch/` | the Switch host: window, GPU drawing, audio, input, memory, `settings.ini` |
| `port/switch/` | the Switch CMake project and shaders |
| `port/runtime/`, `port/hal/`, `port/ui/` | the game's runtime, the NitroSDK stand-ins, the 2D/UI parts shared with the PC port |
| `external/khdays-decomp` | the decompilation (submodule, read-only) |
| `scripts/` | `build-switch.sh`, `package-nsp.sh`, `package-switch.sh`, `stage-switch-mods.py`, the build's checks |
| `tools/` | ROM check and extraction, HD mod tools, host tests (see `tools/README.md`) |
| `docs/` | how the port works (`BUILD.md`, `PLATFORM.md`, `RUNTIME_MAP.md`, `SOUND.md`, ...) |
| `sdk/`, `studio/`, `installer/` | upstream's mod SDK, mod studio and Windows installer (PC port) |

## License

MIT: see [`LICENSE`](LICENSE).

- **The original port:** Copyright (c) 2026 Yokimitsuro and contributors.
- **The Switch port:** Copyright (c) 2026 fildicio and contributors. This covers everything written for it: the new
  2D engine (`raster2d*`), `port/host/switch/`, `port/switch/` with its shaders, and the scripts, tools and tests
  added here. Each file says so in its first lines, or is listed in [`REUSE.toml`](REUSE.toml).

You may use, change and share this code, also in other projects, as long as you keep the copyright and licence text.

Other people's code keeps its own licence, listed in [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md). In particular,
`third_party/lsfg-deko3d` (frame generation, left out of normal builds) is GPL-3.0-or-later. The MIT licence does not
cover the original game.
