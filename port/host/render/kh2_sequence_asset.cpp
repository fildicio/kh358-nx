#include "kh2_sequence_asset.h"

#include "khdays/assets/dds.h"
#include "khdays/assets/image.h"
#include "khdays/assets/kh2_bar.h"

#include <algorithm>
#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <tuple>
#include <cctype>
#include <fstream>
#include <stdexcept>

namespace khdays::render::kh2 {

SequenceAsset load_sequence_asset(const std::filesystem::path &archive, const std::string &entry,
                                  const std::filesystem::path &texture)
{
    return load_sequence_asset(archive, entry, entry, texture);
}

namespace {
using Key = std::tuple<std::string, std::string, std::string, std::string>;
std::mutex mutex;
std::map<Key, std::unique_ptr<SequenceAsset>> preloaded;
bool cache_enabled = false;
SequenceAssetStats stats;
Key key_of(const std::filesystem::path &archive, const std::string &image_entry, const std::string &sequence_entry,
           const std::filesystem::path &texture)
{
    return {archive.string(), image_entry, sequence_entry,
            texture.string()};
}
SequenceAsset read_sequence_asset(const std::filesystem::path &archive, const std::string &image_entry,
                                  const std::string &sequence_entry, const std::filesystem::path &texture);
} // namespace

SequenceAsset load_sequence_asset(const std::filesystem::path &archive, const std::string &image_entry,
                                  const std::string &sequence_entry, const std::filesystem::path &texture)
{
    const auto key = key_of(archive, image_entry, sequence_entry, texture);
    {
        std::lock_guard<std::mutex> lock(mutex);
        const auto found = cache_enabled ? preloaded.find(key) : preloaded.end();
        if (found != preloaded.end()) {
            SequenceAsset out = std::move(*found->second);
            preloaded.erase(found);
            ++stats.preloaded;
            return out;
        }
    }
    const auto from = std::chrono::steady_clock::now();
    struct Timer {
        std::chrono::steady_clock::time_point from;
        ~Timer()
        {
            std::lock_guard<std::mutex> lock(mutex);
            ++stats.sync;
            stats.sync_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
        }
    } timer{from};
    return read_sequence_asset(archive, image_entry, sequence_entry, texture);
}

void preload_sequence_asset(const std::filesystem::path &archive, const std::string &image_entry,
                            const std::string &sequence_entry, const std::filesystem::path &texture)
{
    const auto key = key_of(archive, image_entry, sequence_entry, texture);
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (preloaded.count(key))
            return;
    }
    try {
        auto asset = std::make_unique<SequenceAsset>(read_sequence_asset(archive, image_entry, sequence_entry, texture));
        std::lock_guard<std::mutex> lock(mutex);
        preloaded.emplace(key, std::move(asset));
    } catch (...) {
    }
}

void set_sequence_asset_cache(bool enabled)
{
    std::lock_guard<std::mutex> lock(mutex);
    cache_enabled = enabled;
}

SequenceAssetStats take_sequence_asset_stats()
{
    std::lock_guard<std::mutex> lock(mutex);
    const auto out = stats;
    stats = {};
    return out;
}

namespace {
SequenceAsset read_sequence_asset(const std::filesystem::path &archive, const std::string &image_entry,
                                  const std::string &sequence_entry, const std::filesystem::path &texture)
{
    std::ifstream file(archive, std::ios::binary | std::ios::ate);
    if (!file)
        throw std::runtime_error("KH2 sequence: cannot open archive " + archive.string());
    const auto length = file.tellg();
    if (length < 16 || length > 256 * 1024 * 1024)
        throw std::runtime_error("KH2 sequence: invalid archive size");
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(length));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char *>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
        throw std::runtime_error("KH2 sequence: could not read archive " + archive.string());
    std::optional<assets::kh2::BarEntry> image, sequence;
    for (const auto &e : assets::kh2::bar_entries(bytes.data(), bytes.size())) {
        if (e.type == 0x18 && e.name == image_entry) {
            if (image)
                throw std::runtime_error("KH2 sequence: ambiguous image entry " + image_entry);
            image = e;
        }
        if (e.type == 0x19 && e.name == sequence_entry) {
            if (sequence)
                throw std::runtime_error("KH2 sequence: ambiguous sequence entry " + sequence_entry);
            sequence = e;
        }
    }
    if (!image || !sequence)
        throw std::runtime_error("KH2 sequence: missing IMGD " + image_entry + " or SEQD " + sequence_entry);
    if (image->size < 64 || sequence->size < 0x30)
        throw std::runtime_error("KH2 sequence: truncated IMGD or SEQD entry");
    SequenceAsset out;
    out.logical_size = assets::kh2::read_sequence_image_size(bytes.data() + image->offset, image->size);
    out.sequence = assets::kh2::read_sequence(bytes.data() + sequence->offset, sequence->size);
    auto extension = texture.extension().string();
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c) { return char(std::tolower(c)); });
    out.texture = extension == ".dds" ? assets::read_dds(texture) : assets::read_image(texture);
    return out;
}
} // namespace

} // namespace khdays::render::kh2
