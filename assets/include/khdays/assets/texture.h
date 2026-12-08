#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace khdays::assets {

// An image decoded to RGBA8, rows top to bottom.
struct DecodedTexture final {
    std::string name;
    std::optional<std::string> palette_name;
    std::string format_name;
    int width = 0;
    int height = 0;
    bool color_zero_transparent = false;
    std::vector<std::uint8_t> rgba;
    std::string source; // the file it was read from ("" when embedded): its .kbc beside it (textures.h)
    bool deferred = false; // its PNG not read yet (room_prefetch): width/height from its header, rgba empty, read
                           // by model_load.cpp's add_meshes only when the .kbc beside it is not taken
};

}  // namespace khdays::assets
