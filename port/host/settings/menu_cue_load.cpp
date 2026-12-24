/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
// The game's sounds as plain PCM (menu_cue_load.h): the sound archive read through a ROM reader of its own --
// the sound driver belongs to the game -- and the menus' cues.
#include "menu_cue_load.h"

extern "C" {
#include "../../runtime/core/rom.h"
#include "../../sound/archive.h"
}

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <exception>

namespace khdays::menu_sounds {

namespace {

constexpr const char *kArchivePath = "/snd/sound_data.sdat";

KhdaysRomReader *reader;
u32 archive_offset, archive_size;
KhdaysSoundArchive *archive;

u32 read_archive(void *, u32 offset, void *destination, u32 size)
{
    if (offset >= archive_size) {
        return 0;
    }
    size = std::min(size, archive_size - offset);
    khdays_rom_reader_read(reader, archive_offset + offset, static_cast<u8 *>(destination), size);
    return size;
}

// With the Menu Overhaul, the menus' own sounds: COMMON_SYS's sequences 0-3, one note of SE_SYS_BNK's
// instruments 0-3, as --dump-sounds renders them (whole, at full volume: the sequence's volume goes on top).
struct Cue {
    const char *name; // its sequence
    int wave;         // its wave in SE_SYS_WAVE
    int volume;       // its sequence's volume, 0-127
};
constexpr Cue kCues[kCueCount] = {{"se_sys_click", 39, 65},
                                  {"se_sys_kettei", 40, 120},
                                  {"se_sys_open", 42, 100},
                                  {"se_sys_cancel", 38, 70}}; // KHDAYS_SETTINGS_CUE_*

// Cue `which` as the game sounds it, from a mod's menu_sounds; false if it has none.
bool load_rendered(Pcm &s, int which)
{
    char relative[96], path[1024];
    std::snprintf(relative, sizeof(relative), "menu_sounds/%s.wav", kCues[which].name);
    if (!khdays_mods_find(relative, path, (int)sizeof(path))) {
        return false;
    }
    try {
        const assets::DecodedAudio audio = assets::load_wav(path);
        keep(s, audio, audio.samples.size());
    } catch (const std::exception &e) {
        std::fprintf(stderr, "menu sounds: %s: %s\n", path, e.what()); // the wave alone instead
        s = Pcm{};
    }
    return s.ok;
}

// Wave `wave` of the wave archive `name`.
void load_wave(Pcm &s, const char *name, int wave)
{
    const int n = find(KHDAYS_SOUND_WAVE, name);
    const u32 at = n >= 0 ? record(KHDAYS_SOUND_WAVE, n) : 0;
    u32 offset = 0, size = 0;
    if (at == 0) {
        return;
    }
    const std::vector<std::uint8_t> info = read_bytes(at, 4); // NNSSndArcWaveArcInfo: the file
    if (!file(le32(info.data()) & 0xffffff, &offset, &size) || size < 0x3c) {
        return;
    }
    const std::vector<std::uint8_t> swar = read_bytes(offset, size);
    const u32 count = le32(&swar[0x38]);
    const u32 w = static_cast<u32>(wave);
    if (w >= count || 0x3c + 4 * (w + 1) > swar.size()) {
        return;
    }
    const u32 start = le32(&swar[0x3c + 4 * w]);
    const u32 end = w + 1 < count && 0x3c + 4 * (w + 2) <= swar.size() ? le32(&swar[0x3c + 4 * (w + 1)]) : size;
    if (start >= end || end > swar.size()) {
        return;
    }
    const assets::DecodedAudio audio = assets::decode_swav(&swar[start], end - start);
    keep(s, audio, audio.samples.size());
}

} // namespace

bool open_archive()
{
    static bool tried;
    if (!tried) {
        tried = true;
        reader = khdays_rom_reader_new();
        if (reader != nullptr && khdays_rom_find(kArchivePath, &archive_offset, &archive_size)) {
            archive = khdays_sound_archive_open(read_archive, nullptr);
        }
    }
    return archive != nullptr;
}

std::vector<std::uint8_t> read_bytes(std::uint32_t offset, std::uint32_t size)
{
    std::vector<std::uint8_t> bytes(size);
    if (size != 0) {
        khdays_sound_archive_read(archive, offset, bytes.data(), size);
    }
    return bytes;
}

std::uint32_t le32(const std::uint8_t *p)
{
    return static_cast<u32>(p[0]) | static_cast<u32>(p[1]) << 8 | static_cast<u32>(p[2]) << 16 |
           static_cast<u32>(p[3]) << 24;
}

int find(int kind, const char *name)
{
    char want[160], id[160];
    std::snprintf(want, sizeof(want), kind == KHDAYS_SOUND_STREAM ? "strm/%s" : "wave/%s/0", name);
    const int count = khdays_sound_archive_count(archive, kind);
    for (int n = 0; n < count; ++n) {
        if (khdays_sound_archive_identifier(archive, kind, n, 0, id, (int)sizeof(id)) && std::strcmp(id, want) == 0) {
            return n;
        }
    }
    return -1;
}

std::uint32_t record(int kind, int number)
{
    return khdays_sound_archive_record(archive, kind, number);
}

bool file(std::uint32_t id, std::uint32_t *offset, std::uint32_t *size)
{
    return khdays_sound_archive_file(archive, id, offset, size) != 0;
}

void keep(Pcm &s, const assets::DecodedAudio &audio, std::size_t frames)
{
    frames = std::min(frames, audio.samples.size() / std::max<std::size_t>(1, audio.channels));
    s.channels = audio.channels;
    s.rate = static_cast<int>(audio.sample_rate);
    s.samples.assign(audio.samples.begin(), audio.samples.begin() + static_cast<long long>(frames * audio.channels));
    s.ok = !s.samples.empty() && s.rate > 0 && s.channels > 0;
}

const char *cue_name(int which)
{
    return which >= 0 && which < kCueCount ? kCues[which].name : "";
}

void load_cue(int which, Pcm &s, float *share, bool *rendered)
{
    *rendered = load_rendered(s, which);
    if (!*rendered && open_archive()) {
        load_wave(s, "SE_SYS_WAVE", kCues[which].wave);
    }
    // the sequence's volume as NNS gives it (SND_CalcDecibel: 200 log10(v / 127) tenths of a dB, its share
    // straight); the wave alone, mono, takes the middle pan's half too
    *share = static_cast<float>(kCues[which].volume) / 127.0f * (*rendered ? 1.0f : 0.5f);
}

} // namespace khdays::menu_sounds
