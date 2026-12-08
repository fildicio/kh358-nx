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
//       port/runtime/mods/room_animation.cpp \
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
// roxas_b_h.mdlx and the HD Keyblades' ro_w01100.gltf under the mods-root given (the game's data/mods).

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
int khdays_textures_add_kbc_bytes(const char *, const uint8_t *, size_t, int, int, int, int)
{
    return -1;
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
int khdays_g3d_mod_skinned_ok(uint32_t, int, int)
{
    return 0;
}
int khdays_g3d_mod_skinned(int32_t, uint32_t, uint32_t, int32_t)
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

int main(int argc, char **argv)
{
    fs::path root = argc > 1 ? fs::path(argv[1]) : fs::path("/Users/filippo/Desktop/khdays-port/data/mods");
    std::vector<fs::path> models;
    for (int i = 2; i < argc; ++i)
        models.push_back(fs::path(argv[i]));
    if (models.empty()) {
        models.push_back(root / "HD PACK/graphics/ba/ch/ro/def_hb.p.z/mdl/roxas_b_h.mdlx");
        models.push_back(root / "HD Keyblades/graphics/ba/ch/ro/w_.p2#2/mdl/ro_w01100.gltf");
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
        for (const int percent : {75, 50}) {
            std::printf(" mod_lod %d\n", percent);
            one(name, path.string(), percent);
        }
    }
    if (failures == 0)
        std::printf("PASS: every check held and every sabotage was caught\n");
    else
        std::printf("FAIL: %d checks did not hold\n", failures);
    return failures == 0 ? 0 : 1;
}
