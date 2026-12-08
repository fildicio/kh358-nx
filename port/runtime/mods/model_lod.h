// mod_lod (settings.ini): a mod model's skinned meshes simplified at build time to a percent of their
// triangles, so draw()'s per-vertex skin loop (models.cpp) has fewer vertices to walk. model_lod.cpp,
// called from model_load.cpp's finish_load once every fitting step that reads the meshes has run.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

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

} // namespace khdays::model_parts
