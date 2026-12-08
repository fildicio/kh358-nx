// mod_lod (settings.ini): a mod model's skinned meshes simplified at build time with meshoptimizer
// (third_party/meshoptimizer, MIT), and the vertices no triangle keeps compacted out -- draw()'s skin
// loop (models.cpp) costs per vertex, so the vertex count is what this lowers. Only skinned meshes:
// a mesh every vertex of which follows one joint is rooms' and static geometry, left as it is.
//
// What makes this safe (model_load.cpp finish_load places the call accordingly):
// - `hide`, `cuff` fitting, `align` (foot/hand) and `hand_body` all read the meshes as authored and
//   store positions and joints (never a vertex number), and run before this; hide_mesh /
//   limit_show_mesh / limit_hide_mesh address MESHES by number, and the mesh order and count are
//   untouched here. The secondary motion (cloth) is cooked from the file's own meshes, before
//   add_meshes even takes them, and drives joints at run time: nothing indexes a vertex by number.
// - box_meshes runs after this, so a mesh's box and drawn_triangles cover exactly what is drawn.
// - meshopt_simplify keeps original vertices (it collapses edges, never interpolates a new one),
//   the triangles it keeps stay in their order (its remapIndexBuffer compacts in order: a
//   translucent mesh's blend order within the mesh holds), and meshopt_SimplifyLockBorder locks
//   every border vertex: open edges, and the duplicated vertices of UV seams, cuffs and part splits
//   (their edges are borders in index space), hold in place.
// - the whole NeutralVertex is carried through the remap (positions, normals, uv, colour, joints,
//   weights): the skin cost drops, the look of what remains does not.
//
// One thing the loader's meshes need first: they are unwelded (one vertex per triangle corner, ~3
// per triangle), and meshoptimizer's strict path collapses almost nothing on such a buffer (its
// wedge bookkeeping for same-position vertices with different attributes stalls the collapses --
// measured on roxas_b_h: 4 triangles of 2226 at 1% error; the same mesh welded reaches its exact
// target). So byte-equal vertices are welded first (safe: identical in every attribute, identical
// skinned result), the simplified mesh is welded too, and the carried vertices are welded ones --
// each byte-equal to the source vertices that name it (tools/tests/mod_lod_test.cpp checks exactly
// that).

#include "model_lod.h"

#include "model_parts.h"

#include "../../../third_party/meshoptimizer/src/meshoptimizer.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <type_traits>
#include <unordered_map>
#include <vector>

#ifdef KHDAYS_SWITCH
extern "C" int khdays_switch_mod_lod(void); /* profile_switch.c: settings.ini mod_lod */
#endif

namespace khdays::model_parts {

namespace {

using Vertex = khdays::assets::NeutralVertex;
static_assert(std::is_trivially_copyable<Vertex>::value, "the weld carries vertices by bytes");
static_assert(sizeof(Vertex) == 68, "NeutralVertex: position, texcoord, colour, normal, joints, weights");

// The harness's (tools/tests/mod_lod_test.cpp) override of the setting; 0: the setting alone says.
int override_percent = 0;

// A mesh under this many triangles is left as it is: too small for its shape to survive the LOD,
// and too small for its vertices to matter in the skin's cost.
constexpr std::size_t kLeastTriangles = 300;

// The error bound (a share of the mesh's own size) the simplifier may not cross to reach the
// triangle target: the count is a wish, the shape is the law -- silhouettes hold to this.
constexpr float kErrorLimit = 0.01F;

// Whether the mesh is skinned across joints (its vertices name more than one of them): the meshes
// draw() skins with real matrices. A mesh whose vertices follow one joint only (or none) is a
// room's piece, a held weapon or another static part: left as it is.
bool skinned(const Mesh &mesh, std::size_t joints)
{
    std::uint32_t first = Mesh::kNoJoint;
    for (const auto &v : mesh.vertices) {
        for (std::size_t w = 0; w < 4; ++w) {
            if (v.weights[w] <= 0.0F || v.joints[w] >= joints)
                continue;
            if (first == Mesh::kNoJoint)
                first = v.joints[w];
            else if (v.joints[w] != first)
                return true;
        }
    }
    return false;
}

// The mesh welded byte-equal vertex to byte-equal vertex: the distinct vertices, the triangles as
// indices of them, each welded vertex's own place in the source (`source`), and each source
// vertex's welded one (`of`). Merging is safe only because the merged vertices are byte-equal --
// the same attributes, the same skinned result.
struct Welded {
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
    std::vector<std::uint32_t> source, of;
};

Welded weld(const Mesh &mesh)
{
    std::unordered_map<std::string, std::uint32_t> seen;
    Welded out;
    out.of.resize(mesh.vertices.size());
    for (std::size_t v = 0; v < mesh.vertices.size(); ++v) {
        const std::string key(reinterpret_cast<const char *>(&mesh.vertices[v]), sizeof(Vertex));
        const auto it = seen.find(key);
        if (it != seen.end()) {
            out.of[v] = it->second;
            continue;
        }
        const std::uint32_t id = static_cast<std::uint32_t>(out.vertices.size());
        seen.emplace(key, id);
        out.vertices.push_back(mesh.vertices[v]);
        out.source.push_back(static_cast<std::uint32_t>(v));
        out.of[v] = id;
    }
    out.indices.reserve(mesh.indices.size());
    for (const std::uint32_t index : mesh.indices)
        out.indices.push_back(out.of[index]);
    return out;
}

} // namespace

int mod_lod_percent(void)
{
    if (override_percent != 0)
        return override_percent;
#ifdef KHDAYS_SWITCH
    return khdays_switch_mod_lod();
#else
    return 0; /* the setting is the Switch's; other builds simplify nothing on their own */
#endif
}

void mod_lod_set(int percent)
{
    override_percent = percent;
}

void apply_mod_lod(Model &model, const std::string &name, int percent, LodReport *report)
{
    if (percent <= 0)
        return;
    if (report != nullptr)
        report->percent = percent;
    std::size_t vertices_before = 0, vertices_after = 0, triangles_before = 0, triangles_after = 0;
    std::size_t simplified = 0, statics = 0, tiny = 0, others = 0;
    for (Mesh &mesh : model.meshes) {
        LodMesh done;
        done.vertices_before = mesh.vertices.size();
        done.triangles_before = mesh.indices.size() / 3U;
        done.kept = "simplified";
        vertices_before += done.vertices_before;
        triangles_before += done.triangles_before;
        // what is left as it is, and why
        if (mesh.sky != 0)
            done.kept = "a sky mesh: painted round the camera";
        else if (mesh.shadow_sprite)
            done.kept = "a shadow sprite: its shape is the shadow's";
        else if (mesh.indices.empty() || mesh.vertices.empty())
            done.kept = "no triangles (hide_mesh kept its vertices)";
        else if (done.triangles_before < kLeastTriangles)
            done.kept = "under 300 triangles";
        else if (!skinned(mesh, model.joints.size()))
            done.kept = "static (every vertex follows one joint: a room's or a held piece)";
        else if (done.triangles_before * static_cast<std::size_t>(percent) / 100U >= done.triangles_before)
            done.kept = "already under the target";
        else {
            // the LOD: welded first (the loader's meshes are unwelded; see the file's head), then the
            // triangle target, under the error bound, borders and seams locked
            Welded welded = weld(mesh);
            const std::size_t index_count = welded.indices.size(), vertex_count = welded.vertices.size();
            const std::size_t target = (done.triangles_before * static_cast<std::size_t>(percent) / 100U) * 3U;
            std::vector<std::uint32_t> less(index_count);
            const std::size_t got = meshopt_simplify(
                less.data(), welded.indices.data(), index_count, &welded.vertices.front().position.front(),
                vertex_count, sizeof(Vertex), target, kErrorLimit, meshopt_SimplifyLockBorder);
            if (got >= index_count) {
                done.kept = "the error bound kept it whole";
            } else if (got < 3U) {
                done.kept = "simplifying it left nothing (kept whole)";
            } else {
                // compact: the vertices no triangle keeps are dropped, each kept one carried whole
                // (place: every source vertex's place in the new buffer, or ~0u; byte-equal source
                // vertices share one place -- they were welded into one)
                std::vector<std::uint32_t> fetch(vertex_count, ~0u);
                const std::size_t used = meshopt_optimizeVertexFetchRemap(fetch.data(), less.data(), got, vertex_count);
                std::vector<Vertex> vertices(used);
                for (std::size_t w = 0; w < vertex_count; ++w)
                    if (fetch[w] != ~0u)
                        vertices[fetch[w]] = welded.vertices[w];
                std::vector<std::uint32_t> indices(got);
                for (std::size_t k = 0; k < got; ++k)
                    indices[k] = fetch[less[k]];
                done.place.resize(mesh.vertices.size());
                for (std::size_t v = 0; v < mesh.vertices.size(); ++v)
                    done.place[v] = fetch[welded.of[v]];
                mesh.vertices = std::move(vertices);
                mesh.indices = std::move(indices);
            }
        }
        done.vertices_after = mesh.vertices.size();
        done.triangles_after = mesh.indices.size() / 3U;
        vertices_after += done.vertices_after;
        triangles_after += done.triangles_after;
        if (std::strcmp(done.kept, "simplified") == 0)
            ++simplified;
        else if (std::strncmp(done.kept, "static", 6) == 0)
            ++statics;
        else if (std::strcmp(done.kept, "under 300 triangles") == 0)
            ++tiny;
        else
            ++others;
        if (report != nullptr)
            report->meshes.push_back(std::move(done));
    }
    khdays_log("models: %s: mod_lod %d: %zu vertices %zu triangles -> %zu vertices %zu triangles "
               "(%zu of %zu meshes simplified; %zu static, %zu under 300 triangles, %zu left as they are)",
               name.c_str(), percent, vertices_before, triangles_before, vertices_after, triangles_after, simplified,
               model.meshes.size(), statics, tiny, others);
}

} // namespace khdays::model_parts
