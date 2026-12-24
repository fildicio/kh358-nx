/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
// mod_prep's proof: every .gltf of a mods tree and its tools/mod_prep copy, both imported by the port's own loader
// (assets/src/gltf.cpp's import_gltf, with room_preload's deferred PNGs), must draw the same triangles: per mesh the
// multiset of triangles, each corner's position, normal, texture coordinates (texels, so through the texture's
// size), colour, joints and weights compared bit for bit, the mesh's material and flags the same; a BLEND mesh's
// triangles in the same order too (they are drawn in it). Joints, nodes, animations, textures and the matrix palette
// must be the same as well, and no mesh may have more vertices. With --merged (mod_prep --merge) meshes may have
// been batched: the triangles are then compared per material (every mesh field but its name).
// It prints a table: vertices, triangles, meshes, file size (.gltf + .bin) and import time, before -> after.
//
// Build: tools/mod_prep/build.sh --test
// Run:   build/mod_prep/mod_prep_test [--merged] <original mods> <mod_prep output> [Mod...]
#include "khdays/assets/gltf.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace khdays::assets;

namespace {

template <typename T>
void put(std::string& out, const T& v) {
    out.append(reinterpret_cast<const char*>(&v), sizeof v);
}
void put(std::string& out, const std::string& s) {
    put(out, s.size());
    out += s;
}
template <typename T>
void put(std::string& out, const std::vector<T>& v) {
    put(out, v.size());
    for (const auto& x : v) put(out, x);
}

std::string corner(const NeutralVertex& v) {
    std::string out;
    put(out, v.position);
    put(out, v.normal);
    put(out, v.texcoord);
    put(out, v.color);
    put(out, v.joints);
    put(out, v.weights);
    return out;
}

// A mesh's material and flags (what it is drawn with), with its name or without.
std::string mesh_key(const NeutralMesh& m, bool with_name) {
    std::string out;
    if (with_name) put(out, m.name);
    put(out, m.texture_name);
    put(out, m.material_name);
    put(out, m.material_alpha);
    put(out, m.double_sided);
    put(out, m.alpha_mode);
    put(out, m.alpha_cutoff);
    put(out, m.repeat);
    put(out, m.mirror);
    put(out, m.scroll);
    put(out, m.texture_frames.size());
    for (const auto& [name, frames] : m.texture_frames) {
        put(out, name);
        put(out, frames);
    }
    put(out, m.texture_frames_loop);
    put(out, m.texture_frames_loop_from);
    put(out, m.sky);
    put(out, m.kh2_part);
    return out;
}

std::vector<std::string> triangles(const NeutralMesh& m) {
    std::vector<std::string> out;
    for (std::size_t i = 0; i + 2 < m.indices.size(); i += 3)
        out.push_back(corner(m.vertices.at(m.indices[i])) + corner(m.vertices.at(m.indices[i + 1])) +
                      corner(m.vertices.at(m.indices[i + 2])));
    return out;
}

// Everything but the meshes' geometry: joints, nodes, animations, palette, textures.
std::string rest_of(const ImportedModel& m) {
    std::string out;
    put(out, m.model.palette);
    put(out, m.joints.size());
    for (const auto& j : m.joints) {
        put(out, j.palette_index);
        put(out, j.name);
        put(out, j.inverse_bind);
        put(out, j.world);
        put(out, j.parent);
        put(out, j.no_envelope);
        put(out, j.length);
        put(out, j.node);
    }
    put(out, m.nodes.size());
    for (const auto& n : m.nodes) {
        put(out, n.name);
        put(out, n.parent);
        put(out, n.translation);
        put(out, n.rotation);
        put(out, n.scale);
        put(out, n.local);
    }
    put(out, m.animations.size());
    for (const auto& a : m.animations) {
        put(out, a.name);
        put(out, a.duration);
        put(out, a.loop);
        put(out, a.loop_from);
        put(out, a.tracks.size());
        for (const auto& t : a.tracks) {
            put(out, t.node);
            put(out, t.path);
            put(out, t.step);
            put(out, t.times);
            put(out, t.values);
        }
    }
    put(out, m.textures.size());
    for (const auto& [key, t] : m.textures) {
        put(out, key);
        put(out, t.name);
        put(out, t.width);
        put(out, t.height);
        put(out, t.deferred);
        put(out, fs::path(t.source).filename().string());
        put(out, t.rgba);
    }
    put(out, m.missing_textures.size());
    for (const auto& [a, b] : m.missing_textures) {
        put(out, a);
        put(out, b);
    }
    return out;
}

std::uintmax_t size_of(const fs::path& gltf) {
    std::uintmax_t size = fs::file_size(gltf);
    const fs::path bin = gltf.parent_path() / (gltf.stem().string() + ".bin");
    if (fs::exists(bin)) size += fs::file_size(bin);
    return size;
}

// The fastest of three imports (after one that warms the file cache), in ms.
double import_ms(const fs::path& p, ImportedModel& out) {
    out = import_gltf(p, true);
    double best = 1e30;
    for (int i = 0; i < 3; ++i) {
        const auto t0 = std::chrono::steady_clock::now();
        ImportedModel m = import_gltf(p, true);
        best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    }
    return best;
}

// model_load.cpp's culling chunks (64 triangles in index order, from 4 x 64 up): the sum of their boxes' diagonals,
// to see the triangle reordering keeps them as tight
double chunk_spread(const ImportedModel& m) {
    double sum = 0;
    for (const auto& mesh : m.model.meshes) {
        const std::size_t tris = mesh.indices.size() / 3;
        if (tris < 4 * 64) continue;
        for (std::size_t first = 0; first < tris; first += 64) {
            float lo[3] = {1e30F, 1e30F, 1e30F}, hi[3] = {-1e30F, -1e30F, -1e30F};
            for (std::size_t i = first * 3; i < std::min(tris, first + 64) * 3; ++i)
                for (int c = 0; c < 3; ++c) {
                    lo[c] = std::min(lo[c], mesh.vertices[mesh.indices[i]].position[c]);
                    hi[c] = std::max(hi[c], mesh.vertices[mesh.indices[i]].position[c]);
                }
            double d = 0;
            for (int c = 0; c < 3; ++c) d += double(hi[c] - lo[c]) * double(hi[c] - lo[c]);
            sum += std::sqrt(d);
        }
    }
    return sum;
}

std::size_t vertices_of(const ImportedModel& m) {
    std::size_t n = 0;
    for (const auto& mesh : m.model.meshes) n += mesh.vertices.size();
    return n;
}

}  // namespace

int main(int argc, char** argv) {
    bool merged = false;
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--merged") == 0) merged = true;
        else args.push_back(argv[i]);
    }
    if (args.size() < 2) {
        std::fprintf(stderr, "usage: mod_prep_test [--merged] <original mods> <mod_prep output> [Mod...]\n");
        return 2;
    }
    const fs::path original = args[0], prepped = args[1];
    std::vector<fs::path> roots;
    if (args.size() > 2) {
        for (std::size_t i = 2; i < args.size(); ++i) roots.push_back(original / args[i]);
    } else {
        roots.push_back(original);
    }
    std::vector<fs::path> files;
    for (const fs::path& root : roots)
        for (const auto& e : fs::recursive_directory_iterator(root))
            if (e.is_regular_file() && e.path().extension() == ".gltf") files.push_back(e.path());
    std::sort(files.begin(), files.end());

    long checked = 0, bad = 0, dropped = 0;
    std::size_t total_v[2] = {0, 0}, total_m[2] = {0, 0};
    std::uintmax_t total_bytes[2] = {0, 0};
    double total_ms[2] = {0, 0}, total_spread[2] = {0, 0};
    std::printf("%-58s %15s %7s %11s %19s %17s\n", "file", "vertices", "tris", "meshes", "bytes", "import ms");
    for (const fs::path& a_path : files) {
        const fs::path rel = fs::relative(a_path, original), b_path = prepped / rel;
        const auto fail = [&](const std::string& why) {
            ++bad;
            std::printf("FAIL %s: %s\n", rel.c_str(), why.c_str());
        };
        if (!fs::exists(b_path)) {
            fail("no mod_prep copy");
            continue;
        }
        ImportedModel a, b;
        double ms[2];
        try {
            ms[0] = import_ms(a_path, a);
            ms[1] = import_ms(b_path, b);
        } catch (const std::exception& x) {
            fail(x.what());
            continue;
        }
        ++checked;
        if (rest_of(a) != rest_of(b)) fail("joints, nodes, animations, palette or textures differ");

        std::size_t tris = 0;
        if (!merged) {
            if (a.model.meshes.size() != b.model.meshes.size()) {
                fail("mesh count");
                continue;
            }
            for (std::size_t m = 0; m < a.model.meshes.size(); ++m) {
                const NeutralMesh &ma = a.model.meshes[m], &mb = b.model.meshes[m];
                if (mesh_key(ma, true) != mesh_key(mb, true)) fail("mesh " + std::to_string(m) + "'s material or flags");
                if (mb.vertices.size() > ma.vertices.size()) fail("mesh " + std::to_string(m) + " has more vertices");
                auto ta = triangles(ma), tb = triangles(mb);
                tris += ta.size();
                if (ma.alpha_mode == NeutralMesh::AlphaMode::blend && ta != tb)
                    fail("mesh " + std::to_string(m) + " (BLEND): triangles not in the same order");
                std::sort(ta.begin(), ta.end());
                std::sort(tb.begin(), tb.end());
                if (ta != tb) fail("mesh " + std::to_string(m) + ": triangles differ");
            }
        } else {
            // per material: the triangles of all its meshes; BLEND ones in the meshes' order
            std::map<std::string, std::vector<std::string>> ta, tb;
            for (const auto& [model, into] : {std::pair{&a, &ta}, std::pair{&b, &tb}})
                for (const NeutralMesh& m : model->model.meshes) {
                    auto t = triangles(m);
                    auto& to = (*into)[mesh_key(m, false)];
                    to.insert(to.end(), t.begin(), t.end());
                }
            for (const NeutralMesh& m : a.model.meshes) tris += m.indices.size() / 3;
            if (ta.size() != tb.size()) fail("materials differ");
            for (auto& [key, list] : ta) {
                auto it = tb.find(key);
                if (it == tb.end()) {
                    fail("a material is missing");
                    continue;
                }
                std::vector<std::string> sa = list, sb = it->second;
                std::sort(sa.begin(), sa.end());
                std::sort(sb.begin(), sb.end());
                if (sa != sb) fail("a material's triangles differ");
            }
            for (std::size_t m = 0, n = 0; m < a.model.meshes.size(); ++m) {
                const NeutralMesh& ma = a.model.meshes[m];
                if (ma.alpha_mode != NeutralMesh::AlphaMode::blend) continue;
                while (n < b.model.meshes.size() && b.model.meshes[n].alpha_mode != NeutralMesh::AlphaMode::blend) ++n;
                if (n >= b.model.meshes.size() || mesh_key(ma, true) != mesh_key(b.model.meshes[n], true) ||
                    triangles(ma) != triangles(b.model.meshes[n]))
                    fail("BLEND mesh " + std::to_string(m) + " not kept as it was, in its place");
                ++n;
            }
        }
        const std::size_t va = vertices_of(a), vb = vertices_of(b);
        if (vb > va) fail("more vertices");
        dropped += vb < va ? 1 : 0;
        const std::uintmax_t sa = size_of(a_path), sb = size_of(b_path);
        std::printf("%-58s %7zu->%-7zu %7zu %5zu->%-5zu %9ju->%-9ju %8.2f->%-8.2f\n", rel.c_str(), va, vb, tris,
                    a.model.meshes.size(), b.model.meshes.size(), sa, sb, ms[0], ms[1]);
        total_v[0] += va;
        total_v[1] += vb;
        total_m[0] += a.model.meshes.size();
        total_m[1] += b.model.meshes.size();
        total_bytes[0] += sa;
        total_bytes[1] += sb;
        total_spread[0] += chunk_spread(a);
        total_spread[1] += chunk_spread(b);
        total_ms[0] += ms[0];
        total_ms[1] += ms[1];
    }
    std::printf("%-58s %7zu->%-7zu %7s %5zu->%-5zu %9ju->%-9ju %8.2f->%-8.2f\n", "TOTAL", total_v[0], total_v[1], "",
                total_m[0], total_m[1], total_bytes[0], total_bytes[1], total_ms[0], total_ms[1]);
    std::printf("culling chunks (64 triangles): their boxes' diagonals sum %.0f -> %.0f\n", total_spread[0],
                total_spread[1]);
    std::printf("%ld files checked, %ld with fewer vertices, %ld failures\n", checked, dropped, bad);
    return bad != 0 || checked == 0;
}
