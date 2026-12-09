// mod_lod (settings.ini) proved on the host against real mod models: roxas_b_h.mdlx (a KH2 model, the
// coat Roxas) and an HD Keyblade's .gltf are built through the same code the Switch runs at load
// (model_load.cpp's finish_load -> model_lod.cpp's apply_mod_lod) with the setting off, 75 and 50,
// and what comes out is checked against the contract that makes the LOD safe to draw:
//
// - with mod_lod off the built model is byte-identical to one built with no LOD at all (the setting
//   changes nothing when it is off), and the load is deterministic;
// - every index of every simplified mesh is a valid vertex;
// - every vertex the remap kept carries every attribute of its source vertex, byte for byte
//   (position, texcoord, colour, normal, joints, weights -- the whole NeutralVertex): byte-equal
//   vertices are welded first (the loader's meshes are unwelded; model_lod.cpp's head says why) and
//   meshoptimizer only drops and rewires vertices, never rewrites one;
// - the game's own call site (the LOD run inside finish_load) produces exactly what the checked call
//   produces (apply_mod_lod with the report captured);
// - a sabotaged remap (an off-by-one) is caught by the same check: the check is not vacuous.
//
// mod_weld (model_lod.cpp apply_mod_weld) on the same models and on four Twilight Town rooms (tt_02,
// tt_03, tt_06_1, tt_08_1): every triangle's corners, in order, byte for byte the unwelded build's;
// no two vertices left byte-equal and none unnamed; the game's call site equal to the checked call;
// a second pass a no-op (an offline-welded mod); the weld's time printed. Three sabotages (a corner
// naming its neighbour, a dropped UV, the unwelded buffer itself) must be caught.
//
// mod_lod_rooms (model_lod.cpp apply_mod_lod_rooms) on the same models, each under its game name
// (mi/wd/... for a room): the game's call site equal to the checked call; a model that is no room
// untouched; for a room, every simplified mesh's kept vertices its sources' whole, its open-border
// vertices all drawn, and the picture kept -- every source corner and triangle middle shown by a drawn
// triangle within twice the error, 2 texels, 10 colour steps and 0.25 of a normal. The position-only
// ceiling (the picture ignored) is printed beside it, and what a distance LOD's far level could reach (half
// the triangles asked, 10x and 400x the error, borders locked: 72-87% of Twilight Town's rooms are left, so
// no far level was built -- the rooms are many small meshes whose open borders hold most vertices). Four
// sabotages (an off-by-one remap, a UV moved 8 texels, a careless position-only simplify with free borders --
// its picture and its borders) must be caught.
//
// What is simplified and what is skipped, and why, is printed per mesh (model_lod.cpp's rules: only
// skinned meshes of 300 triangles or more; rooms' and other static meshes, sky meshes, shadow
// sprites and tiny meshes stay as they are), with each model's and the totals' vertex and triangle
// counts before and after -- the skin cost (models.cpp's skin_vertices) is per vertex, so the vertex
// count is the saving.
//
// Build (macOS/Linux; the same sources the Switch build links, the DS side and the textures stubbed
// as port/tools/replay_game_stubs.cpp stubs them for khdays-secondary-replay -- the textures
// themselves are what tools/tests/gltf_textures_test.cpp settles):
//   DEPS=/tmp/mod_lod_deps
//   mkdir -p $DEPS
//   curl -fsSL https://raw.githubusercontent.com/ufbx/ufbx/26a482ae66871d7de36eb722aa060bce95bce274/ufbx.h \
//       -o $DEPS/ufbx.h   # ufbx v0.23.1, the commit THIRD_PARTY_NOTICES.md records
//   curl -fsSL https://raw.githubusercontent.com/ufbx/ufbx/26a482ae66871d7de36eb722aa060bce95bce274/ufbx.c \
//       -o $DEPS/ufbx.c
//   curl -fsSL https://raw.githubusercontent.com/jkuhlmann/cgltf/85cd62382dfea638278962690cf515023f33ed00/cgltf.h \
//       -o $DEPS/cgltf.h
//   curl -fsSL https://raw.githubusercontent.com/nothings/stb/2c980bb59875b0d32144a71867fbdebb2f77cd20/stb_image.h \
//       -o $DEPS/stb_image.h
//   cc -std=c11 -c -I port -I port/host/switch/include -include khdays_gcc.h \
//      port/gfx/mips.c port/runtime/core/phases.c port/gpu/vram_map.c $DEPS/ufbx.c
//   c++ -std=c++20 -O1 -I assets/include -I port -I port/host/switch/include \
//       -I port/runtime/mods -I port/runtime/mods/secondary -I build/port/gen-nx -I $DEPS \
//       -include khdays_gcc.h \
//       tools/tests/mod_lod_test.cpp \
//       port/runtime/mods/model_load.cpp port/runtime/mods/model_lod.cpp port/runtime/mods/import_cache.cpp \
//       port/runtime/mods/model_bones.cpp port/runtime/mods/model_kh2_motions.cpp \
//       port/runtime/mods/model_own_skeleton.cpp port/runtime/mods/model_hands.cpp \
//       port/runtime/mods/model_stance.cpp port/runtime/mods/face.cpp port/runtime/mods/models.cpp \
//       port/runtime/mods/room_animation.cpp port/runtime/mods/room_preload.cpp \
//       port/runtime/mods/secondary/config.cpp port/runtime/mods/secondary/rig.cpp \
//       port/runtime/mods/secondary/collision.cpp port/runtime/mods/secondary/solver.cpp \
//       port/runtime/mods/secondary/actor.cpp port/runtime/mods/secondary/days_environment.cpp \
//       port/runtime/mods/secondary/model_link.cpp \
//       assets/src/gltf.cpp assets/src/fbx.cpp assets/src/image.cpp assets/src/dds.cpp \
//       assets/src/kh2_mdlx.cpp assets/src/kh2_map.cpp assets/src/kh2_bar.cpp \
//       assets/src/kh2_motion.cpp assets/src/animation.cpp assets/src/mesh.cpp \
//       third_party/meshoptimizer/src/simplifier.cpp \
//       third_party/meshoptimizer/src/vfetchoptimizer.cpp \
//       port/tools/replay_game_stubs.cpp \
//       mips.o phases.o vram_map.o ufbx.o -o /tmp/mod_lod_test
//   /tmp/mod_lod_test [mods-root] [model ...]
// Exit 0: every check held (and the sabotage was caught). The default models are the HD PACK's
// roxas_b_h.mdlx, the HD Keyblades' ro_w01100.gltf and the Twilight Town rooms above under the
// mods-root given (the game's data/mods, or a package's sdmc/switch/khdays/mods).

#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "runtime/mods/model_lod.h"
#include "runtime/mods/model_parts.h"
#include "../../third_party/meshoptimizer/src/meshoptimizer.h"

namespace fs = std::filesystem;
using khdays::assets::NeutralVertex;
using khdays::model_parts::LodMesh;
using khdays::model_parts::LodReport;
using khdays::model_parts::Mesh;
using khdays::model_parts::Model;

// --- the game's and the host's side the closure calls and the tests do not care about ----------
// (port/tools/replay_game_stubs.cpp already stubs the rest of it; these are the texture and origin
// paths -- the textures themselves are what tools/tests/gltf_textures_test.cpp settles.)
extern "C" {
#include "gfx/g3d.h"
#include "gpu/texdecode.h"
#include "gpu/vram_map.h"
#include "host/render/png_io.h"
#include "runtime/core/origin.h"
#include "runtime/core/split.h"
#include "runtime/core/vram.h"
#include "runtime/display/texture_banks.h"
#include "runtime/mods/names.h"
#include "runtime/mods/textures.h"
#include <windows.h>

int khdays_textures_add_kbc(const char *, const char *, int, int, int, int)
{
    return -1; // no .kbc in the test (tools/tests/gltf_textures_test.cpp settles the textures)
}
const KhdaysTextureReplacement *khdays_textures_replacement(int)
{
    return nullptr;
}
void log_present(const char *, ...) {} // present.log's lines: the test's are on stdout
const KhdaysVramPages *khdays_vram_pages(void)
{
    return nullptr; // nothing is mapped (vram.h: the hardware reads zero there)
}
const u8 *khdays_vram_bank(int)
{
    return nullptr;
}
uint8_t *khdays_png_read(const char *, int *, int *, const char **error)
{
    if (error != nullptr)
        *error = "no PNG in the test";
    return nullptr;
}
uint8_t *khdays_png_read_memory(const uint8_t *, int, int *, int *, const char **error)
{
    if (error != nullptr)
        *error = "no PNG in the test";
    return nullptr;
}
void khdays_png_free(uint8_t *) {}
const char *khdays_png_write(const char *, const uint8_t *, int, int)
{
    return "no PNG in the test";
}
const char *khdays_png_write_indexed(const char *, const uint8_t *, int, int, const uint8_t *, int, int)
{
    return "no PNG in the test";
}
void khdays_png_preload(const char *) {}
int khdays_names_texture(const char *, u32, int, const char *, u32, char *, int)
{
    return 0;
}
int khdays_names_world_models(const char *, void (*)(void *, const char *, const char *, u32), void *)
{
    return 0; // room_preload's enumeration: no ROM in the test
}
u32 khdays_origin_bank_changes(int)
{
    return 0;
}
int khdays_origin_of_bank(int, u32, const char **file, u32 *file_offset, u32 *run)
{
    if (file != nullptr)
        *file = nullptr;
    if (file_offset != nullptr)
        *file_offset = 0;
    if (run != nullptr)
        *run = 0;
    return 0;
}
// the work split and the task API: nothing else runs in the test, so a posted task runs here and
// now (split.c's own contract outside the Switch: "a task runs where it is posted")
void khdays_split(KhdaysSplitFn fn, void *ctx, int n, int grain)
{
    (void)grain;
    if (fn != nullptr && n > 0)
        fn(ctx, 0, n);
}
int khdays_tasks_later(void)
{
    return 0;
}
unsigned long long khdays_task_post(KhdaysTaskFn fn, void *ctx)
{
    if (fn != nullptr)
        fn(ctx);
    return 1;
}
void khdays_task_wait(unsigned long long) {}
int khdays_task_done(unsigned long long)
{
    return 1;
}
void khdays_tex_decode(const KhdaysVramPages *, uint32_t, uint32_t, uint32_t *) {}
int32_t khdays_texture_banks_replacement(int32_t, uint32_t, uint32_t)
{
    return -1; // no replacement
}
uint64_t khdays_g3d_draw_fingerprint(void)
{
    return 0;
}
void khdays_g3d_lights(KhdaysG3dLights *out)
{
    std::memset(out, 0, sizeof *out);
}
int khdays_g3d_mod_skinned_ok(uint32_t, int, int, int)
{
    return 0;
}
int khdays_g3d_mod_skinned(int32_t, uint32_t, uint32_t, int32_t, int, float, float)
{
    return 0;
}
int khdays_g3d_mod_translucent(uint32_t, int)
{
    return 0;
}
int khdays_g3d_mod_skinned_keys(const KhdaysG3dClipVertex *, uint32_t, float *, float *)
{
    return 0;
}
uint32_t khdays_g3d_mod_past_sides(float, float, float, float, float)
{
    return 0;
}
int khdays_g3d_mod_skinned_inside(float, float, float, float, float, float)
{
    return 0;
}
int khdays_g3d_mod_skinned_guarded(float, float, float, float, float, float)
{
    return 0;
}
int khdays_g3d_mod_skinned_partial(KhdaysG3dClipVertex *, const unsigned char *, const uint32_t *, const uint32_t *,
                                   int32_t, int32_t, float, float, uint32_t, uint32_t, int32_t, int, int, int,
                                   KhdaysG3dModFullRow, void *, KhdaysG3dModPartial *)
{
    return 0;
}
int khdays_shadow_capturing(void)
{
    return 0;
}
void khdays_g3d_mod_viewport(float viewport[4])
{
    std::memset(viewport, 0, 4 * sizeof(float));
}
void khdays_g3d_replay_free(KhdaysG3dReplay *) {}
void khdays_g3d_replay_mark(KhdaysG3dReplay *) {}
int khdays_g3d_replay_take(KhdaysG3dReplay *)
{
    return 0;
}
int khdays_g3d_replay_put(const KhdaysG3dReplay *)
{
    return 0;
}
BOOL khdays_switch_query_performance_counter(LARGE_INTEGER *out)
{
    static unsigned long long now = 0;
    out->QuadPart = static_cast<LONGLONG>(now += 1000); // a monotonic stand-in, 1000 counts a call
    return 1;
}
BOOL khdays_switch_query_performance_frequency(LARGE_INTEGER *out)
{
    out->QuadPart = 10000000; // 100 ns a count, as Windows' own
    return 1;
}
DWORD khdays_switch_create_directory(const char *)
{
    return 1;
}
} // extern "C"

static int failures = 0;

static void failed(const char *model, const std::string &what)
{
    ++failures;
    std::printf("FAIL %s: %s\n", model, what.c_str());
}

// The built model's bytes: every mesh's whole vertex and index buffers (the NeutralVertex is
// plain data; every attribute rides in its bytes) with the counts and the scalars the LOD must
// not touch. Boxes and drawn_triangles are box_meshes's, computed from the meshes -- left out
// here, settled by the call's place in finish_load instead (before box_meshes).
static std::vector<unsigned char> snapshot(const Model &model)
{
    std::vector<unsigned char> bytes;
    const auto put = [&bytes](const void *p, std::size_t n) {
        const auto *b = static_cast<const unsigned char *>(p);
        bytes.insert(bytes.end(), b, b + n);
    };
    const std::size_t meshes = model.meshes.size(), joints = model.joints.size();
    put(&meshes, sizeof meshes);
    put(&joints, sizeof joints);
    for (const Mesh &mesh : model.meshes) {
        const std::size_t vertices = mesh.vertices.size(), indices = mesh.indices.size();
        put(&vertices, sizeof vertices);
        put(&indices, sizeof indices);
        if (vertices != 0)
            put(mesh.vertices.data(), vertices * sizeof(NeutralVertex));
        if (indices != 0)
            put(mesh.indices.data(), indices * sizeof(std::uint32_t));
        put(&mesh.kh2_part, sizeof mesh.kh2_part);
        put(&mesh.limit, sizeof mesh.limit);
        put(&mesh.sky, sizeof mesh.sky);
        put(&mesh.translucent, sizeof mesh.translucent);
        put(&mesh.shadow_sprite, sizeof mesh.shadow_sprite);
        put(&mesh.double_sided, sizeof mesh.double_sided);
        put(&mesh.tex_w, sizeof mesh.tex_w);
        put(&mesh.tex_h, sizeof mesh.tex_h);
        put(&mesh.cutoff, sizeof mesh.cutoff);
    }
    return bytes;
}

// Whether two meshes' geometry is the same bytes: the vertex and index buffers carry every
// attribute (the NeutralVertex is plain data).
static bool same_bytes(const Mesh &a, const Mesh &b)
{
    return a.vertices.size() == b.vertices.size() && a.indices.size() == b.indices.size() &&
           (a.vertices.empty() ||
            std::memcmp(a.vertices.data(), b.vertices.data(), a.vertices.size() * sizeof(NeutralVertex)) == 0) &&
           (a.indices.empty() ||
            std::memcmp(a.indices.data(), b.indices.data(), a.indices.size() * sizeof(std::uint32_t)) == 0);
}

// The remap's contract, checked against the meshes as they were built at off: every kept vertex's
// whole NeutralVertex is its source's, byte for byte, and every index names a kept vertex. `place`
// is LodMesh::place (each old vertex's place in the new buffer, ~0u dropped); passing a broken one
// (the sabotage) must make this return problems.
static std::size_t check_remap(const Mesh &was, const Mesh &now, const std::vector<std::uint32_t> &place)
{
    std::size_t problems = 0;
    for (std::size_t i = 0; i < was.vertices.size(); ++i) {
        const std::uint32_t at = i < place.size() ? place[i] : ~0u;
        if (at == ~0u)
            continue;
        if (at >= now.vertices.size() ||
            std::memcmp(&now.vertices[at], &was.vertices[i], sizeof(NeutralVertex)) != 0)
            ++problems;
    }
    for (const std::uint32_t index : now.indices)
        if (index >= now.vertices.size())
            ++problems;
    return problems;
}

// The triangles' wiring, re-derived here: the source welded byte by byte, meshoptimizer run with
// model_lod.cpp's own arguments (deterministic), and every corner of every drawn triangle compared,
// byte for byte, with the vertex the simplifier chose for it. check_remap proves each kept vertex is
// its source's; this proves each triangle joins the right ones (a shifted index list passes the
// first and fails this).
static std::size_t check_triangles(const Mesh &was, const Mesh &now, int percent)
{
    std::map<std::string, std::uint32_t> seen;
    std::vector<NeutralVertex> welded;
    std::vector<std::uint32_t> indices;
    std::vector<std::uint32_t> of(was.vertices.size());
    for (std::size_t v = 0; v < was.vertices.size(); ++v) {
        const std::string key(reinterpret_cast<const char *>(&was.vertices[v]), sizeof(NeutralVertex));
        const auto it = seen.emplace(key, static_cast<std::uint32_t>(welded.size()));
        if (it.second)
            welded.push_back(was.vertices[v]);
        of[v] = it.first->second;
    }
    for (const std::uint32_t index : was.indices)
        indices.push_back(of[index]);
    const std::size_t target = (was.indices.size() / 3U * static_cast<std::size_t>(percent) / 100U) * 3U;
    std::vector<std::uint32_t> less(indices.size());
    less.resize(meshopt_simplify(less.data(), indices.data(), indices.size(), &welded.front().position.front(),
                                 welded.size(), sizeof(NeutralVertex), target, 0.01F,
                                 meshopt_SimplifyLockBorder));
    if (less.size() != now.indices.size())
        return less.size() > now.indices.size() ? less.size() - now.indices.size() : now.indices.size() - less.size();
    std::size_t problems = 0;
    for (std::size_t k = 0; k < less.size(); ++k)
        if (now.indices[k] >= now.vertices.size() ||
            std::memcmp(&now.vertices[now.indices[k]], &welded[less[k]], sizeof(NeutralVertex)) != 0)
            ++problems;
    return problems;
}

// One model, one setting: built through the game's call site and through the checked call (the
// report captured), the two compared, the checks run and the sabotage attempted.
static void one(const std::string &name, const std::string &path, int percent)
{
    const char *model = name.c_str();
    // the game's call site: finish_load runs apply_mod_lod itself, on the worker as the Switch does
    khdays::model_parts::mod_lod_set(percent);
    std::unique_ptr<Model> gamed = khdays::model_parts::load(name, path, nullptr, 0);
    if (!gamed) {
        failed(model, "the model did not build at all");
        return;
    }
    const std::vector<unsigned char> built = snapshot(*gamed);
    // the same load with the LOD run here, its report in hand
    khdays::model_parts::mod_lod_set(0);
    std::unique_ptr<Model> checked = khdays::model_parts::load(name, path, nullptr, 0);
    if (!checked) {
        failed(model, "the model did not build (checked run)");
        return;
    }
    std::unique_ptr<Model> was = khdays::model_parts::load(name, path, nullptr, 0); // the meshes as authored
    LodReport report;
    khdays::model_parts::apply_mod_lod(*checked, name, percent, &report);
    if (snapshot(*checked) != built)
        failed(model, "the game's call site and the checked call disagree");
    if (report.meshes.size() != was->meshes.size()) {
        failed(model, "the report's mesh count is not the model's");
        return;
    }
    std::size_t vertices_before = 0, vertices_after = 0, triangles_before = 0, triangles_after = 0;
    for (std::size_t i = 0; i < report.meshes.size(); ++i) {
        const LodMesh &lod = report.meshes[i];
        const Mesh &source = was->meshes[i], &now = checked->meshes[i];
        vertices_before += lod.vertices_before;
        vertices_after += lod.vertices_after;
        triangles_before += lod.triangles_before;
        triangles_after += lod.triangles_after;
        std::printf("  mesh %zu: %zu vertices %zu triangles -> %zu vertices %zu triangles (%s)\n", i,
                    lod.vertices_before, lod.triangles_before, lod.vertices_after, lod.triangles_after, lod.kept);
        if (std::strcmp(lod.kept, "simplified") == 0) {
            const std::size_t problems = check_remap(source, now, lod.place);
            if (problems != 0)
                failed(model, "mesh " + std::to_string(i) + ": " + std::to_string(problems) +
                                  " remapped vertices or indices did not carry");
            if (const std::size_t wrong = check_triangles(source, now, percent); wrong != 0)
                failed(model, "mesh " + std::to_string(i) + ": " + std::to_string(wrong) +
                                  " triangle corners are not the simplifier's");
            // the sabotage: the same check on a remap broken off by one must find it
            std::vector<std::uint32_t> broken = lod.place;
            for (std::uint32_t &at : broken)
                if (at != ~0u)
                    ++at;
            const std::size_t caught = check_remap(source, now, broken);
            if (caught == 0)
                failed(model, "mesh " + std::to_string(i) + ": the check did not catch an off-by-one remap");
            else
                std::printf("    sabotage: an off-by-one remap caught (%zu mismatches)\n", caught);
        } else if (!same_bytes(source, now)) {
            failed(model, "mesh " + std::to_string(i) + ": a skipped mesh changed");
        }
    }
    std::printf("  total: %zu vertices %zu triangles -> %zu vertices %zu triangles\n", vertices_before,
                triangles_before, vertices_after, triangles_after);
}

// mod_weld: a mesh's triangles, corner by corner, against the same mesh as the loader built it: each
// corner's whole NeutralVertex byte for byte (position, texcoord, colour, normal, joints, weights) and
// in the same triangle order. Returns the corners that differ (a count mismatch counts them all).
static std::size_t check_corners(const Mesh &was, const Mesh &now)
{
    if (was.indices.size() != now.indices.size())
        return std::max(was.indices.size(), now.indices.size());
    std::size_t problems = 0;
    for (std::size_t k = 0; k < now.indices.size(); ++k)
        if (now.indices[k] >= now.vertices.size() || was.indices[k] >= was.vertices.size() ||
            std::memcmp(&now.vertices[now.indices[k]], &was.vertices[was.indices[k]], sizeof(NeutralVertex)) != 0)
            ++problems;
    return problems;
}

// Whether the weld did its job: no two vertices byte-equal, none that no triangle names.
static std::size_t check_welded(const Mesh &now)
{
    std::size_t problems = 0;
    std::map<std::string, int> seen;
    for (const NeutralVertex &v : now.vertices)
        if (!seen.emplace(std::string(reinterpret_cast<const char *>(&v), sizeof v), 0).second)
            ++problems;
    std::vector<char> named(now.vertices.size(), 0);
    for (const std::uint32_t index : now.indices)
        if (index < named.size())
            named[index] = 1;
    for (const char n : named)
        problems += n == 0 ? 1U : 0U;
    return problems;
}

static double ms_since(std::chrono::steady_clock::time_point began)
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
}

// mod_weld on one model: the game's call site against the checked call, every mesh's corners against
// the unwelded build, the weld's own result (distinct, all named), a second pass a no-op, and three
// sabotages that must be caught.
static void weld_one(const std::string &name, const std::string &path)
{
    const char *model = name.c_str();
    khdays::model_parts::mod_lod_set(0);
    khdays::model_parts::mod_weld_set(0);
    std::unique_ptr<Model> was = khdays::model_parts::load(name, path, nullptr, 0); // as the loader builds it
    khdays::model_parts::mod_weld_set(1);
    std::unique_ptr<Model> gamed = khdays::model_parts::load(name, path, nullptr, 0); // finish_load welds
    khdays::model_parts::mod_weld_set(0);
    std::unique_ptr<Model> checked = khdays::model_parts::load(name, path, nullptr, 0);
    if (!was || !gamed || !checked) {
        failed(model, "the model did not build at all (weld)");
        return;
    }
    khdays::model_parts::WeldReport report;
    auto began = std::chrono::steady_clock::now();
    khdays::model_parts::apply_mod_weld(*checked, name, &report);
    const double first_ms = ms_since(began);
    const std::vector<unsigned char> welded = snapshot(*checked);
    if (welded != snapshot(*gamed))
        failed(model, "weld: the game's call site and the checked call disagree");
    if (report.meshes.size() != was->meshes.size() || checked->meshes.size() != was->meshes.size()) {
        failed(model, "weld: the mesh count changed");
        return;
    }
    std::size_t v_before = 0, v_after = 0, triangles = 0, meshes_welded = 0, sabotaged = 0;
    for (std::size_t i = 0; i < was->meshes.size(); ++i) {
        const Mesh &source = was->meshes[i], &now = checked->meshes[i];
        v_before += source.vertices.size();
        v_after += now.vertices.size();
        triangles += now.indices.size() / 3U;
        meshes_welded += report.meshes[i].place.empty() ? 0U : 1U;
        if (const std::size_t wrong = check_corners(source, now); wrong != 0)
            failed(model, "weld: mesh " + std::to_string(i) + ": " + std::to_string(wrong) + " corners changed");
        if (!report.meshes[i].place.empty()) {
            if (const std::size_t wrong = check_welded(now); wrong != 0)
                failed(model, "weld: mesh " + std::to_string(i) + ": " + std::to_string(wrong) +
                                  " vertices duplicated or unnamed");
            if (const std::size_t wrong = check_remap(source, now, report.meshes[i].place); wrong != 0)
                failed(model, "weld: mesh " + std::to_string(i) + ": the place map does not carry");
        } else if (!same_bytes(source, now)) {
            failed(model, "weld: mesh " + std::to_string(i) + ": an untouched mesh changed");
        }
        // the sabotages, on the first welded mesh with two vertices or more: each must be caught
        if (sabotaged == 0 && !report.meshes[i].place.empty() && now.vertices.size() > 1) {
            ++sabotaged;
            Mesh broken = now; // a broken remap: one corner names its neighbour vertex
            broken.indices[0] = (broken.indices[0] + 1U) % static_cast<std::uint32_t>(broken.vertices.size());
            const std::size_t remap_caught = check_corners(source, broken);
            broken = now; // a dropped UV: one vertex's texcoord lost
            broken.vertices[broken.indices[0]].texcoord = {0.0F, 0.0F};
            if (now.vertices[now.indices[0]].texcoord == broken.vertices[broken.indices[0]].texcoord)
                broken.vertices[broken.indices[0]].texcoord[0] = 1.0F;
            const std::size_t uv_caught = check_corners(source, broken);
            const std::size_t unwelded_caught = check_welded(source); // the loader's own buffer: not welded
            std::printf("  weld sabotage (mesh %zu): broken remap %zu corners caught, dropped UV %zu corners "
                        "caught, unwelded buffer %zu duplicates caught\n",
                        i, remap_caught, uv_caught, unwelded_caught);
            if (remap_caught == 0 || uv_caught == 0 || unwelded_caught == 0)
                failed(model, "weld: a sabotage was not caught");
        }
    }
    // a second pass on welded meshes: nothing to merge, nothing touched (the offline-welded case)
    began = std::chrono::steady_clock::now();
    khdays::model_parts::WeldReport again;
    khdays::model_parts::apply_mod_weld(*checked, name, &again);
    const double second_ms = ms_since(began);
    if (snapshot(*checked) != welded)
        failed(model, "weld: a second pass changed a welded model");
    for (const auto &mesh : again.meshes)
        if (!mesh.place.empty())
            failed(model, "weld: a second pass welded again");
    std::printf("  mod_weld: %zu meshes (%zu welded), %zu triangles, %zu vertices -> %zu; %.2f ms, again %.2f ms\n",
                was->meshes.size(), meshes_welded, triangles, v_before, v_after, first_ms, second_ms);
}

// --- mod_lod_rooms -------------------------------------------------------------------------------

// What a point of the source surface shows: where it is and what it is painted with.
struct Sample {
    std::array<float, 3> at{};
    std::array<float, 2> uv{};
    std::array<float, 4> rgba{};
    std::array<float, 3> normal{};
};

static std::array<float, 3> unit(const std::array<float, 3> &n)
{
    const float l = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    return l > 0.0F ? std::array<float, 3>{n[0] / l, n[1] / l, n[2] / l} : std::array<float, 3>{0.0F, 0.0F, 0.0F};
}

// The point of a triangle's corners `a b c` blended by `w`.
static Sample blend(const NeutralVertex &a, const NeutralVertex &b, const NeutralVertex &c, const std::array<float, 3> &w)
{
    Sample s;
    for (std::size_t k = 0; k < 3; ++k)
        s.at[k] = a.position[k] * w[0] + b.position[k] * w[1] + c.position[k] * w[2];
    for (std::size_t k = 0; k < 2; ++k)
        s.uv[k] = a.texcoord[k] * w[0] + b.texcoord[k] * w[1] + c.texcoord[k] * w[2];
    for (std::size_t k = 0; k < 4; ++k)
        s.rgba[k] = (a.color[k] * w[0] + b.color[k] * w[1] + c.color[k] * w[2]) / 255.0F;
    const std::array<float, 3> na = unit(a.normal), nb = unit(b.normal), nc = unit(c.normal);
    for (std::size_t k = 0; k < 3; ++k)
        s.normal[k] = na[k] * w[0] + nb[k] * w[1] + nc[k] * w[2];
    return s;
}

// The triangle's point closest to `p`, as the corners' weights (Ericson, Real-Time Collision Detection 5.1.5).
static std::array<float, 3> closest(const std::array<float, 3> &p, const std::array<float, 3> &a,
                                    const std::array<float, 3> &b, const std::array<float, 3> &c)
{
    const auto sub = [](const std::array<float, 3> &x, const std::array<float, 3> &y) {
        return std::array<float, 3>{x[0] - y[0], x[1] - y[1], x[2] - y[2]};
    };
    const auto dot = [](const std::array<float, 3> &x, const std::array<float, 3> &y) {
        return x[0] * y[0] + x[1] * y[1] + x[2] * y[2];
    };
    const std::array<float, 3> ab = sub(b, a), ac = sub(c, a), ap = sub(p, a);
    const float d1 = dot(ab, ap), d2 = dot(ac, ap);
    if (d1 <= 0 && d2 <= 0)
        return {1, 0, 0};
    const std::array<float, 3> bp = sub(p, b);
    const float d3 = dot(ab, bp), d4 = dot(ac, bp);
    if (d3 >= 0 && d4 <= d3)
        return {0, 1, 0};
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0) {
        const float v = d1 / (d1 - d3);
        return {1 - v, v, 0};
    }
    const std::array<float, 3> cp = sub(p, c);
    const float d5 = dot(ab, cp), d6 = dot(ac, cp);
    if (d6 >= 0 && d5 <= d6)
        return {0, 0, 1};
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0) {
        const float w = d2 / (d2 - d6);
        return {1 - w, 0, w};
    }
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0) {
        const float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return {0, 1 - w, w};
    }
    const float denom = 1 / (va + vb + vc);
    const float v = vb * denom, w = vc * denom;
    return {1 - v - w, v, w};
}

// The picture check's tolerances: a source point is kept when a drawn triangle passes within `distance`
// of it and shows, there, its texcoord within `texels`, its colour within `colour` (a channel, 0..1) and
// its normal within `normal` (the unit normals' difference). Looser than the simplifier's own bounds (its
// error is a quadric's, summed over the planes a vertex lies on, not a point's distance) but tight enough
// to see: half a millimetre in a room metres wide, two texels, ten colour steps.
struct Tolerance {
    float distance, texels, colour, normal;
};

// How many points of the source mesh (every corner and every triangle's middle) the drawn mesh does not
// show within `tol`; `worst` the worst point's own measure (the least, over the triangles passing within
// the distance, of its largest share of a tolerance: <= 1 kept), for the log.
static std::size_t check_picture(const Mesh &was, const Mesh &now, const Tolerance &tol, float &worst)
{
    std::vector<Sample> points;
    for (std::size_t t = 0; t + 2 < was.indices.size(); t += 3) {
        const NeutralVertex &a = was.vertices[was.indices[t]], &b = was.vertices[was.indices[t + 1]],
                            &c = was.vertices[was.indices[t + 2]];
        points.push_back(blend(a, b, c, {1, 0, 0}));
        points.push_back(blend(a, b, c, {0, 1, 0}));
        points.push_back(blend(a, b, c, {0, 0, 1}));
        points.push_back(blend(a, b, c, {1.0F / 3, 1.0F / 3, 1.0F / 3}));
    }
    std::size_t missing = 0;
    worst = 0.0F;
    for (const Sample &p : points) {
        float best = 1e30F;
        for (std::size_t t = 0; t + 2 < now.indices.size(); t += 3) {
            const NeutralVertex &a = now.vertices[now.indices[t]], &b = now.vertices[now.indices[t + 1]],
                                &c = now.vertices[now.indices[t + 2]];
            const Sample q = blend(a, b, c, closest(p.at, a.position, b.position, c.position));
            float d = 0.0F;
            for (std::size_t k = 0; k < 3; ++k)
                d += (q.at[k] - p.at[k]) * (q.at[k] - p.at[k]);
            d = std::sqrt(d);
            if (d > tol.distance)
                continue;
            float share = d / tol.distance;
            for (std::size_t k = 0; k < 2; ++k)
                share = std::max(share, std::fabs(q.uv[k] - p.uv[k]) / tol.texels);
            for (std::size_t k = 0; k < 4; ++k)
                share = std::max(share, std::fabs(q.rgba[k] - p.rgba[k]) / tol.colour);
            float n = 0.0F;
            for (std::size_t k = 0; k < 3; ++k)
                n += (q.normal[k] - p.normal[k]) * (q.normal[k] - p.normal[k]);
            share = std::max(share, std::sqrt(n) / tol.normal);
            best = std::min(best, share);
        }
        worst = std::max(worst, best);
        missing += best > 1.0F ? 1U : 0U;
    }
    return missing;
}

// The source mesh's open-border vertices (on an edge only one triangle has, the edge's ends taken by
// position, as meshoptimizer takes them): where it meets the room's next mesh. Each must still be drawn:
// how many are not.
static std::size_t check_borders(const Mesh &was, const Mesh &now)
{
    std::map<std::array<float, 3>, std::uint32_t> at;
    std::vector<std::uint32_t> spot(was.vertices.size());
    for (std::size_t v = 0; v < was.vertices.size(); ++v)
        spot[v] = at.emplace(was.vertices[v].position, static_cast<std::uint32_t>(at.size())).first->second;
    std::map<std::pair<std::uint32_t, std::uint32_t>, int> edges;
    for (std::size_t t = 0; t + 2 < was.indices.size(); t += 3)
        for (std::size_t e = 0; e < 3; ++e) {
            const std::uint32_t a = spot[was.indices[t + e]], b = spot[was.indices[t + (e + 1) % 3]];
            ++edges[{std::min(a, b), std::max(a, b)}];
        }
    std::vector<char> border(at.size(), 0);
    for (const auto &[edge, count] : edges)
        if (count == 1)
            border[edge.first] = border[edge.second] = 1;
    // the drawn vertices' positions
    std::map<std::array<float, 3>, int> drawn;
    for (const std::uint32_t index : now.indices)
        drawn[now.vertices[index].position] = 1;
    std::size_t lost = 0;
    for (std::size_t v = 0; v < was.vertices.size(); ++v)
        if (border[spot[v]] != 0 && drawn.count(was.vertices[v].position) == 0)
            ++lost;
    return lost;
}

// Whether a mesh's vertices name more than one joint (model_lod.cpp's own rule: such a mesh is mod_lod's).
static bool skinned_mesh(const Mesh &mesh, std::size_t joints)
{
    std::uint32_t first = Mesh::kNoJoint;
    for (const NeutralVertex &v : mesh.vertices)
        for (std::size_t w = 0; w < 4; ++w) {
            if (v.weights[w] <= 0.0F || v.joints[w] >= joints)
                continue;
            if (first == Mesh::kNoJoint)
                first = v.joints[w];
            else if (v.joints[w] != first)
                return true;
        }
    return false;
}

// The game's name of a mod file: its path under graphics/, the extension off (mi/wd/wd_tt#14/mdl/tt_06_1).
static std::string game_name(const fs::path &path)
{
    const std::string p = path.generic_string();
    const std::size_t g = p.find("/graphics/");
    if (g == std::string::npos)
        return path.stem().string();
    return (fs::path(p.substr(g + 10)).parent_path() / path.stem()).generic_string();
}

// mod_lod_rooms on one model: the game's call site against the checked call; for a room, every
// simplified mesh's remap, borders and picture checked, and four sabotages that must be caught; for
// another model, nothing touched.
static void rooms_one(const fs::path &path)
{
    const std::string name = game_name(path);
    const char *model = name.c_str();
    khdays::model_parts::mod_lod_set(0);
    khdays::model_parts::mod_weld_set(-1);
    khdays::model_parts::mod_lod_rooms_set(-1);
    std::unique_ptr<Model> was = khdays::model_parts::load(name, path.string(), nullptr, 0);
    khdays::model_parts::mod_lod_rooms_set(1);
    std::unique_ptr<Model> gamed = khdays::model_parts::load(name, path.string(), nullptr, 0);
    khdays::model_parts::mod_lod_rooms_set(-1);
    std::unique_ptr<Model> checked = khdays::model_parts::load(name, path.string(), nullptr, 0);
    khdays::model_parts::mod_weld_set(0);
    khdays::model_parts::mod_lod_rooms_set(0);
    if (!was || !gamed || !checked) {
        failed(model, "the model did not build at all (rooms)");
        return;
    }
    LodReport report;
    const auto began = std::chrono::steady_clock::now();
    khdays::model_parts::apply_mod_lod_rooms(*checked, name, &report);
    const double took = ms_since(began);
    if (snapshot(*checked) != snapshot(*gamed))
        failed(model, "rooms: the game's call site and the checked call disagree");
    if (name.rfind("mi/wd/", 0) != 0) { // the test's own rule (a world's room), not the code's under test
        if (snapshot(*checked) != snapshot(*was) || !report.meshes.empty())
            failed(model, "rooms: a model that is no room was touched");
        else
            std::printf("  mod_lod_rooms: no room's name: left as it is\n");
        return;
    }
    if (report.meshes.size() != was->meshes.size()) {
        failed(model, "rooms: the report's mesh count is not the model's");
        return;
    }
    const khdays::model_parts::RoomLodBounds bounds = khdays::model_parts::room_lod_bounds(*was);
    const Tolerance tol{bounds.error * 2.0F, 2.0F, 10.0F / 255.0F, 0.25F};
    std::size_t v_before = 0, v_after = 0, t_before = 0, t_after = 0, simplified = 0, ceiling = 0;
    float worst = 0.0F;
    std::size_t far[2] = {0, 0}; // a far level's reach at 10x and 400x the error (the picture ignored)
    bool sabotaged = false;
    for (std::size_t i = 0; i < was->meshes.size(); ++i) {
        const LodMesh &lod = report.meshes[i];
        const Mesh &source = was->meshes[i], &now = checked->meshes[i];
        v_before += source.vertices.size();
        v_after += now.vertices.size();
        t_before += source.indices.size() / 3U;
        t_after += now.indices.size() / 3U;
        const bool eligible = source.sky == 0 && !source.shadow_sprite && !source.translucent &&
                              source.indices.size() / 3U >= khdays::model_parts::kRoomLeastTriangles;
        // what any LOD could reach on it, the picture ignored: position only, borders locked, the same error
        std::vector<NeutralVertex> vertices = source.vertices;
        std::vector<std::uint32_t> indices = source.indices;
        if (!indices.empty())
            khdays::model_parts::weld_vertices(vertices, indices);
        if (eligible) {
            std::vector<std::uint32_t> less(indices.size());
            ceiling += meshopt_simplify(less.data(), indices.data(), indices.size(), &vertices.front().position.front(),
                                        vertices.size(), sizeof(NeutralVertex), 0, bounds.error,
                                        meshopt_SimplifyLockBorder | meshopt_SimplifyErrorAbsolute, nullptr) / 3U;
            // a distance LOD's far level (a building small on the screen): half the triangles asked, 10x and
            // 400x the error, the picture ignored -- the borders stay locked (the room's meshes meet edge to
            // edge: freed, cracks open)
            for (std::size_t k = 0; k < 2; ++k)
                far[k] += meshopt_simplify(less.data(), indices.data(), indices.size(),
                                           &vertices.front().position.front(), vertices.size(), sizeof(NeutralVertex),
                                           indices.size() / 6U * 3U, bounds.error * (k == 0 ? 10.0F : 400.0F),
                                           meshopt_SimplifyLockBorder | meshopt_SimplifyErrorAbsolute, nullptr) /
                          3U;
        } else {
            ceiling += source.indices.size() / 3U;
            far[0] += source.indices.size() / 3U;
            far[1] += source.indices.size() / 3U;
        }
        if (std::strcmp(lod.kept, "simplified") != 0) {
            if (!same_bytes(source, now))
                failed(model, "rooms: mesh " + std::to_string(i) + ": a skipped mesh changed");
        } else {
            ++simplified;
            if (const std::size_t wrong = check_remap(source, now, lod.place); wrong != 0)
                failed(model, "rooms: mesh " + std::to_string(i) + ": " + std::to_string(wrong) +
                                  " remapped vertices or indices did not carry");
            if (const std::size_t lost = check_borders(source, now); lost != 0)
                failed(model, "rooms: mesh " + std::to_string(i) + ": " + std::to_string(lost) +
                                  " border vertices lost");
            float mesh_worst = 0.0F;
            if (const std::size_t missing = check_picture(source, now, tol, mesh_worst); missing != 0)
                failed(model, "rooms: mesh " + std::to_string(i) + ": " + std::to_string(missing) +
                                  " points of the picture not kept (worst " + std::to_string(mesh_worst) + ")");
            worst = std::max(worst, mesh_worst);
        }
        // the sabotages, on the first mesh the LOD may take (simplified or not): each must be caught
        if (!sabotaged && eligible && !skinned_mesh(source, was->joints.size())) {
            sabotaged = true;
            std::vector<std::uint32_t> place = lod.place; // an off-by-one remap (identity when kept whole)
            if (place.empty())
                for (std::uint32_t v = 0; v < source.vertices.size(); ++v)
                    place.push_back(v);
            for (std::uint32_t &at : place)
                if (at != ~0u)
                    ++at;
            const std::size_t remap_caught = check_remap(source, now, place);
            Mesh uv = now; // a dropped UV: a drawn vertex's texcoord moved 8 texels
            uv.vertices[uv.indices[0]].texcoord[0] += 8.0F;
            float w = 0.0F;
            const std::size_t uv_caught = check_picture(source, uv, tol, w);
            // a careless simplifier: position only, 5% of the mesh, borders free
            Mesh careless = source;
            careless.vertices = vertices;
            careless.indices.resize(indices.size());
            careless.indices.resize(meshopt_simplify(careless.indices.data(), indices.data(), indices.size(),
                                                     &vertices.front().position.front(), vertices.size(),
                                                     sizeof(NeutralVertex), 0, 0.05F, 0, nullptr));
            const std::size_t coarse_caught = check_picture(source, careless, tol, w);
            const std::size_t border_caught = check_borders(source, careless);
            std::printf("  rooms sabotage (mesh %zu): off-by-one remap %zu caught, a UV moved %zu points caught, a "
                        "careless simplify (%zu -> %zu triangles) %zu points and %zu border vertices caught\n",
                        i, remap_caught, uv_caught, source.indices.size() / 3U, careless.indices.size() / 3U,
                        coarse_caught, border_caught);
            if (remap_caught == 0 || uv_caught == 0 || coarse_caught == 0 || border_caught == 0)
                failed(model, "rooms: a sabotage was not caught");
        }
    }
    std::printf("  a distance LOD's far level could reach (position only, borders locked, half asked): %zu (%.1f%%) at "
                "10x the error, %zu (%.1f%%) at 400x\n",
                far[0], t_before != 0 ? 100.0 * static_cast<double>(far[0]) / static_cast<double>(t_before) : 0.0,
                far[1], t_before != 0 ? 100.0 * static_cast<double>(far[1]) / static_cast<double>(t_before) : 0.0);
    if (!sabotaged)
        failed(model, "rooms: no mesh to sabotage");
    std::printf("  mod_lod_rooms: %zu of %zu meshes simplified, %zu vertices %zu triangles -> %zu vertices %zu "
                "triangles (%.1f%% of the triangles; position only, the picture ignored: %zu, %.1f%%); error %.4g "
                "units; worst point %.2f of a tolerance; %.1f ms\n",
                simplified, was->meshes.size(), v_before, t_before, v_after, t_after,
                t_before != 0 ? 100.0 * static_cast<double>(t_after) / static_cast<double>(t_before) : 0.0, ceiling,
                t_before != 0 ? 100.0 * static_cast<double>(ceiling) / static_cast<double>(t_before) : 0.0,
                static_cast<double>(bounds.error), static_cast<double>(worst), took);
}

int main(int argc, char **argv)
{
    fs::path root = argc > 1 ? fs::path(argv[1]) : fs::path("/Users/filippo/Desktop/khdays-port/data/mods");
    std::vector<fs::path> models;
    for (int i = 2; i < argc; ++i)
        models.push_back(fs::path(argv[i]));
    if (models.empty()) {
        models.push_back(root / "HD PACK/graphics/ba/ch/ro/def_hb.p.z/mdl/roxas_b_h.mdlx");
        models.push_back(root / "HD Keyblades/graphics/ba/ch/ro/w_.p2#2/mdl/ro_w01100.gltf");
        const fs::path tt = root / "Twilight Town/graphics/mi/wd";
        for (const char *room : {"wd_tt#2/mdl/tt_02.gltf", "wd_tt#4/mdl/tt_03.gltf", "wd_tt#14/mdl/tt_06_1.gltf",
                                 "wd_tt#21/mdl/tt_08_1.gltf"})
            models.push_back(tt / room);
    }

    for (const fs::path &path : models) {
        const std::string name = path.stem().string();
        std::printf("%s (%s)\n", name.c_str(), path.string().c_str());
        // off: two builds byte-identical, and the LOD at 0 a byte identity on them
        khdays::model_parts::mod_lod_set(0);
        std::unique_ptr<Model> first = khdays::model_parts::load(name, path.string(), nullptr, 0);
        std::unique_ptr<Model> second = khdays::model_parts::load(name, path.string(), nullptr, 0);
        if (!first || !second) {
            failed(name.c_str(), "the model did not build at all");
            continue;
        }
        const std::vector<unsigned char> built = snapshot(*first);
        khdays::model_parts::apply_mod_lod(*second, name, 0);
        if (snapshot(*second) != built)
            failed(name.c_str(), "mod_lod off is not a byte identity");
        else
            std::printf("  off: %zu meshes, byte-identical to a build with no LOD\n", first->meshes.size());
        weld_one(name, path.string());
        for (const int percent : {75, 50}) {
            std::printf(" mod_lod %d\n", percent);
            one(name, path.string(), percent);
        }
        rooms_one(path);
    }
    if (failures == 0)
        std::printf("PASS: every check held and every sabotage was caught\n");
    else
        std::printf("FAIL: %d checks did not hold\n", failures);
    return failures == 0 ? 0 : 1;
}
