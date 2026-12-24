/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
// kh2-plain-room <map file> <pictures folder> <settings> <out.gltf>: a KINGDOM HEARTS II map of the player's own copy
// made into a room's model, its shapes and pictures alone (khdays/assets/kh2_plain.h), its pictures beside it as PNG.
// `<pictures folder>` holds the map's remastered pictures (-N.dds). Nothing is written when an effect is left in it.
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#include "khdays/assets/kh2_plain.h"
#include "khdays/assets/kh2_room.h"
#include "stb_image_write.h"

namespace {

namespace fs = std::filesystem;
namespace kh2 = khdays::assets::kh2;

std::vector<char> read_all(const char* path) {
    std::ifstream in(path, std::ios::binary);
    std::vector<char> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (data.empty())
        throw std::runtime_error(std::string(path) + ": cannot be read, or empty");
    return data;
}

int run(char** args) {
    const std::vector<char> map = read_all(args[1]);
    const std::vector<char> settings = read_all(args[3]);
    const fs::path pictures = args[2];
    const fs::path out = args[4];
    if (!fs::is_directory(pictures))
        throw std::runtime_error(std::string(args[2]) + ": no such folder");
    kh2::PlainRoom plain;
    try {
        plain = kh2::read_plain_room(std::string(settings.begin(), settings.end()));
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string(args[3]) + ": " + e.what());
    }
    std::map<std::string, khdays::assets::DecodedTexture> made;  // written once the room is known to be good
    const auto room = kh2::room_model(
        reinterpret_cast<const std::uint8_t*>(map.data()), map.size(), pictures, out.stem().string(),
        [&](const std::string& name, const khdays::assets::DecodedTexture& picture) { made[name] = picture; }, &plain);
    const auto effects = kh2::effects_in(room.scene);
    for (const auto& e : effects)
        std::fprintf(stderr, "left in: %s\n", e.c_str());
    if (!effects.empty())
        throw std::runtime_error("effects left in the room; nothing written");
    std::size_t triangles = 0;
    for (const auto& mesh : room.scene.meshes) {
        for (const auto& p : mesh.primitives)
            triangles += p.indices.size() / 3;
    }
    if (triangles == 0)
        throw std::runtime_error("no triangles; nothing written");
    if (out.has_parent_path())
        fs::create_directories(out.parent_path());
    for (const auto& [name, picture] : made) {
        const fs::path file = out.parent_path() / name;
        if (stbi_write_png(file.string().c_str(), picture.width, picture.height, 4, picture.rgba.data(),
                           picture.width * 4) == 0)
            throw std::runtime_error(file.string() + ": cannot be written");
    }
    std::ofstream gltf(out, std::ios::binary);
    gltf << khdays::assets::scene_to_gltf(room.scene);
    gltf.close();
    if (!gltf)
        throw std::runtime_error(out.string() + ": cannot be written");
    for (const auto& line : room.report)
        std::printf("note: %s\n", line.c_str());
    std::printf("%s: %zu triangles, %zu pictures, no effects\n", out.string().c_str(), triangles, made.size());
    return 0;
}

}  // namespace

int main(int count, char** args) {
    if (count != 5) {
        std::fprintf(stderr, "kh2-plain-room <map file> <pictures folder> <settings> <out.gltf>\n");
        return 2;
    }
    try {
        return run(args);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "kh2-plain-room: %s\n", e.what());
        return 1;
    }
}
