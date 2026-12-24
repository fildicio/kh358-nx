/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
// gpu_skin_chunks (settings.ini) proved on the host against real room models: each mesh is built through
// the code the Switch runs at load (model_load.cpp's load -> box_meshes, which makes Mesh::chunks), then
// looked at from random cameras, and models.cpp's mark_chunks is checked against the exact per-vertex
// answer the partial path computes without it:
//
// - the chunks cover every triangle once, in drawing order, and each chunk's box holds its corners;
// - every triangle is classified "wholly past a side" (left out, its ordinal place kept) with the chunks
//   exactly when it is without them: a corner whose chunks are all left out takes their sides, and each
//   is a side it truly lies past -- so what the draw records is the same;
// - a sabotaged chunk box (shrunk to its first triangle) is caught by the same check.
//
// It also prints how much of the partial path's corner work the chunks save (the slim pass is per corner).
//
// Build: as tools/tests/mod_lod_test.cpp, with this file in place of mod_lod_test.cpp, -o /tmp/room_chunks_test
//   (models.cpp now also calls g3d, task and shadow functions replay_game_stubs.cpp does not stub: link a
//   few empty ones beside it, with khdays_g3d_mod_past_sides copied from g3d_geometry.c)
//   /tmp/room_chunks_test [model ...]   (default: Twilight Town's tt_06_1 and tt_08_1 under data/mods)
// Exit 0: every check held and the sabotage was caught.

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

#include "runtime/mods/model_parts.h"

namespace fs = std::filesystem;
using khdays::model_parts::Mat;
using khdays::model_parts::Mesh;
using khdays::model_parts::Model;

static int failures = 0;

static Mat mul(const Mat &a, const Mat &b) // column-major a * b
{
    Mat r{};
    for (int c = 0; c < 4; ++c)
        for (int row = 0; row < 4; ++row) {
            float v = 0.0F;
            for (int k = 0; k < 4; ++k)
                v += a[static_cast<std::size_t>(k * 4 + row)] * b[static_cast<std::size_t>(c * 4 + k)];
            r[static_cast<std::size_t>(c * 4 + row)] = v;
        }
    return r;
}

// a camera at `eye` looking along yaw/pitch, 60 degrees across, 4:3 (the DS's), GL clip conventions
static Mat camera(const std::array<float, 3> &eye, float yaw, float pitch)
{
    const float f[3] = {std::cos(pitch) * std::sin(yaw), std::sin(pitch), std::cos(pitch) * std::cos(yaw)};
    float r[3] = {f[2], 0.0F, -f[0]};
    const float rl = std::sqrt(r[0] * r[0] + r[2] * r[2]);
    r[0] /= rl;
    r[2] /= rl;
    const float u[3] = {r[1] * f[2] - r[2] * f[1], r[2] * f[0] - r[0] * f[2], r[0] * f[1] - r[1] * f[0]};
    Mat view{};
    for (int i = 0; i < 3; ++i) {
        view[static_cast<std::size_t>(i * 4 + 0)] = r[i];
        view[static_cast<std::size_t>(i * 4 + 1)] = u[i];
        view[static_cast<std::size_t>(i * 4 + 2)] = -f[i];
    }
    view[12] = -(r[0] * eye[0] + r[1] * eye[1] + r[2] * eye[2]);
    view[13] = -(u[0] * eye[0] + u[1] * eye[1] + u[2] * eye[2]);
    view[14] = (f[0] * eye[0] + f[1] * eye[1] + f[2] * eye[2]);
    view[15] = 1.0F;
    const float t = 1.0F / std::tan(0.5F), n = 0.1F, far = 4000.0F;
    Mat proj{};
    proj[0] = t / (4.0F / 3.0F);
    proj[5] = t;
    proj[10] = -(far + n) / (far - n);
    proj[11] = -1.0F;
    proj[14] = -2.0F * far * n / (far - n);
    return mul(proj, view);
}

struct Counts {
    unsigned long long triangles = 0, past = 0, chunk_left = 0, corners = 0, corners_skipped = 0, mismatches = 0;
};

// one mesh from one camera: the partial path's per-corner answer with and without the chunks
static void look(const Mesh &mesh, const Mat &s, const Mat &proj, Counts &n)
{
    const float side = KHDAYS_G3D_CULL_MARGIN;
    std::vector<unsigned char> need, chunk_past, exact(mesh.vertices.size());
    khdays::model_parts::mark_chunks(mesh, s, proj, side, side, need, chunk_past);
    for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
        const auto p = khdays::model_parts::point(s, mesh.vertices[i].position);
        exact[i] = static_cast<unsigned char>(
            khdays_g3d_mod_past_sides(proj[0] * p[0] + proj[4] * p[1] + proj[8] * p[2] + proj[12],
                                      proj[1] * p[0] + proj[5] * p[1] + proj[9] * p[2] + proj[13],
                                      proj[3] * p[0] + proj[7] * p[1] + proj[11] * p[2] + proj[15], side, side));
        ++n.corners;
        n.corners_skipped += need[i] == 0 ? 1 : 0;
    }
    for (const Mesh::Chunk &chunk : mesh.chunks)
        for (std::uint32_t t = chunk.first; t < chunk.first + chunk.count; ++t) {
            const std::uint32_t *c = &mesh.indices[static_cast<std::size_t>(t) * 3];
            const auto as_drawn = [&](std::uint32_t v) { return need[v] != 0 ? exact[v] : chunk_past[v]; };
            const bool with = (as_drawn(c[0]) & as_drawn(c[1]) & as_drawn(c[2])) != 0;
            const bool without = (exact[c[0]] & exact[c[1]] & exact[c[2]]) != 0;
            ++n.triangles;
            n.past += without ? 1 : 0;
            n.chunk_left += (need[c[0]] == 0 && need[c[1]] == 0 && need[c[2]] == 0) ? 1 : 0;
            n.mismatches += with != without ? 1 : 0;
        }
}

static bool covered(const Mesh &mesh)
{
    std::uint32_t next = 0;
    for (const Mesh::Chunk &chunk : mesh.chunks) {
        if (chunk.first != next || chunk.count == 0 || chunk.count > Mesh::kChunkTriangles)
            return false;
        for (std::uint32_t i = chunk.first * 3; i < (chunk.first + chunk.count) * 3; ++i)
            for (std::size_t c = 0; c < 3; ++c) {
                const float v = mesh.vertices[mesh.indices[i]].position[c];
                if (v < chunk.low[c] || v > chunk.high[c])
                    return false;
            }
        next += chunk.count;
    }
    return next == mesh.indices.size() / 3;
}

int main(int argc, char **argv)
{
    const fs::path tt = "/Users/filippo/Desktop/khdays-port/data/mods/Twilight Town/graphics/mi/wd";
    std::vector<fs::path> models;
    for (int i = 1; i < argc; ++i)
        models.push_back(argv[i]);
    if (models.empty()) {
        models.push_back(tt / "wd_tt#14/mdl/tt_06_1.gltf");
        models.push_back(tt / "wd_tt#21/mdl/tt_08_1.gltf");
    }
    std::mt19937 rng(358);
    for (const fs::path &path : models) {
        const std::string name = path.stem().string();
        std::unique_ptr<Model> model = khdays::model_parts::load(name, path.string(), nullptr, 0);
        if (!model) {
            std::printf("FAIL %s: did not build\n", name.c_str());
            ++failures;
            continue;
        }
        // the cameras: inside the room's whole box, any direction, a little up or down
        std::array<float, 3> lo{1e30F, 1e30F, 1e30F}, hi{-1e30F, -1e30F, -1e30F};
        std::size_t chunked = 0, meshes = 0;
        for (const Mesh &mesh : model->meshes) {
            ++meshes;
            if (!mesh.boxed)
                continue;
            for (std::size_t c = 0; c < 3; ++c) {
                lo[c] = std::fmin(lo[c], mesh.box_low[c]);
                hi[c] = std::fmax(hi[c], mesh.box_high[c]);
            }
            if (mesh.chunks.empty())
                continue;
            ++chunked;
            if (!covered(mesh)) {
                std::printf("FAIL %s: a mesh's chunks do not cover its triangles or hold their corners\n",
                            name.c_str());
                ++failures;
            }
        }
        Counts n, sabotaged;
        Mat identity{};
        identity[0] = identity[5] = identity[10] = identity[15] = 1.0F;
        std::uniform_real_distribution<float> unit(0.0F, 1.0F);
        for (int shot = 0; shot < 64; ++shot) {
            std::array<float, 3> eye{};
            for (std::size_t c = 0; c < 3; ++c)
                eye[c] = lo[c] + (hi[c] - lo[c]) * (c == 1 ? 0.1F + 0.2F * unit(rng) : unit(rng));
            const Mat proj = camera(eye, 6.2831853F * unit(rng), -0.4F + 0.6F * unit(rng));
            for (const Mesh &mesh : model->meshes) {
                if (mesh.chunks.empty())
                    continue;
                look(mesh, identity, proj, n);
                if (shot < 8) { // the sabotage: each box shrunk to its first triangle's corners
                    Mesh bad = mesh;
                    for (Mesh::Chunk &chunk : bad.chunks) {
                        const std::uint32_t *c = &bad.indices[static_cast<std::size_t>(chunk.first) * 3];
                        chunk.low = chunk.high = bad.vertices[c[0]].position;
                        for (int k = 1; k < 3; ++k)
                            for (std::size_t a = 0; a < 3; ++a) {
                                chunk.low[a] = std::fmin(chunk.low[a], bad.vertices[c[k]].position[a]);
                                chunk.high[a] = std::fmax(chunk.high[a], bad.vertices[c[k]].position[a]);
                            }
                    }
                    look(bad, identity, proj, sabotaged);
                }
            }
        }
        std::printf("%s: %zu meshes, %zu chunked; %llu triangle looks, %llu wholly past a side, %llu of them in "
                    "chunks left out (%.0f%%); corners skipped %.0f%%; mismatches %llu (sabotaged: %llu)\n",
                    name.c_str(), meshes, chunked, n.triangles, n.past, n.chunk_left,
                    n.past ? 100.0 * static_cast<double>(n.chunk_left) / static_cast<double>(n.past) : 0.0,
                    n.corners ? 100.0 * static_cast<double>(n.corners_skipped) / static_cast<double>(n.corners) : 0.0,
                    n.mismatches, sabotaged.mismatches);
        if (n.mismatches != 0) {
            std::printf("FAIL %s: the chunks changed a triangle's classification\n", name.c_str());
            ++failures;
        }
        if (sabotaged.mismatches == 0) {
            std::printf("FAIL %s: the sabotaged boxes were not caught\n", name.c_str());
            ++failures;
        }
    }
    if (failures == 0)
        std::printf("PASS: every check held and the sabotage was caught\n");
    return failures == 0 ? 0 : 1;
}
