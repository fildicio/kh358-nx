#pragma once

#include <filesystem>

#include "khdays/assets/model_import.h"

namespace khdays::assets {

// Import a .gltf or .glb file: its textures from files beside it (PNG, JPEG,
// TGA, BMP; image.h) or embedded (a buffer view or a data URI). Throws
// std::runtime_error on failure.
// `defer_kbc_images`: a file image with a .kbc beside it is not read (its width and height taken from the
// PNG's header, `DecodedTexture::deferred` set): the caller reads it only where it needs its texels
// (model_load.cpp's add_meshes, when the .kbc is not taken). The runtime's room_prefetch.
ImportedModel import_gltf(const std::filesystem::path& input_path, bool defer_kbc_images = false);

}  // namespace khdays::assets
