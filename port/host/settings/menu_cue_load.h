/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
// The game's own sounds as plain PCM, read straight from the sound archive (snd/sound_data.sdat) or a mod's
// menu_sounds/*.wav: the settings menu's volume samples and the menus' cues (settings_sample.cpp plays them on
// SDL streams, the Switch's menu_cue_switch.cpp mixes them into its sound thread). No SDL: both builds share it.
// Runs on the window's thread.
#ifndef KHDAYS_MENU_CUE_LOAD_H
#define KHDAYS_MENU_CUE_LOAD_H

#include "khdays/assets/audio.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace khdays::menu_sounds {

struct Pcm {
    bool ok = false;
    int channels = 0;
    int rate = 0;
    std::vector<std::int16_t> samples; // interleaved
};

// The sound archive opened once (its own ROM reader); false when the ROM has none.
bool open_archive();
std::vector<std::uint8_t> read_bytes(std::uint32_t offset, std::uint32_t size);
std::uint32_t le32(const std::uint8_t *p);
// The number of the sound of `kind` (KHDAYS_SOUND_*) named `name` ("strm/<name>" or "wave/<name>/0"), or -1.
int find(int kind, const char *name);
std::uint32_t record(int kind, int number);
bool file(std::uint32_t id, std::uint32_t *offset, std::uint32_t *size);
// The first `frames` of `audio` into `s`.
void keep(Pcm &s, const assets::DecodedAudio &audio, std::size_t frames);

// The menus' cues (KHDAYS_SETTINGS_CUE_*, settings_sample.h): the game's se_sys_click, kettei, open and cancel.
constexpr int kCueCount = 4;
const char *cue_name(int which);
// Cue `which` as the game sounds it: a mod's menu_sounds/<name>.wav (its own render, stereo), else its wave
// alone of SE_SYS_WAVE (also when the file is not PCM). `share` is the part of the effects' level it plays at
// (its sequence's volume; the mono wave alone also takes the middle pan's half). Throws on a malformed archive.
void load_cue(int which, Pcm &s, float *share, bool *rendered);

} // namespace khdays::menu_sounds

#endif
