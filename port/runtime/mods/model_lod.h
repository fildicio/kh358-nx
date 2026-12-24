/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
// mod_lod (settings.ini): a mod model's skinned meshes simplified at build time to a percent of their
// triangles, so draw()'s per-vertex skin loop (models.cpp) has fewer vertices to walk. model_lod.cpp,
// called from model_load.cpp's finish_load once every fitting step that reads the meshes has run.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace khdays::assets {
struct NeutralVertex;
}

namespace khdays::model_parts {

struct Model;

// What apply_mod_lod did to one mesh (the harness's checks, tools/tests/mod_lod_test.cpp).
struct LodMesh {
    std::size_t vertices_before = 0, vertices_after = 0;
    std::size_t triangles_before = 0, triangles_after = 0;
    const char *kept = nullptr; // simplified, or why it was left as it was
    // each source vertex's place in the new buffer, ~0u for one dropped: the whole NeutralVertex was
    // carried to it (every attribute, the remap's contract). Byte-equal source vertices share one
    // place: they were welded into one vertex (identical in every attribute)
    std::vector<std::uint32_t> place;
};

struct LodReport {
    int percent = 0;
    std::vector<LodMesh> meshes; // in the model's mesh order
};

// The settings.ini `mod_lod` value: 0 off, else the percent of each mesh's triangles kept.
// The Switch reads it through profile_switch.c's accessor (khdays_switch_mod_lod); every other
// build has no such setting and simplifies nothing unless mod_lod_set says to (the host harness).
int mod_lod_percent(void);
void mod_lod_set(int percent); // the harness's override (0: the setting alone says)

// Simplifies the model's skinned meshes to `percent` of their triangles and compacts the vertices
// no triangle keeps (the skin cost is the vertex count). Skipped, as they are: rooms' and other
// static meshes (every vertex follows one joint), meshes under 300 triangles, and a mesh's sky and
// shadow sprites. Runs after hide/cuff/align/hand fitting (they read the meshes as authored) and
// before box_meshes (its boxes must cover what is drawn). Log: one "models: %s: mod_lod ..." line.
void apply_mod_lod(Model &model, const std::string &name, int percent, LodReport *report = nullptr);

// mod_weld (settings.ini, default off): each mesh's byte-equal vertices merged into one (identical in
// every attribute -- position, texcoord, colour, normal, joints, weights -- so the same skinned result)
// and the vertices no triangle names dropped; the kept ones in the order the triangles first name them.
// Lossless: every triangle's corners are, in order, byte for byte what they were. The loader's meshes
// are unwelded (one vertex per corner, ~3 a triangle): the per-vertex skin passes (models.cpp's
// skin_vertices, the partial path's slim pass) and the GPU skin arena then hold ~3x fewer vertices.
// A mesh with nothing to merge or drop (one welded offline) is left untouched: the pass is a no-op.
struct WeldMesh {
    std::size_t vertices_before = 0, vertices_after = 0;
    // each source vertex's place in the new buffer, ~0u for one no triangle named; empty: left untouched
    std::vector<std::uint32_t> place;
};
struct WeldReport {
    std::vector<WeldMesh> meshes; // in the model's mesh order
};
int mod_weld_on(void);
void mod_weld_set(int on); // the harness's override (0: the setting alone says)
// One mesh's buffers welded in place; false (and nothing changed) when there is nothing to merge or
// drop, or an index names no vertex. `place`, when given, receives WeldMesh::place.
bool weld_vertices(std::vector<khdays::assets::NeutralVertex> &vertices, std::vector<std::uint32_t> &indices,
                   std::vector<std::uint32_t> *place = nullptr);
// Every mesh with triangles welded (hide_mesh's emptied ones keep their vertices). Runs where
// apply_mod_lod does, before it (finish_load). Log: one "models: %s: mod_weld ..." line.
void apply_mod_weld(Model &model, const std::string &name, WeldReport *report = nullptr);

} // namespace khdays::model_parts
