# kh358-nx

**Kingdom Hearts 358/2 Days** on the **Nintendo Switch** as homebrew (`.nro`): the game's own code,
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
- The game's language follows the console's (French, German, Italian, Spanish; English otherwise).

### Saves

- Saves go to `sdmc:/switch/khdays/saves/`. A save is written to a temporary file and put in place
  when whole; a save interrupted half way is finished at the next start.
- `autosave = on`: after a cleared mission the camp writes file 99. Off: only your own saves.
- `hitch_io` (off): saves are written by a background thread.

### Memory and loading

- The port needs the console's full memory, so it starts from hbmenu by title takeover (see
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

`settings.ini` has about 160 keys. Most are speed experiments from the 30 fps work, written `off`
until they are proven on hardware, and several say "test" in their own description. Examples:
`frame_skip`, `hd_pipeline`, `hd_3d_slim`, `pic_fast`, `gpu2d_split`, `gpu2d_dirty`, `cpu_trim`,
`ui_fixes`. `present60` and `frame_gen` (frame doubling; `frame_gen` needs a shader cache you provide
in `sdmc:/switch/khdays/lsfg/Cache/`) are experiments too. Turn one on, play, and read the log; if
the picture breaks, turn it off. The `*_REPORT.md` files in the root folder say what each one
measured.

## Installing

You need a Switch that runs homebrew, an SD card, and your own copy of the game as a `.nds` file
(`tools/supported_roms.json` lists the supported European and US dumps by SHA-256).

1. **Extract the game's data on your PC** (Python 3.11 or newer, from the repository's root):

   ```sh
   python3 tools/verify_rom.py /path/to/game.nds      # checks that the dump is a supported one
   python3 tools/extract_data.py /path/to/game.nds    # writes data/extracted/<16 hex digits>/
   ```

   The result has `system/` and `nitrofs/` (the game's files). `extract_data.py --help` lists
   `--output` and `--force`.
2. **Get `khdays.nro`**: build it (see "Building").
3. **Copy to the SD card** this layout:

   ```text
   sdmc:/switch/khdays/
   ├── khdays.nro
   ├── data/
   │   └── extracted/
   │       └── <16 hex digits>/      the folder step 1 made (system/, nitrofs/, ...)
   ├── mods/                         optional: one folder per mod
   ├── saves/                        made by the game
   ├── settings.ini                  made on the first run
   ├── present.log                   made on every run
   └── logs/                         made when the log settings are on
   ```

   `scripts/package-switch.sh` builds the empty tree (the NRO, `data/`, `mods/`, `saves/`) in
   `build-switch/package/sdmc/`; copy its `sdmc` folder to the root of the card, then add your data.
4. **Launch with a title takeover.** Hold **R** while you start any game, then pick `khdays` in
   hbmenu. Do not start it from the Album: that is applet mode, where homebrew gets only a few
   hundred MB, too little for the game.
5. **First run.** The port writes `settings.ini` with the defaults and a comment on every setting.
   Quit the game, edit the file, start again: settings are read once at start.

`scripts/package-nsp.sh` makes an installable NSP from your own build (it needs hacbrewpack and your
console's keys; its header comment says how). The NSP can use all four CPU cores.

## Building

The build runs inside the devkitPro Docker image, so the host needs few tools.

**Prerequisites**

- [Docker](https://www.docker.com/). The script runs `devkitpro/devkita64:latest` and Docker pulls it
  the first time. The toolchain, libnx, the portlibs and the shader compiler are inside it.
- `git`, with submodules: the game's decompiled C is the `external/khdays-decomp` submodule.
- Internet on the first build: `scripts/gen-switch-sources.sh` downloads `pycparser` 3.12 into
  `build/deps/` (the image has no pip). The generator runs on the image's Python, which must be 3.10
  or newer; the host's Python is not used for the build.
- The build needs no ROM and no game data.

**Steps**

```sh
git clone --recurse-submodules https://github.com/fildicio/kh358-nx.git
cd kh358-nx
scripts/build-switch.sh
```

If you cloned without `--recurse-submodules`, run `git submodule update --init` first.

The first run generates the game's rewritten sources (one pass; the script says "several minutes")
and then compiles. The output is `build-switch/khdays.nro`, and the last line printed is
`Built .../build-switch/khdays.nro`.

**What a good build prints.** Before the NRO is packed, four checks run, and each one stops the build
if it fails. The lines to look for:

```text
tls-check: PASS, ...
dksh-check: PASS, ...
bindings-check: PASS, ...
diag-hooks-check: PASS
```

`tls-check` guards against a thread-local codegen problem that crashes the game at boot. The notes
`[switch] no icon at ...` and `[switch] no nacptool in this image ...` are harmless: the NRO just has
no icon or title.

**Incremental rebuilds.** Run `scripts/build-switch.sh` again. The generated sources in
`build/port/gen-nx` are made again only when a file in `port/hal`, `port/tools`, `port/abi` or
`port/compat` is newer than them; the rest is a normal Ninja rebuild. Environment variables the script
reads: `BUILD_DIR` (output folder), `GEN_DIR`, `JOBS`, `DEVKIT_CPUS` (Docker CPU limit),
`DEVKIT_IMAGE`, `CMAKE_BUILD_TYPE` (default `Release`).

**Host tests.** Small tests of the decision logic run on your computer with only a C compiler.
For example:

```sh
tools/tests/frameskip_test.sh                   # ends with "frameskip_test.sh: PASS ..."
python3 -m unittest discover -s tools/tests     # the ROM and extraction tools' tests
```

There are about 57 `tools/tests/*.sh` scripts; the header comment of each says what it checks.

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
| `scripts/` | `build-switch.sh`, `package-switch.sh`, `stage-switch-mods.py`, the build's checks |
| `tools/` | ROM check and extraction, HD mod tools, host tests (see `tools/README.md`) |
| `docs/` | how the port works (`BUILD.md`, `PLATFORM.md`, `RUNTIME_MAP.md`, `SOUND.md`, ...) |
| `sdk/`, `studio/`, `installer/` | upstream's mod SDK, mod studio and Windows installer (PC port) |

## License

MIT, as upstream: see [`LICENSE`](LICENSE) (Copyright (c) 2026 Yokimitsuro and contributors) and
[`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md).
