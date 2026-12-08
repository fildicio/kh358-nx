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
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <type_traits>
#include <unordered_map>
#include <vector>

#ifdef KHDAYS_SWITCH
extern "C" int khdays_switch_mod_lod(void);  /* profile_switch.c: settings.ini mod_lod */
extern "C" int khdays_switch_mod_weld(void); /* profile_switch.c: settings.ini mod_weld */
extern "C" int khdays_switch_mod_lod_rooms(void); /* profile_switch.c: settings.ini mod_lod_rooms */
#endif

namespace khdays::model_parts {

namespace {

using Vertex = khdays::assets::NeutralVertex;
static_assert(std::is_trivially_copyable<Vertex>::value, "the weld carries vertices by bytes");
static_assert(sizeof(Vertex) == 68, "NeutralVertex: position, texcoord, colour, normal, joints, weights");

// The harness's (tools/tests/mod_lod_test.cpp) overrides of the settings; 0: the setting alone says.
int override_percent = 0;
int override_weld = 0;
int override_rooms = 0;

// A vertex's 68 bytes as 17 words, hashed for the weld's table (equality is still the bytes' own).
std::uint32_t vertex_hash(const Vertex &v)
{
    static_assert(sizeof(Vertex) % 4 == 0, "the weld hashes whole words");
    std::uint32_t words[sizeof(Vertex) / 4];
    std::memcpy(words, &v, sizeof(Vertex));
    std::uint32_t h = 0x811c9dc5U;
    for (const std::uint32_t w : words) {
        h ^= w;
        h *= 0x01000193U;
        h ^= h >> 15;
    }
    return h;
}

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

// mod_lod_rooms' bounds: the most a room's surface may move (a share of the room's extent), and what
// a drift of each attribute is worth against it -- a collapse whose weighed error passes `error` is
// refused, so these are the largest changes a collapse can make alone.
constexpr float kRoomError = 0.0005F;      // of the room's extent
constexpr float kRoomTexels = 0.5F;        // half a texel of the texture's own size
constexpr float kRoomColour = 4.0F / 255;  // four steps of a vertex colour channel
constexpr float kRoomNormal = 0.05F;       // a normal turned ~3 degrees
// The attribute weights' factor over the whole-mesh rate above: the attribute error is area-weighted, so
// a drift of `tolerance` across a triangle 1/1000 of the mesh is still worth `error`. Measured on Twilight
// Town's rooms (tools/tests/mod_lod_test.cpp's picture check: every corner and triangle middle kept within
// 2 texels, 10 colour steps, 0.25 of a normal): x1 let texels drift by ~250, x100 by ~120, x1000 none.
constexpr float kRoomStrict = 1000.0F;

// One static room mesh simplified under `bounds` (see apply_mod_lod_rooms); the kept vertices are
// source vertices whole. `place`: each source vertex's place in the new buffer, ~0u dropped. Returns
// LodMesh::kept.
const char *simplify_room_mesh(Mesh &mesh, const RoomLodBounds &bounds, std::vector<std::uint32_t> &place)
{
    // welded first (byte-equal vertices only; see the file's head): a no-op when mod_weld ran
    std::vector<Vertex> vertices = mesh.vertices;
    std::vector<std::uint32_t> indices = mesh.indices, welded_of;
    const bool welded = weld_vertices(vertices, indices, &welded_of);
    const std::size_t count = vertices.size();
    // meshoptimizer measures positions in the mesh's own extent (its rescalePositions) and attributes as
    // they are, but weighs an attribute's error by the area it spans (quadricFromAttributes), unnormalised:
    // (error / extent) / tolerance makes a drift of `tolerance` cost `error` only across the whole mesh,
    // and a small triangle's drift ~1/size times more. kRoomStrict closes that gap (see its note).
    std::array<float, 3> low = vertices.front().position, high = low;
    for (const Vertex &v : vertices)
        for (std::size_t a = 0; a < 3; ++a) {
            low[a] = std::min(low[a], v.position[a]);
            high[a] = std::max(high[a], v.position[a]);
        }
    const float extent = std::max({high[0] - low[0], high[1] - low[1], high[2] - low[2]});
    if (!(extent > 0.0F) || !(bounds.error > 0.0F))
        return "no extent to measure an error in";
    constexpr std::size_t kAttributes = 9; // u v (texels), r g b a (0..1), the unit normal
    std::vector<float> attributes(count * kAttributes);
    for (std::size_t i = 0; i < count; ++i) {
        const Vertex &v = vertices[i];
        float *a = &attributes[i * kAttributes];
        a[0] = v.texcoord[0];
        a[1] = v.texcoord[1];
        for (std::size_t c = 0; c < 4; ++c)
            a[2 + c] = static_cast<float>(v.color[c]) / 255.0F;
        const float length = std::sqrt(v.normal[0] * v.normal[0] + v.normal[1] * v.normal[1] + v.normal[2] * v.normal[2]);
        for (std::size_t c = 0; c < 3; ++c)
            a[6 + c] = length > 0.0F ? v.normal[c] / length : 0.0F;
    }
    const float unit = kRoomStrict * bounds.error / extent;
    const float weights[kAttributes] = {unit / bounds.texels, unit / bounds.texels, unit / bounds.colour,
                                        unit / bounds.colour, unit / bounds.colour, unit / bounds.colour,
                                        unit / bounds.normal, unit / bounds.normal, unit / bounds.normal};
    std::vector<std::uint32_t> less(indices.size());
    const std::size_t got = meshopt_simplifyWithAttributes(
        less.data(), indices.data(), indices.size(), &vertices.front().position.front(), count, sizeof(Vertex),
        attributes.data(), kAttributes * sizeof(float), weights, kAttributes, nullptr, 0, bounds.error,
        meshopt_SimplifyLockBorder | meshopt_SimplifyErrorAbsolute, nullptr);
    if (got >= indices.size())
        return "the bounds kept it whole";
    if (got < 3U)
        return "simplifying it left nothing (kept whole)";
    // compact as apply_mod_lod does: the dropped vertices out, the kept ones carried whole
    std::vector<std::uint32_t> fetch(count, ~0u);
    const std::size_t used = meshopt_optimizeVertexFetchRemap(fetch.data(), less.data(), got, count);
    std::vector<Vertex> kept(used);
    for (std::size_t w = 0; w < count; ++w)
        if (fetch[w] != ~0u)
            kept[fetch[w]] = vertices[w];
    std::vector<std::uint32_t> drawn(got);
    for (std::size_t k = 0; k < got; ++k)
        drawn[k] = fetch[less[k]];
    place.assign(mesh.vertices.size(), ~0u);
    for (std::size_t v = 0; v < mesh.vertices.size(); ++v) {
        const std::uint32_t at = welded ? welded_of[v] : static_cast<std::uint32_t>(v);
        place[v] = at == ~0u ? ~0u : fetch[at];
    }
    mesh.vertices = std::move(kept);
    mesh.indices = std::move(drawn);
    return "simplified";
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

int mod_weld_on(void)
{
    if (override_weld != 0)
        return override_weld > 0 ? 1 : 0;
#ifdef KHDAYS_SWITCH
    return khdays_switch_mod_weld();
#else
    return 0; /* the setting is the Switch's; other builds weld nothing on their own */
#endif
}

void mod_weld_set(int on)
{
    override_weld = on;
}

bool weld_vertices(std::vector<Vertex> &vertices, std::vector<std::uint32_t> &indices, std::vector<std::uint32_t> *place)
{
    const std::size_t count = vertices.size();
    if (count == 0 || indices.empty() || count >= 0xffffffffU)
        return false;
    for (const std::uint32_t index : indices)
        if (index >= count)
            return false; // a broken mesh is left exactly as it came
    // open addressing over the welded vertices (their numbers, ~0u empty), at most half full
    std::size_t size = 16;
    while (size < count * 2)
        size <<= 1;
    std::vector<std::uint32_t> table(size, ~0u);
    std::vector<std::uint32_t> remap(count, ~0u); // each source vertex's welded one
    std::vector<std::uint32_t> kept;              // each welded vertex's first source vertex
    kept.reserve(count);
    for (const std::uint32_t index : indices) {
        if (remap[index] != ~0u)
            continue;
        const Vertex &v = vertices[index];
        std::size_t at = vertex_hash(v) & (size - 1);
        while (table[at] != ~0u && std::memcmp(&vertices[kept[table[at]]], &v, sizeof(Vertex)) != 0)
            at = (at + 1) & (size - 1);
        if (table[at] == ~0u) {
            table[at] = static_cast<std::uint32_t>(kept.size());
            kept.push_back(index);
        }
        remap[index] = table[at];
    }
    if (kept.size() == count)
        return false; // nothing merged, nothing dropped: already welded, left untouched
    std::vector<Vertex> welded(kept.size());
    for (std::size_t w = 0; w < kept.size(); ++w)
        welded[w] = vertices[kept[w]];
    for (std::uint32_t &index : indices)
        index = remap[index];
    vertices = std::move(welded);
    if (place != nullptr)
        *place = std::move(remap);
    return true;
}

void apply_mod_weld(Model &model, const std::string &name, WeldReport *report)
{
    std::size_t before = 0, after = 0, welded = 0;
    for (Mesh &mesh : model.meshes) {
        WeldMesh done;
        done.vertices_before = mesh.vertices.size();
        // hide_mesh's emptied meshes (no triangles) keep their vertices, as hide_mesh leaves them
        if (!mesh.indices.empty() && weld_vertices(mesh.vertices, mesh.indices, &done.place))
            ++welded;
        done.vertices_after = mesh.vertices.size();
        before += done.vertices_before;
        after += done.vertices_after;
        if (report != nullptr)
            report->meshes.push_back(std::move(done));
    }
    khdays_log("models: %s: mod_weld: %zu vertices -> %zu (%zu of %zu meshes welded; triangles as they were)",
               name.c_str(), before, after, welded, model.meshes.size());
}

int mod_lod_rooms_on(void)
{
    if (override_rooms != 0)
        return override_rooms > 0 ? 1 : 0;
#ifdef KHDAYS_SWITCH
    return khdays_switch_mod_lod_rooms();
#else
    return 0; /* the setting is the Switch's; other builds simplify nothing on their own */
#endif
}

void mod_lod_rooms_set(int on)
{
    override_rooms = on;
}

bool lod_room_name(const std::string &name)
{
    return name.rfind("mi/wd/", 0) == 0;
}

RoomLodBounds room_lod_bounds(const Model &model)
{
    std::array<float, 3> low{0.0F, 0.0F, 0.0F}, high{0.0F, 0.0F, 0.0F};
    bool any = false;
    for (const Mesh &mesh : model.meshes)
        for (const Vertex &v : mesh.vertices)
            for (std::size_t a = 0; a < 3; ++a) {
                low[a] = any ? std::min(low[a], v.position[a]) : v.position[a];
                high[a] = any ? std::max(high[a], v.position[a]) : v.position[a];
                any = a == 2 ? true : any;
            }
    const float extent = std::max({high[0] - low[0], high[1] - low[1], high[2] - low[2]});
    RoomLodBounds bounds;
    bounds.error = extent * kRoomError;
    bounds.texels = kRoomTexels;
    bounds.colour = kRoomColour;
    bounds.normal = kRoomNormal;
    return bounds;
}

void apply_mod_lod_rooms(Model &model, const std::string &name, LodReport *report)
{
    if (!lod_room_name(name))
        return;
    const RoomLodBounds bounds = room_lod_bounds(model);
    std::size_t vertices_before = 0, vertices_after = 0, triangles_before = 0, triangles_after = 0;
    std::size_t simplified = 0, skipped = 0;
    for (Mesh &mesh : model.meshes) {
        LodMesh done;
        done.vertices_before = mesh.vertices.size();
        done.triangles_before = mesh.indices.size() / 3U;
        done.kept = "simplified";
        vertices_before += done.vertices_before;
        triangles_before += done.triangles_before;
        if (mesh.sky != 0)
            done.kept = "a sky mesh: painted round the camera";
        else if (mesh.shadow_sprite)
            done.kept = "a shadow sprite: its shape is the shadow's";
        else if (mesh.translucent)
            done.kept = "translucent: what shows through it is its shape's";
        else if (mesh.indices.empty() || mesh.vertices.empty())
            done.kept = "no triangles (hide_mesh kept its vertices)";
        else if (done.triangles_before < kRoomLeastTriangles)
            done.kept = "under 32 triangles";
        else if (skinned(mesh, model.joints.size()))
            done.kept = "skinned (mod_lod's)";
        else
            done.kept = simplify_room_mesh(mesh, bounds, done.place);
        done.vertices_after = mesh.vertices.size();
        done.triangles_after = mesh.indices.size() / 3U;
        vertices_after += done.vertices_after;
        triangles_after += done.triangles_after;
        if (std::strcmp(done.kept, "simplified") == 0)
            ++simplified;
        else
            ++skipped;
        if (report != nullptr)
            report->meshes.push_back(std::move(done));
    }
    khdays_log("models: %s: mod_lod_rooms: %zu vertices %zu triangles -> %zu vertices %zu triangles "
               "(%zu of %zu meshes simplified, %zu left as they are; error %.4g units, %.2g texels)",
               name.c_str(), vertices_before, triangles_before, vertices_after, triangles_after, simplified,
               model.meshes.size(), skipped, static_cast<double>(bounds.error), static_cast<double>(bounds.texels));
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
