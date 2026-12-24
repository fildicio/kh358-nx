/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
// room_cache's .kmc files made on the PC, so even a room's first visit on the Switch reads one file
// (import_cache.h): for every .gltf under the folders given, the import the Switch makes (import_gltf, the PNGs
// beside a .kbc deferred: room_prefetch), its pictures' .kbc bytes (hd_bc) and the texels add_meshes would
// decode (prepare), written beside it as "<file>.kmc" -- always made again, so pictures staged again are in it.
// The same code as the Switch's (import_cache.cpp, gltf.cpp): its paths inside the model's folder are kept
// relative, and a copied model file is recognised by its bytes' checksum, so the .kmc reads back on the card.
// Run it on the staged package (scripts/stage-switch-mods.py --room-cache does), never on data/mods.
//
// Build (macOS/Linux):
//   DEPS=/Users/filippo/Desktop/khdays-port/build-switch/_deps   # cgltf.h, stb_image.h
//   c++ -std=c++20 -O2 -I assets/include -I port/runtime/mods -I $DEPS/cgltf-src -I $DEPS/stb-src \
//       tools/room_cache_build.cpp port/runtime/mods/import_cache.cpp \
//       assets/src/gltf.cpp assets/src/image.cpp assets/src/dds.cpp -o build/room_cache_build
//   build/room_cache_build [--no-prefetch] [--no-bc] "build-switch/package/sdmc/switch/khdays/mods/Twilight Town"
// --no-prefetch / --no-bc: for settings.ini room_prefetch = off / hd_bc = off (a .kmc made with other settings
// is refused on the Switch, which then makes its own).
#include "import_cache.h"
#include "khdays/assets/gltf.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;
namespace cache = khdays::import_cache;

int main(int argc, char **argv)
{
    bool defer = true, bc = true;
    std::vector<fs::path> roots;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--no-prefetch") == 0)
            defer = false;
        else if (std::strcmp(argv[i], "--no-bc") == 0)
            bc = false;
        else
            roots.emplace_back(argv[i]);
    }
    if (roots.empty()) {
        std::fprintf(stderr, "usage: room_cache_build [--no-prefetch] [--no-bc] <mods folder>...\n");
        return 2;
    }
    const std::uint32_t options = (defer ? cache::kDeferred : 0U) | (bc ? cache::kBlocks : 0U);
    std::vector<fs::path> models;
    for (const fs::path &root : roots)
        for (auto &e : fs::recursive_directory_iterator(root))
            if (e.is_regular_file() && e.path().extension() == ".gltf")
                models.push_back(e.path());
    std::sort(models.begin(), models.end());
    int made = 0, failed = 0;
    double megabytes = 0.0;
    const auto began = std::chrono::steady_clock::now();
    for (const fs::path &path : models) {
        const std::string file = path.generic_string();
        std::string why;
        try {
            khdays::assets::ImportedModel model = khdays::assets::import_gltf(path, defer);
            const cache::Blocks blocks = bc ? cache::read_blocks(model) : cache::Blocks{};
            const int texels = cache::prepare(model, blocks, file);
            const std::string kmc = cache::cache_path(file);
            if (!cache::write(kmc, file, options, model, blocks, &why)) {
                ++failed;
                std::printf("FAIL %s: %s\n", file.c_str(), why.c_str());
                continue;
            }
            ++made;
            const double mb = static_cast<double>(fs::file_size(kmc)) / 1048576.0;
            megabytes += mb;
            std::printf("%-28s %5.1f MB: %zu meshes, %zu pictures' .kbc, %d pictures' texels\n",
                        path.filename().string().c_str(), mb, model.model.meshes.size(), blocks.size(), texels);
        } catch (const std::exception &e) {
            ++failed;
            std::printf("FAIL %s: %s\n", file.c_str(), e.what());
        }
    }
    std::printf("%d .kmc made (%.1f MB) in %.1f s, %d failed\n", made, megabytes,
                std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count(), failed);
    return failed != 0;
}
