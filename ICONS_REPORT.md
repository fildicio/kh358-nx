# ICONS report — upstream's button icons + heart counter/camp fix taken into the Switch port

Base `63847444`, worktree `khdays-port-icons`. Two upstream commits taken in, then the Switch side
wired up. Nothing pushed. No game assets added; nothing outside `port/`, `installer/`, `tools/`
touched by the new work.

## 1. Upstream changes taken in (cherry-picked in plan order)

| step | commit | result |
|---|---|---|
| 0 | — | `6366ef46` — `evidence/ICONS_BEFORE.md`: the state before, measured first (RULE) |
| 1 | `e1f2be8` (from `khdays-retail-and-hd`) — "fix(hd): heart counter and Menu Overhaul camp from the American ROM (#72)" | `63f449bd`, one conflict resolved |
| 2 | `a52d7624` (from `khdays-rest`) — "feat(settings): choose the gamepad's button icons -- Automatic, Generic, Xbox, PlayStation, Switch" | `c66ecb16`, clean pick (17 files) |

The one conflict was `installer/mod_inputs.txt`'s `# tools` line (both commits change the tools'
digest there): **both sides kept** — every mod entry from both commits, and the digest recalculated
for our tree (`6e607c4f…`, computed with `setup_steps.py mods_digest()`; the method was verified by
reproducing the base's own digest before use). `installer/tests/mod_inputs_test.py` passes on it.

`README.md` conflicts were skipped on purpose: the repo's `.gitattributes` keeps ours (`merge=ours`).

### `e1f2be8` — heart counter and Menu Overhaul camp, from the American ROM (5 files)

A tooling fix: the HD-text/mod tools only worked with the European ROM. The American game loads the
field overlay 0x20 lower (0x0204CAA0 vs 0x0204CAC0) with the heart counter's tables at the same
places in its file, and has English's and French's files only. What the commit changes:

- `tools/hd/heart_points.py` — accepts either game's field overlay and counts the heart counter's
  tables from one address; stops asking for `arc_es`; the counter is made for the cart's languages.
- `tools/mods/overhaul/camp.py` — the Menu Overhaul's camp takes the English HD camp layout for a
  language the cart lacks (it used to ask for the German HD camp layout).
- `installer/tests/heart_points_test.py` — new test: either game's field overlay normalizes to one
  table address, and an unknown address raises `ValueError`.
- `installer/hd_inputs.txt`, `installer/mod_inputs.txt` — the tools' digests updated.

No game data and no `port/` code in this commit — the Switch NRO is unaffected; what it buys is the
installer being able to build the heart-counter and camp mods from an American ROM.

### `a52d7624` — the `button_icons` family setting (gamepad button icons)

The PC feature taken as-is: `port/host/app/{devices.c,devices.h,profile.c,profile.h,window.c}`,
`port/host/render/onescreen.c`, `port/host/screens/{layout_screen.c,ui_text.c,ui_text.h}`,
`port/host/settings/{settings_menu.cpp,settings_model.c,settings_model.h,settings_ui.h}`,
`port/ui/{button_icons.c,button_icons.h}`, `port/tests/input_test.c` (its new icon rows) and
`installer/default_settings.ini`.

**Verified for Switch correctness**: the mapping is **by position**, so the prompts name the right
physical button — the Switch's diamond is the DS's button for button (A east, B south, X north,
Y west), and upstream's names follow the family shown's letter at each place
(`khdays_pad_icon_name`: the Switch's south is `switch_button_b`, east `switch_button_a`, Start
`switch_button_plus`, Select `switch_button_minus`, R `switch_button_r`, ZL/ZR `switch_button_zl`/
`switch_button_zr`). The KH2-style `pad_layout` prompts therefore draw the button the player
presses. Confirmed by `port/tests/input_test.c`'s own rows (`south[switch] = "switch_button_b"` etc.,
all passing in the `khdays-input` run below).

## 2. The Switch side (new work in this task)

The Switch build compiles none of `devices.c`/`profile.c`/`settings_menu.cpp` — the shims in
`port/host/switch/` stand in for them. Wired up there:

- `port/host/switch/include/switch_sys.h` — `KhdaysSwitchSettings.button_icons` (the port's own
  settings struct).
- `port/host/switch/profile_switch.c` — parses `button_icons` in `settings.ini`, writes the line with
  its comment in the default file, logs it in the `settings:` boot line of `present.log`:

  ```ini
  button_icons = auto    # the buttons the prompts show: auto, generic, xbox, playstation or switch
  ```

  (`auto|generic|xbox|playstation|switch`; an unknown word is reported in `present.log` and the
  default kept, as the file's own header promises.)
- `port/host/switch/devices_switch.c` — the family rule of the PC's `devices.c`
  (`khdays_pad_family_for`: an explicit value wins; `auto` follows the pad SDL names),
  `khdays_devices_icon_family` (default path: `auto` on the console's pad → the Switch family),
  `khdays_pad_family_icons`/`khdays_pad_collection_icons`, the input names of `profile.c`, and the
  Kenney names of the PC's `settings_menu.cpp icon_name` (family tables). The prompt bindings are the
  physical buttons `window_switch.c` maps the DS's own to (its `KH2_BUTTONS`/`DS_BUTTONS`), so
  `ui/button_icons.c` draws the Switch pad's icons by default.
- `port/host/switch/host_stubs.c` — `khdays_pad_icon_png` serves the embedded PNGs from the generated
  `pad_icons.h` (the names live in `devices_switch.c` now).
- `port/host/switch/sdl3_shim.c` — `SDL_GetGamepadType` reports
  `SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO` for the console's own pad: that is what `auto` follows.

### The pictures, and their bytes (RULE: state the bytes)

The prompts' PNGs are Kenney's Input Prompts (`port/resources/input_prompts/Nintendo Switch/Double/`),
the same files the PC build embeds in its executable. The Switch build embeds them in the NRO by
`port/switch/CMakeLists.txt`'s `KHDAYS_PAD_ICONS` → generated `pad_icons.h`:

- the embedded set is now **82 icons / 78,617 bytes** (Xbox Series 30,937 + Nintendo Switch 33,060 +
  PlayStation Series 14,620; the sticks' twelve way icons included);
- **28 Switch-family icons added by this task: 27,834 bytes** — `switch_button_zl`, `switch_button_zr`,
  `switch_button_plus`, `switch_button_minus`, `switch_button_home`, `switch_dpad_none`,
  `switch_dpad_{up,down,left,right}`, `switch_dpad_{horizontal,vertical}`, `switch_stick_l`,
  `switch_stick_r`, `switch_stick_l_press`, `switch_stick_r_press`, and the sticks' twelve way icons
  (`switch_stick_{l,r}_{up,down,left,right,horizontal,vertical}` for the field's prompts);
- the seven already embedded (A/B/X/Y/L/R, `controller_switch_pro`) are kept.

No images added to the repo: the PNGs are the ones the working tree already carried, only referenced
from the Switch target.

## 3. Tests — exact commands and results

| command | result |
|---|---|
| `tools/tests/switch_icons_test.sh` (new) | **PASS** — plain build passes; the `-DSWITCH_ICONS_SABOTAGE` build (auto shows the generic pad; the DS's A bound to the bottom button) is **caught: FAIL**, exit 1 |
| `tools/tests/switch_icons_wiring_check.sh` (new) | **PASS** — the shims are listed in `port/switch/CMakeLists.txt` (RULE-4 proof), every `switch_` name the prompts can ask for is in `KHDAYS_PAD_ICONS`, the bindings name `window_switch.c`'s buttons |
| `tools/tests/khdays_input_test.sh` (new) | **PASS** — the PC's `khdays-input` (`port/tests/input_test.c`) built and run on this host: `all input checks passed`, the button icons' name expectations included |
| `tools/tests/ui_fixes_text_test.sh` | **PASS** (unchanged code path, run for the record) |
| `port/tests/hd_text_test.c` built+run | `HD text operations: FAIL (100 failures)` — **identical to the base**, the 100 pre-existing `palette_hashes` failures measured in `evidence/ICONS_BEFORE.md`; nothing new |
| `installer/tests/heart_points_test.py` (from `e1f2be8`) | **OK** — 13 tests |
| `installer/tests/mod_inputs_test.py` | **OK** — 3 tests, on the digests recomputed after the conflict resolution |
| `installer/tests/hd_inputs_test.py` | **OK** — 4 tests |

Host notes: the installer tests run with `build/tests/venv/bin/python` (python3.15 + pillow/numpy);
the system `python3` (3.9) errors on the test code's `zip(..., strict=True)` (3.10+) — a harness
limitation, not a failure. `tools/tests/khdays_input_test.sh` fetches ImGui and stb once into
`build/tests/deps` (the same pins the PC build uses) and generates `pad_icons.h`/`menu_font.h` the
way `port/CMakeLists.txt` does. The Switch build itself was not built (RULE) — the hardware step
below is what verifies the NRO.

## 4. Hardware test steps (on the Switch, when convenient)

1. Build the NRO from this worktree and copy it to `sdmc:/switch/khdays/`.
2. Start with no `settings.ini`: the generated file has the `button_icons = auto` line and comment.
3. In the campaign, open a screen that shows button prompts: the buttons draw the **Switch pad's**
   icons (B south, A east, + Start, − Select, R, ZL/ZR) — that is `auto` on the console.
4. Set `button_icons = switch`, relaunch: unchanged. `button_icons = xbox`: the same physical buttons
   draw Xbox icons. `button_icons = wii` (bad): `present.log`'s `settings:` line reports it and the
   default is kept.
5. The heart counter / camp (commit `63f449bd`): run the installer against an American ROM and
   check the heart counter's HD text and the Menu Overhaul's camp build and apply (the European ROM
   keeps working as before).

## 5. Risks and notes

- **`khdays_pad_icon_name`'s family tables are a mirror** of `settings_menu.cpp`'s (which the Switch
  build does not compile). If upstream adds an input to one table, the other must follow;
  `switch_icons_wiring_check.sh` and `khdays_input_test.sh`'s icon rows are the guard.
- **The Switch family has no HD-PACK collection icons** (the PC uses Kenney's for it too), so
  `khdays_pad_collection_icons` answers 0 for Nintendo — same as the PC, not a regression.
- The prompt bindings in `devices_switch.c` mirror `window_switch.c`'s maps by hand. If
  `window_switch.c`'s `KH2_BUTTONS`/`DS_BUTTONS` change, the wiring check fails until the two agree —
  that is its job.
- Not built here: the Switch target (RULE). `devices_switch.c`/`host_stubs.c`/`profile_switch.c` are
  host-verified only; the hardware step is the final word.
- The commits are local only (nothing pushed); `evidence/PLAN.md`, `evidence/RULES.md`,
  `evidence/QWEN-HELPER.md` are untracked working files left as found.
