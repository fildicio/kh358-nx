/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
// The menus' cues on the Switch (settings_sample.h's khdays_menu_cue): the PC's settings_sample.cpp plays them on
// SDL streams; here the same sounds (menu_cue_load.h) are resampled once to the device's 48 kHz stereo and handed
// to the sound thread's cue voices (menu_cue_mix.h). Runs on the window's thread.
extern "C" {
#include "../settings/settings_sample.h"
#include "../app/devices.h"
#include "../../runtime/mods/installed.h"
#include "menu_cue_mix.h"

void log_present(const char *format, ...);
}

#include "../settings/menu_cue_load.h"

#include <cstdint>
#include <exception>
#include <vector>

namespace {

using namespace khdays::menu_sounds;

struct Cue {
    bool tried = false;
    std::vector<std::int16_t> stereo; // at KHDAYS_CUE_RATE; never changed once made (the sound thread reads it)
    float share = 0.0f;               // of the effects' level
};
Cue cues[kCueCount];

void load(int which, Cue &cue)
{
    Pcm pcm;
    bool rendered = false;
    try {
        load_cue(which, pcm, &cue.share, &rendered);
    } catch (const std::exception &e) {
        log_present("menu cues: %s not loaded: %s", cue_name(which), e.what());
        return;
    }
    if (!pcm.ok) {
        log_present("menu cues: %s not loaded: no mods/*/menu_sounds/%s.wav and no SE_SYS_WAVE in the ROM's sound "
                    "archive",
                    cue_name(which), cue_name(which));
        return;
    }
    const int frames = static_cast<int>(pcm.samples.size()) / pcm.channels;
    cue.stereo.resize(static_cast<std::size_t>(khdays_cue_resampled_frames(frames, pcm.rate)) * 2);
    khdays_cue_resample(pcm.samples.data(), frames, pcm.channels, pcm.rate, cue.stereo.data());
    log_present("menu cues: %s loaded from %s: %d frames at %d Hz x%d, %zu at 48 kHz, share %.2f", cue_name(which),
                rendered ? "menu_sounds" : "SE_SYS_WAVE", frames, pcm.rate, pcm.channels, cue.stereo.size() / 2,
                (double)cue.share);
}

} // namespace

extern "C" void khdays_menu_cue(int which)
{
    if (which < 0 || which >= kCueCount) {
        return;
    }
    if (!khdays_mod_installed(KHDAYS_MOD_MENU_OVERHAUL)) {
        static bool said;
        if (!said) {
            said = true;
            log_present("menu cues: off, the Menu Overhaul is not installed");
        }
        return;
    }
    Cue &cue = cues[which];
    if (!cue.tried) {
        cue.tried = true;
        load(which, cue);
    }
    if (cue.stereo.empty()) {
        return;
    }
    const KhdaysSound &levels = khdays_devices_profile()->sound;
    const float gain = static_cast<float>(levels.volume) / 100.0f * static_cast<float>(levels.effects) / 100.0f;
    khdays_cue_play(cue.stereo.data(), static_cast<int>(cue.stereo.size() / 2), gain * cue.share);
}
