/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
// room_preload's proof, on the host against the staged Twilight Town (its .kbc beside every PNG:
// scripts/stage-switch-mods.py): the world's archive served as the game reads it (the mod's own
// files/mi/wd/wd_tt), parsed by the real names.cpp; the real preload driven through its own entry
// points (room_preload_begin / room_preload_poll, KHDAYS_ROOM_PRELOAD=1); and every room it built
// compared with one built ON DEMAND -- the same (key, name, path, file, offset) the game's own
// draw_begin passes when it asks:
//
// - the identity underneath it all: the game's own namer (khdays_names_model) maps the preload's
//   (file, offset) back to the room's name -- the name the mod's graphics file is found by -- so the
//   built model sits under the very key ("<file>@<offset>", models.cpp draw_begin's own writing)
//   the game looks up, and the preload's ask and the game's ask are the same ask;
// - the built models byte for byte: mesh count, every mesh's whole vertex and index buffers (the
//   NeutralVertex is plain data, every attribute rides in its bytes), the texture ids the meshes
//   draw (mesh.replacement and every frame picture's, from the real textures.c registry), the
//   joints, the cull boxes, the model's own animation -- all identical;
// - the sabotage: the same comparison on a WRONG preload must fail -- an offset shifted past the
//   model (nothing starts there: the game's namer says no, the game's model cannot be read), and a
//   room built from another room's mod file (both models build fine: only the comparison catches
//   it). The checks are not vacuous.
//
// room_preload_first (run with KHDAYS_ROOM_PRELOAD_FIRST=1; KHDAYS_ROOM_PRELOAD_SETTLE_MS shortens its
// quiet time, 300 ms here unless given): the game's first ask is Twilight Town's intro room (tt_06_1)
// and the queue must hold tt_06's own rooms first, then every other in ascending read size (its .kmc,
// else its model file and .bin: computed here on its own) -- the archive's order must FAIL the same
// check (it is not vacuous); no build of ours may start inside the quiet time after the entry, nor while
// the game's own build of tt_06_1 runs, nor within the quiet time after it ended; one starts after.
// Printed: the bytes read ahead of tt_08_1 (the next room the intro asks for), archive order vs ours.
//
// room_early (run with KHDAYS_ROOM_EARLY=1; KHDAYS_ROOM_EARLY_MAP names the learned file, default
// ./room_early_test.txt, removed first): the test runs itself four times, each a fresh process as each
// boot of the Switch is --
// - learn: the triggers of a first viewing (scene EV_S#4, world mi/wd/wd_tt) start nothing; the game's
//   ask for tt_06_1 then tt_08_1 records tt_06_1 (the FIRST room after them) for both in the file;
// - scene: an unknown scene starts nothing; scene EV_S#4 starts tt_06_1's build at the hint itself (no
//   draw between); polled while the video would play, it is kept; the game's ask finds it built (0 ms
//   waited) and the world's other rooms are queued from that find (the game's load branch never runs);
//   the early model is byte for byte the one built on demand;
// - world: the world read (any thread) starts nothing until the game thread's poll, which starts
//   tt_06_1; the game's ask during the build takes it (one model, not kept twice);
// - off: the flag off, the learned file there: no trigger starts anything.
//
// What is printed per room: the room's name, its meshes, vertices, index bytes, its distinct texture
// ids, and the byte totals compared; the totals at the end. Exit 0: every preloaded room is the
// on-demand model, and every sabotage was caught.
//
// Build (macOS/Linux; the same sources the Switch build links, the game's side stubbed -- the ROM
// serves the mod's own world archive, the mods' files walked from the root given; the REAL textures.c
// linked so the texture ids compared are the registry's own):
//   DEPS=/Users/filippo/Desktop/khdays-port/build-switch/_deps   # cgltf.h, stb_image.h, ufbx.c
//   cc -std=c11 -c -I port -I port/host/switch/include -include khdays_gcc.h \
//      port/gfx/mips.c port/runtime/mods/textures.c port/runtime/core/phases.c port/gpu/vram_map.c $DEPS/ufbx.c
//   c++ -std=c++20 -O1 -I assets/include -I port -I port/host/switch/include \
//       -I port/runtime/mods -I port/runtime/mods/secondary -I $DEPS -include khdays_gcc.h \
//       tools/tests/room_preload_test.cpp tools/tests/room_preload_test_stubs.cpp \
//       port/runtime/mods/room_preload.cpp port/runtime/mods/names.cpp port/runtime/mods/models.cpp \
//       port/runtime/mods/model_load.cpp port/runtime/mods/model_lod.cpp port/runtime/mods/import_cache.cpp \
//       port/runtime/mods/model_bones.cpp port/runtime/mods/model_kh2_motions.cpp \
//       port/runtime/mods/model_own_skeleton.cpp port/runtime/mods/model_hands.cpp \
//       port/runtime/mods/model_stance.cpp port/runtime/mods/face.cpp port/runtime/mods/room_animation.cpp \
//       port/runtime/mods/secondary/config.cpp port/runtime/mods/secondary/rig.cpp \
//       port/runtime/mods/secondary/collision.cpp port/runtime/mods/secondary/solver.cpp \
//       port/runtime/mods/secondary/actor.cpp port/runtime/mods/secondary/days_environment.cpp \
//       port/runtime/mods/secondary/model_link.cpp \
//       assets/src/gltf.cpp assets/src/fbx.cpp assets/src/image.cpp assets/src/dds.cpp \
//       assets/src/kh2_mdlx.cpp assets/src/kh2_map.cpp assets/src/kh2_bar.cpp assets/src/kh2_motion.cpp \
//       assets/src/animation.cpp assets/src/mesh.cpp assets/src/font.cpp assets/src/message.cpp \
//       assets/src/gltf_export.cpp \
//       third_party/meshoptimizer/src/simplifier.cpp third_party/meshoptimizer/src/vfetchoptimizer.cpp \
//       mips.o textures.o phases.o vram_map.o ufbx.o -o /tmp/room_preload_test
//   python3 scripts/stage-switch-mods.py   # once: the staged Twilight Town under build-switch/package
//   /tmp/room_preload_test build-switch/package/sdmc/switch/khdays/mods
// The .kbc must be there (the staged package): they are what hd_bc takes, and the proof runs with it
// on, the Switch's own settings.

#include <chrono>
#include <cinttypes>
#include <cstdarg>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "runtime/mods/model_parts.h"

extern "C" {
#include "../../port/runtime/core/phases.h"
#include "../../port/runtime/core/rom.h"
#include "../../port/runtime/core/session_log.h"
#include "../../port/runtime/core/split.h"
#include "../../port/runtime/mods/names.h"
#include "../../port/runtime/mods/textures.h"
#include "../../port/host/app/hud_settings.h"
#include "../../port/host/app/host.h"
}

namespace fs = std::filesystem;
using khdays::model_parts::Mat;
using khdays::model_parts::Model;
using khdays::model_parts::Mesh;

// --- the game's side, stubbed ------------------------------------------------------------------------------

static fs::path archive_on_disk; // the mod's files/mi/wd/wd_tt: the archive the game reads with the mod on
static std::FILE *archive_file = nullptr;
static std::mutex archive_lock; // the rooms' listing (KHDAYS_ROOM_LIST_AHEAD=1) reads beside the game's thread

// room_list_ahead: the game's draws go on until the listing's rooms are in the queue (at once without the flag)
static void listed()
{
    const char *ahead = std::getenv("KHDAYS_ROOM_LIST_AHEAD");
    if (ahead == nullptr || std::strcmp(ahead, "1") != 0) {
        return;
    }
    const auto from = std::chrono::steady_clock::now();
    while (khdays::model_parts::room_preload_queue().empty() &&
           std::chrono::steady_clock::now() - from < std::chrono::seconds(60)) {
        khdays::model_parts::room_preload_poll();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    std::printf("room_list_ahead: %zu rooms queued %.1f ms after the world's entry, by the poll\n",
                khdays::model_parts::room_preload_queue().size(),
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count());
}

extern "C" int khdays_rom_find(const char *path, u32 *offset, u32 *size)
{
    if (std::strcmp(path, "mi/wd/wd_tt") != 0 || archive_file == nullptr) {
        return 0;
    }
    std::lock_guard<std::mutex> hold(archive_lock);
    std::fseek(archive_file, 0, SEEK_END);
    const long bytes = std::ftell(archive_file);
    std::fseek(archive_file, 0, SEEK_SET);
    *offset = 0;
    *size = static_cast<u32>(bytes);
    return 1;
}

static void archive_read(u32 at, u8 *out, u32 bytes)
{
    std::lock_guard<std::mutex> hold(archive_lock);
    if (archive_file != nullptr) {
        std::fseek(archive_file, static_cast<long>(at), SEEK_SET);
        std::fread(out, 1, bytes, archive_file);
    }
}

extern "C" void khdays_rom_read(u32 offset, u8 *destination, u32 size)
{
    archive_read(offset, destination, size);
}

struct KhdaysRomReader {
    int unused;
};

extern "C" KhdaysRomReader *khdays_rom_reader_new(void)
{
    return new KhdaysRomReader{0};
}

extern "C" void khdays_rom_reader_read(KhdaysRomReader *reader, u32 offset, u8 *destination, u32 size)
{
    (void)reader;
    archive_read(offset, destination, size);
}

// the mods' files, walked from the root given (as the game's own find answers from its index)
static fs::path mods_root;

extern "C" int khdays_mods_find(const char *relative, char *path, int size)
{
    std::error_code ec;
    for (const auto &entry : fs::directory_iterator(mods_root, ec)) {
        const fs::path held = entry.path() / fs::path(std::u8string(relative, relative + std::strlen(relative)));
        if (fs::is_regular_file(held, ec)) {
            const std::string text = held.string();
            const int n = std::snprintf(path, static_cast<std::size_t>(size), "%s", text.c_str());
            if (n > 0 && n < size) {
                return 1;
            }
        }
    }
    return 0;
}

// no characters of the mods', no switch settings: the rooms' bones.txt name none
struct KhdaysCharacter; // characters.h's own type, only named here
extern "C" const KhdaysCharacter *khdays_characters_of_model(const char *)
{
    return nullptr;
}
extern "C" const char *const khdays_hud_setting_keys[KHDAYS_OPT_COUNT] = {}; // model_bones.cpp's table
extern "C" int khdays_hud_setting(int)
{
    return 1;
}

// the session log to stdout, so the preload's own lines are part of the proof's output
extern "C" void khdays_log(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    std::vprintf(format, args);
    va_end(args);
    std::printf("\n");
}

extern "C" {
int khdays_log_on(void)
{
    return 1;
}
void khdays_log_frame(u32)
{
}
void log_present(const char *, ...)
{
}

// the rest of the game's side models.cpp's tree touches (port/tools/replay_game_stubs.cpp's list,
// the pieces the proof never runs): no drawing, no textures of the game's own, no clock
int khdays_host_gpu_skinning(void)
{
    return 0;
}
int khdays_host_gpu_skin_translucent(void)
{
    return 0;
}
int khdays_host_gpu_skin_partial(void)
{
    return 0;
}
int khdays_host_gpu_skin_mesh(const void *, const void *, int32_t, const void *, int32_t)
{
    return 0;
}
void khdays_host_gpu_skin_forget(const void *)
{
}
static uint32_t skin_room_left = UINT32_MAX; // the GPU skinning's vertex arena, as the test sets it
uint32_t khdays_host_gpu_skin_room(void)
{
    return skin_room_left;
}
int32_t khdays_host_gpu_skin(const void *, const void *, int32_t, const void *, const void *, const void *,
                             const void *, float, float, float, float, float, float, int, int, int, int,
                             const float *, const void *, int32_t, int32_t, const float *, uint32_t)
{
    return 0;
}
void khdays_host_gpu_skin_saved(double, int32_t)
{
}
void khdays_host_models_shown(void)
{
}
uint64_t khdays_g3d_draw_fingerprint(void)
{
    return 0;
}
void khdays_g3d_lights(KhdaysG3dLights *out)
{
    std::memset(out, 0, sizeof *out);
}
void khdays_g3d_mod_viewport(float viewport[4])
{
    std::memset(viewport, 0, 4 * sizeof(float));
}
int khdays_g3d_mod_skinned_ok(uint32_t, int, int, int)
{
    return 0;
}
int khdays_g3d_mod_skinned(int32_t, uint32_t, uint32_t, int32_t, int, float, float)
{
    return 0;
}
void khdays_g3d_replay_free(KhdaysG3dReplay *)
{
}
void khdays_g3d_replay_mark(KhdaysG3dReplay *)
{
}
int khdays_g3d_replay_take(KhdaysG3dReplay *)
{
    return 0;
}
int khdays_g3d_replay_put(const KhdaysG3dReplay *)
{
    return 0;
}
int khdays_origin_of_ram(u32, const char **file, u32 *file_offset, u32 *run)
{
    if (file != nullptr)
        *file = nullptr;
    if (file_offset != nullptr)
        *file_offset = 0;
    if (run != nullptr)
        *run = 0;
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
u32 khdays_origin_bank_changes(int)
{
    return 0;
}
int khdays_rooms_model(const char *, char *, int)
{
    return 0;
}
const char *khdays_character_base_hand(int, int)
{
    return nullptr;
}
int khdays_mods_started_count(void)
{
    return 0;
}
const char *khdays_mods_started_path(int)
{
    return nullptr;
}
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
void khdays_task_wait(unsigned long long)
{
}
int khdays_task_done(unsigned long long)
{
    return 1;
}
u32 khdays_events_vblank_count(void)
{
    static u32 vblanks = 0;
    return ++vblanks;
}
int khdays_link_paused(void)
{
    return 1;
}
// the HD text and the graphics flags: the .kbc path on, as the Switch's settings have it
int khdays_host_graphics_flags(void)
{
    return 0x40; // KHDAYS_HOST_HD_BC (host.h): the .kbc taken where its blocks draw the treatment
}
uint8_t *khdays_png_read(const char *, int *, int *, const char **error)
{
    if (error != nullptr)
        *error = "no game-PNG in the test";
    return nullptr;
}
uint8_t *khdays_png_read_memory(const uint8_t *, int, int *, int *, const char **error)
{
    if (error != nullptr)
        *error = "no game-PNG in the test";
    return nullptr;
}
void khdays_png_free(uint8_t *)
{
}
const char *khdays_png_write(const char *, const uint8_t *, int, int)
{
    return "no PNG in the test";
}
const char *khdays_png_write_indexed(const char *, const uint8_t *, int, int, const uint8_t *, int, int)
{
    return "no PNG in the test";
}
void khdays_png_preload(const char *)
{
}
void khdays_tex_decode(const KhdaysVramPages *, uint32_t, uint32_t, uint32_t *)
{
}
int32_t khdays_texture_banks_replacement(int32_t, uint32_t, uint32_t)
{
    return -1;
}
const uint8_t *khdays_vram_bank(int)
{
    return nullptr;
}
const KhdaysVramPages *khdays_vram_pages(void)
{
    return nullptr;
}
}

// --- the comparison ----------------------------------------------------------------------------------------

static int failures = 0;

static void failed(const std::string &room, const std::string &what)
{
    ++failures;
    std::printf("FAIL %s: %s\n", room.c_str(), what.c_str());
}

// Everything of the model the draw reads, as bytes (mod_lod_test's snapshot, the rooms' own fields):
// the meshes with their whole vertex and index buffers and the texture ids they draw, the joints with
// their matrices, the game's nodes, the cull boxes and the model's own animation.
static std::vector<unsigned char> snapshot(const Model &m)
{
    std::vector<unsigned char> bytes;
    const auto put = [&bytes](const void *p, std::size_t n) {
        const auto *b = static_cast<const unsigned char *>(p);
        bytes.insert(bytes.end(), b, b + n);
    };
    const auto put_text = [&put](const std::string &s) {
        const std::size_t n = s.size();
        put(&n, sizeof n);
        put(s.data(), n);
    };
    const std::size_t meshes = m.meshes.size(), joints = m.joints.size(), nodes = m.node_rest_inverse.size();
    put(&meshes, sizeof meshes);
    put(&joints, sizeof joints);
    put(&nodes, sizeof nodes);
    for (const Mesh &mesh : m.meshes) {
        const std::size_t vertices = mesh.vertices.size(), indices = mesh.indices.size(),
                         pictures = mesh.frame_pictures.size(), boxes = mesh.joint_boxes.size();
        put(&vertices, sizeof vertices);
        put(&indices, sizeof indices);
        if (vertices != 0)
            put(mesh.vertices.data(), vertices * sizeof(khdays::assets::NeutralVertex));
        if (indices != 0)
            put(mesh.indices.data(), indices * sizeof(std::uint32_t));
        put(&mesh.replacement, sizeof mesh.replacement); // the texture the mesh draws
        put(&mesh.tex_w, sizeof mesh.tex_w);
        put(&mesh.tex_h, sizeof mesh.tex_h);
        put(&mesh.translucent, sizeof mesh.translucent);
        put(&mesh.limit, sizeof mesh.limit);
        put(&mesh.sky, sizeof mesh.sky);
        put(&mesh.double_sided, sizeof mesh.double_sided);
        put(&mesh.shadow_sprite, sizeof mesh.shadow_sprite);
        put(&mesh.vertex_alpha, sizeof mesh.vertex_alpha);
        put(&mesh.cutoff, sizeof mesh.cutoff);
        put(&mesh.boxed, sizeof mesh.boxed);
        put(&mesh.box_joint, sizeof mesh.box_joint);
        put(&mesh.box_low, sizeof mesh.box_low);
        put(&mesh.box_high, sizeof mesh.box_high);
        put(&boxes, sizeof boxes);
        for (const Mesh::JointBox &box : mesh.joint_boxes) {
            put(&box.joint, sizeof box.joint);
            put(&box.low, sizeof box.low);
            put(&box.high, sizeof box.high);
        }
        put(&pictures, sizeof pictures);
        for (const Mesh::Picture &picture : mesh.frame_pictures) { // its own animation's frames' textures
            put(&picture.replacement, sizeof picture.replacement);
            put(&picture.w, sizeof picture.w);
            put(&picture.h, sizeof picture.h);
            put(&picture.translucent, sizeof picture.translucent);
        }
        put(&mesh.frames_loop, sizeof mesh.frames_loop);
        put(&mesh.frames_loop_from, sizeof mesh.frames_loop_from);
        put(&mesh.scroll, sizeof mesh.scroll);
    }
    for (const khdays::model_parts::Joint &joint : m.joints) {
        put_text(joint.name);
        put(&joint.node, sizeof joint.node);
        put(&joint.parent, sizeof joint.parent);
        put(&joint.exact, sizeof joint.exact);
        put(&joint.placed, sizeof joint.placed);
        put(&joint.inverse_bind, sizeof joint.inverse_bind);
    }
    for (const Mat &rest : m.node_rest_inverse)
        put(rest.data(), rest.size() * sizeof(rest[0]));
    for (const int parent : m.node_parent)
        put(&parent, sizeof parent);
    for (const std::string &name : m.node_names)
        put_text(name);
    put(&m.scale, sizeof m.scale);
    put(&m.game_scale, sizeof m.game_scale);
    put(&m.cull, sizeof m.cull);
    const std::size_t kept = m.kept_lists.size();
    put(&kept, sizeof kept);
    const int has_own = m.own != nullptr;
    put(&has_own, sizeof has_own);
    if (m.own != nullptr) { // the room's own animation, as the draw plays it
        const std::size_t rest = m.own->rest.size(), clips = m.own->clips.size(), held = m.own->held.size();
        put(&rest, sizeof rest);
        put(&m.own->root, sizeof m.own->root);
        for (const khdays::model_parts::Trs &trs : m.own->rest) {
            put(&trs.t, sizeof trs.t);
            put(&trs.r, sizeof trs.r);
            put(&trs.s, sizeof trs.s);
        }
        put(&clips, sizeof clips);
        put(&held, sizeof held);
    }
    return bytes;
}

// One room of the world, as both sides name it.
struct Room {
    std::string key, name, path, file;
    u32 offset = 0;
};

static std::string key_of(const std::string &file, u32 offset)
{
    char key[160];
    std::snprintf(key, sizeof(key), "%s@%x", file.c_str(), offset);
    return key;
}

// The world's rooms, from the game's own enumeration (the one the preload itself uses).
static std::vector<Room> world_rooms()
{
    struct Found {
        std::vector<Room> rooms;
    } found;
    khdays_names_world_models(
        "mi/wd/wd_tt",
        [](void *ctx, const char *room, const char *file, u32 offset) {
            auto *found = static_cast<Found *>(ctx);
            for (const char *extension : {".gltf", ".glb", ".fbx", ".mdlx"}) {
                char relative[320], held[1024];
                std::snprintf(relative, sizeof(relative), "graphics/%s%s", room, extension);
                if (khdays_mods_find(relative, held, sizeof(held))) {
                    Room r;
                    r.name = room;
                    r.file = file;
                    r.offset = offset;
                    r.key = key_of(file, offset);
                    r.path = held;
                    found->rooms.push_back(std::move(r));
                    break;
                }
            }
        },
        &found);
    return std::move(found.rooms);
}

// A model built on demand, as the game's own draw_begin asks for it: the same (key, name, path, file,
// offset), load_ahead's worker built to the end. Null when the game's model cannot be read there.
// room_preload_first's read size, worked out here on its own: the .kmc beside the model, else the
// model file and a glTF's .bin
static std::uint64_t read_bytes(const std::string &path)
{
    std::error_code ec;
    if (fs::exists(path + ".kmc", ec)) {
        return fs::file_size(path + ".kmc", ec);
    }
    fs::path bin = path;
    bin.replace_extension(".bin");
    return fs::file_size(path, ec) + (fs::exists(bin, ec) ? fs::file_size(bin, ec) : 0);
}

static std::string place_of(const std::string &name)
{
    const std::string model = name.substr(name.rfind('/') + 1);
    const std::size_t one = model.find('_');
    return model.substr(0, one == std::string::npos ? one : model.find('_', one + 1));
}

// The entered room's place's rooms first, then the read sizes never decreasing; why not, or "".
static std::string order_broken(const std::vector<std::string> &names, const std::string &entered,
                                const std::vector<Room> &rooms)
{
    auto path_of = [&](const std::string &name) {
        for (const Room &r : rooms) {
            if (r.name == name) {
                return r.path;
            }
        }
        return std::string();
    };
    bool siblings = true;
    std::uint64_t last = 0;
    for (const std::string &n : names) {
        const bool sibling = place_of(n) == place_of(entered);
        if (sibling && !siblings) {
            return n + " (" + place_of(entered) + "'s) comes after another place's room";
        }
        if (!sibling) {
            const std::uint64_t bytes = read_bytes(path_of(n));
            if (siblings) {
                siblings = false;
            } else if (bytes < last) {
                return n + " (" + std::to_string(bytes) + " bytes) comes after a bigger read (" +
                       std::to_string(last) + ")";
            }
            last = bytes;
        }
    }
    return "";
}

static std::unique_ptr<Model> built_on_demand(const Room &r)
{
    std::unique_ptr<Model> out;
    if (!khdays::model_parts::load_ahead(r.key, r.name, r.path, r.file.c_str(), r.offset, out)) {
        while (!khdays::model_parts::load_ahead(r.key, r.name, r.path, r.file.c_str(), r.offset, out)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2)); // the game's own wait loop's pace
        }
    }
    if (out != nullptr && khdays::model_parts::room_of_replaced_world(r.name, r.path.c_str())) {
        out->room = true; // as draw_begin flags the room its world's mod replaces
    }
    return out;
}

extern "C" void khdays_room_early_scene(const char *scene);
extern "C" void khdays_room_early_world(const char *world);

static std::string slurp(const std::string &path)
{
    std::string text;
    if (std::FILE *f = std::fopen(path.c_str(), "rb")) {
        char buffer[4096];
        std::size_t n;
        while ((n = std::fread(buffer, 1, sizeof(buffer), f)) > 0)
            text.append(buffer, n);
        std::fclose(f);
    }
    return text;
}

// One room_early phase (a fresh process each, as each boot); `intro` tt_06_1, `next` tt_08_1.
static void early_phase(const std::string &phase, const Room &intro, const Room &next, const std::string &map)
{
    namespace mp = khdays::model_parts;
    auto settle_build = [&](const Room &r) { // the worker's build collected before the process ends
        std::unique_ptr<Model> out;
        while (!mp::load_ahead(r.key, r.name, r.path, r.file.c_str(), r.offset, out))
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
    };
    if (phase == "learn") {
        khdays_room_early_scene("EV_S#4");
        khdays_room_early_world("mi/wd/wd_tt");
        mp::room_preload_poll();
        if (mp::building(nullptr) || !mp::models.empty()) {
            failed(intro.name, "room_early: a trigger never learned started a build");
        } else {
            std::printf("learn: the first viewing's triggers start nothing\n");
        }
        // the game's ask, draw_begin's load branch with the flag on: its build first, the world's queue after
        mp::room_preload_wanted(intro.key);
        std::unique_ptr<Model> own;
        mp::load_ahead(intro.key, intro.name, intro.path, intro.file.c_str(), intro.offset, own);
        mp::room_preload_begin(intro.name, intro.path.c_str(), intro.key);
        settle_build(intro);
        // the next room the intro asks for: not the one the triggers led to
        mp::room_preload_wanted(next.key);
        mp::room_preload_begin(next.name, next.path.c_str(), next.key);
        const std::string text = slurp(map);
        const std::string want_scene = "scene EV_S#4\t" + intro.name + "\n";
        const std::string want_world = "world mi/wd/wd_tt\t" + intro.name + "\n";
        if (text.find(want_scene) == std::string::npos || text.find(want_world) == std::string::npos ||
            text.find(next.name) != std::string::npos) {
            failed(intro.name, "room_early: the learned file is not {scene EV_S#4, world mi/wd/wd_tt} -> " +
                                   intro.name + ": [" + text + "]");
        } else {
            std::printf("learn: %s holds both triggers -> %s\n", map.c_str(), intro.name.c_str());
        }
        listed(); // the listing's thread collected before the process ends, as the game's next draw does
    } else if (phase == "scene") {
        khdays_room_early_scene("EV_S#9");
        if (mp::building(nullptr)) {
            failed(intro.name, "room_early: a scene never learned started a build");
        }
        const auto hinted = std::chrono::steady_clock::now();
        khdays_room_early_scene("EV_S#4");
        // room_list_ahead: its place in the archive is looked for on a thread, the build started by a later poll
        for (int k = 0; std::getenv("KHDAYS_ROOM_LIST_AHEAD") != nullptr && k < 2000 && !mp::building(intro.key.c_str()) &&
                        mp::models.find(intro.key) == mp::models.end(); ++k) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            mp::room_preload_poll();
        }
        if (!mp::building(intro.key.c_str()) && mp::models.find(intro.key) == mp::models.end()) {
            failed(intro.name, "room_early: scene EV_S#4 did not start " + intro.name + "'s build at the hint");
            return;
        }
        std::printf("scene: EV_S#4's hint started %s's build at once\n", intro.name.c_str());
        // the video plays: the game's draws poll (its fade) until the build is kept
        while (mp::models.find(intro.key) == mp::models.end() &&
               std::chrono::steady_clock::now() - hinted < std::chrono::seconds(60)) {
            mp::room_preload_poll();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        const auto found = mp::models.find(intro.key);
        if (found == mp::models.end() || found->second == nullptr) {
            failed(intro.name, "room_early: the early build was never kept");
            return;
        }
        std::printf("scene: %s built and kept %.0f ms after the hint (the video still playing)\n", intro.name.c_str(),
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - hinted).count());
        // the game's ask after the video: draw_begin's find hits (0 ms waited), and the world is entered from it
        mp::room_preload_found(intro.key, *found->second);
        listed();
        const std::vector<std::string> queue = mp::room_preload_queue();
        if (mp::room_preload_pending() == 0 || queue.empty()) {
            failed(intro.name, "room_early: the early room found, but its world's other rooms were never queued");
        } else {
            std::printf("scene: the game's ask found it (0 ms waited); %zu other rooms queued from the find\n",
                        queue.size());
        }
        if (slurp(map).find("EV_S#9") != std::string::npos) {
            failed(intro.name, "room_early: scene EV_S#9, superseded by EV_S#4 before the room, was learned too");
        }
        std::unique_ptr<Model> demand = built_on_demand(intro);
        if (demand == nullptr || snapshot(*found->second) != snapshot(*demand) || found->second->room != demand->room) {
            failed(intro.name, "room_early: the early model is not the on-demand one");
        } else {
            std::printf("scene: the early %s is byte for byte the on-demand build\n", intro.name.c_str());
        }
    } else if (phase == "world") {
        khdays_room_early_world("mi/wd/wd_tt");
        if (mp::building(nullptr)) {
            failed(intro.name, "room_early: the world read started a build off the game's thread");
        }
        mp::room_preload_poll();
        // room_list_ahead: its place in the archive is looked for on a thread, the build started by a later poll
        for (int k = 0; std::getenv("KHDAYS_ROOM_LIST_AHEAD") != nullptr && k < 2000 && !mp::building(intro.key.c_str()) &&
                        mp::models.find(intro.key) == mp::models.end(); ++k) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
            mp::room_preload_poll();
        }
        if (!mp::building(intro.key.c_str())) {
            failed(intro.name, "room_early: the poll after world mi/wd/wd_tt's read did not start " + intro.name);
            return;
        }
        std::printf("world: the poll after the world's read started %s\n", intro.name.c_str());
        // the game asks while it builds: its own load takes the same build
        mp::room_preload_wanted(intro.key);
        std::unique_ptr<Model> own;
        while (!mp::load_ahead(intro.key, intro.name, intro.path, intro.file.c_str(), intro.offset, own)) {
            mp::room_preload_poll();
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        for (int i = 0; i < 20; ++i)
            mp::room_preload_poll();
        if (own == nullptr || mp::models.find(intro.key) != mp::models.end() || mp::building(intro.key.c_str())) {
            failed(intro.name, "room_early: the game's ask during the early build did not take it alone");
        } else {
            std::printf("world: the game's ask took the early build (one model, nothing kept twice)\n");
        }
    } else if (phase == "off") {
        khdays_room_early_scene("EV_S#4");
        khdays_room_early_world("mi/wd/wd_tt");
        mp::room_preload_poll();
        if (mp::building(nullptr) || !mp::models.empty()) {
            failed(intro.name, "room_early off: a trigger started a build");
        } else {
            std::printf("off: the learned file there, the flag off: nothing started\n");
        }
    }
}

int main(int argc, char **argv)
{
    const fs::path root = argc > 1 ? fs::path(argv[1]) : fs::path("build-switch/package/sdmc/switch/khdays/mods");
    mods_root = root;
    archive_on_disk = root / "Twilight Town" / "files" / "mi" / "wd" / "wd_tt";
    archive_file = std::fopen(archive_on_disk.string().c_str(), "rb");
    if (archive_file == nullptr) {
        std::printf("FAIL: %s is not there (stage the mod: scripts/stage-switch-mods.py)\n",
                    archive_on_disk.string().c_str());
        return 1;
    }
    if (std::getenv("KHDAYS_BUILDS_AT_ONCE") != nullptr) { // hd_model_wait's: three builds beside each other
        std::vector<Room> asks = world_rooms();
        if (asks.size() > 9)
            asks.resize(9);
        for (const auto &e : fs::recursive_directory_iterator(root / "KH2 Organization" / "graphics" / "mi" / "ch"))
            if (e.path().extension() == ".mdlx" && asks.size() < 24) { // bodies with cloth: no game's model here
                Room r;
                r.name = r.key = e.path().stem().string();
                r.path = e.path().string();
                asks.push_back(r);
            }
        std::size_t next = 0, built = 0;
        std::vector<const Room *> running;
        while (built + failures < asks.size()) {
            while (running.size() < 3 && next < asks.size())
                running.push_back(&asks[next++]);
            for (std::size_t i = 0; i < running.size();) {
                const Room &r = *running[i];
                std::unique_ptr<khdays::model_parts::Model> out;
                if (!khdays::model_parts::load_ahead(r.key, r.name, r.path, r.file.empty() ? nullptr : r.file.c_str(),
                                                     r.offset, out)) {
                    ++i;
                    continue;
                }
                if (out == nullptr)
                    failed(r.name, "not built beside the others");
                else
                    ++built;
                running.erase(running.begin() + static_cast<std::ptrdiff_t>(i));
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        std::printf("%s: %zu models built, three at once\n", failures == 0 ? "PASS" : "FAIL", built);
        return failures == 0 ? 0 : 1;
    }
    setenv("KHDAYS_ROOM_PRELOAD", "1", 1); // the flag, as the Switch's settings.ini would
    const char *early_phase_name = std::getenv("KHDAYS_ROOM_EARLY_PHASE");
    const char *early_flag = std::getenv("KHDAYS_ROOM_EARLY");
    if (early_phase_name != nullptr || (early_flag != nullptr && std::strcmp(early_flag, "1") == 0)) {
        const std::vector<Room> all = world_rooms();
        const Room *intro = nullptr, *next = nullptr;
        for (const Room &r : all) {
            if (r.name.size() >= 8 && r.name.compare(r.name.size() - 8, 8, "/tt_06_1") == 0)
                intro = &r;
            if (r.name.size() >= 8 && r.name.compare(r.name.size() - 8, 8, "/tt_08_1") == 0)
                next = &r;
        }
        if (intro == nullptr || next == nullptr) {
            std::printf("FAIL: tt_06_1 or tt_08_1 is not a replaced room\n");
            return 1;
        }
        if (std::getenv("KHDAYS_ROOM_EARLY_MAP") == nullptr)
            setenv("KHDAYS_ROOM_EARLY_MAP", "room_early_test.txt", 1);
        const std::string map = std::getenv("KHDAYS_ROOM_EARLY_MAP");
        if (early_phase_name != nullptr) {
            early_phase(early_phase_name, *intro, *next, map);
            std::printf("%s: %s\n", early_phase_name, failures == 0 ? "PASS" : "FAIL");
            return failures == 0 ? 0 : 1;
        }
        std::remove(map.c_str());
        int failed_phases = 0;
        for (const char *phase : {"learn", "scene", "world", "off"}) {
            const std::string command = std::string("KHDAYS_ROOM_EARLY_PHASE=") + phase +
                                        " KHDAYS_ROOM_EARLY=" + (std::strcmp(phase, "off") == 0 ? "0" : "1") + " \"" +
                                        argv[0] + "\" \"" + root.string() + "\"";
            failed_phases += std::system(command.c_str()) != 0 ? 1 : 0;
        }
        std::remove(map.c_str());
        std::printf("room_early: %s (%d of 4 phases failed)\n", failed_phases == 0 ? "PASS" : "FAIL", failed_phases);
        return failed_phases == 0 ? 0 : 1;
    }

    const std::vector<Room> rooms = world_rooms();
    std::printf("mi/wd/wd_tt: %zu models in its archive, the mod replaces the ones below\n", rooms.size());
    if (rooms.size() < 2) {
        std::printf("FAIL: fewer than two replaced rooms to compare\n");
        return 1;
    }
    for (const Room &r : rooms) {
        std::printf("  %s <- %s\n", r.name.c_str(), r.path.c_str());
    }

    // the game's first ask, as draw_begin makes it: the first replaced room, its own key (room_preload_first:
    // the intro's tt_06_1, the room the hardware's session entered Twilight Town with)
    const char *first_flag = std::getenv("KHDAYS_ROOM_PRELOAD_FIRST");
    const bool first_mode = first_flag != nullptr && std::strcmp(first_flag, "1") == 0;
    if (first_mode && std::getenv("KHDAYS_ROOM_PRELOAD_SETTLE_MS") == nullptr) {
        setenv("KHDAYS_ROOM_PRELOAD_SETTLE_MS", "300", 1);
    }
    const long settle_ms = first_mode ? std::strtol(std::getenv("KHDAYS_ROOM_PRELOAD_SETTLE_MS"), nullptr, 10) : 0;
    Room first = rooms.front();
    for (const Room &r : rooms) {
        if (first_mode && place_of(r.name) == "tt_06" && r.name.size() >= 8 &&
            r.name.compare(r.name.size() - 8, 8, "/tt_06_1") == 0) {
            first = r;
        }
    }
    const auto entered_at = std::chrono::steady_clock::now();
    const auto asked_at = std::chrono::steady_clock::now();
    khdays::model_parts::room_preload_begin(first.name, first.path.c_str(), first.key);
    std::printf("room_preload_begin held the draw %.1f ms\n",
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - asked_at).count());
    // the skin arena nearly full: nothing may be built ahead, the queue only waits
    skin_room_left = 1u << 20;
    listed();
    if (khdays::model_parts::room_preload_pending() == 0) {
        failed(first.name, "nothing was queued (the flag off?)");
    }
    const int waiting = khdays::model_parts::room_preload_pending();
    for (int i = 0; i < 50; ++i) {
        khdays::model_parts::room_preload_poll();
    }
    if (khdays::model_parts::room_preload_pending() != waiting || khdays::model_parts::models.size() != 0 ||
        khdays::model_parts::building(nullptr)) {
        failed(first.name, "rooms were built ahead with the GPU skin arena nearly full");
    } else {
        std::printf("the skin arena nearly full: %d rooms wait, none built\n", waiting);
    }
    skin_room_left = UINT32_MAX;
    if (first_mode) {
        using khdays::model_parts::room_preload_started;
        const std::vector<std::string> ours = khdays::model_parts::room_preload_queue();
        std::vector<std::string> archive;
        for (const Room &r : rooms) {
            if (r.key != first.key) {
                archive.push_back(r.name);
            }
        }
        std::printf("room_preload_first, entered with %s:\n", first.name.c_str());
        for (const std::string &n : ours) {
            std::printf("  %s\n", n.c_str());
        }
        const std::string broken = order_broken(ours, first.name, rooms);
        if (!broken.empty()) {
            failed(first.name, "room_preload_first's order: " + broken);
        } else {
            std::printf("  the order holds: %s's own rooms first, then the read sizes never decreasing\n",
                        place_of(first.name).c_str());
        }
        const std::string old_broken = order_broken(archive, first.name, rooms);
        if (old_broken.empty()) {
            failed(first.name, "the archive's order passes the order check too (the check is vacuous)");
        } else {
            std::printf("  the archive's order fails the same check: %s: caught\n", old_broken.c_str());
        }
        // the bytes read ahead of the next room the intro asks for (tt_08_1), archive order vs ours
        auto ahead = [&](const std::vector<std::string> &names) {
            std::uint64_t bytes = 0;
            for (const std::string &n : names) {
                if (n.size() >= 8 && n.compare(n.size() - 8, 8, "/tt_08_1") == 0) {
                    return bytes;
                }
                for (const Room &r : rooms) {
                    bytes += r.name == n ? read_bytes(r.path) : 0;
                }
            }
            return bytes;
        };
        std::printf("  read ahead of tt_08_1: %.1f MB in the archive's order, %.1f MB in ours\n",
                    static_cast<double>(ahead(archive)) / 1048576.0, static_cast<double>(ahead(ours)) / 1048576.0);

        // the quiet time: nothing of ours starts right after the entry (the 50 polls above already ran
        // with the skin arena full: these with it free)
        for (int i = 0; i < 50; ++i) {
            khdays::model_parts::room_preload_poll();
        }
        const auto since_entry = std::chrono::duration_cast<std::chrono::milliseconds>(
                                     std::chrono::steady_clock::now() - entered_at)
                                     .count();
        if (since_entry < settle_ms && (room_preload_started() != 0 || khdays::model_parts::building(nullptr))) {
            failed(first.name, "a room started inside the quiet time after the entry");
        } else {
            std::printf("  %lld ms after the entry: no room of ours started\n", static_cast<long long>(since_entry));
        }
        // the game's own build of tt_06_1 (draw_begin's ask, the room_wait loop polling as it waits): no
        // room of ours starts while it runs
        std::unique_ptr<Model> own;
        bool started_during = false;
        while (!khdays::model_parts::load_ahead(first.key, first.name, first.path, first.file.c_str(), first.offset,
                                                 own)) {
            khdays::model_parts::room_preload_poll();
            started_during = started_during || room_preload_started() != 0;
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        const auto own_done = std::chrono::steady_clock::now();
        if (own == nullptr || started_during) {
            failed(first.name, own == nullptr ? "the game's own build could not be read"
                                              : "a room of ours started while the game's own build ran");
        } else {
            std::printf("  the game's own %s build: no room of ours started while it ran\n", first.name.c_str());
        }
        // and none within the quiet time after it ended; one once it has passed
        long long first_start_ms = -1;
        while (std::chrono::steady_clock::now() - own_done < std::chrono::milliseconds(settle_ms * 3)) {
            khdays::model_parts::room_preload_poll();
            if (room_preload_started() != 0) {
                first_start_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                     std::chrono::steady_clock::now() - own_done)
                                     .count();
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        if (first_start_ms < 0) {
            failed(first.name, "no room of ours started after the quiet time");
        } else if (first_start_ms < settle_ms - 20) { // the last poll that saw the build ran up to a few ms earlier
            failed(first.name, "a room of ours started " + std::to_string(first_start_ms) +
                                   " ms after the game's own build, inside the quiet time");
        } else {
            std::printf("  the first of ours (%s) started %lld ms after the game's own build (quiet time %ld ms)\n",
                        ours.front().c_str(), first_start_ms, settle_ms);
        }
    }
    while (khdays::model_parts::room_preload_pending() != 0) {
        khdays::model_parts::room_preload_poll();
    }
    std::printf("the queue drained: the other rooms preloaded\n");

    // every OTHER room: what the preload kept, against the same room built on demand
    unsigned long long vertex_bytes = 0, index_bytes = 0;
    std::size_t compared = 0;
    for (std::size_t i = 0; i < rooms.size(); ++i) {
        const Room &r = rooms[i];
        if (r.key == first.key) {
            continue; // the game's own ask, never ours
        }
        const auto preloaded = khdays::model_parts::models.find(r.key);
        if (preloaded == khdays::model_parts::models.end() || preloaded->second == nullptr) {
            failed(r.name, "not preloaded (the poll should have built it)");
            continue;
        }
        // the identity: the game's own namer maps (file, offset) back to the room's name
        char named[160];
        if (khdays_names_model(r.file.c_str(), r.offset, named, sizeof(named)) == 0 || named != r.name) {
            failed(r.name, "the game's namer does not map the preload's (file, offset) back to it");
            continue;
        }
        const Model &kept = *preloaded->second;
        std::unique_ptr<Model> demand = built_on_demand(r);
        if (demand == nullptr) {
            failed(r.name, "the on-demand build could not be read");
            continue;
        }
        const std::vector<unsigned char> a = snapshot(kept), b = snapshot(*demand);
        std::size_t vertices = 0, indices = 0, ids = 0;
        for (const Mesh &mesh : kept.meshes) {
            vertices += mesh.vertices.size();
            indices += mesh.indices.size() * 4;
            ids += mesh.replacement >= 0 ? 1u : 0u;
        }
        vertex_bytes += vertices * sizeof(khdays::assets::NeutralVertex);
        index_bytes += indices;
        ++compared;
        if (kept.room != demand->room) {
            failed(r.name, "the room flag differs (draw_begin's light tint would differ)");
        }
        if (a != b) {
            failed(r.name, "the preloaded model is not the on-demand one (mesh count, vertex/index bytes, "
                           "texture ids, joints, boxes or own animation differ)");
        } else {
            std::printf("  %s: %zu meshes, %zu vertices (%zu bytes), %zu index bytes, %zu texture ids: "
                        "identical, %zu bytes compared\n",
                        r.name.c_str(), kept.meshes.size(), vertices, vertices * sizeof(khdays::assets::NeutralVertex),
                        indices, ids, a.size());
        }
    }

    // the first room, the game's own ask, still comparable: preloaded paths never built it, the
    // demand path must
    {
        std::unique_ptr<Model> demand = built_on_demand(first);
        if (demand == nullptr) {
            failed(first.name, "the first room's on-demand build could not be read");
        } else if (demand->meshes.empty()) {
            failed(first.name, "the first room built empty");
        } else {
            std::printf("  %s (the game's own ask): %zu meshes on demand\n", first.name.c_str(),
                        demand->meshes.size());
        }
    }

    // --- the sabotage: a wrong preload must be caught ----------------------------------------------------
    std::printf("the sabotage\n");
    {
        // S1: the game model's offset shifted past the model: nothing starts there -- the game's
        // namer says no and the game's own model cannot be read, both sides of the ask fail
        const Room &r = rooms[1].key != first.key ? rooms[1] : rooms[0];
        Room wrong = r;
        wrong.offset += 4;
        wrong.key = key_of(wrong.file, wrong.offset);
        char named[160];
        const bool name_caught = khdays_names_model(wrong.file.c_str(), wrong.offset, named, sizeof(named)) == 0 ||
                                 named != wrong.name;
        std::unique_ptr<Model> no_model = built_on_demand(wrong);
        if (name_caught && no_model == nullptr) {
            std::printf("  S1 %s at +%d: the namer says no model starts there and no model builds: caught\n",
                        r.name.c_str(), 4);
        } else {
            failed(r.name, "S1: a shifted offset was not caught");
        }
    }
    {
        // S2: a room built from ANOTHER room's mod file (both models build fine): only the byte
        // comparison can catch it
        if (rooms.size() >= 3) {
            const Room &a = rooms[1], &b = rooms[2];
            std::unique_ptr<Model> right = built_on_demand(a);
            std::unique_ptr<Model> wrong = built_on_demand(b);
            if (right == nullptr || wrong == nullptr) {
                failed(a.name, "S2: its rooms would not build");
            } else if (snapshot(*right) == snapshot(*wrong)) {
                failed(a.name, "S2: two different rooms compared equal (the comparison is vacuous)");
            } else {
                std::printf("  S2 %s against %s: %zu and %zu bytes, differ: caught\n", a.name.c_str(), b.name.c_str(),
                            snapshot(*right).size(), snapshot(*wrong).size());
            }
        } else {
            std::printf("  S2 skipped: fewer than three rooms\n");
        }
    }

    std::printf("%zu rooms compared, %llu vertex bytes, %llu index bytes; %d failures\n", compared, vertex_bytes,
                index_bytes, failures);
    if (failures == 0) {
        std::printf("PASS: every preloaded room is the on-demand model, and both sabotages were caught\n");
    } else {
        std::printf("FAIL: %d checks did not hold\n", failures);
    }
    return failures == 0 ? 0 : 1;
}
