/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
// A world a mod replaces, its rooms built before the game asks for them (settings.ini room_preload). A
// replaced world's rooms are big and slow to build -- Twilight Town's, 8 Dec (the session log): tt_06_1
// 5166 ms (file 2666: the 4 MB glTF read from the card, its 3.8 MB base64 mesh buffer, 215 PNG header
// opens; meshes 2485), tt_08_1 2618, tt_37 1354 -- and the game asks for a room only as a scene needs
// it, the room's first draw holding the game's time meanwhile (room_wait: the same three waited 5149,
// 2612 and 1316 ms). When the game's draw begins the build of the first room of such a world
// (models.cpp draw_begin -> room_preload_begin), every other room the same mod replaces is queued
// here; the queue is built ONE room at a time by the same worker machinery the game's own loads use
// (load_ahead), and a next one only while no other build runs (building()), so the game's own loads
// keep the worker to themselves. The next room's draw_begin finds its model in `models` already built:
// the room_wait hold waits 0 ms. Which model is drawn, and how, is unchanged -- only when it is built.
//
// What is built and never drawn is kept under a byte cap (kKeepBytes, the model's own meshes and
// joints -- the textures its materials registered sit in the GPU's replacement buffer, which has its
// own ceiling and empties and refills itself as drawn, hd_deko3d.c). The oldest never-drawn room is
// dropped when the cap is crossed; a room the game drew is never dropped (it left `kept` at its first
// draw_begin), and the drop runs inside draw_begin -- the game's thread, between draws -- so what is
// being drawn is never under the drop either. All the state here is the game thread's alone, as
// models' and load_ahead's.
//
// room_preload_first (settings.ini, default off): the queue in the archive's order started Twilight
// Town's biggest room (tt_02, a 60 MB .kmc read in 1081 ms) in the very frame the scene began -- the
// session log of 8 Dec 22:44 -- so for its first 1.3 s the card and the import core were the preload's
// while the game read its own (tt_06_2's 33 ms read against ~7 ms alone; 217 of 300 VBlanks repeated,
// a 343 ms stall) and the room the game asked for next (tt_08_1) waited behind 135 MB of others. With
// the flag: the entered room's own siblings first (tt_06_1 -> tt_06_2), then the rest smallest file
// first (the biggest last), and no build starts until kSettle has passed since the world was entered or
// the game's own build last ran (the scene's start and every room it asks for keep the card to themselves).
//
// room_early (settings.ini, default off): Twilight Town's intro (8 Dec 23:22) plays the HD video of EV_S#4
// for ~50 s with the game held, and only when it ends does the game read the world and ask for tt_06_1
// (the clock tower's room): its 413 ms .kmc read was waited for (room_wait, 494 ms) after the video, the
// card idle all along. The first replaced room a trigger led to -- a scene's HD video starting (scene
// EV_S#4), a world's archive read (world mi/wd/wd_tt) -- is learned (room_early.txt beside settings.ini,
// one "<trigger>\t<room>" a line) and, the next time the trigger comes, built from that moment on: the
// game's ask then finds it built (or building, the wait shorter). A trigger never seen before starts
// nothing (the first viewing waits as before); a wrong guess costs one build kept under the cap. With
// it on, draw_begin also queues the world's other rooms after its own build has started, not before.
#include "model_parts.h"

#include "../core/session_log.h"
extern "C" {
#include "../core/rom.h"
#include "../../host/app/host.h" // khdays_host_gpu_skin_forget (a dropped model's meshes)
#include "names.h"
}

#include "../core/stall_parts.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#ifdef KHDAYS_SWITCH
extern "C" int khdays_switch_room_list_ahead(void);   /* profile_switch.c: settings.ini room_list_ahead */
extern "C" int khdays_switch_sys_pin(int core, const char *who); /* switch_sys.c */
extern "C" int khdays_switch_room_preload(void);       /* profile_switch.c: settings.ini room_preload */
extern "C" int khdays_switch_room_preload_first(void); /* profile_switch.c: settings.ini room_preload_first */
extern "C" int khdays_switch_room_early(void);         /* profile_switch.c: settings.ini room_early */
#endif

namespace khdays::model_parts {

namespace {

using Clock = std::chrono::steady_clock;

// Whether the flag is on: the Switch's settings.ini room_preload; the host's proof harness
// (tools/tests/room_preload_test.cpp) turns it on with KHDAYS_ROOM_PRELOAD=1.
bool preload_on()
{
#ifdef KHDAYS_SWITCH
    return khdays_switch_room_preload() != 0;
#else
    static int on = -1;
    if (on < 0) {
        const char *v = std::getenv("KHDAYS_ROOM_PRELOAD");
        on = v != nullptr && std::strcmp(v, "1") == 0 ? 1 : 0;
    }
    return on != 0;
#endif
}

// room_preload_first: the Switch's settings.ini; the proof harness's KHDAYS_ROOM_PRELOAD_FIRST=1.
bool first_on()
{
#ifdef KHDAYS_SWITCH
    return khdays_switch_room_preload_first() != 0;
#else
    static int on = -1;
    if (on < 0) {
        const char *v = std::getenv("KHDAYS_ROOM_PRELOAD_FIRST");
        on = v != nullptr && std::strcmp(v, "1") == 0 ? 1 : 0;
    }
    return on != 0;
#endif
}

// room_early: the Switch's settings.ini; the proof harness's KHDAYS_ROOM_EARLY=1.
bool early_on()
{
#ifdef KHDAYS_SWITCH
    return khdays_switch_room_early() != 0;
#else
    static int on = -1;
    if (on < 0) {
        const char *v = std::getenv("KHDAYS_ROOM_EARLY");
        on = v != nullptr && std::strcmp(v, "1") == 0 ? 1 : 0;
    }
    return on != 0;
#endif
}

// room_list_ahead: the Switch's settings.ini; the proof harness's KHDAYS_ROOM_LIST_AHEAD=1. A world's rooms are found
// (its archive's members unpacked and named, the mods' files looked up, their sizes asked of the card) on core 2, not
// inside the draw that entered the world: 314 to 568 ms in one go there (21-24 Dec, once a world).
bool list_ahead_on()
{
#ifdef KHDAYS_SWITCH
    return khdays_switch_room_list_ahead() != 0;
#else
    static int on = -1;
    if (on < 0) {
        const char *v = std::getenv("KHDAYS_ROOM_LIST_AHEAD");
        on = v != nullptr && std::strcmp(v, "1") == 0 ? 1 : 0;
    }
    return on != 0;
#endif
}

// room_early's learned triggers, beside settings.ini; the proof harness names its own (none: kept in memory).
std::string early_map_path()
{
#ifdef KHDAYS_SWITCH
    return "sdmc:/switch/khdays/room_early.txt";
#else
    const char *v = std::getenv("KHDAYS_ROOM_EARLY_MAP");
    return v != nullptr ? v : "";
#endif
}

// room_preload_first's quiet time: no build of ours starts until this long after the world was entered or
// the game's own build was last seen running (a scene's first second: its own reads, its music's stream).
// The proof harness shortens it (KHDAYS_ROOM_PRELOAD_SETTLE_MS).
std::chrono::milliseconds settle()
{
    long ms = 1000;
#ifndef KHDAYS_SWITCH
    if (const char *v = std::getenv("KHDAYS_ROOM_PRELOAD_SETTLE_MS"))
        ms = std::strtol(v, nullptr, 10);
#endif
    return std::chrono::milliseconds(ms);
}

// One room of the queue: everything load_ahead asks of the game's model, as draw_begin's own load
// branch names it (the key models are kept by, the room's name, the mod's file, the game's file and
// the model's offset in it).
struct Room {
    std::string key, name, path, file;
    u32 offset = 0;
    std::uint64_t bytes = 0; // room_preload_first: what its build reads (its .kmc, else its model file)
};

// A built room the game has not drawn yet (kept under the cap): what it cost and when it was built.
struct Kept {
    std::uint64_t bytes = 0;
    Clock::time_point built = Clock::now();
};

std::vector<Room> queued;         // to build, the archive's own member order (room_preload_first: its own)
std::size_t queued_at = 0;         // the next one to start
std::string in_flight;            // the key of the room building now ("" none)
Room building_room;                // its own arguments, to poll load_ahead with
Clock::time_point building_began;
std::map<std::string, Kept> kept;  // by key: built, never drawn
std::uint64_t kept_bytes = 0;
std::set<std::string> worlds;      // worlds already enumerated ("mi/wd/wd_tt")
std::set<std::string> mine;        // every key this queue ever held (queued or building)
std::set<std::string> wanted;      // of those, the keys the game asked for itself: never kept
Clock::time_point quiet_since;     // room_preload_first: the world's entry or the game's own build last seen

// room_early: a trigger seen, not yet followed by a replaced room's ask
struct Trigger {
    std::string what; // "scene EV_S#4", "world mi/wd/wd_tt"
    Clock::time_point at;
};
std::map<std::string, std::string> learned; // trigger -> the first replaced room it led to
bool learned_read = false;
std::vector<Trigger> triggers;              // seen since the last replaced room's ask
struct Early {
    Room room;
    Clock::time_point began;
};
std::map<std::string, Early> early;         // by key: started by a trigger, its build not yet collected
std::map<std::string, Room> early_rooms;    // by key: every room a trigger started (its world queued when found)
std::mutex world_hint_lock;                 // the card's read may come on another thread: only this crosses it
std::string world_hint;                     // a world read, taken by the next poll ("" none)
// a trigger is followed by its room within this (a scene's HD videos run up to a few minutes)
constexpr std::chrono::seconds kLearnWindow{300};

// The never-drawn rooms' byte cap: the models' own meshes and joints, what the preload holds that the
// game would not (a room of Twilight Town's is ~5.5 MB; the whole world's ~25). The application's
// ~3.2 GB holds far more; the cap is the guardrail against a world mod far bigger than these.
constexpr std::uint64_t kKeepBytes = 256ull << 20;
// The GPU skinning's vertex arena is never given back (a dropped room's bytes stay): no room is built ahead
// once less than this is left, so the game's own rooms and characters still skin on the GPU.
constexpr std::uint32_t kSkinRoomFloor = 32u << 20;

// What a built room's model keeps in memory: its meshes' vertices (the 68-byte NeutralVertex, every
// attribute in its bytes) and indices, and its joints.
std::uint64_t model_bytes(const Model &m)
{
    std::uint64_t bytes = m.joints.size() * sizeof(Joint);
    for (const Mesh &mesh : m.meshes)
        bytes += mesh.vertices.size() * sizeof(khdays::assets::NeutralVertex) + mesh.indices.size() * 4;
    return bytes;
}

// What a room's build reads from the card: its .kmc (room_cache) when there, else its model file and a
// glTF's .bin beside it.
std::uint64_t file_bytes(const std::string &path)
{
    std::error_code ec;
    const std::filesystem::path model = u8(path);
    const std::filesystem::path kmc = u8(path + ".kmc");
    /* area_fast: one SD query for the .kmc, not exists() then file_size() (each an IPC call, ms each, on the game's
     * thread: 26 rooms at Twilight Town's entry) */
    const std::uint64_t cached = std::filesystem::file_size(kmc, ec);
    if (!ec)
        return cached;
    ec.clear();
    std::uint64_t bytes = std::filesystem::file_size(model, ec);
    if (ec)
        bytes = 0;
    std::filesystem::path bin = model;
    bin.replace_extension(".bin");
    if (std::filesystem::exists(bin, ec))
        bytes += std::filesystem::file_size(bin, ec);
    return bytes;
}

// A room's place in its world: its model's name up to the second underscore ("tt_06_1", "tt_06_2" and
// "tt_06_gateopen" are tt_06's), the rooms one scene draws together.
std::string place_of(const std::string &name)
{
    const std::size_t slash = name.rfind('/');
    const std::string model = slash == std::string::npos ? name : name.substr(slash + 1);
    const std::size_t one = model.find('_');
    const std::size_t two = one == std::string::npos ? one : model.find('_', one + 1);
    return two == std::string::npos ? model : model.substr(0, two);
}

// room_preload_first's order: the entered room's siblings first, then the smallest read first (equal
// sizes keep the archive's order).
void order_first(std::vector<Room> &rooms, const std::string &entered)
{
    const std::string place = place_of(entered);
    for (Room &r : rooms)
        r.bytes = file_bytes(r.path);
    std::stable_sort(rooms.begin(), rooms.end(), [&](const Room &a, const Room &b) {
        const bool sa = place_of(a.name) == place, sb = place_of(b.name) == place;
        if (sa != sb)
            return sa;
        return a.bytes < b.bytes;
    });
}

// models' key of a game model: draw_begin's own writing of it (models.cpp "<file>@<offset>").
std::string key_of(const std::string &file, u32 offset)
{
    char key[160];
    std::snprintf(key, sizeof(key), "%s@%x", file.c_str(), offset);
    return key;
}

// One room built and taken: kept for the game's next asking (never drawn: over the cap it is the one
// to go). Returns whether it was kept.
bool keep_built(const std::string &key, std::unique_ptr<Model> built, const Clock::time_point &began)
{
    if (built == nullptr || models.find(key) != models.end()) {
        return false; // it could not be read, or the game's own load won the race to it
    }
    const std::string name = built->name;
    if (room_of_replaced_world(built->name, built->path.c_str())) {
        built->room = true; // as draw_begin's own load branch flags it (the room's light tint)
    }
    const std::uint64_t bytes = model_bytes(*built);
    kept.emplace(key, Kept{bytes, Clock::now()});
    kept_bytes += bytes;
    models.emplace(key, std::move(built));
    khdays_log("models: %s preloaded in %.0f ms", name.c_str(),
               std::chrono::duration<double, std::milli>(Clock::now() - began).count());
    return true;
}

// The never-drawn rooms over the cap: the oldest goes (never one the game drew -- those are not in
// `kept` -- and the drop runs between draws, so the room being drawn is not under it either).
void drop_over_cap()
{
    while (kept_bytes > kKeepBytes && !kept.empty()) {
        const auto oldest = std::min_element(kept.begin(), kept.end(), [](const auto &a, const auto &b) {
            return a.second.built < b.second.built;
        });
        const auto it = models.find(oldest->first);
        if (it == models.end()) { // freed meanwhile by models_evict (room_keep off): its bytes leave the count too,
                                  // or the cap stays crossed and drops every kept room after it
            kept_bytes -= oldest->second.bytes;
            kept.erase(oldest);
            continue;
        }
        const std::string name = it->second != nullptr ? it->second->name : oldest->first;
        // its meshes' skin registrations go with it, so a mesh later placed at the same address can
        // never answer an old one's (skin_deko3d.c's registry is keyed by the Mesh address)
        if (it->second != nullptr)
            for (const Mesh &mesh : it->second->meshes)
                khdays_host_gpu_skin_forget(&mesh);
        kept_bytes -= oldest->second.bytes;
        kept.erase(oldest);
        models.erase(it);
        khdays_log("models: %s preloaded and never drawn: dropped, the kept rooms over their cap (%.1f MB left)",
                   name.c_str(), static_cast<double>(kept_bytes) / 1048576.0);
    }
}

} // namespace

// Whether `path` (a mod's model replacing `name`, "mi/wd/wd_<code>#<member>/mdl/<model>") is in the mod
// that also replaces the world's archive ("files/mi/wd/wd_<code>"). models.cpp's draw_begin asks this of
// every room it loads; the preload's enumeration asks it of the rooms it queues. (Moved here from
// models.cpp with the rest of the preload; the declaration it had there is model_parts.h's.)
bool room_of_replaced_world(const std::string &name, const char *path)
{
    const auto hash = name.find('#');
    if (name.rfind("mi/wd/wd_", 0) != 0 || hash == std::string::npos)
        return false;
    char archive[260];
    if (!khdays_mods_find(("files/" + name.substr(0, hash)).c_str(), archive, sizeof(archive)))
        return false;
    // mods/<Mod>/files/mi/wd/wd_<code>: the mod is four folders up
    const std::filesystem::path mod = u8(archive).parent_path().parent_path().parent_path().parent_path();
    /* area_fast: the paths compared as text first (both built by khdays_mods_find from the same mod folder and
     * name): equivalent() asks the SD for both files (two IPC calls, a room, every room the game loads and the
     * preload's enumeration) -- kept only for a spelling that differs */
    const std::filesystem::path own = (mod / "graphics" / (u8(name).string() + u8(path).extension().string()))
                                          .lexically_normal();
    const std::filesystem::path given = u8(path).lexically_normal();
    const auto low = [](std::string s) {
        for (char &c : s)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    if (low(own.generic_string()) == low(given.generic_string()))
        return true;
    std::error_code ec;
    return std::filesystem::equivalent(own, given, ec);
}

namespace {

// Every model the world's (replaced) archive holds, with the file and offset that name it in the game's
// own terms; the ones the mod ships graphics for are the replaced rooms. `skip_key` (the room the game is
// loading right now) is left out, `only` (room_early's one room) keeps that name alone; `named` the count.
std::vector<Room> replaced_rooms(const std::string &world, const std::string &skip_key, const char *only, int &named)
{
    struct Found {
        std::vector<Room> rooms;
        const std::string *skip;
        const char *only;
    } found;
    found.skip = &skip_key;
    found.only = only;
    named = khdays_names_world_models(
        world.c_str(),
        [](void *ctx, const char *room, const char *file, u32 offset) {
            Found *found = static_cast<Found *>(ctx);
            if (found->only != nullptr && std::strcmp(room, found->only) != 0) {
                return;
            }
            Room r;
            r.name = room;
            r.file = file;
            r.offset = offset;
            r.key = key_of(r.file, offset);
            if (r.key == *found->skip) {
                return; // the room the game is loading right now
            }
            for (const char *extension : {".gltf", ".glb", ".fbx", ".mdlx"}) {
                char relative[320], held[1024];
                std::snprintf(relative, sizeof(relative), "graphics/%s%s", room, extension);
                if (khdays_mods_find(relative, held, sizeof(held))) {
                    r.path = held;
                    break; // the first extension that is there, draw_begin's own order
                }
            }
            if (r.path.empty() || !room_of_replaced_world(r.name, r.path.c_str())) {
                return; // the game's own room, or another mod's file: never drawn as this world's
            }
            found->rooms.push_back(std::move(r));
        },
        &found);
    return std::move(found.rooms);
}

// room_early's learned triggers, read once from the card (or the harness's file).
void read_learned()
{
    if (learned_read) {
        return;
    }
    learned_read = true;
    const std::string path = early_map_path();
    if (path.empty()) {
        return;
    }
    std::ifstream in(path);
    std::string line;
    while (std::getline(in, line)) {
        const auto tab = line.find('\t');
        if (tab != std::string::npos && tab > 0 && tab + 1 < line.size()) {
            learned[line.substr(0, tab)] = line.substr(tab + 1);
        }
    }
    if (!learned.empty()) {
        khdays_log("models: room_early: %zu triggers learned before (%s)", learned.size(), path.c_str());
    }
}

void write_learned()
{
    const std::string path = early_map_path();
    if (path.empty()) {
        return;
    }
    std::ofstream out(path, std::ios::trunc);
    for (const auto &[trigger, room] : learned)
        out << trigger << '\t' << room << '\n';
}

// A replaced room asked for (draw_begin's load branch, or a room a trigger built found): the triggers
// seen since the last such ask led to it -- the first room after them, the one to build early next time.
// A world's read leads only to its own world's rooms.
void learn(const std::string &name)
{
    if (triggers.empty()) {
        return;
    }
    read_learned();
    bool changed = false;
    const auto now = Clock::now();
    for (const Trigger &t : triggers) {
        if (now - t.at > kLearnWindow) {
            continue;
        }
        if (t.what.rfind("world ", 0) == 0 && name.rfind(t.what.substr(6) + "#", 0) != 0) {
            continue;
        }
        auto &room = learned[t.what];
        if (room != name) {
            room = name;
            changed = true;
            khdays_log("models: room_early: %s led to %s: learned, built from it on next time", t.what.c_str(),
                       name.c_str());
        }
    }
    triggers.clear();
    if (changed) {
        write_learned();
    }
}

// A world's other rooms, found by a thread of their own (room_list_ahead): the thread writes `rooms` and `named`, then
// `done`; the game's thread reads them once it sees `done`, and joins it. Nothing else crosses.
struct Listing {
    std::string world, name, own_key;
    std::string trigger; // room_early's: `name` alone is looked for, then built
    std::vector<Room> rooms;
    int named = 0;
    std::atomic<bool> done{false};
    std::thread thread;
};
std::vector<Listing *> listings; // the game's thread's; one still running when the program ends is left as it is

void list_rooms(Listing &l)
{
    l.rooms = replaced_rooms(l.world, l.own_key, l.trigger.empty() ? nullptr : l.name.c_str(), l.named);
    if (!l.trigger.empty())
        return;
    if (first_on())
        order_first(l.rooms, l.name);
}

// The listing on a thread (room_list_ahead); false with the setting off or no thread to have: the caller's to do
bool list_on_thread(Listing *l)
{
    if (!list_ahead_on())
        return false;
    try {
        first_on(); // its answer is read once, here: the thread below only looks at it
        l->thread = std::thread([l] {
#ifdef KHDAYS_SWITCH
            khdays_switch_sys_pin(2, "the rooms' listing");
#endif
            try {
                list_rooms(*l);
            } catch (...) { // no memory: none built ahead, the game's own draws build them
                l->rooms.clear();
            }
            l->done.store(true, std::memory_order_release);
        });
    } catch (const std::system_error &) {
        return false;
    }
    listings.push_back(l);
    return true;
}

// A trigger's room found among its world's (`found` empty: not a replaced room now): its build starts.
void begin_early(const std::string &trigger, const std::string &name, std::vector<Room> &found)
{
    if (found.empty()) {
        khdays_log("models: room_early: %s's room %s is not a replaced room now", trigger.c_str(), name.c_str());
        return;
    }
    Room &r = found.front();
    if (models.find(r.key) != models.end() || building(r.key.c_str()) || early.count(r.key) != 0) {
        return; // built or building already
    }
    if (khdays_host_gpu_skin_room() < kSkinRoomFloor) {
        return; // the GPU skin arena nearly full: the game's own ask builds it, as without the flag
    }
    mine.insert(r.key);
    early_rooms[r.key] = r;
    const Clock::time_point began = Clock::now();
    std::unique_ptr<Model> built;
    if (!load_ahead(r.key, r.name, r.path, r.file.c_str(), r.offset, built)) {
        khdays_log("models: room_early: %s: %s built from now on", trigger.c_str(), r.name.c_str());
        early.emplace(r.key, Early{r, began});
        return;
    }
    if (keep_built(r.key, std::move(built), began)) { // no worker: built at once
        drop_over_cap();
    }
}

// The learned room's file looked for among its world's: every member of the archive read, 47-73 ms on the game's thread
// at each world's entry (29 Dec's log, "names" with 47-58 files), so on the listing's thread; poll_listings goes on.
void look_early(const std::string &trigger, const std::string &name)
{
    auto l = std::make_unique<Listing>();
    l->world = name.substr(0, name.find('#'));
    l->name = name;
    l->trigger = trigger;
    if (list_on_thread(l.get())) {
        l.release();
        return;
    }
    list_rooms(*l);
    begin_early(trigger, name, l->rooms);
}

// A trigger came (the game's thread): its learned room's build starts now, on the worker as a preload's.
void start_early(const std::string &trigger)
{
    read_learned();
    // a later trigger of the same kind supersedes the earlier (two scenes in a row: the second led to the room)
    const std::string kind = trigger.substr(0, trigger.find(' ') + 1);
    triggers.erase(std::remove_if(triggers.begin(), triggers.end(),
                                  [&](const Trigger &t) { return t.what.rfind(kind, 0) == 0; }),
                   triggers.end());
    triggers.push_back(Trigger{trigger, Clock::now()});
    const auto it = learned.find(trigger);
    if (it == learned.end()) {
        khdays_log("models: room_early: %s seen, nothing learned for it yet", trigger.c_str());
        return;
    }
    const std::string &name = it->second;
    const auto hash = name.find('#');
    if (hash == std::string::npos) {
        return;
    }
    look_early(trigger, name);
}

// The game's thread, every poll: the world read hinted meanwhile, and the early builds that finished.
void poll_early()
{
    std::string world;
    {
        std::lock_guard<std::mutex> hold(world_hint_lock);
        world.swap(world_hint);
    }
    if (!world.empty()) {
        start_early("world " + world);
    }
    for (auto it = early.begin(); it != early.end();) {
        const Room &r = it->second.room;
        if (wanted.count(r.key) != 0) {
            it = early.erase(it); // the game's own ask took its build (draw_begin's load_ahead collects it)
            continue;
        }
        std::unique_ptr<Model> built;
        if (!load_ahead(r.key, r.name, r.path, r.file.c_str(), r.offset, built)) {
            ++it;
            continue;
        }
        if (keep_built(r.key, std::move(built), it->second.began)) {
            drop_over_cap();
        }
        it = early.erase(it);
    }
}

// The game's thread: the world's rooms found, queued to build.
void queue_rooms(Listing &l)
{
    if (first_on())
        quiet_since = Clock::now();
    // the ones the game has built already (or is building) are not ours to build
    unsigned queued_now = 0;
    for (Room &r : l.rooms) {
        if (models.find(r.key) != models.end() || building(r.key.c_str())) {
            continue;
        }
        ++queued_now;
        mine.insert(r.key);
        queued.push_back(std::move(r));
    }
    khdays_log("models: %s entered: %d models in its archive, %u other rooms replaced, built ahead (room_preload)",
               l.world.c_str(), l.named, queued_now);
    if (first_on() && queued_now > 0) {
        const Room &first = queued[queued.size() - queued_now], &last = queued.back();
        khdays_log("models: room_preload_first: %s's own rooms first, then the smallest read first: %s %.1f MB "
                   "first, %s %.1f MB last; none starts until %lld ms after the game's own builds",
                   place_of(l.name).c_str(), first.name.c_str(),
                   static_cast<double>(first.bytes) / 1048576.0, last.name.c_str(),
                   static_cast<double>(last.bytes) / 1048576.0, static_cast<long long>(settle().count()));
    }
}

void poll_listings()
{
    for (std::size_t i = 0; i < listings.size();) {
        Listing *l = listings[i];
        if (!l->done.load(std::memory_order_acquire)) {
            ++i;
            continue;
        }
        l->thread.join();
        if (l->trigger.empty())
            queue_rooms(*l);
        else
            begin_early(l->trigger, l->name, l->rooms);
        delete l;
        listings.erase(listings.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

} // namespace

// The game's draw begins the build of a replaced world's room (models.cpp draw_begin): queue the
// world's OTHER replaced rooms, once a world. `name` the room's ("mi/wd/wd_tt#14/mdl/tt_06_1"), `path`
// its mod file, `own_key` the key the game's own load builds it under.
void room_preload_begin(const std::string &name, const char *path, const std::string &own_key)
{
    if (early_on()) {
        learn(name);
    }
    if (!preload_on() || name.rfind("mi/wd/wd_", 0) != 0) {
        return;
    }
    const auto hash = name.find('#');
    if (hash == std::string::npos) {
        return;
    }
    const std::string world = name.substr(0, hash);
    if (!worlds.insert(world).second) {
        return; // already queued (draw_begin asks again every redraw while its own room builds)
    }
    auto *l = new Listing;
    l->world = world;
    l->name = name;
    l->own_key = own_key;
    if (list_on_thread(l))
        return; // room_preload_poll queues what it finds
    const unsigned long long at = khdays_stall_part_now();
    list_rooms(*l);
    khdays_stall_part_add(KHDAYS_STALL_ROOMS, at);
    queue_rooms(*l);
    delete l;
}

// The game thread's poll, once every model draw (models.cpp draw_begin): the room whose build finished
// is kept for the game's next asking, and the next queued room starts only while no other build runs
// (the game's own load, or the game's wait on one of ours -- its draw_begin holds the thread there, and
// a next build would only compete with it for the worker).
void room_preload_poll()
{
    poll_listings();
    if (early_on()) {
        poll_early();
    }
    if (!preload_on()) {
        return;
    }
    if (!in_flight.empty()) {
        if (wanted.count(in_flight) != 0) {
            // the game asked for it while it built: its own draw takes it (draw_begin's load_ahead
            // finds the same build in flight and waits or redraws), ours to keep it is not
            in_flight.clear();
            return;
        }
        std::unique_ptr<Model> built;
        if (!load_ahead(building_room.key, building_room.name, building_room.path, building_room.file.c_str(),
                        building_room.offset, built)) {
            return; // still building
        }
        const std::string key = in_flight;
        const Clock::time_point began = building_began;
        in_flight.clear();
        if (keep_built(key, std::move(built), began)) {
            drop_over_cap();
        }
    }
    if (first_on() && in_flight.empty() && building(nullptr)) {
        quiet_since = Clock::now(); // the game's own build runs: the card is its own until it settles
    }
    if (in_flight.empty() && queued_at < queued.size() && !building(nullptr) &&
        khdays_host_gpu_skin_room() >= kSkinRoomFloor && (!first_on() || Clock::now() - quiet_since >= settle())) {
        const Room &r = queued[queued_at++];
        if (models.find(r.key) != models.end() || wanted.count(r.key) != 0) {
            return; // the game's own ask built it while it sat in the queue
        }
        std::unique_ptr<Model> built;
        in_flight = r.key;
        building_room = r;
        building_began = Clock::now();
        if (!load_ahead(r.key, r.name, r.path, r.file.c_str(), r.offset, built)) {
            return; // the build started on the worker
        }
        // it built at once (no worker to start) or could not be read: the answer as it stands
        const std::string key = r.key;
        const Clock::time_point began = building_began;
        const bool readable = built != nullptr;
        in_flight.clear();
        if (keep_built(key, std::move(built), began)) {
            drop_over_cap();
        } else if (!readable) {
            khdays_log("models: %s could not be read ahead: built when the game asks for it", r.name.c_str());
        }
    }
}

// draw_begin found the model already in `models` (models.cpp): a room built ahead, hit. The room leaves
// `kept` -- the game has drawn it now, and what is drawn is never dropped.
void room_preload_found(const std::string &key, const Model &found)
{
    if (const auto e = early_rooms.find(key); e != early_rooms.end()) {
        // a room a trigger built, found: the game's ask never reached the load branch, so its world's
        // other rooms are queued here, as that branch's room_preload_begin would have
        const Room r = e->second;
        early_rooms.erase(e);
        room_preload_begin(r.name, r.path.c_str(), key);
    }
    const auto it = kept.find(key);
    if (it == kept.end()) {
        return;
    }
    kept_bytes -= it->second.bytes;
    kept.erase(it);
    khdays_log("models: %s found preloaded", found.name.c_str());
}

// draw_begin is loading this key itself (models.cpp's load branch): the room is the game's own ask now,
// whatever the queue or the build in flight held for it -- never kept, never hit, never dropped.
void room_preload_wanted(const std::string &key)
{
    if (mine.count(key) == 0 && kept.count(key) == 0) {
        return; // not one of ours (every model load asks: the common case, one or two set looks)
    }
    wanted.insert(key);
    if (first_on()) {
        quiet_since = Clock::now();
    }
    const auto it = kept.find(key);
    if (it != kept.end()) { // the game's find came before its load branch, so a kept room was found and
                            // leaves there; if the order ever changes, the room is the game's now too
        kept_bytes -= it->second.bytes;
        kept.erase(it);
    }
}

// The proof harness's question (tools/tests/room_preload_test.cpp): whether anything is still queued or
// building. The game's own draw_begin needs no answer -- it polls every draw.
int room_preload_pending()
{
    if (!preload_on()) {
        return 0;
    }
return !listings.empty() || !in_flight.empty() || queued_at < queued.size();
}

// The proof harness's view of the queue: the rooms in the order they start, and how many have started.
std::vector<std::string> room_preload_queue()
{
    std::vector<std::string> names;
    for (const Room &r : queued)
        names.push_back(r.name);
    return names;
}

std::size_t room_preload_started()
{
    return queued_at;
}

bool room_early_on()
{
    return early_on();
}

} // namespace khdays::model_parts

// room_early's triggers (scene_trace.c: a scene's HD video started, the game's thread; saveworld.c: a world's
// archive read, the card's reader -- taken by the game thread's next poll).
extern "C" void khdays_room_early_scene(const char *scene)
{
    using namespace khdays::model_parts;
    if (scene != nullptr && scene[0] != '\0' && early_on()) {
        start_early(std::string("scene ") + scene);
    }
}

extern "C" void khdays_room_early_world(const char *world)
{
    using namespace khdays::model_parts;
    if (world != nullptr && world[0] != '\0' && early_on()) {
        std::lock_guard<std::mutex> hold(world_hint_lock);
        world_hint = world;
    }
}

namespace khdays::model_parts {

} // namespace khdays::model_parts
