/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
// room_cache's proof (import_cache.h): for every .gltf under a mods folder, the import made as the Switch makes it
// (import_gltf, the PNGs beside a .kbc deferred -- room_prefetch -- and, a second time, every PNG decoded), written
// to a .kmc with its pictures' .kbc bytes, read back, and compared field by field, byte for byte, with the import
// itself: every mesh's vertices (texcoords included) and indices, its material fields, the palette, the nodes,
// joints, animations, every texture (key, size -- a deferred one's too: the UVs were scaled by it --, texels,
// source, deferred) and the .kbc bytes against the files on disk. Then the sabotage the test must catch: a stale
// cache (the model file's time changed), a truncated one, a flipped byte, other options, and a corrupted field
// (texcoords scaled) that only the comparison sees. The .kmc files are written under the scratch folder given,
// never beside the mods.
//
// Build (macOS/Linux):
//   DEPS=/Users/filippo/Desktop/khdays-port/build-switch/_deps   # cgltf.h, stb_image.h
//   c++ -std=c++20 -O2 -I assets/include -I port/runtime/mods -I $DEPS/cgltf-src -I $DEPS/stb-src \
//       tools/tests/room_cache_test.cpp port/runtime/mods/import_cache.cpp \
//       assets/src/gltf.cpp assets/src/image.cpp assets/src/dds.cpp -o build/room_cache_test
//   build/room_cache_test "<staged mods>/Twilight Town" build/room_cache_scratch
// Exit 0: every file's cache is its import, and every sabotage was caught.
#include "import_cache.h"
#include "khdays/assets/gltf.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>

namespace fs = std::filesystem;
using namespace khdays::assets;
namespace cache = khdays::import_cache;

namespace {

// Field-by-field differences, independent of the cache's own (de)serialisation; each first one per label printed.
struct Compare {
    long differences = 0;
    std::string where;
    bool quiet = false;
    void diff(const std::string &what)
    {
        if (differences++ < 8 && !quiet)
            std::printf("    differs: %s %s\n", where.c_str(), what.c_str());
    }
    template <class T> void bytes(const std::vector<T> &a, const std::vector<T> &b, const char *what)
    {
        if (a.size() != b.size() || (!a.empty() && std::memcmp(a.data(), b.data(), a.size() * sizeof(T)) != 0))
            diff(what);
    }
    template <class T> void same(const T &a, const T &b, const char *what)
    {
        if (std::memcmp(&a, &b, sizeof(T)) != 0)
            diff(what);
    }
    void same(const std::string &a, const std::string &b, const char *what)
    {
        if (a != b)
            diff(what);
    }
    void same(bool a, bool b, const char *what)
    {
        if (a != b)
            diff(what);
    }
};

void compare(Compare &c, const ImportedModel &a, const ImportedModel &b)
{
    const NeutralModel &x = a.model, &y = b.model;
    c.same(x.name, y.name, "model name");
    c.bytes(x.palette, y.palette, "palette");
    c.bytes(x.object_matrices, y.object_matrices, "object matrices");
    c.bytes(x.object_parents, y.object_parents, "object parents");
    c.same(x.object_names == y.object_names, true, "object names");
    c.same(x.palette_bones == y.palette_bones, true, "palette bones");
    c.same(x.header_vertex_count, y.header_vertex_count, "header vertex count");
    c.same(y.skinning == nullptr, true, "skinning");
    if (x.meshes.size() != y.meshes.size()) {
        c.diff("mesh count");
        return;
    }
    for (std::size_t m = 0; m < x.meshes.size(); ++m) {
        const NeutralMesh &p = x.meshes[m], &q = y.meshes[m];
        c.same(p.list_offset, q.list_offset, "list_offset");
        c.same(p.name, q.name, "mesh name");
        c.same(p.texture_name, q.texture_name, "texture_name");
        c.same(p.material_name, q.material_name, "material_name");
        c.same(p.material_alpha, q.material_alpha, "material_alpha");
        c.same(p.double_sided, q.double_sided, "double_sided");
        c.same(p.alpha_mode, q.alpha_mode, "alpha_mode");
        c.same(p.alpha_cutoff, q.alpha_cutoff, "alpha_cutoff");
        c.same(p.repeat, q.repeat, "repeat");
        c.same(p.mirror, q.mirror, "mirror");
        c.same(p.scroll, q.scroll, "scroll");
        c.same(p.texture_frames == q.texture_frames, true, "texture_frames");
        c.same(p.texture_frames_loop, q.texture_frames_loop, "texture_frames_loop");
        c.same(p.texture_frames_loop_from, q.texture_frames_loop_from, "texture_frames_loop_from");
        c.same(p.sky, q.sky, "sky");
        c.same(p.kh2_part, q.kh2_part, "kh2_part");
        c.bytes(p.vertices, q.vertices, "vertices (positions, texcoords, colours, normals, joints, weights)");
        c.bytes(p.indices, q.indices, "indices");
    }
    if (a.textures.size() != b.textures.size()) {
        c.diff("texture count");
    } else {
        for (std::size_t t = 0; t < a.textures.size(); ++t) {
            const DecodedTexture &p = a.textures[t].second, &q = b.textures[t].second;
            c.same(a.textures[t].first, b.textures[t].first, "texture key");
            c.same(p.name, q.name, "texture name");
            c.same(p.palette_name == q.palette_name, true, "palette_name");
            c.same(p.format_name, q.format_name, "format_name");
            c.same(p.width, q.width, "texture width");
            c.same(p.height, q.height, "texture height");
            c.same(p.color_zero_transparent, q.color_zero_transparent, "color_zero_transparent");
            c.bytes(p.rgba, q.rgba, "texels");
            c.same(p.source, q.source, "texture source");
            c.same(p.deferred, q.deferred, "deferred");
        }
    }
    if (a.joints.size() != b.joints.size()) {
        c.diff("joint count");
    } else {
        for (std::size_t j = 0; j < a.joints.size(); ++j) {
            const ImportedJoint &p = a.joints[j], &q = b.joints[j];
            c.same(p.palette_index, q.palette_index, "joint palette_index");
            c.same(p.name, q.name, "joint name");
            c.same(p.inverse_bind, q.inverse_bind, "joint inverse_bind");
            c.same(p.world, q.world, "joint world");
            c.same(p.parent, q.parent, "joint parent");
            c.same(p.no_envelope, q.no_envelope, "joint no_envelope");
            c.same(p.length, q.length, "joint length");
            c.same(p.node, q.node, "joint node");
        }
    }
    c.same(a.missing_textures == b.missing_textures, true, "missing_textures");
    c.same(a.notes == b.notes, true, "notes");
    if (a.nodes.size() != b.nodes.size()) {
        c.diff("node count");
    } else {
        for (std::size_t n = 0; n < a.nodes.size(); ++n) {
            const ImportedNode &p = a.nodes[n], &q = b.nodes[n];
            c.same(p.name, q.name, "node name");
            c.same(p.parent, q.parent, "node parent");
            c.same(p.translation, q.translation, "node translation");
            c.same(p.rotation, q.rotation, "node rotation");
            c.same(p.scale, q.scale, "node scale");
            c.same(p.local, q.local, "node local");
        }
    }
    if (a.animations.size() != b.animations.size()) {
        c.diff("animation count");
    } else {
        for (std::size_t n = 0; n < a.animations.size(); ++n) {
            const ImportedAnimation &p = a.animations[n], &q = b.animations[n];
            c.same(p.name, q.name, "animation name");
            c.same(p.duration, q.duration, "animation duration");
            c.same(p.loop, q.loop, "animation loop");
            c.same(p.loop_from, q.loop_from, "animation loop_from");
            if (p.tracks.size() != q.tracks.size()) {
                c.diff("track count");
                continue;
            }
            for (std::size_t t = 0; t < p.tracks.size(); ++t) {
                c.same(p.tracks[t].node, q.tracks[t].node, "track node");
                c.same(p.tracks[t].path, q.tracks[t].path, "track path");
                c.same(p.tracks[t].step, q.tracks[t].step, "track step");
                c.bytes(p.tracks[t].times, q.tracks[t].times, "track times");
                c.bytes(p.tracks[t].values, q.tracks[t].values, "track values");
            }
        }
    }
    if (a.texture_animations.size() != b.texture_animations.size()) {
        c.diff("texture animation count");
    } else {
        for (std::size_t n = 0; n < a.texture_animations.size(); ++n) {
            const auto &p = a.texture_animations[n], &q = b.texture_animations[n];
            c.same(p.texture, q.texture, "texture animation texture");
            c.same(std::array{p.x, p.y, p.width, p.height, p.default_script, p.first_slot},
                   std::array{q.x, q.y, q.width, q.height, q.default_script, q.first_slot}, "texture animation place");
            c.same(p.sprites == q.sprites, true, "texture animation sprites");
            c.bytes(p.slot_script, q.slot_script, "texture animation slot_script");
            bool same = p.scripts.size() == q.scripts.size();
            for (std::size_t s = 0; same && s < p.scripts.size(); ++s) {
                same = p.scripts[s].size() == q.scripts[s].size();
                for (std::size_t k = 0; same && k < p.scripts[s].size(); ++k) {
                    const auto &u = p.scripts[s][k], &v = q.scripts[s][k];
                    same = u.kind == v.kind && u.jump == v.jump && u.min_frames == v.min_frames &&
                           u.max_frames == v.max_frames && u.sprite == v.sprite;
                }
            }
            c.same(same, true, "texture animation scripts");
        }
    }
}

std::vector<std::uint8_t> file_bytes(const fs::path &path)
{
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

double ms_since(std::chrono::steady_clock::time_point from)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
}

} // namespace

int main(int argc, char **argv)
{
    if (argc < 3) {
        std::fprintf(stderr, "usage: room_cache_test <mods folder> <scratch folder>\n");
        return 2;
    }
    const fs::path scratch = argv[2];
    fs::create_directories(scratch);
    long files = 0, failures = 0, deferred = 0, blocks_total = 0, texels_total = 0, sabotages = 0, caught = 0;
    fs::path moved_model; // the relocation check's: a model with pictures
    std::vector<fs::path> models;
    for (auto &e : fs::recursive_directory_iterator(argv[1]))
        if (e.path().extension() == ".gltf")
            models.push_back(e.path());
    std::sort(models.begin(), models.end());
    for (const fs::path &path : models) {
        const std::string file = path.string();
        const fs::path kmc = scratch / (path.filename().string() + ".kmc");
        std::map<std::string, std::vector<std::uint8_t>> eager_texels; // import_gltf's own decode, to check prepare's
        for (const bool defer : {false, true}) {
            const auto t0 = std::chrono::steady_clock::now();
            ImportedModel a;
            try {
                a = import_gltf(path, defer);
            } catch (const std::exception &e) {
                std::printf("skip %s: %s\n", file.c_str(), e.what());
                continue;
            }
            const double import_ms = ms_since(t0);
            const auto tb = std::chrono::steady_clock::now();
            const cache::Blocks blocks = cache::read_blocks(a);
            const int texels = cache::prepare(a, blocks, file); // what add_meshes would decode, carried
            const double blocks_ms = ms_since(tb);
            if (!defer)
                for (const auto &[k, t] : a.textures)
                    eager_texels[k] = t.rgba;
            const std::uint32_t options = (defer ? cache::kDeferred : 0U) | cache::kBlocks;
            std::string why;
            const auto t1 = std::chrono::steady_clock::now();
            if (!cache::write(kmc.string(), file, options, a, blocks, &why)) {
                ++failures;
                std::printf("FAIL %s: not written: %s\n", file.c_str(), why.c_str());
                continue;
            }
            const double write_ms = ms_since(t1);
            ImportedModel b;
            cache::Blocks read_blocks;
            const auto t2 = std::chrono::steady_clock::now();
            if (!cache::read(kmc.string(), file, options, b, read_blocks, &why)) {
                ++failures;
                std::printf("FAIL %s: not read back: %s\n", file.c_str(), why.c_str());
                continue;
            }
            const double read_ms = ms_since(t2);
            Compare c;
            c.where = path.filename().string() + (defer ? " (deferred)" : " (eager)");
            compare(c, a, b);
            // prepare's texels are the ones import_gltf decodes itself
            if (defer)
                for (const auto &[k, t] : b.textures)
                    if (!t.deferred && !t.source.empty() && eager_texels.count(k) != 0 && t.rgba != eager_texels[k])
                        c.diff("prepare's texels of " + k);
            texels_total += defer ? texels : 0;
            if (defer && !blocks.empty() && moved_model.empty())
                moved_model = path;
            // the blocks: every .kbc beside a picture, as the file on disk is
            long kbc_files = 0;
            for (const auto &[png, texture] : b.textures) {
                if (texture.source.empty())
                    continue;
                fs::path k = texture.source;
                k.replace_extension(".kbc");
                if (!fs::exists(k))
                    continue;
                ++kbc_files;
                const auto at = read_blocks.find(texture.source);
                if (at == read_blocks.end() || at->second != file_bytes(k))
                    c.diff("the .kbc bytes of " + k.filename().string());
                // a deferred picture keeps its size: import_gltf scaled the UVs by it
                if (texture.deferred && (texture.width <= 0 || texture.height <= 0))
                    c.diff("a deferred picture's size is 0");
            }
            if (read_blocks.size() != blocks.size())
                c.diff("block count");
            for (const auto &[k, t] : b.textures)
                deferred += t.deferred ? 1 : 0;
            blocks_total += static_cast<long>(read_blocks.size());
            ++files;
            failures += c.differences != 0 ? 1 : 0;
            std::printf("%s %-24s %s: import %7.1f ms + .kbc/texels %6.1f ms, cache read %6.1f ms (write %6.1f), "
                        "%5.1f MB, %zu meshes, %zu textures, %ld .kbc, %d texels, %ld differences\n",
                        c.differences != 0 ? "FAIL" : "ok  ", path.filename().c_str(), defer ? "deferred" : "eager   ",
                        import_ms, blocks_ms, read_ms, write_ms, static_cast<double>(fs::file_size(kmc)) / 1048576.0,
                        b.model.meshes.size(), b.textures.size(), kbc_files, texels, c.differences);

            // sabotage, once per model, on the deferred import (the Switch's): each must be caught
            if (!defer)
                continue;
            const auto expect = [&](bool refused, const char *what, const std::string &reason) {
                ++sabotages;
                caught += refused ? 1 : 0;
                if (!refused) {
                    ++failures;
                    std::printf("FAIL sabotage not caught: %s %s\n", path.filename().c_str(), what);
                } else if (sabotages <= 6) {
                    std::printf("     sabotage caught: %s (%s)\n", what, reason.c_str());
                }
            };
            ImportedModel x;
            cache::Blocks xb;
            // (1) truncated: one byte short, and half of it
            const auto whole = file_bytes(kmc);
            for (const std::size_t keep : {whole.size() - 1, whole.size() / 2}) {
                const fs::path cut = scratch / "truncated.kmc";
                std::ofstream(cut, std::ios::binary).write(reinterpret_cast<const char *>(whole.data()),
                                                           static_cast<std::streamsize>(keep));
                expect(!cache::read(cut.string(), file, options, x, xb, &why) && x.model.meshes.empty(), "truncated",
                       why);
            }
            // (2) a flipped byte in the body
            {
                auto flipped = whole;
                flipped[flipped.size() - flipped.size() / 3] ^= 0x10;
                const fs::path bad = scratch / "flipped.kmc";
                std::ofstream(bad, std::ios::binary).write(reinterpret_cast<const char *>(flipped.data()),
                                                           static_cast<std::streamsize>(flipped.size()));
                expect(!cache::read(bad.string(), file, options, x, xb, &why), "flipped byte", why);
            }
            // (3) other options (room_prefetch or hd_bc changed)
            expect(!cache::read(kmc.string(), file, options ^ cache::kDeferred, x, xb, &why), "other options", why);
            // (4) another model file's cache
            expect(!cache::read(kmc.string(), file + "x", options, x, xb, &why), "another file", why);
            // (5) a corrupted field the cache would carry: texcoords scaled -- only the comparison sees it
            {
                ImportedModel bad = b;
                for (auto &mesh : bad.model.meshes)
                    for (auto &v : mesh.vertices)
                        v.texcoord[0] *= 2.0F;
                Compare d;
                d.where = "(sabotage)";
                d.quiet = true;
                compare(d, a, bad);
                const bool any_mesh = std::any_of(b.model.meshes.begin(), b.model.meshes.end(),
                                                  [](const NeutralMesh &m) { return !m.vertices.empty(); });
                if (any_mesh)
                    expect(d.differences > 0, "texcoords scaled", "the comparison");
            }
        }
    }
    const auto check = [&](bool ok, const std::string &what) {
        ++sabotages;
        caught += ok ? 1 : 0;
        failures += ok ? 0 : 1;
        std::printf("     %s: %s\n", ok ? "ok" : "FAIL", what.c_str());
    };
    // (6) stale, on a copy of the smallest model: a time moved on alone is taken (the bytes' checksum stands for
    // it, a staged or PC-made .kmc) and noted; the same size with a changed byte, or another size, is refused
    {
        fs::path smallest;
        for (const fs::path &p : models)
            if (smallest.empty() || fs::file_size(p) < fs::file_size(smallest))
                smallest = p;
        const fs::path copy = scratch / smallest.filename();
        fs::copy_file(smallest, copy, fs::copy_options::overwrite_existing);
        const ImportedModel a = import_gltf(copy, true);
        const std::string kmc = cache::cache_path(copy.string());
        std::string why;
        ImportedModel x;
        cache::Blocks xb;
        const bool written = cache::write(kmc, copy.string(), cache::kDeferred, a, {}, &why);
        const bool fresh = written && cache::read(kmc, copy.string(), cache::kDeferred, x, xb, &why) && why.empty();
        fs::last_write_time(copy, fs::last_write_time(copy) + std::chrono::seconds(10));
        const bool moved = cache::read(kmc, copy.string(), cache::kDeferred, x, xb, &why);
        const std::string noted = why;
        why.clear();
        const bool again = cache::read(kmc, copy.string(), cache::kDeferred, x, xb, &why) && why.empty();
        check(fresh && moved && !noted.empty() && again,
              "time moved on, bytes the same: taken (" + noted + "), then taken by its time alone");
        auto bytes = file_bytes(copy);
        bytes[bytes.size() / 2] ^= 0x01;
        std::ofstream(copy, std::ios::binary).write(reinterpret_cast<const char *>(bytes.data()),
                                                    static_cast<std::streamsize>(bytes.size()));
        check(!cache::read(kmc, copy.string(), cache::kDeferred, x, xb, &why),
              "stale, same size, a byte changed: refused (" + why + ")");
        std::ofstream(copy, std::ios::binary | std::ios::app).put('\n');
        check(!cache::read(kmc, copy.string(), cache::kDeferred, x, xb, &why),
              "stale, another size: refused (" + why + ")");
    }
    // (7) moved: a model and its .kmc copied to another folder (the PC's to the Switch's card) read back with its
    // pictures' paths in the new folder
    if (!moved_model.empty()) {
        const fs::path there = scratch / "moved";
        fs::create_directories(there);
        const fs::path copy = there / moved_model.filename();
        fs::copy_file(moved_model, copy, fs::copy_options::overwrite_existing);
        const ImportedModel a = import_gltf(moved_model, true);
        cache::Blocks blocks = cache::read_blocks(a);
        ImportedModel prepared = a;
        cache::prepare(prepared, blocks, moved_model.string());
        std::string why;
        const std::string kmc = cache::cache_path(copy.string());
        cache::write(kmc, moved_model.string(), cache::kDeferred | cache::kBlocks, prepared, blocks, &why);
        ImportedModel x;
        cache::Blocks xb;
        const bool read = cache::read(kmc, copy.string(), cache::kDeferred | cache::kBlocks, x, xb, &why);
        const std::string from = moved_model.parent_path().string() + "/", to = there.string() + "/";
        bool placed = read && xb.size() == blocks.size() && x.textures.size() == prepared.textures.size();
        for (std::size_t t = 0; placed && t < x.textures.size(); ++t) {
            const std::string &was = prepared.textures[t].second.source, &is = x.textures[t].second.source;
            placed = was.rfind(from, 0) == 0 ? is == to + was.substr(from.size()) : is == was;
        }
        for (const auto &[k, v] : blocks)
            placed = placed && xb.count(to + k.substr(from.size())) != 0;
        check(placed, "moved to another folder: its pictures' paths there (" + moved_model.filename().string() + ")");
    }
    std::printf("%ld imports compared, %ld deferred textures, %ld .kbc and %ld pictures' texels carried, %ld/%ld "
                "sabotages and checks passed, %ld failures\n",
                files, deferred, blocks_total, texels_total, caught, sabotages, failures);
    return failures != 0;
}
