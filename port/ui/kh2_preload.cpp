/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
// hitch_text: the KH2 HUD art the portraits and the reticles load (their first use read the SD card on
// the game thread) is decoded ahead on one background thread; their load_sequence_asset calls then take
// it (kh2_sequence_asset.cpp's cache), and still read synchronously whatever was not ready.
extern "C" {
#include "../runtime/core/rom.h"
#include "../host/screens/ui_text.h"
int khdays_settings_game_language(void);
#include "button_icons.h"
#ifdef KHDAYS_SWITCH
#include "../runtime/core/thread_reap.h"
int khdays_mods_indexed(void); /* rom.cpp: the mods' folders all listed */
int khdays_switch_sys_pin_spare(int fallback, const char *who);
#endif
}
#include "hitch_text.h"
#include "kh2_hp_config.h"
#include "kh2_portrait.h"
#include "kh2_preload.h"
#include "../host/render/kh2_sequence_asset.h"
#include <array>
#include <cstdio>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

namespace {
namespace render = khdays::render::kh2;
namespace ui = khdays::ui::kh2;
struct Job {
    std::filesystem::path archive, texture;
    std::string image_entry, sequence_entry;
};
std::filesystem::path path(const std::string &s)
{
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t *>(s.data()), s.size()));
}
#ifdef KHDAYS_SWITCH
void *icons_main(void *)
{
    khdays_switch_sys_pin_spare(2, "the button icons");
    khdays_button_icons_ahead();
    return nullptr;
}

// The icons of the texts' buttons: their sheet was read by the frame of the first text box with one.
void icons_poll()
{
    static bool asked = false;
    if (asked || !khdays_mods_indexed())
        return;
    asked = true;
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 512 * 1024);
    khdays_thread_run(&attr, icons_main, nullptr); // not started: read when first needed, as before
    pthread_attr_destroy(&attr);
}
#endif
bool started = false;
unsigned attempts = 0;

void run(std::vector<Job> jobs, std::string portraits, std::string reticles)
{
    // config parsing is pure; it runs here so the game thread only pays for the two path lookups
    try {
        if (!portraits.empty()) {
            const auto configs = ui::load_portrait_config(path(portraits));
            const auto folder = path(portraits).parent_path();
            for (const auto &row : configs)
                for (const auto &c : row)
                    if (c.enabled)
                        jobs.push_back({folder / path(c.archive), folder / path(c.texture), c.image_entry,
                                        c.sequence_entry});
        }
    } catch (...) {
    }
    try {
        if (!reticles.empty()) {
            const auto configs = ui::load_reticle_configs(path(reticles));
            const auto folder = path(reticles).parent_path();
            for (const auto &c : configs)
                if (c.enabled && c.animation >= 0)
                    jobs.push_back({folder / path(c.archive), folder / path(c.texture), c.entry, c.entry});
        }
    } catch (...) {
    }
    for (const auto &j : jobs)
        render::preload_sequence_asset(j.archive, j.image_entry, j.sequence_entry, j.texture);
}
} // namespace

extern "C" void khdays_ui_kh2_preload_poll(unsigned frame)
{
    (void)frame;
    const bool on = khdays_hitch_text == 1;
    render::set_sequence_asset_cache(on);
    if (on) {
        const auto s = render::take_sequence_asset_stats();
        for (unsigned i = 0; i < s.preloaded; ++i)
            khdays_hitch_count(KHT_ART_PRELOADED);
        for (unsigned i = 0; i < s.sync; ++i)
            khdays_hitch_count(KHT_ART_SYNC);
        khdays_hitch_add_us(KHT_MS_ART, (uint64_t)(s.sync_ms * 1000.0));
    }
#ifdef KHDAYS_SWITCH
    if (on)
        icons_poll();
#endif
    if (!on || started || attempts > 600)
        return;
    if (attempts++ % 30)
        return;
    // the mod list is walked on a thread of its own; ask again until it knows the files
    char portraits[2048], reticles[2048], name[128];
    const bool have_portraits =
        khdays_mods_find("graphics/UI/btl/main.p2#1/chr/portraits.json", portraits, sizeof(portraits)) != 0;
    const char *language = khdays_language_code(khdays_settings_game_language());
    std::snprintf(name, sizeof(name), "layouts/gauge/%s/gauge.json", language && *language ? language : "en");
    bool have_reticles = khdays_mods_find(name, reticles, sizeof(reticles)) != 0;
    if (!have_reticles)
        have_reticles = khdays_mods_find("layouts/gauge/en/gauge.json", reticles, sizeof(reticles)) != 0;
    if (!have_portraits && !have_reticles)
        return;
    started = true;
    new std::thread(run, std::vector<Job>(), std::string(have_portraits ? portraits : ""),
                    std::string(have_reticles ? reticles : "")); /* never detached nor freed */
}
