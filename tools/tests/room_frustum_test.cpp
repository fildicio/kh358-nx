/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
// cull_frustum (settings.ini) proved on the host against real room models: each mesh is built through the
// code the Switch runs at load (model_load.cpp's load -> box_meshes), its cells made by build_cells (what
// box_meshes does with the flag on), then looked at from random cameras under a room transform, and the
// frustum cull (models.cpp's box_frustum_past, mark_cells, frustum_past) is checked against the truth:
//
// - the cells cover every triangle once and each cell's box holds its corners;
// - nothing visible is left out: every triangle that keeps a piece after clipping at the view's true sides
//   and near plane (|x| <= widen * w, |y| <= w, z >= -w: finish_mod_polygon's clip volume, the hardware's
//   frame) lies in a mesh, a cell and a corner set none of the planes leaves out;
// - with the cells, every triangle is classified past a plane exactly when its corners' own bits say so (the
//   partial path's slim pass reads a cell's bits for its corners instead of placing them);
// - more cells are left out than the old drawing-order chunks under twice the view's sides (gpu_skin_chunks),
//   and fewer triangles are drawn.
//
// Build: as tools/tests/room_chunks_test.cpp, with this file in its place.
//   room_frustum_test [model ...]   (default: Twilight Town's rooms under the testtex package's mods)
// Exit 0: every check held.

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

#include "runtime/mods/model_parts.h"

namespace fs = std::filesystem;
using khdays::model_parts::CullFrustum;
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

// a camera at `eye` looking along yaw/pitch, 60 degrees up and down, 4:3 (the DS's), GL clip conventions
static Mat camera(const std::array<float, 3> &eye, float yaw, float pitch, float near)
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
    const float t = 1.0F / std::tan(0.5F), far = 400.0F;
    Mat proj{};
    proj[0] = t / (4.0F / 3.0F);
    proj[5] = t;
    proj[10] = -(far + near) / (far - near);
    proj[11] = -1.0F;
    proj[14] = -2.0F * far * near / (far - near);
    return mul(proj, view);
}

// the room's transform, as the game's model matrix: turned about y, scaled, moved
static Mat room(float yaw, float scale, const std::array<float, 3> &at)
{
    Mat m{};
    m[0] = std::cos(yaw) * scale;
    m[2] = -std::sin(yaw) * scale;
    m[5] = scale;
    m[8] = std::sin(yaw) * scale;
    m[10] = std::cos(yaw) * scale;
    m[12] = at[0];
    m[13] = at[1];
    m[14] = at[2];
    m[15] = 1.0F;
    return m;
}

struct Row {
    double x, y, z, w;
};

static Row row(const Mat &s, const Mat &proj, const std::array<float, 3> &position)
{
    const auto p = khdays::model_parts::point(s, position);
    return {proj[0] * p[0] + proj[4] * p[1] + proj[8] * p[2] + proj[12],
            proj[1] * p[0] + proj[5] * p[1] + proj[9] * p[2] + proj[13],
            proj[2] * p[0] + proj[6] * p[1] + proj[10] * p[2] + proj[14],
            proj[3] * p[0] + proj[7] * p[1] + proj[11] * p[2] + proj[15]};
}

// whether anything of the triangle is left after clipping at the view's true planes (homogeneous, as
// finish_mod_polygon clips: widen * w - x, widen * w + x, w - y, w + y, w + z, each >= 0)
static bool visible(const Row tri[3], double widen)
{
    std::vector<Row> poly(tri, tri + 3), next;
    for (int plane = 0; plane < 5 && !poly.empty(); ++plane) {
        const auto d = [&](const Row &r) {
            switch (plane) {
            case 0: return widen * r.w - r.x;
            case 1: return widen * r.w + r.x;
            case 2: return r.w - r.y;
            case 3: return r.w + r.y;
            default: return r.w + r.z;
            }
        };
        next.clear();
        for (std::size_t i = 0; i < poly.size(); ++i) {
            const Row &a = poly[i], &b = poly[(i + 1) % poly.size()];
            const double da = d(a), db = d(b);
            if (da >= 0)
                next.push_back(a);
            if ((da >= 0) != (db >= 0)) {
                const double t = da / (da - db);
                next.push_back({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t,
                                a.w + (b.w - a.w) * t});
            }
        }
        poly.swap(next);
    }
    if (poly.size() < 3)
        return false;
    // a point at w > 0 (a sliver left only at the cone's apex, w == 0, shows nothing)
    for (const Row &r : poly)
        if (r.w > 1e-9)
            return true;
    return false;
}

struct Counts {
    unsigned long long triangles = 0, visible = 0, missed = 0, mismatches = 0;
    unsigned long long old_chunks = 0, old_chunks_left = 0, cells = 0, cells_left = 0;
    unsigned long long old_kept = 0, new_kept = 0, meshes = 0, old_meshes_left = 0, new_meshes_left = 0;
    // over every big mesh, a mesh left out whole counting all its runs or cells as left out
    unsigned long long old_runs_all = 0, old_runs_all_left = 0, cells_all = 0, cells_all_left = 0;
};

static unsigned old_box_past(const Mat &s, const Mat &proj, const std::array<float, 3> &low,
                             const std::array<float, 3> &high, float side_x, float side_y)
{
    unsigned past = 0xfu;
    for (std::size_t c = 0; c < 8; ++c) {
        const Row r = row(s, proj, {(c & 1) != 0 ? high[0] : low[0], (c & 2) != 0 ? high[1] : low[1],
                                    (c & 4) != 0 ? high[2] : low[2]});
        past &= khdays_g3d_mod_past_sides(static_cast<float>(r.x), static_cast<float>(r.y), static_cast<float>(r.w),
                                          side_x, side_y);
    }
    return past;
}

static void look(const Mesh &mesh, const Mat &s, const Mat &proj, float widen, Counts &n)
{
    const float side_x = KHDAYS_G3D_CULL_MARGIN * widen, side_y = KHDAYS_G3D_CULL_MARGIN;
    const CullFrustum f = khdays::model_parts::cull_frustum(side_x, side_y);
    const std::size_t triangles = mesh.indices.size() / 3;
    std::vector<Row> rows(mesh.vertices.size());
    std::vector<unsigned char> old_bits(rows.size()), new_bits(rows.size());
    for (std::size_t i = 0; i < rows.size(); ++i) {
        rows[i] = row(s, proj, mesh.vertices[i].position);
        old_bits[i] = static_cast<unsigned char>(khdays_g3d_mod_past_sides(
            static_cast<float>(rows[i].x), static_cast<float>(rows[i].y), static_cast<float>(rows[i].w), side_x,
            side_y));
        new_bits[i] = static_cast<unsigned char>(khdays::model_parts::frustum_past(
            f, static_cast<float>(rows[i].x), static_cast<float>(rows[i].y), static_cast<float>(rows[i].z),
            static_cast<float>(rows[i].w)));
    }
    ++n.meshes;
    const bool old_mesh_left = old_box_past(s, proj, mesh.box_low, mesh.box_high, side_x, side_y) != 0;
    const bool new_mesh_left = khdays::model_parts::box_frustum_past(s, proj, mesh.box_low, mesh.box_high, f) != 0;
    n.old_meshes_left += old_mesh_left ? 1 : 0;
    n.new_meshes_left += new_mesh_left ? 1 : 0;
    // the old drawing-order chunks, as gpu_skin_chunks leaves them out (only while the mesh is not left out whole)
    if (!old_mesh_left && !mesh.chunks.empty()) {
        std::vector<unsigned char> need, past;
        const unsigned left = khdays::model_parts::mark_chunks(mesh, s, proj, side_x, side_y, need, past);
        n.old_chunks_left += left;
        n.old_chunks += mesh.chunks.size();
        n.old_runs_all_left += left;
    } else if (!mesh.chunks.empty()) {
        n.old_runs_all_left += mesh.chunks.size();
    }
    n.old_runs_all += mesh.chunks.size();
    n.cells_all += mesh.cells.size();
    if (new_mesh_left)
        n.cells_all_left += mesh.cells.size();
    std::vector<unsigned char> need, cell_past, cell_left, out(triangles, 0);
    if (!new_mesh_left && !mesh.cells.empty()) {
        const unsigned left = khdays::model_parts::mark_cells(mesh, s, proj, f, need, cell_past, &cell_left);
        n.cells_left += left;
        n.cells_all_left += left;
        n.cells += mesh.cells.size();
        for (std::size_t c = 0; c < mesh.cells.size(); ++c)
            if (cell_left[c] != 0)
                for (std::uint32_t i = 0; i < mesh.cells[c].count; ++i)
                    out[mesh.cell_triangles[mesh.cells[c].first + i]] = 1;
    }
    for (std::size_t t = 0; t < triangles; ++t) {
        const std::uint32_t *c = &mesh.indices[t * 3];
        const Row tri[3] = {rows[c[0]], rows[c[1]], rows[c[2]]};
        const bool seen = visible(tri, widen);
        const bool old_past = old_mesh_left || (old_bits[c[0]] & old_bits[c[1]] & old_bits[c[2]]) != 0;
        const bool tri_past = (new_bits[c[0]] & new_bits[c[1]] & new_bits[c[2]]) != 0;
        const bool new_past = new_mesh_left || out[t] != 0 || tri_past;
        ++n.triangles;
        n.visible += seen ? 1 : 0;
        n.old_kept += old_past ? 0 : 1;
        n.new_kept += new_past ? 0 : 1;
        if (seen && new_past) {
            if (n.missed < 3)
                std::printf("  missed: triangle %zu (mesh %s, cell %d, own %d)\n", t, new_mesh_left ? "out" : "in",
                            out[t], tri_past ? 1 : 0);
            ++n.missed;
        }
        // the partial path's classification with the cells' bits for unplaced corners
        if (!new_mesh_left && !mesh.cells.empty()) {
            const auto as_drawn = [&](std::uint32_t v) { return need[v] != 0 ? new_bits[v] : cell_past[v]; };
            const bool with = (as_drawn(c[0]) & as_drawn(c[1]) & as_drawn(c[2])) != 0;
            n.mismatches += with != tri_past ? 1 : 0;
        }
    }
}

static bool covered(const Mesh &mesh)
{
    std::vector<unsigned char> seen(mesh.indices.size() / 3, 0);
    std::size_t total = 0;
    for (const Mesh::Chunk &cell : mesh.cells) {
        if (cell.count == 0 || cell.count > Mesh::kChunkTriangles)
            return false;
        for (std::uint32_t i = 0; i < cell.count; ++i) {
            const std::uint32_t t = mesh.cell_triangles[cell.first + i];
            if (t >= seen.size() || seen[t]++ != 0)
                return false;
            for (std::uint32_t k = 0; k < 3; ++k)
                for (std::size_t a = 0; a < 3; ++a) {
                    const float v = mesh.vertices[mesh.indices[t * 3 + k]].position[a];
                    if (v < cell.low[a] || v > cell.high[a])
                        return false;
                }
        }
        total += cell.count;
    }
    return total == seen.size();
}

static double pct(unsigned long long a, unsigned long long b)
{
    return b != 0 ? 100.0 * static_cast<double>(a) / static_cast<double>(b) : 0.0;
}

int main(int argc, char **argv)
{
    const fs::path tt = "/Users/filippo/Desktop/khdays-port-testtex/build-switch/package/sdmc/switch/khdays/mods/"
                        "Twilight Town/graphics/mi/wd";
    std::vector<fs::path> models;
    for (int i = 1; i < argc; ++i)
        models.push_back(argv[i]);
    if (models.empty())
        for (const char *m : {"wd_tt#14/mdl/tt_06_1.gltf", "wd_tt#21/mdl/tt_08_1.gltf", "wd_tt#2/mdl/tt_02.gltf",
                              "wd_tt#4/mdl/tt_03.gltf", "wd_tt#8/mdl/tt_04_1.gltf", "wd_tt#17/mdl/tt_07_1.gltf"})
            models.push_back(tt / m);
    std::mt19937 rng(358);
    std::uniform_real_distribution<float> unit(0.0F, 1.0F);
    Counts all;
    for (const fs::path &path : models) {
        const std::string name = path.stem().string();
        std::unique_ptr<Model> model = khdays::model_parts::load(name, path.string(), nullptr, 0);
        if (!model) {
            std::printf("FAIL %s: did not build\n", name.c_str());
            ++failures;
            continue;
        }
        std::array<float, 3> lo{1e30F, 1e30F, 1e30F}, hi{-1e30F, -1e30F, -1e30F};
        std::size_t celled = 0, boxed = 0;
        for (Mesh &mesh : model->meshes) {
            khdays::model_parts::build_cells(mesh); // as box_meshes with cull_frustum on
            if (!mesh.boxed)
                continue;
            ++boxed;
            for (std::size_t c = 0; c < 3; ++c) {
                lo[c] = std::fmin(lo[c], mesh.box_low[c]);
                hi[c] = std::fmax(hi[c], mesh.box_high[c]);
            }
            if (mesh.cells.empty())
                continue;
            ++celled;
            if (!covered(mesh)) {
                std::printf("FAIL %s: a mesh's cells do not cover its triangles once or hold their corners\n",
                            name.c_str());
                ++failures;
            }
        }
        Counts n;
        for (int shot = 0; shot < 48; ++shot) {
            // the room turned, scaled and moved (the game's model matrix), the camera inside it, near or far
            // plane close, 4:3 or widened to 16:9
            const float scale = 0.05F + 0.2F * unit(rng), yaw = 6.2831853F * unit(rng);
            const std::array<float, 3> at{40.0F * unit(rng) - 20.0F, 5.0F * unit(rng), 40.0F * unit(rng) - 20.0F};
            const Mat s = room(yaw, scale, at);
            std::array<float, 3> local{};
            for (std::size_t c = 0; c < 3; ++c)
                local[c] = lo[c] + (hi[c] - lo[c]) * (c == 1 ? 0.05F + 0.2F * unit(rng) : unit(rng));
            const auto eye = khdays::model_parts::point(s, local);
            const float near = shot % 3 == 0 ? 0.01F : 0.25F;
            const float widen = shot % 2 == 0 ? 1.0F : (16.0F / 9.0F) / (4.0F / 3.0F);
            const Mat proj = camera(eye, 6.2831853F * unit(rng), -0.5F + 0.8F * unit(rng), near);
            for (const Mesh &mesh : model->meshes)
                if (mesh.boxed)
                    look(mesh, s, proj, widen, n);
        }
        std::printf("%s: %zu boxed meshes, %zu with cells; %llu triangle looks, %llu visible; chunks %llu, %llu left "
                    "out by their boxes (%.0f%%) -> cells %llu, %llu left out (%.0f%%); meshes left out %.0f%% -> "
                    "%.0f%%; triangles drawn %.0f%% -> %.0f%%; missed %llu, mismatches %llu\n"
                    "  big meshes' runs/cells left out, whole meshes included: %.0f%% -> %.0f%%\n",
                    name.c_str(), boxed, celled, n.triangles, n.visible, n.old_chunks, n.old_chunks_left,
                    pct(n.old_chunks_left, n.old_chunks), n.cells, n.cells_left, pct(n.cells_left, n.cells),
                    pct(n.old_meshes_left, n.meshes), pct(n.new_meshes_left, n.meshes), pct(n.old_kept, n.triangles),
                    pct(n.new_kept, n.triangles), n.missed, n.mismatches, pct(n.old_runs_all_left, n.old_runs_all),
                    pct(n.cells_all_left, n.cells_all));
        if (n.missed != 0) {
            std::printf("FAIL %s: a visible triangle was left out\n", name.c_str());
            ++failures;
        }
        if (n.mismatches != 0) {
            std::printf("FAIL %s: the cells changed a triangle's classification\n", name.c_str());
            ++failures;
        }
        if (n.cells != 0 && !(pct(n.cells_left, n.cells) > pct(n.old_chunks_left, n.old_chunks))) {
            std::printf("FAIL %s: the cells are not left out more often than the old chunks\n", name.c_str());
            ++failures;
        }
        if (n.new_kept > n.old_kept) {
            std::printf("FAIL %s: more triangles drawn than before\n", name.c_str());
            ++failures;
        }
        all.triangles += n.triangles;
        all.visible += n.visible;
        all.old_chunks += n.old_chunks;
        all.old_chunks_left += n.old_chunks_left;
        all.cells += n.cells;
        all.cells_left += n.cells_left;
        all.old_kept += n.old_kept;
        all.new_kept += n.new_kept;
        all.old_runs_all += n.old_runs_all;
        all.old_runs_all_left += n.old_runs_all_left;
        all.cells_all += n.cells_all;
        all.cells_all_left += n.cells_all_left;
        all.missed += n.missed;
    }
    std::printf("all: chunks left out %.1f%% -> cells left out %.1f%% (whole meshes included: %.1f%% -> %.1f%%); "
                "triangles drawn %.1f%% -> %.1f%% (visible %.1f%%); missed %llu\n",
                pct(all.old_chunks_left, all.old_chunks), pct(all.cells_left, all.cells),
                pct(all.old_runs_all_left, all.old_runs_all), pct(all.cells_all_left, all.cells_all),
                pct(all.old_kept, all.triangles), pct(all.new_kept, all.triangles), pct(all.visible, all.triangles), all.missed);
    if (failures == 0)
        std::printf("PASS: every check held\n");
    return failures == 0 ? 0 : 1;
}
