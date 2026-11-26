# kh358-nx

**Kingdom Hearts 358/2 Days** on the **Nintendo Switch** as homebrew (`.nro`).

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

Work in progress, tested on real hardware: GPU rendering in HD with FSR, HD texture and sound mods,
about **30 FPS** in the field, saves, KH2-style controls and touch. Not yet: 60 FPS, HD cutscenes,
the PC's settings menu (use `settings.ini`).

## Installing

1. Extract the game's data with upstream's tools on your PC:
   `python3 tools/extract_data.py /path/to/game.nds`
2. Copy `khdays.nro`, `data/` and optional `mods/` to `sdmc:/switch/khdays/`.
3. Hold **R** while starting any game (title takeover) and pick `khdays` in hbmenu.
   Not from the Album: it gets too little memory there.

Settings are in `sdmc:/switch/khdays/settings.ini`, written with defaults on the first run.
Report problems in [the issues](https://github.com/fildicio/kh358-nx/issues) with
`sdmc:/switch/khdays/present.log`.

## Building

Needs Docker (`devkitpro/devkita64`) and Python 3.10+:

```sh
scripts/build-switch.sh    # -> build-switch/khdays.nro (must print "tls-check: PASS")
```

## License

MIT, as upstream: see [`LICENSE`](LICENSE) (Copyright (c) 2026 Yokimitsuro and contributors) and
[`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md).
