// The settings menu's sample sounds (settings_sample.h): the game's own (Title_BGM_PCM8, Roxas's
// rox_warai_S01, a wave of SE_SYS_WAVE), decoded straight from the archive -- the sound driver belongs
// to the paused game -- and played at the volumes the mixer would give them (docs/PLATFORM.md).
#include "settings_sample.h"
#include "settings_ui.h"
#include "menu_cue_load.h"

#include "khdays/assets/audio.h"

extern "C" {
#include "../app/devices.h"
#include "../../runtime/core/rom.h"
#include "../../runtime/mods/installed.h"
#include "../../sound/archive.h"
}

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <exception>
#include <vector>

namespace {

using namespace khdays::menu_sounds;

constexpr float kSampleSeconds = 2.5f;   // how much of a stream is played
constexpr float kShortestEffect = 0.15f; // effects shorter than this are too short to hear

enum Kind { MUSIC, EFFECTS, VOICES, KINDS };

struct Sample {
    bool tried = false;
    Pcm pcm;
    float volume = 1.0f; // the volume the archive gives it
};

Sample samples[KINDS];
SDL_AudioStream *stream;

SDL_AudioSpec spec_of(const Pcm &pcm)
{
    SDL_AudioSpec spec{};
    spec.format = SDL_AUDIO_S16;
    spec.channels = pcm.channels;
    spec.freq = pcm.rate;
    return spec;
}

// Reads and decodes the first seconds of a stream, from the start of its file.
void load_stream(Sample &s, const char *name)
{
    const int n = find(KHDAYS_SOUND_STREAM, name);
    const u32 at = n >= 0 ? record(KHDAYS_SOUND_STREAM, n) : 0;
    u32 offset = 0, size = 0;
    if (at == 0) {
        return;
    }
    // NNSSndArcStrmInfo: the file (its low 24 bits), the volume, ...
    const std::vector<std::uint8_t> info = read_bytes(at, 8);
    if (!file(le32(info.data()) & 0xffffff, &offset, &size) || size < 0x68) {
        return;
    }
    const std::vector<std::uint8_t> head = read_bytes(offset, 0x68);
    const u32 channels = std::max<u32>(1, head[0x1a] | head[0x1b] << 8);
    const u32 rate = head[0x1c] | head[0x1d] << 8;
    const u32 data = le32(&head[0x28]), block = le32(&head[0x30]), block_samples = le32(&head[0x34]);
    if (rate == 0 || block_samples == 0) {
        return;
    }
    const u32 blocks = static_cast<u32>(kSampleSeconds * (float)rate / (float)block_samples) + 1;
    const u32 want = std::min(size, data + blocks * channels * block);
    const std::vector<std::uint8_t> bytes = read_bytes(offset, want);
    keep(s.pcm, khdays::assets::decode_strm(bytes.data(), bytes.size()),
         static_cast<std::size_t>(kSampleSeconds * (float)rate));
    s.volume = static_cast<float>(info[4]) / 127.0f;
}

// The first wave of a wave archive that plays once and is long enough to hear.
void load_effect(Sample &s, const char *name)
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
    for (u32 w = 0; w < count && 0x3c + 4 * (w + 1) <= swar.size(); ++w) {
        const u32 start = le32(&swar[0x3c + 4 * w]);
        const u32 end = w + 1 < count && 0x3c + 4 * (w + 2) <= swar.size() ? le32(&swar[0x3c + 4 * (w + 1)]) : size;
        if (start >= end || end > swar.size()) {
            continue;
        }
        const khdays::assets::DecodedAudio audio = khdays::assets::decode_swav(&swar[start], end - start);
        const float seconds = audio.sample_rate != 0
                                  ? (float)audio.samples.size() / (float)audio.channels / (float)audio.sample_rate
                                  : 0.0f;
        if (!audio.loops && seconds >= kShortestEffect) {
            keep(s.pcm, audio, audio.samples.size());
            return;
        }
    }
}

Sample *sample_of(int kind)
{
    Sample &s = samples[kind];
    if (!s.tried) {
        s.tried = true;
        try {
            if (open_archive()) {
                switch (kind) {
                case MUSIC: load_stream(s, "Title_BGM_PCM8"); break;
                case VOICES: load_stream(s, "rox_warai_S01"); break;
                default: load_effect(s, "SE_SYS_WAVE"); break;
                }
            }
        } catch (const std::exception &e) {
            std::fprintf(stderr, "settings: no sample for a volume: %s\n", e.what());
            s.pcm.ok = false;
        }
        static const char *const names[KINDS] = {"music", "effects", "voices"};
        if (s.pcm.ok) {
            std::fprintf(stderr, "settings: the %s volume's sample: %.2f s at %d Hz, %d channel(s)\n", names[kind],
                         (double)s.pcm.samples.size() / s.pcm.channels / s.pcm.rate, s.pcm.rate, s.pcm.channels);
        } else {
            std::fprintf(stderr, "settings: the sound archive gave no sample for the %s volume\n", names[kind]);
        }
    }
    return s.pcm.ok ? &s : nullptr;
}

void play(int kind, float gain)
{
    const Sample *s = sample_of(kind);
    if (s == nullptr) {
        return;
    }
    const SDL_AudioSpec spec = spec_of(s->pcm);
    if (stream == nullptr) {
        stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
        if (stream == nullptr) {
            std::fprintf(stderr, "settings: no stream for the volumes' samples: %s\n", SDL_GetError());
            return;
        }
    }
    SDL_ClearAudioStream(stream);
    SDL_SetAudioStreamFormat(stream, &spec, nullptr);
    SDL_SetAudioStreamGain(stream, gain * s->volume);
    SDL_PutAudioStreamData(stream, s->pcm.samples.data(),
                           static_cast<int>(s->pcm.samples.size() * sizeof(std::int16_t)));
    SDL_ResumeAudioStreamDevice(stream);
}

// With the Menu Overhaul, the menus' own sounds (menu_cue_load.h's cues). The game plays each on a sequence
// player of its own (PLAYER_SE has 14): a sound goes on as the next starts. A few streams in turn do the same.
struct CueSample {
    bool tried = false;
    Pcm pcm;
    float share = 0.0f; // of the effects' level
};
CueSample cue_samples[kCueCount];
constexpr int kCueStreams = 4;
SDL_AudioStream *cue_streams[kCueStreams];
int cue_next;

void play_cue(int which, const KhdaysSound *levels)
{
    if (which < 0 || which >= kCueCount || levels == nullptr || !khdays_mod_installed(KHDAYS_MOD_MENU_OVERHAUL)) {
        return;
    }
    CueSample &s = cue_samples[which];
    if (!s.tried) {
        s.tried = true;
        try {
            bool rendered = false;
            load_cue(which, s.pcm, &s.share, &rendered);
        } catch (const std::exception &e) {
            std::fprintf(stderr, "settings: no menu sound %d: %s\n", which, e.what());
            s.pcm.ok = false;
        }
    }
    if (!s.pcm.ok) {
        return;
    }
    const SDL_AudioSpec spec = spec_of(s.pcm);
    SDL_AudioStream *&stream_now = cue_streams[cue_next];
    cue_next = (cue_next + 1) % kCueStreams;
    if (stream_now == nullptr) {
        stream_now = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
        if (stream_now == nullptr) {
            std::fprintf(stderr, "settings: no stream for the menu's sounds: %s\n", SDL_GetError());
            return;
        }
    }
    const float gain = static_cast<float>(levels->volume) / 100.0f * static_cast<float>(levels->effects) / 100.0f;
    SDL_ClearAudioStream(stream_now);
    SDL_SetAudioStreamFormat(stream_now, &spec, nullptr);
    SDL_SetAudioStreamGain(stream_now, gain * s.share);
    SDL_PutAudioStreamData(stream_now, s.pcm.samples.data(),
                           static_cast<int>(s.pcm.samples.size() * sizeof(std::int16_t)));
    SDL_ResumeAudioStreamDevice(stream_now);
}

// The menu asks for its sounds through this (settings_ui.h); the tests' builds of the menu have none.
struct RegisterCue {
    RegisterCue()
    {
        khdays_settings_set_cue(play_cue);
    }
} register_cue;

} // namespace

extern "C" void khdays_settings_sample(const KhdaysSound *before, const KhdaysSound *now)
{
    const float master = static_cast<float>(now->volume) / 100.0f;
    if (now->music != before->music) {
        play(MUSIC, master * static_cast<float>(now->music) / 100.0f);
    } else if (now->voices != before->voices) {
        play(VOICES, master * static_cast<float>(now->voices) / 100.0f);
    } else if (now->effects != before->effects || now->volume != before->volume) {
        play(EFFECTS, master * static_cast<float>(now->effects) / 100.0f);
    }
    // the movies volume: there is no movie sound to play here (khdays_settings_sample_has_movies)
}

extern "C" void khdays_settings_sample_stop(void)
{
    if (stream != nullptr) {
        SDL_ClearAudioStream(stream);
        SDL_PauseAudioStreamDevice(stream);
    }
}

extern "C" int khdays_settings_sample_has_movies(void)
{
    return 0; // playing an HD video's sound as the sample is not built
}

extern "C" void khdays_menu_cue(int which)
{
    play_cue(which, &khdays_devices_profile()->sound);
}
