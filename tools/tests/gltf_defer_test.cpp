/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
// room_prefetch's proof: every .gltf/.glb under a mods folder imported eagerly and with import_gltf(path, true);
// each deferred texture, read later as model_load.cpp's add_meshes does, must equal the eager one byte for byte.
// Build: c++ -std=c++20 -I assets/include -I <cgltf/stb deps> tools/tests/gltf_defer_test.cpp assets/src/gltf.cpp
//        assets/src/image.cpp assets/src/dds.cpp; run with a staged mods folder (its .kbc files beside the PNGs).
#include "khdays/assets/gltf.h"
#include "khdays/assets/image.h"
#include <cstdio>
#include <filesystem>
namespace fs = std::filesystem;
using namespace khdays::assets;
int main(int argc, char **argv) {
    long files = 0, deferred = 0, bad = 0;
    for (auto &e : fs::recursive_directory_iterator(argv[1])) {
        auto ext = e.path().extension();
        if (ext != ".gltf" && ext != ".glb") continue;
        ImportedModel a, b;
        try { a = import_gltf(e.path()); b = import_gltf(e.path(), true); } catch (std::exception &x) { std::printf("skip %s: %s\n", e.path().c_str(), x.what()); continue; }
        ++files;
        if (a.textures.size() != b.textures.size()) { ++bad; std::printf("FAIL count %s\n", e.path().c_str()); continue; }
        for (std::size_t i = 0; i < a.textures.size(); ++i) {
            const auto &k = a.textures[i].first; const auto &ta = a.textures[i].second;
            if (b.textures[i].first != k) { ++bad; std::printf("FAIL key %s\n", k.c_str()); continue; }
            auto tb = b.textures[i].second;
            if (tb.deferred) {
                ++deferred;
                if (!tb.rgba.empty()) { ++bad; std::printf("FAIL deferred has texels %s\n", k.c_str()); }
                tb.rgba = read_image(tb.source).rgba;
            }
            if (ta.width != tb.width || ta.height != tb.height || ta.rgba != tb.rgba || ta.source != tb.source || ta.name != tb.name) {
                ++bad; std::printf("FAIL differs %s %s\n", e.path().c_str(), k.c_str());
            }
        }
        if (a.model.meshes.size() != b.model.meshes.size()) { ++bad; std::printf("FAIL meshes %s\n", e.path().c_str()); continue; }
        // the UVs are scaled by the texture's size at import: a deferred texture must still carry it
        // (8 Dec: a size of 0 made every UV 0, Twilight Town drawn in flat colours)
        for (std::size_t m = 0; m < a.model.meshes.size(); ++m) {
            const auto &va = a.model.meshes[m].vertices, &vb = b.model.meshes[m].vertices;
            bool same = va.size() == vb.size();
            for (std::size_t v = 0; same && v < va.size(); ++v)
                same = va[v].texcoord == vb[v].texcoord;
            if (!same) { ++bad; std::printf("FAIL texcoords %s mesh %zu\n", e.path().c_str(), m); break; }
        }
    }
    std::printf("%ld files, %ld textures deferred, %ld failures\n", files, deferred, bad);
    return bad != 0;
}
