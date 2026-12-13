#pragma once

#include "khdays/assets/kh2_sequence.h"
#include "khdays/assets/texture.h"

#include <array>
#include <filesystem>
#include <string>

namespace khdays::render::kh2 {

struct SequenceAsset final {
    assets::kh2::SequenceData sequence;
    assets::DecodedTexture texture;
    std::array<int, 2> logical_size{};
};

// File resolution stays outside the parser/evaluator. The installer can later
// supply these same paths without changing sequence playback or rendering.
SequenceAsset load_sequence_asset(const std::filesystem::path &archive, const std::string &entry,
                                  const std::filesystem::path &texture);
SequenceAsset load_sequence_asset(const std::filesystem::path &archive, const std::string &image_entry,
                                  const std::string &sequence_entry, const std::filesystem::path &texture);

// hitch_text: decode an asset ahead (any thread) and keep it until a load_sequence_asset call with the
// same four arguments takes it (then it is gone from here: the caller owns it). Errors are swallowed;
// the synchronous load then fails the same way it always did.
void preload_sequence_asset(const std::filesystem::path &archive, const std::string &image_entry,
                            const std::string &sequence_entry, const std::filesystem::path &texture);
// Off: the preloaded assets stay unused and every load reads as before.
void set_sequence_asset_cache(bool enabled);
struct SequenceAssetStats final {
    unsigned preloaded = 0, sync = 0; // loads served from the preload / read from disk, since the last take
    double sync_ms = 0;               // time of the synchronous ones
};
SequenceAssetStats take_sequence_asset_stats();

} // namespace khdays::render::kh2
