/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
// room_cache (settings.ini, default off): a mod model file's import (import_gltf's ImportedModel) kept in a
// binary file beside it, "<file>.kmc", with the .kbc blocks beside its pictures, so a room is read back in one
// go instead of its glTF parsed, its base64 decoded and its hundreds of pictures opened one by one.
//
// Everything the room's build reads from the card is in it, so a hit costs one stat and one read: the .kbc bytes,
// and the texels of the PNGs add_meshes would decode (prepare: an opaque or cut-out material whose .kbc it
// cannot take, an unknown material's, a face's). Paths inside the model's folder are kept relative to it, so a
// .kmc made on a PC (tools/room_cache_build.cpp) reads back on the Switch.
//
// What is cached is the import alone (plain vectors: vertices, indices, joints, nodes, materials' textures by
// key with their size, source and `deferred`), not the built model: the textures are still registered, the
// secondary motion cooked and the meshes fitted by model_load.cpp's own path, from the same ImportedModel.
//
// The cache is taken only when its header matches: the format's version, the options it was made with (the
// PNGs deferred or not, the .kbc carried or not), the model file's name and size, and its modification time --
// or, where that differs (a copied file), its bytes' checksum, the time then written into the header; then its
// body's length and checksum, and every read checked against the body's end. Anything else (stale, truncated,
// corrupt, another version) is refused with the reason, and the caller imports the file as before.
// A picture or .kbc re-staged beside an unchanged model file is not noticed: delete the .kmc files then.
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "khdays/assets/model_import.h"

namespace khdays::import_cache {

// The .kbc files' bytes beside the model's pictures, by the picture's path (DecodedTexture::source).
using Blocks = std::map<std::string, std::vector<std::uint8_t>>;

enum Options : std::uint32_t {
    kDeferred = 1U, // import_gltf's defer_kbc_images
    kBlocks = 2U,   // the .kbc blocks carried
};

// "<file>.kmc"
std::string cache_path(const std::string &file);

// The .kbc beside each picture of `model` that has a file (its extension swapped, as textures.c looks for it).
Blocks read_blocks(const khdays::assets::ImportedModel &model);

// Decodes, on several threads, the deferred pictures whose texels add_meshes will need (see above), as it would
// (read_image of the picture's file); returns how many. Before `write`, so the .kmc carries them.
int prepare(khdays::assets::ImportedModel &model, const Blocks &blocks, const std::string &file);

// Writes `model` (and `blocks`) to `cache` for the model file `file`, through "<cache>.tmp" renamed over it.
// False, with the reason, when it cannot (a model with a skinning program, which glTF never has; a full card).
bool write(const std::string &cache, const std::string &file, std::uint32_t options,
           const khdays::assets::ImportedModel &model, const Blocks &blocks, std::string *why = nullptr);

// Reads `cache` back when it is the one for `file` as it is now and `options`: true and `model`, `blocks`
// filled (`why` set when the header's time was renewed); else false, with the reason, and both left empty.
bool read(const std::string &cache, const std::string &file, std::uint32_t options,
          khdays::assets::ImportedModel &model, Blocks &blocks, std::string *why = nullptr);

} // namespace khdays::import_cache
