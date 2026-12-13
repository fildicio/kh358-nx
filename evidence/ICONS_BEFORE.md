# ICONS "before" measurements (step 0, base 63847444)

- `port/tests/hd_text_test.c` (cc -std=c11 -O2 + hud_settings.c + SDL3): "HD text operations:
  FAIL (100 failures)" -- the 100 pre-existing palette_hashes failures PLAN says to ignore.
- `installer/tests/heart_points_test.py`: 12 tests, FAILED (errors=3) -- the heart counter bug
  e1f2be8 fixes.
- Embedded pad icons on the Switch (port/switch/CMakeLists.txt KHDAYS_PAD_ICONS): 23 Xbox +
  7 Switch (a b x y l r, controller_switch_pro). The Switch family needs more (zl zr plus minus,
  D-pad, sticks) after a52d7624.
- `button_icons` does not exist in the settings yet (no profile_switch.c parse, no settings.ini
  line).
- No shader/compose/gpu files will be touched (RULES).
