// The game card's ROM, rebuilt from the extracted data (rom.h): read through the card bus as on the DS,
// each file through the VFS so a mod replaces it. The layout is the original's (a bigger mod file past
// the end, the FAT patched); gaps read 0xff; the three ranges the extraction drops stop the process.
#include "rom.h"
#include "enemy_overlays.h"
#include "stall_parts.h"
#include "file_cache.h" // FILECACHE: kept file bytes behind settings.ini's file_cache
#include "ram_preload.h" // RAM_PRELOAD: the hot loads' bytes primed before the game asks
#include "mods_index.h"  // the mods' index kept between starts
#include "load_freeze.h" // LOAD_FREEZE: a game file read ahead whole on its first load
#include "text_patches.h"

extern "C" {
#include "../../host/app/host.h"     // khdays_host_tell_no_data
#include "../../host/app/instance.h" // khdays_host_user_folder
#include "../mods/days.h"
#include "../mods/list.h"
void khdays_camp_preload(int language); // host/screens/camp_look.c
#include "origin.h"
#include "session_log.h"
}
#include "../menus/saveworld.h"
#include "../mods/fonts.h"
#include "../rooms/added.h"

#include "khdays/assets/message.h" // lz_decompress
#include "khdays/vfs/filesystem.h"

extern "C" {
#include <windows.h> // GlobalMemoryStatusEx (the Switch shim is C)
#ifdef KHDAYS_SWITCH
#include "../../host/switch/include/switch_sys.h" // khdays_switch_settings: the file_cache lever
#endif
}

#include <algorithm>
#include <cstdio>
#include <exception>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <array>
#include <list>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#ifdef KHDAYS_SWITCH
#include <atomic>
#include <chrono>
#include <memory>
#include <thread>
#endif
#include <vector>

namespace {

namespace fs = std::filesystem;

// A path from UTF-8 text (fs::u8path's, deprecated in C++20).
fs::path utf8_path(std::string_view text)
{
    return fs::path(std::u8string(text.begin(), text.end()));
}

struct Region {
    u32 start;
    u32 end;
    int kind;  // what serves it: see read_region
    int index; // file id for kind GAME_FILE
};

enum { HEADER, SYSTEM_BLOB, FAT, GAME_FILE, UNEXTRACTED };

std::vector<u8> header;
std::vector<u8> fat; // as the game reads it (moved mod files patched in)
struct Blob {
    u32 start;
    std::vector<u8> bytes;
};
std::vector<Blob> blobs; // arm9, arm7, overlay table, fnt
constexpr int OVERLAY_TABLE_BLOB = 2;

// The header's game code and ROM version of the US release whose layout rom.h describes.
constexpr char US_GAME_CODE[] = "YKGE";
constexpr u32 GAME_CODE_AT = 0x0c;
constexpr u32 ROM_VERSION_AT = 0x1e;
constexpr u8 US_ROM_VERSION = 0;
bool us_card;

// A US card's overlay table at the EU build's addresses: each 32-byte entry's RAM address and its
// static initializers' start and end (fields 1, 4 and 5; an empty one stays 0). Its file id and
// compressed size are the card's own.
void move_us_overlay_table(std::vector<u8> &table)
{
    constexpr u32 ENTRY = 32;
    constexpr int SHIFTED[] = {1, 4, 5};
    for (size_t at = 0; at + ENTRY <= table.size(); at += ENTRY) {
        for (const int field : SHIFTED) {
            u32 value;
            std::memcpy(&value, table.data() + at + 4 * field, 4);
            if (value != 0) {
                value += KHDAYS_US_SHIFT;
                std::memcpy(table.data() + at + 4 * field, &value, 4);
            }
        }
    }
}

// The enemies' overlays each at its own place (enemy_overlays.h): their RAM address and static initializers moved
// in the table, the DS's address kept (khdays_rom_overlay_home).
std::vector<u32> overlay_homes; // by overlay id; 0: not moved
void move_enemy_overlays(std::vector<u8> &table)
{
    constexpr u32 ENTRY = 32;
    for (size_t at = 0; at + ENTRY <= table.size(); at += ENTRY) {
        u32 entry[8];
        std::memcpy(entry, table.data() + at, sizeof(entry));
        if (entry[0] < KHDAYS_ENEMY_OVERLAY_FIRST || entry[0] > KHDAYS_ENEMY_OVERLAY_LAST) {
            continue;
        }
        const u32 home = entry[1];
        const u32 moved = KHDAYS_ENEMY_OVERLAYS + (entry[0] - KHDAYS_ENEMY_OVERLAY_FIRST) * KHDAYS_ENEMY_OVERLAY_SPAN;
        if (overlay_homes.size() <= entry[0]) {
            overlay_homes.resize(entry[0] + 1, 0);
        }
        overlay_homes[entry[0]] = home;
        for (const int field : {1, 4, 5}) {
            if (entry[field] != 0) {
                entry[field] = entry[field] - home + moved;
            }
        }
        std::memcpy(table.data() + at, entry, sizeof(entry));
    }
}

struct GameFile {
    fs::path path; // resolved through the VFS
    u32 size;
    std::vector<u8> bytes; // the port's wording of a file (text_patches.h), served from memory
};
std::vector<GameFile> files;
std::vector<std::string> game_paths; // by file id: the FNT's name, or _unnamed/file_NNNNN.bin
std::map<std::string, u32> file_ids; // the game's paths, as the FNT names them
std::vector<Region> regions;         // sorted by start
u32 image_end;                       // past everything placed

// The files the mods add (khdays_rom_add_file), by their paths in lower case: the image's range and id.
struct Added {
    u32 top, bottom, id;
};
std::map<std::string, Added> added;

std::string lower(std::string_view text)
{
    std::string s(text);
    for (char &c : s) {
        c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    }
    return s;
}

u32 le32(const u8 *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | static_cast<u32>(p[3]) << 24;
}
u16 le16(const u8 *p)
{
    return static_cast<u16>(p[0] | p[1] << 8);
}

// A path as UTF-8 (the message box's).
std::string utf8(const fs::path &p)
{
    const auto u = p.u8string();
    return std::string(u.begin(), u.end());
}

[[noreturn]] void fail(const std::string &what)
{
    std::fprintf(stderr, "rom: %s\n", what.c_str());
    std::fflush(stderr);
    // the player told too (a window's message box: the port may run with no console)
    std::error_code ec;
    const fs::path root = fs::absolute(khdays::vfs::data_root(), ec);
    khdays_host_tell_no_data(utf8(ec ? khdays::vfs::data_root() : root).c_str(), what.c_str());
    std::exit(8);
}

std::vector<u8> read_whole(const fs::path &path)
{
    std::ifstream in{path, std::ios::binary};
    if (!in) {
        fail("cannot read " + path.string());
    }
    return {std::istreambuf_iterator<char>(in), {}};
}

// FNT: file id -> game path.
void walk_fnt(const std::vector<u8> &fnt, u32 dir, const std::string &prefix, std::map<u32, std::string> &names)
{
    const u8 *entry = fnt.data() + 8 * (dir & 0xfff);
    const u8 *p = fnt.data() + le32(entry);
    u32 id = le16(entry + 4);
    for (;;) {
        const u8 type = *p++;
        if (type == 0) {
            return;
        }
        const std::string name(reinterpret_cast<const char *>(p), type & 0x7f);
        p += type & 0x7f;
        if (type & 0x80) {
            const u32 sub = le16(p);
            p += 2;
            walk_fnt(fnt, sub, prefix + name + "/", names);
        } else {
            names[id++] = prefix + name;
        }
    }
}

} // namespace

// Open files, most recently used first. The game reads a file in 0x200-byte blocks and opening costs
// most (a field's load reads about a hundred files), so up to 192 stay open, each with a buffer of up
// to 64 KB; a read that goes on where the last ended does not seek. Each thread has a reader of its
// own.
struct OpenFile {
    int id;
    std::vector<char> buffer;
    std::ifstream in;
    u32 at = ~0u; // where the next read would start without a seek
};
#ifdef KHDAYS_SWITCH
// The card's files in blocks kept for small reads that jump about (the sound archive's: hundreds of 1 KB reads a
// load, each a read off the SD), the last used kept
constexpr u32 kBlock = 32 * 1024;
constexpr std::size_t kBlocks = 32;
struct CachedBlock {
    int id = -1;
    u32 index = 0, size = 0;
    unsigned long long used = 0;
    std::vector<u8> bytes;
};
#endif
#ifdef KHDAYS_SWITCH
// The game's files read into memory by a thread after the start (preload_files): a read off the SD inside the
// game's frame made it late, and a late frame is slow motion. A file is served from memory once its pointer is
// set; until then from the SD as before. The pointers and sizes are fixed for ids below preload_count.
namespace {
std::unique_ptr<std::atomic<const u8 *>[]> preloaded;
std::vector<u32> preload_sizes;
u32 preload_count;
} // namespace
#endif
struct KhdaysRomReader {
    std::list<OpenFile> open_files;
#ifdef KHDAYS_SWITCH
    std::array<CachedBlock, kBlocks> blocks;
    unsigned long long uses = 0;
#endif
};

namespace {

KhdaysRomReader card_reader;

OpenFile &handle(KhdaysRomReader &reader, int id)
{
    auto &open_files = reader.open_files;
    for (auto it = open_files.begin(); it != open_files.end(); ++it) {
        if (it->id == id) {
            open_files.splice(open_files.begin(), open_files, it);
            return open_files.front();
        }
    }
    if (open_files.size() >= 192) {
        open_files.pop_back();
    }
    open_files.emplace_front();
    OpenFile &f = open_files.front();
    f.id = id;
    f.buffer.resize(std::min<std::size_t>(64 * 1024, files[id].size + 1u));
    f.in.rdbuf()->pubsetbuf(f.buffer.data(), static_cast<std::streamsize>(f.buffer.size()));
    f.in.open(files[id].path, std::ios::binary);
    if (!f.in) {
        fail("cannot open " + files[id].path.string());
    }
    return f;
}

#ifdef KHDAYS_SWITCH
extern "C" int khdays_switch_file_cache_on(void);  /* host/switch/compose2d_deko3d.c: the ab turn */
extern "C" int khdays_switch_keep_reads_on(void); /* compose2d_deko3d.c: the kept bytes' way this frame */
extern "C" int khdays_switch_load_freeze_on(void); /* compose2d_deko3d.c: LOAD_FREEZE's way this frame */

// FILECACHE: the cache itself (file_cache.h), one for every reader: its budget the setting's
// file_cache_mb, its lock the gate below (the game's thread and the sound's read the same kept
// bytes). Made on first use -- the settings are read before the first load but not necessarily
// before this file's own start.
std::mutex file_cache_gate;
KhdaysFileCache *file_cache;

void cache_lock(void *gate)
{
    static_cast<std::mutex *>(gate)->lock();
}

void cache_unlock(void *gate)
{
    static_cast<std::mutex *>(gate)->unlock();
}

KhdaysFileCache *file_cache_instance(void)
{
    static std::mutex making;
    std::lock_guard<std::mutex> held(making);
    if (file_cache == nullptr) {
        file_cache = khdays_file_cache_new((size_t)khdays_switch_settings()->file_cache_mb << 20);
        if (file_cache != nullptr)
            khdays_file_cache_set_lock(file_cache, cache_lock, cache_unlock, &file_cache_gate);
    }
    return file_cache;
}

// The SD behind the cache: the same open stream the direct read walks (handle), so a miss costs
// exactly what today's read costs and answers the same bytes (the bytes past the file's end
// left alone, as the stream leaves them).
struct StreamSource {
    KhdaysRomReader *reader;
    int id;
};

size_t stream_size(void *self)
{
    return files[static_cast<StreamSource *>(self)->id].size;
}

size_t stream_read(void *self, size_t offset, unsigned char *out, size_t size)
{
    StreamSource *s = static_cast<StreamSource *>(self);
    OpenFile &f = handle(*s->reader, s->id);
    f.in.clear();
    f.in.seekg(static_cast<std::streamoff>(offset));
    f.in.read(reinterpret_cast<char *>(out), static_cast<std::streamsize>(size));
    f.at = ~0u;
    return static_cast<size_t>(f.in.gcount());
}

// LOAD_FREEZE: the read-ahead's bookkeeping (load_freeze.h). Its budget is the kept bytes' own
// (file_cache_mb): the read-ahead never keeps more than the cache can hold, so filling a file
// ahead only changes when its bytes are read, never which bytes a load answers. On a file's first
// load, and only while the lever is on (khdays_switch_load_freeze_on, its ab turn), the file's
// head is read whole into the cache's kept ranges; its later loads are then RAM hits. The fill is
// the primer's own read (ram_preload.h) through the same stream, so the bytes are exactly the
// on-demand bytes.
KhdaysLoadFreeze load_freeze;

static void load_freeze_fill(int id, const KhdaysFileCacheSource *through)
{
    static int ready;
    if (khdays_switch_load_freeze_on() == 0)
        return;
    if (!ready) {
        ready = 1;
        khdays_load_freeze_init(&load_freeze, (size_t)khdays_switch_settings()->file_cache_mb << 20);
    }
    KhdaysFileCache *cache = file_cache_instance();
    if (cache == nullptr)
        return;
    /* A per-file cap: the small/medium files the loads repeat (the UI's archives, the fonts, a
     * save's files) read whole; a huge one keeps its head and the rest reads on demand as before. */
    static const size_t kFileCap = (size_t)4 << 20;
    const size_t size = files[id].size;
    const size_t want = size < kFileCap ? size : kFileCap;
    khdays_load_freeze_fill(&load_freeze, cache, id, game_paths[id].c_str(), size, want, through);
}

// The ab line's stats (compose2d_deko3d.c): the files read ahead whole in the window that just ran.
extern "C" void khdays_load_freeze_stats_log(const char *label)
{
    size_t bytes = 0;
    const size_t files_n = khdays_load_freeze_window(&load_freeze, &bytes);
    khdays_log("load_freeze: read ahead %zu files, %.1f MB (%s) in the window that just ran", files_n,
               bytes / 1048576.0, label);
}

void read_cached(KhdaysRomReader &reader, int id, u32 at, u8 *out, u32 size)
{
    StreamSource source = {&reader, id};
    KhdaysFileCacheSource through;
    through.size = stream_size;
    through.read = stream_read;
    through.write = nullptr; /* the card is read-only; the host's writes drop what is kept */
    through.self = &source;
    load_freeze_fill(id, &through); /* LOAD_FREEZE: the file read ahead whole on its first load */
    khdays_file_cache_read(file_cache_instance(), game_paths[id].c_str(), at, out, size, &through);
}
#endif

// The card's reads served as they were; read_region below adds the file_cache step 0's measurement.
void serve_region(KhdaysRomReader &reader, const Region &r, u32 offset, u8 *out, u32 size)
{
    const u32 at = offset - r.start;
    switch (r.kind) {
    case HEADER: std::memcpy(out, header.data() + at, size); return;
    case SYSTEM_BLOB: std::memcpy(out, blobs[r.index].bytes.data() + at, size); return;
    case FAT: std::memcpy(out, fat.data() + at, size); return;
    case GAME_FILE: {
        if (!files[r.index].bytes.empty()) {
            std::memcpy(out, files[r.index].bytes.data() + at, size);
            return;
        }
#ifdef KHDAYS_SWITCH
        if (static_cast<u32>(r.index) < preload_count) {
            if (const u8 *kept = preloaded[r.index].load(std::memory_order_acquire)) {
                const u32 have = preload_sizes[r.index];
                if (at < have)
                    std::memcpy(out, kept + at, std::min(size, have - at)); // past the end: as the stream read it
                return;
            }
        }
#endif
#ifdef KHDAYS_SWITCH
        if (khdays_switch_keep_reads_on() != 0) {
            /* FILECACHE/RAM_PRELOAD: the kept bytes first, the SD behind them (file_cache.h); with
             * both settings off (or in an ab lever's off window) this is today's block cache and
             * stream, below, untouched. The bytes served are the same either way (the cache reads
             * through the same stream): the lever changes where a load's bytes come from, never
             * which bytes. ram_preload's primer fills the same kept bytes before the game asks
             * (preload_files below), so a primed load is answered here with no SD seek. */
            read_cached(reader, r.index, at, out, size);
            return;
        }
#endif
        OpenFile &f = handle(reader, r.index);
#ifdef KHDAYS_SWITCH
        if (size < 2 * kBlock) {
            u32 done = 0;
            while (done < size) {
                const u32 index = (at + done) / kBlock, inside = (at + done) % kBlock;
                CachedBlock *b = nullptr, *oldest = &reader.blocks[0];
                for (CachedBlock &c : reader.blocks) {
                    if (c.id == r.index && c.index == index) {
                        b = &c;
                        break;
                    }
                    if (c.used < oldest->used)
                        oldest = &c;
                }
                if (b == nullptr) {
                    b = oldest;
                    b->bytes.resize(kBlock);
                    f.in.clear();
                    f.in.seekg(static_cast<std::streamoff>(index) * kBlock);
                    f.in.read(reinterpret_cast<char *>(b->bytes.data()), kBlock);
                    b->size = static_cast<u32>(f.in.gcount());
                    b->id = r.index;
                    b->index = index;
                    f.at = ~0u;
                }
                b->used = ++reader.uses;
                if (inside >= b->size)
                    break; // past the file's end: as the stream read it
                const u32 n = std::min(size - done, b->size - inside);
                std::memcpy(out + done, b->bytes.data() + inside, n);
                done += n;
            }
            return;
        }
#endif
        if (f.at != at || !f.in) {
            f.in.clear();
            f.in.seekg(at);
        }
        f.in.read(reinterpret_cast<char *>(out), size);
        f.at = f.in ? at + size : ~0u;
        return;
    }
    default: {
        char message[96];
        std::snprintf(message, sizeof(message), "the game read ROM bytes the extraction does not keep (0x%08x)",
                      offset);
        fail(message);
    }
    }
}

#ifdef KHDAYS_SWITCH
// FILECACHE step 0's measurement: what each file's reads cost while settings.ini's file_cache is on
// (or ab), summed over the 300-frame window and printed there (khdays_rom_load_stats_log): which
// loads really cost the stalls -- per file, the loads, the bytes and the milliseconds off the SD.
// Counted under the setting alone: with it off this wrapper is serve_region and nothing else.
struct LoadStat {
    unsigned long long loads = 0, bytes = 0, game = 0;
    double ms = 0;
};
std::vector<LoadStat> load_stats;
std::mutex load_stats_lock;
#endif

void read_region(KhdaysRomReader &reader, const Region &r, u32 offset, u8 *out, u32 size)
{
#ifdef KHDAYS_SWITCH
    if (r.kind == GAME_FILE && khdays_switch_settings()->file_cache != 0) {
        const auto began = std::chrono::steady_clock::now();
        serve_region(reader, r, offset, out, size);
        const double ms =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
        std::lock_guard<std::mutex> held(load_stats_lock);
        if (load_stats.size() <= static_cast<std::size_t>(r.index))
            load_stats.resize(static_cast<std::size_t>(r.index) + 1);
        LoadStat &stat = load_stats[static_cast<std::size_t>(r.index)];
        ++stat.loads;
        stat.bytes += size;
        stat.ms += ms;
        if (&reader == &card_reader) /* the game thread's own reader (khdays_rom_read); the sound
                                      * thread's is its own (khdays_rom_reader_read) */
            ++stat.game;
        return;
    }
#endif
    serve_region(reader, r, offset, out, size);
}

} // namespace

// A world's archive, the map pictures or a language's map chains with what the rooms the mods add put in them and a
// replaced world's rooms' own heights (runtime/rooms/added.h) into `out`; false when they change nothing.
static bool added_rooms(const std::string &game_path, const fs::path &source, std::vector<u8> &out)
{
    khdays_rooms_load();
    std::ifstream in(source, std::ios::binary);
    std::vector<u8> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    // a world's archive a mod replaces: its rooms' heights their own floors', where the game's do not hold them
    bool raised = false;
    if (game_path.rfind("mi/wd/wd_", 0) == 0 && khdays::vfs::find_in_mods(fs::path("files") / utf8_path(game_path))) {
        std::ifstream own(khdays::vfs::data_root() / "nitrofs" / utf8_path(game_path), std::ios::binary);
        const std::vector<u8> game_bytes((std::istreambuf_iterator<char>(own)), std::istreambuf_iterator<char>());
        raised = khdays_rooms_own_heights(game_bytes, bytes);
    }
    KhdaysGameFiles game;
    game.read = [](const std::string &other) {
        std::vector<u8> b;
        if (const auto path = khdays::vfs::resolve_original(other)) {
            std::ifstream file(*path, std::ios::binary);
            b.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
        }
        return b;
    };
    if (khdays_rooms_merge(game_path, bytes, out, game))
        return true;
    if (raised)
        out = std::move(bytes);
    return raised;
}

// The VFS reads the mods on as the game started, in the list's order (runtime/mods/list.h).
static void give_vfs_the_mods()
{
    std::vector<fs::path> active;
    for (int i = 0; i < khdays_mods_started_count(); ++i) {
        if (const char *path = khdays_mods_started_path(i)) {
            active.push_back(utf8_path(path));
        }
    }
    khdays::vfs::set_mods(std::move(active));
}

#ifdef KHDAYS_SWITCH
extern "C" int khdays_switch_sys_pin(int core, const char *who); /* switch_sys.c */
extern "C" int khdays_switch_sys_pin_spare(int fallback, const char *who); /* switch_sys.c: core 3 when granted */
extern "C" int khdays_textures_loading(void); /* runtime/mods/textures.c */
extern "C" void log_present(const char *format, ...); /* host/switch/present_deko3d.cpp */

namespace {

constexpr unsigned long long kPreloadLimit = 768ull << 20; // more than that and the SD serves them as before

// RAM_PRELOAD: prime one file's head (ram_preload.h) into the file cache under the same key
// read_cached serves (game_paths[id]), so a load inside the primed head hits it. Its own FILE per
// file -- never the shared reader (handle): the game's thread is reading through that one while
// this thread primes (the cache's own lock covers only the kept bytes).
struct PrimeSource {
    std::string path;
    size_t size;
    std::FILE *in;
};

size_t prime_size(void *self)
{
    return static_cast<PrimeSource *>(self)->size;
}

size_t prime_read(void *self, size_t offset, unsigned char *out, size_t size)
{
    PrimeSource *s = static_cast<PrimeSource *>(self);
    if (s->in == nullptr) {
        s->in = std::fopen(s->path.c_str(), "rb");
        if (s->in == nullptr)
            return 0;
    }
    std::fseek(s->in, static_cast<long>(offset), SEEK_SET);
    return std::fread(out, 1, size, s->in);
}

size_t prime_write(void *self, size_t offset, const unsigned char *data, size_t size)
{
    (void)self;
    (void)offset;
    (void)data;
    return size; // read-only, as the card is: the write reports itself and keeps nothing
}

size_t ram_preload_prime(KhdaysRamPreload *primer, const char *name, size_t want)
{
    const auto it = file_ids.find(name);
    if (it == file_ids.end() || it->second >= game_paths.size())
        return 0; // not in this install: the loads of it never come
    const u32 id = it->second;
    if (!files[id].bytes.empty() || files[id].size == 0)
        return 0; // served from memory already
    const auto u8 = files[id].path.u8string();
    PrimeSource source = {std::string(u8.begin(), u8.end()), files[id].size, nullptr};
    KhdaysFileCacheSource through;
    through.size = prime_size;
    through.read = prime_read;
    through.write = prime_write;
    through.self = &source;
    const size_t got = khdays_ram_preload_head(primer, file_cache_instance(), game_paths[id].c_str(),
                                               files[id].size, want, &through);
    if (source.in != nullptr)
        std::fclose(source.in);
    return got;
}

void preload_files(std::vector<std::string> paths)
{
    khdays_switch_sys_pin_spare(2, "the ROM's preload");
    // the HD fonts first: a text box's first use of one decoded its PNG on the game's thread
    for (const char *font : {"text/font_eu_08.nftr", "text/font_eu_08s.nftr", "text/font_eu_10.nftr",
                             "text/font_eu_10s.nftr", "text/font_eu_10all.nftr"})
        khdays::hd_fonts::preload(font);
    // the Menu Overhaul's camp pictures: its first opening decoded them on the window's thread (1.4 s).
    // Before the ROM's files (they took 40 s): the title's save list draws with them, and CONTINUE pressed sooner
    // held the window on the frame before it for 1.3-1.5 s
    const auto menu_began = std::chrono::steady_clock::now();
    khdays_camp_preload(khdays_settings_game_language());
    khdays_log("rom: the camp menu's pictures decoded ahead in %.2f s",
               std::chrono::duration<double>(std::chrono::steady_clock::now() - menu_began).count());
    const auto began = std::chrono::steady_clock::now();
    std::atomic<unsigned long long> total{0};
    std::atomic<u32> kept{0}, next{0};
    std::atomic<bool> no_memory{false};
    /* rom_readers: the files read by this many threads at once, each taking the next file (all on the spare core:
     * they wait on the SD, not the CPU). 22 Dec: 1876 files, 248 MB in 30-55 s one at a time -- mostly each file's
     * open (a few ms of the SD's own time each), which the others' overlap; the game's own loads before the end
     * read the SD (the World Map's first opening held 1.4 s) */
    /* A room's HD textures have the card to themselves: the first room entered 15 to 20 s after the start, this preload
     * (some 30 s) still running, waited 2147 and 2928 ms for them, 249 to 894 ms once it was over (26 Dec's log). Each
     * reader steps aside 15 s in all at most; what is not kept yet the game reads off the SD as before */
    std::atomic<unsigned> stepped{0};
    const auto step_aside = [&stepped](unsigned &left) {
        while (left > 0 && khdays_textures_loading() != 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            --left;
            ++stepped;
        }
    };
    const auto reader = [&](bool pin) {
        unsigned left = 15000 / 5;
        if (pin)
            khdays_switch_sys_pin_spare(2, "the ROM's preload");
        for (;;) {
            step_aside(left);
            const u32 id = next.fetch_add(1);
            if (id >= preload_count || no_memory.load())
                return;
        const u32 size = preload_sizes[id];
        if (size == 0 || paths[id].empty() || preloaded[id].load(std::memory_order_acquire) != nullptr)
            continue; // (boot_first's sound bank: kept before the game started)
        u8 *bytes = static_cast<u8 *>(std::malloc(size));
        if (bytes == nullptr) {
            khdays_log("rom: no memory for file %u (%u bytes): the rest stay on the SD", id, size);
            no_memory.store(true);
            return;
        }
        std::FILE *in = std::fopen(paths[id].c_str(), "rb");
        std::size_t got = 0;
        if (in != nullptr) {
            std::setvbuf(in, nullptr, _IONBF, 0); // read straight into `bytes` (the 1 MB reads below)
            while (got < size) {
                step_aside(left);
                const std::size_t n = std::fread(bytes + got, 1, std::min<std::size_t>(size - got, 1u << 20), in);
                if (n == 0)
                    break;
                got += n;
            }
            std::fclose(in);
        }
        if (got != size) {
            std::free(bytes);
            continue;
        }
        preloaded[id].store(bytes, std::memory_order_release); // never freed: the game reads it until the end
        total += size;
        ++kept;
        }
    };
    {
        const int readers = std::clamp(khdays_switch_settings()->rom_readers, 1, 4);
        std::vector<std::thread> more;
        for (int r = 1; r < readers; ++r)
            more.emplace_back(reader, true);
        reader(false);
        for (auto &t : more)
            t.join();
        khdays_log("rom: the preload read by %d threads", readers);
        log_present("rom: the preload over, %.1f s; its %d readers stepped aside %u ms in all for HD textures",
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count(), readers,
                    stepped.load() * 5u);
    }
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
    MEMORYSTATUSEX memory;
    memory.dwLength = sizeof(memory);
    if (!GlobalMemoryStatusEx(&memory)) {
        memory.ullAvailPhys = memory.ullTotalPhys = 0;
    }
    khdays_log("rom: %u files, %.1f MB kept in memory in %.1f s; %llu of %llu MB of memory free", kept.load(),
               total.load() / 1048576.0, seconds, (unsigned long long)(memory.ullAvailPhys >> 20),
               (unsigned long long)(memory.ullTotalPhys >> 20));
    // RAM_PRELOAD's primer (runtime/core/ram_preload.h): the loads the evidence log shows costing
    // the stalls -- snd/sound_data.sdat's bank index (evidence/run-1213-latest.log: 18,217 loads,
    // 17.6 s of SD seeks in the boot/title window alone), the fonts and the small UI archives --
    // kept before the game asks. Only when the whole-file preload above did NOT run
    // (preload_count == 0): where it did, serve_region's preloaded[] answer serves every file
    // from RAM already and priming would only keep the same bytes twice.
    if (preload_count == 0 && khdays_switch_settings()->ram_preload != 0) {
        const auto prime_began = std::chrono::steady_clock::now();
        KhdaysRamPreload primer;
        khdays_ram_preload_init(&primer, (size_t)khdays_switch_settings()->ram_preload_mb << 20);
        size_t primed = 0;
        primed += ram_preload_prime(&primer, "snd/sound_data.sdat", (size_t)16 << 20); // the bank index's head
        for (const char *font : {"text/font_eu_08.nftr", "text/font_eu_08s.nftr", "text/font_eu_10.nftr",
                                 "text/font_eu_10s.nftr", "text/font_eu_10all.nftr"})
            primed += ram_preload_prime(&primer, font, ~(size_t)0); // whole: a font file is small
        primed += ram_preload_prime(&primer, "ttl/ttl.p2", ~(size_t)0);
        primed += ram_preload_prime(&primer, "db/db.p2", ~(size_t)0);
        khdays_log("ram_preload: %zu bytes of the hot loads kept before the game asked (cap %d MB) in %.2f s",
                   primed, khdays_switch_settings()->ram_preload_mb,
                   std::chrono::duration<double>(std::chrono::steady_clock::now() - prime_began).count());
    }
}

void start_preload()
{
    const u32 count = static_cast<u32>(files.size());
    std::vector<std::string> paths(count);
    std::vector<u32> sizes(count, 0);
    unsigned long long total = 0;
    for (u32 id = 0; id < count; ++id) {
        if (!files[id].bytes.empty() || files[id].size == 0)
            continue; // served from memory already
        const auto u8 = files[id].path.u8string();
        paths[id].assign(u8.begin(), u8.end());
        sizes[id] = files[id].size;
        total += sizes[id];
    }
    if (total > kPreloadLimit) {
        khdays_log("rom: the files are %.1f MB, more than kept in memory: read off the SD", total / 1048576.0);
        if (khdays_switch_settings()->ram_preload == 0)
            return; // as before: nothing runs
        // RAM_PRELOAD: the small hot set still runs (preload_files): the HD fonts' and the camp
        // pictures' preloads and the primer, which this whole-file gate used to swallow along
        // with everything else (a modded/HD install is over the limit and lost them all).
        new std::thread(preload_files, std::vector<std::string>()); /* never detached nor freed */
        return;
    }
    preloaded.reset(new std::atomic<const u8 *>[count]);
    for (u32 id = 0; id < count; ++id)
        preloaded[id].store(nullptr, std::memory_order_relaxed);
    preload_sizes = std::move(sizes);
    preload_count = count;
    /* boot_first: the sound bank read whole before the game starts. The game's thread scans its index at boot in
     * ~18,000 tiny reads, each an SD seek (~1 ms): 17.6 s of black before the title (evidence/run-1213-latest.log,
     * 22 Dec's log the same), the preload thread reaching it only after. One 63 MB read is ~1-2 s */
    if (khdays_switch_settings()->boot_first != 0) {
        const auto began = std::chrono::steady_clock::now();
        for (u32 id = 0; id < count; ++id) {
            const std::string &path = paths[id];
            static const char kBank[] = "snd/sound_data.sdat";
            if (preload_sizes[id] == 0 || path.size() < sizeof(kBank) - 1 ||
                path.compare(path.size() - (sizeof(kBank) - 1), sizeof(kBank) - 1, kBank) != 0)
                continue;
            const u32 size = preload_sizes[id];
            u8 *bytes = static_cast<u8 *>(std::malloc(size));
            std::FILE *in = bytes != nullptr ? std::fopen(path.c_str(), "rb") : nullptr;
            std::size_t got = 0;
            if (in != nullptr) {
                std::setvbuf(in, nullptr, _IONBF, 0);
                while (got < size) {
                    const std::size_t n = std::fread(bytes + got, 1, std::min<std::size_t>(size - got, 4u << 20), in);
                    if (n == 0)
                        break;
                    got += n;
                }
                std::fclose(in);
            }
            if (got == size) {
                preloaded[id].store(bytes, std::memory_order_release); // never freed, as the preload's
            } else {
                std::free(bytes); // the preload thread reads it as before
                got = 0;
            }
            khdays_log("rom: boot_first: the sound bank (%u bytes) %s in %.2f s, before the game started", size,
                       got == size ? "kept" : "not read (left to the preload)",
                       std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count());
            break;
        }
    }
    new std::thread(preload_files, std::move(paths)); /* never detached (libnx's detach throws) nor freed */
}

} // namespace
#endif

#ifdef KHDAYS_SWITCH
extern "C" void khdays_boot_step(const char *step); // host/switch/present_deko3d.cpp
#define BOOT_STEP(step) khdays_boot_step(step)
#else
#define BOOT_STEP(step) ((void)0)
#endif

extern "C" int khdays_rom_init(void)
{
    BOOT_STEP("the mods' folders");
#ifdef KHDAYS_SWITCH
    std::set_terminate([] { // an exception nothing catches: named, not a silent black screen
        const char *what = "not a std::exception";
        std::string kept;
        try {
            if (std::current_exception())
                std::rethrow_exception(std::current_exception());
        } catch (const std::exception &e) {
            kept = e.what();
            what = kept.c_str();
        } catch (...) {
        }
        khdays_boot_step("STOPPED by an exception, named on the next line");
        khdays_boot_step(what);
        std::abort();
    });
#endif
    khdays_days_unpack_all("mods");                      // the .days mods' files copied out where the VFS reads them
    khdays_mods_scan("mods", khdays_host_user_folder()); // the VFS's mods root, beside the game
    khdays_mods_start();
    give_vfs_the_mods();
    if (!khdays::vfs::autodetect_data_root()) {
        std::error_code ec;
        const fs::path searched = fs::absolute("data/extracted", ec);
        std::fprintf(stderr, "rom: no extracted data under data/extracted\n");
        khdays_host_tell_no_data(utf8(ec ? fs::path("data/extracted") : searched).c_str(), nullptr);
        return 0;
    }
    BOOT_STEP("the game's files");
    khdays_days_check_originals(utf8(khdays::vfs::data_root() / "nitrofs").c_str());
    const fs::path system = khdays::vfs::data_root() / "system";
    header = read_whole(system / "header.bin");
    if (header.size() != 0x200) {
        fail("system/header.bin is not a 0x200-byte cartridge header (re-run the extractor)");
    }
    const auto field = [](u32 offset) { return le32(header.data() + offset); };
    us_card =
        std::memcmp(header.data() + GAME_CODE_AT, US_GAME_CODE, 4) == 0 && header[ROM_VERSION_AT] == US_ROM_VERSION;

    const struct {
        const char *name;
        u32 offset_field;
        u32 size_field;
    } system_files[] = {
        {"arm9.bin", 0x20, 0x2c},
        {"arm7.bin", 0x30, 0x3c},
        {"arm9_overlay_table.bin", 0x50, 0x54},
        {"fnt.bin", 0x40, 0x44},
    };
    regions.push_back({0, 0x200, HEADER, 0});
    for (const auto &s : system_files) {
        Blob blob{field(s.offset_field), read_whole(system / s.name)};
        if (blob.bytes.size() != field(s.size_field)) {
            fail(std::string("system/") + s.name + " does not match the header's size");
        }
        regions.push_back({blob.start, blob.start + static_cast<u32>(blob.bytes.size()), SYSTEM_BLOB,
                           static_cast<int>(blobs.size())});
        blobs.push_back(std::move(blob));
    }
    if (us_card) {
        move_us_overlay_table(blobs[OVERLAY_TABLE_BLOB].bytes);
    }
    move_enemy_overlays(blobs[OVERLAY_TABLE_BLOB].bytes);
    fat = read_whole(system / "fat.bin");
    regions.push_back({field(0x48), field(0x48) + static_cast<u32>(fat.size()), FAT, 0});

    // Data the extraction does not keep (see the file comment).
    regions.push_back({0x200, 0x4000, UNEXTRACTED, 0});
    regions.push_back({field(0x20) + field(0x2c), field(0x50), UNEXTRACTED, 0});
    if (field(0x68) != 0) {
        const u32 banner = field(0x68);
        // Banner version 1 is 0x840 bytes; later versions are larger, and
        // the start is enough to stop on.
        regions.push_back({banner, banner + 0x840, UNEXTRACTED, 0});
    }

#ifdef KHDAYS_SWITCH
    BOOT_STEP("the mods' files/ and the game's folders listed");
    khdays::vfs::list_files([](const fs::path &folder, const khdays::vfs::ListedEntry &each) {
        return khdays_switch_sys_list(
                   utf8(folder).c_str(),
                   [](void *ctx, const char *name, int is_folder, long long size) {
                       (*static_cast<const khdays::vfs::ListedEntry *>(ctx))(name, is_folder != 0,
                                                                            static_cast<std::uintmax_t>(size));
                   },
                   const_cast<khdays::vfs::ListedEntry *>(&each)) != 0;
    });
#endif
    BOOT_STEP("the game's file list, with the mods' in it");
    // Files, by FAT id, through the VFS.
    std::map<u32, std::string> names;
    walk_fnt(blobs[3].bytes, 0xf000, "", names);
    for (const auto &[id, name] : names) {
        file_ids[name] = id;
    }
    const u32 count = static_cast<u32>(fat.size() / 8);
    u32 rom_end = field(0x80);
    files.resize(count);
    game_paths.resize(count);
    for (u32 id = 0; id < count; ++id) {
        const u32 start = le32(fat.data() + 8 * id);
        const u32 end = le32(fat.data() + 8 * id + 4);
        char unnamed[32];
        std::snprintf(unnamed, sizeof(unnamed), "_unnamed/file_%05u.bin", id);
        const auto it = names.find(id);
        const std::string game_path = it != names.end() ? it->second : unnamed;
        const auto path = khdays::vfs::resolve_original(game_path);
        if (!path) {
            fail("no file for " + game_path);
        }
        // a mission world a mod replaces (the studio's map editor): its rooms' models named from the start,
        // so the mod's are drawn even with HD graphics off (models.cpp)
        if (game_path.rfind("mi/wd/wd_", 0) == 0 &&
            khdays::vfs::find_in_mods(fs::path("files") / utf8_path(game_path))) {
            khdays_origin_want();
        }
        std::vector<u8> worded;
        if (khdays_text_patch(game_path, *path, worded)) {
            const u32 bytes = static_cast<u32>(worded.size());
            files[id] = {*path, bytes, std::move(worded)};
        } else if (khdays_rooms_serves(game_path) && added_rooms(game_path, *path, worded)) {
            const u32 bytes = static_cast<u32>(worded.size()); // the mods' rooms put after the world's own, their maps
            files[id] = {*path, bytes, std::move(worded)};
            if (game_path.rfind("mi/wd/wd_", 0) == 0)
                khdays_origin_want(); // their models named from the start, drawn as the mods' (models.cpp)
        } else {
            const auto known = khdays::vfs::listed_size(*path); // no question to the card for a listed one
            files[id] = {*path, static_cast<u32>(known ? *known : fs::file_size(*path)), {}};
        }
        const u32 size = files[id].size;
        game_paths[id] = game_path;
        u32 placed = start;
        if (size != end - start) {
            // A mod of another size: past everything else, 0x200-aligned.
            placed = (rom_end + 0x1ff) & ~0x1ffu;
            rom_end = placed + size;
            for (int b = 0; b < 4; ++b) {
                fat[8 * id + b] = static_cast<u8>(placed >> (8 * b));
                fat[8 * id + 4 + b] = static_cast<u8>((placed + size) >> (8 * b));
            }
        }
        if (size != 0) {
            regions.push_back({placed, placed + size, GAME_FILE, static_cast<int>(id)});
        }
    }
    std::sort(regions.begin(), regions.end(), [](const Region &a, const Region &b) { return a.start < b.start; });
    image_end = rom_end;
#ifdef KHDAYS_SWITCH
    BOOT_STEP("the preload's start (the sound bank)");
    start_preload();
#endif
    return 1;
}

namespace {

// A file the game does not have placed past everything else: read from `where`, or served from `bytes`.
int add(const char *path, const fs::path &where, std::uint64_t size, std::vector<u8> bytes)
{
    if (size == 0 || size > 0xffffffffull - image_end - 0x200u) {
        return 0;
    }
    const u32 placed = (image_end + 0x1ff) & ~0x1ffu;
    const u32 id = static_cast<u32>(files.size());
    image_end = placed + static_cast<u32>(size);
    files.push_back({where, static_cast<u32>(size), std::move(bytes)});
    game_paths.emplace_back(path);
    regions.push_back({placed, image_end, GAME_FILE, static_cast<int>(id)}); // the last: still in order
    added[lower(path)] = {placed, image_end, id};
    return 1;
}

} // namespace

extern "C" int khdays_rom_add_file(const char *path, const char *disk)
{
    const fs::path where = utf8_path(disk);
    std::error_code ec;
    const auto size = fs::file_size(where, ec);
    return !ec && add(path, where, size, {});
}

extern "C" int khdays_rom_add_bytes(const char *path, const unsigned char *data, unsigned int size)
{
    return add(path, {}, size, std::vector<u8>(data, data + size));
}

extern "C" int khdays_rom_add_alias(const char *path, const char *game_path)
{
    const auto it = file_ids.find(game_path);
    if (it == file_ids.end()) {
        return 0;
    }
    const u32 id = it->second;
    added[lower(path)] = {le32(fat.data() + 8 * id), le32(fat.data() + 8 * id + 4), id};
    return 1;
}

extern "C" int khdays_rom_added_file(const char *path, unsigned int *bounds)
{
    if (added.empty()) {
        return 0;
    }
    while (*path == '/') {
        ++path;
    }
    const auto it = added.find(lower(path));
    if (it == added.end()) {
        return 0;
    }
    bounds[0] = it->second.top;
    bounds[1] = it->second.bottom;
    bounds[2] = it->second.id;
    khdays_log("rom: the game opened %s, a mod's (the image's 0x%08x-0x%08x)", path, it->second.top, it->second.bottom);
    return 1;
}

extern "C" const u8 *khdays_rom_header(void)
{
    return header.data();
}

extern "C" int khdays_rom_is_us(void)
{
    return us_card ? 1 : 0;
}

extern "C" u32 khdays_rom_overlay_home(int id)
{
    return id >= 0 && static_cast<size_t>(id) < overlay_homes.size() ? overlay_homes[static_cast<size_t>(id)] : 0;
}

extern "C" int khdays_rom_language(int language)
{
    constexpr int ENGLISH = 1;
    constexpr int FRENCH = 2;
    return us_card && language != ENGLISH && language != FRENCH ? ENGLISH : language;
}

namespace {

#ifdef KHDAYS_SWITCH
// The card's reads the port has answered, all told (events.c khdays_beat_line): a load that hangs
// has them standing still, a slow one keeps them moving.
static unsigned long long switch_rom_reads, switch_rom_bytes;
#endif

// The regions are read-only once khdays_rom_init has built them, so any
// thread can read them with a reader of its own.
void read_rom(KhdaysRomReader &reader, u32 offset, u8 *destination, u32 size)
{
#ifdef KHDAYS_SWITCH
    ++switch_rom_reads;
    switch_rom_bytes += size;
#endif
    while (size != 0) {
        // The last region starting at or before offset.
        auto it = std::upper_bound(regions.begin(), regions.end(), offset,
                                   [](u32 value, const Region &r) { return value < r.start; });
        u32 chunk;
        if (it != regions.begin() && offset < std::prev(it)->end) {
            const Region &r = *std::prev(it);
            chunk = std::min(size, r.end - offset);
            read_region(reader, r, offset, destination, chunk);
        } else {
            // Padding up to the next region.
            const u32 next = it != regions.end() ? it->start : 0xffffffffu;
            chunk = std::min(size, next - offset);
            std::memset(destination, 0xff, chunk);
        }
        offset += chunk;
        destination += chunk;
        size -= chunk;
    }
}

} // namespace

extern "C" void khdays_rom_read(u32 offset, u8 *destination, u32 size)
{
    khdays_saveworld_card_read(offset); /* the mission worlds' archives read: the save list's world */
    const unsigned long long at = khdays_stall_part_now();
    read_rom(card_reader, offset, destination, size);
    khdays_stall_part_add(KHDAYS_STALL_READS, at);
}

#ifdef KHDAYS_SWITCH
extern "C" unsigned long long khdays_rom_reads(unsigned long long *bytes)
{
    if (bytes != nullptr) {
        *bytes = switch_rom_bytes;
    }
    return switch_rom_reads;
}

// The mem: report's file_cache numbers (memory_switch.c's consumers line, evidence/PLAN.md's
// step 0): what the cache keeps now, and the budget it keeps it under (settings.ini's
// file_cache_mb). 0/0 with file_cache off: the cache is made on the first cached load.
extern "C" void khdays_rom_file_cache_bytes(unsigned long long *used, unsigned long long *cap)
{
    *used = file_cache != nullptr ? (unsigned long long)khdays_file_cache_used(file_cache) : 0;
    *cap = (unsigned long long)khdays_switch_settings()->file_cache_mb << 20;
}

// FILECACHE step 0: the window's per-file reads (read_region's sums), one line each by cost: the
// loads, the bytes and the milliseconds they took. Once per 300 frames, behind the setting.
extern "C" void khdays_rom_load_stats_log(const char *label)
{
    void log_present(const char *format, ...); /* host/switch's present thread's */
    std::vector<LoadStat> window;
    {
        std::lock_guard<std::mutex> held(load_stats_lock);
        window.swap(load_stats);
    }
    std::vector<std::size_t> ids;
    unsigned long long loads = 0, game = 0, bytes = 0;
    double ms = 0;
    for (std::size_t id = 0; id < window.size(); ++id) {
        const LoadStat &s = window[id];
        if (s.loads == 0)
            continue;
        ids.push_back(id);
        loads += s.loads;
        game += s.game;
        bytes += s.bytes;
        ms += s.ms;
    }
    std::sort(ids.begin(), ids.end(),
              [&window](std::size_t a, std::size_t b) { return window[a].ms > window[b].ms; });
    log_present("file_cache %s: %u files read, %llu loads (%llu the game's thread), %.1f MB, %.1f ms "
                "in the window that just ran",
                label, (unsigned)ids.size(), loads, game, (double)bytes / 1048576.0, ms);
    for (std::size_t n = 0; n < ids.size(); ++n) {
        if (n == 24) {
            unsigned long long rest_loads = 0;
            double rest_ms = 0;
            for (std::size_t k = n; k < ids.size(); ++k) {
                rest_loads += window[ids[k]].loads;
                rest_ms += window[ids[k]].ms;
            }
            log_present("file_cache: and %u more files: %llu loads, %.1f ms",
                        (unsigned)(ids.size() - n), rest_loads, rest_ms);
            break;
        }
        const LoadStat &s = window[ids[n]];
        log_present("file_cache: %s: %llu loads (%llu the game's), %llu bytes, %.2f ms",
                    game_paths[ids[n]].c_str(), s.loads, s.game, s.bytes, s.ms);
    }
}
#endif

extern "C" void khdays_rom_file_cache_written(const char *path)
{
#ifdef KHDAYS_SWITCH
    if (file_cache != nullptr) {
        khdays_file_cache_drop(file_cache, path);
        return;
    }
#endif
    (void)path;
}

extern "C" KhdaysRomReader *khdays_rom_reader_new(void)
{
    return new KhdaysRomReader;
}

extern "C" void khdays_rom_reader_read(KhdaysRomReader *reader, u32 offset, u8 *destination, u32 size)
{
    read_rom(*reader, offset, destination, size);
}

extern "C" int khdays_rom_file_data(KhdaysRomReader *reader, const char *path, int entry, u8 **data, u32 *size)
{
    u32 top = 0, bytes = 0;
    std::vector<u8> out;
    bool packed = false;
    *data = nullptr;
    *size = 0;
    if (!khdays_rom_find(path, &top, &bytes)) {
        return 0;
    }
    if (entry < 0) {
        const std::size_t n = std::strlen(path);
        out.resize(bytes);
        read_rom(*reader, top, out.data(), bytes);
        packed = n > 2 && std::strcmp(path + n - 2, ".z") == 0;
    } else {
        u8 head[0x10], at[2], raw[4];
        if (bytes < sizeof(head)) {
            return 0;
        }
        read_rom(*reader, top, head, sizeof(head));
        const u32 count = le16(head + 2) & 0x1ffu;
        if (head[0] != 'P' || head[1] != '2' || static_cast<u32>(entry) >= count) {
            return 0;
        }
        read_rom(*reader, top + 0x10 + 2 * static_cast<u32>(entry), at, sizeof(at));
        read_rom(*reader, top + 0x10 + (count + 1) / 2 * 4 + 4 * static_cast<u32>(entry), raw, sizeof(raw));
        const u32 within = le32(head + 0xc) + (static_cast<u32>(le16(at)) << 9);
        const u32 length = le32(raw) & 0x7fffffffu;
        if (within > bytes || length > bytes - within) {
            return 0;
        }
        out.resize(length);
        read_rom(*reader, top + within, out.data(), length);
        packed = (le32(raw) & 0x80000000u) != 0;
    }
    if (packed) {
        try {
            out = khdays::assets::lz_decompress(out);
        } catch (...) {
            return 0;
        }
    }
    *data = static_cast<u8 *>(std::malloc(out.empty() ? 1 : out.size()));
    if (*data == nullptr) {
        return 0;
    }
    if (!out.empty()) {
        std::memcpy(*data, out.data(), out.size());
    }
    *size = static_cast<u32>(out.size());
    return 1;
}

extern "C" int khdays_rom_find(const char *path, u32 *offset, u32 *size)
{
    while (*path == '/') {
        ++path;
    }
    const auto it = file_ids.find(path);
    if (it == file_ids.end()) {
        const auto more = added.find(lower(path)); // a file a mod adds
        if (more == added.end()) {
            return 0;
        }
        *offset = more->second.top;
        *size = more->second.bottom - more->second.top;
        return 1;
    }
    *offset = le32(fat.data() + 8 * it->second);
    *size = le32(fat.data() + 8 * it->second + 4) - *offset;
    return 1;
}

extern "C" int khdays_rom_file_count(void)
{
    return static_cast<int>(fat.size() / 8); // the table's files, not the mods' added ones
}

extern "C" int khdays_rom_file_info(int id, char *path, int size, u32 *offset, u32 *bytes)
{
    if (id < 0 || id >= khdays_rom_file_count()) {
        return 0;
    }
    const std::string &name = game_paths[static_cast<std::size_t>(id)];
    if (name.size() + 1 > static_cast<std::size_t>(size)) {
        return 0;
    }
    std::memcpy(path, name.c_str(), name.size() + 1);
    *offset = le32(fat.data() + 8 * id);
    *bytes = le32(fat.data() + 8 * id + 4) - *offset;
    return 1;
}

extern "C" int khdays_rom_file_at(u32 offset, char *path, int size, u32 *within)
{
    const auto it = std::upper_bound(regions.begin(), regions.end(), offset,
                                     [](u32 value, const Region &r) { return value < r.start; });
    if (it == regions.begin() || offset >= std::prev(it)->end || std::prev(it)->kind != GAME_FILE) {
        return 0;
    }
    const Region &r = *std::prev(it);
    const std::string &name = game_paths[static_cast<std::size_t>(r.index)];
    if (name.size() + 1 > static_cast<std::size_t>(size)) {
        return 0;
    }
    std::memcpy(path, name.c_str(), name.size() + 1);
    *within = offset - r.start;
    return 1;
}

extern "C" int khdays_rom_area_at(u32 offset, char *name, int size, u32 *start, u32 *end)
{
    // the system blobs in the order khdays_rom_init reads them
    static const char *const blob_names[] = {"(the ARM9 binary)", "(the ARM7 binary)", "(the overlay table)",
                                             "(the FNT)"};
    const auto it = std::upper_bound(regions.begin(), regions.end(), offset,
                                     [](u32 value, const Region &r) { return value < r.start; });
    if (it == regions.begin() || offset >= std::prev(it)->end) {
        return 0;
    }
    const Region &r = *std::prev(it);
    std::string what;
    switch (r.kind) {
    case HEADER: what = "(the header)"; break;
    case SYSTEM_BLOB: what = r.index >= 0 && r.index < 4 ? blob_names[r.index] : "(a system file)"; break;
    case FAT: what = "(the FAT)"; break;
    case GAME_FILE: what = game_paths[static_cast<std::size_t>(r.index)]; break;
    default: return 0;
    }
    if (what.size() + 1 > static_cast<std::size_t>(size)) {
        return 0;
    }
    std::memcpy(name, what.c_str(), what.size() + 1);
    *start = r.start;
    *end = r.end;
    return 1;
}

#ifdef KHDAYS_SWITCH
/* The Switch's mod lookups. find_in_mods stats the name in every mod on the SD (an IPC call, milliseconds
 * each), and the models ask theirs inside the game's frame: a frame that ran late, the game slowed. The mods
 * are set once at the start, so a thread lists all their folders once (names in lower case: the SD's FAT
 * ignores case, as the stat did); until it is done a folder is listed when first asked. Answers are kept. */
namespace {

std::mutex mods_lock;
std::unordered_map<std::string, std::string> mods_known;                       /* relative -> path or "" */
std::unordered_map<std::string, std::unordered_set<std::string>> mods_folders; /* folder (lower) -> names */
bool mods_indexed;                                                             /* every folder is listed */
bool mods_walking;

std::string folder_key(const fs::path &folder)
{
    const auto u8 = folder.lexically_normal().u8string();
    std::string key = lower(std::string(u8.begin(), u8.end()));
    while (key.size() > 1 && key.back() == '/')
        key.pop_back();
    return key;
}

struct Listing {
    const fs::path *folder;
    std::unordered_set<std::string> *names;
    std::vector<fs::path> *subfolders;
};

std::unordered_set<std::string> list_folder(const fs::path &folder, std::vector<fs::path> *subfolders)
{
    std::unordered_set<std::string> names;
    const auto u8 = folder.u8string();
    Listing listing{&folder, &names, subfolders};
    khdays_switch_sys_list(std::string(u8.begin(), u8.end()).c_str(),
                           [](void *ctx, const char *name, int is_folder, long long) {
                               auto *l = static_cast<Listing *>(ctx);
                               l->names->emplace(lower(name));
                               if (l->subfolders != nullptr && is_folder)
                                   l->subfolders->push_back(*l->folder / utf8_path(name));
                           },
                           &listing);
    return names;
}

constexpr const char *MODS_INDEX = "sdmc:/switch/khdays/mods_index.txt";

std::string whole_file(const char *path)
{
    std::string text;
    if (std::FILE *in = std::fopen(path, "rb")) {
        std::fseek(in, 0, SEEK_END);
        const long size = std::ftell(in);
        std::rewind(in);
        if (size > 0 && size < (16 << 20)) {
            text.resize(static_cast<std::size_t>(size));
            text.resize(std::fread(text.data(), 1, text.size(), in));
        }
        std::fclose(in);
    }
    return text;
}

void keep_index(const std::string &key, const khdays::mods_index::Folders &all)
{
    const std::string text = khdays::mods_index::write(key, all), part = std::string(MODS_INDEX) + ".part";
    std::FILE *out = text.empty() ? nullptr : std::fopen(part.c_str(), "wb");
    if (out == nullptr)
        return;
    const bool whole = std::fwrite(text.data(), 1, text.size(), out) == text.size();
    if (std::fclose(out) != 0 || !whole) {
        std::remove(part.c_str());
        return;
    }
    std::remove(MODS_INDEX); /* the SD's rename does not replace; a file missing or cut short is listed again */
    std::rename(part.c_str(), MODS_INDEX);
}

/* The last start's index (mods_index.h) answers at once; the card is then listed again, a little at a time from a
 * minute on (some 5% of its time), and what changed since taken in and kept for the next start. With no index of
 * these mods, the card is listed at full speed, as before. */
void walk_mods()
{
    khdays_switch_sys_pin_spare(2, "the mods' index");
    std::unordered_map<std::string, std::unordered_set<std::string>> all, kept;
    std::vector<fs::path> todo;
    std::string key;
    for (int i = 0; i < khdays_mods_started_count(); ++i)
        if (const char *mod = khdays_mods_started_path(i)) {
            todo.push_back(utf8_path(mod));
            key += std::string(mod) + "|";
        }
    const bool known = khdays::mods_index::read(whole_file(MODS_INDEX), key, kept);
    if (known) {
        const std::size_t folders = kept.size();
        {
            std::lock_guard<std::mutex> lock(mods_lock);
            mods_folders = kept;
            mods_indexed = true;
        }
        khdays_log("mods: %zu folders known from the last start (mods_index.txt)", folders);
        std::this_thread::sleep_for(std::chrono::seconds(60));
    }
    std::size_t names = 0;
    while (!todo.empty()) {
        const fs::path folder = todo.back();
        todo.pop_back();
        auto listed = list_folder(folder, &todo);
        names += listed.size();
        all[folder_key(folder)] = std::move(listed);
        if (known)
            std::this_thread::sleep_for(std::chrono::milliseconds(60));
    }
    const std::size_t folders = all.size();
    const bool changed = !known || all != kept;
    if (changed) {
        std::lock_guard<std::mutex> lock(mods_lock);
        mods_folders = all;
        mods_indexed = true;
        if (known)
            mods_known.clear(); /* answered from the old names */
    }
    khdays_log("mods: %zu folders, %zu names indexed%s", folders, names,
               !known ? "" : changed ? " again: the mods changed since the last start" : " again: as the last start's");
    if (changed)
        keep_index(key, all);
}

std::string switch_mods_find(const char *relative);
} // namespace

/* player_ahead (models.cpp): the mods' index is done (khdays_mods_find answers without listing the SD) */
extern "C" int khdays_mods_indexed(void)
{
    std::lock_guard<std::mutex> lock(mods_lock);
    return mods_indexed ? 1 : 0;
}

namespace {
std::string switch_mods_find(const char *relative)
{
    /* The lock is held only for the maps, never across an SD listing (an IPC call, ms each): the game's
     * thread (the save list asks every frame) must not wait behind another thread's folder scan. */
    {
        std::lock_guard<std::mutex> lock(mods_lock);
        if (!mods_walking && khdays_mods_started_count() > 0) {
            mods_walking = true;
            new std::thread(walk_mods); /* never detached (libnx's detach throws) nor freed: it ends alone */
        }
        const auto it = mods_known.find(relative);
        if (it != mods_known.end())
            return it->second;
    }
    const fs::path rel = utf8_path(relative);
    const auto leaf_u8 = rel.filename().u8string();
    const std::string leaf = lower(std::string(leaf_u8.begin(), leaf_u8.end()));
    std::string text;
    for (int i = 0; i < khdays_mods_started_count() && text.empty(); ++i) {
        const char *mod = khdays_mods_started_path(i);
        if (mod == nullptr)
            continue;
        const fs::path candidate = utf8_path(mod) / rel;
        const std::string key = folder_key(candidate.parent_path());
        bool found = false, have = false;
        {
            std::lock_guard<std::mutex> lock(mods_lock);
            const auto listed = mods_folders.find(key);
            if (listed != mods_folders.end()) {
                have = true;
                found = listed->second.count(leaf) != 0;
            } else if (mods_indexed) {
                continue; /* no such folder */
            }
        }
        if (!have) {
            const unsigned long long at = khdays_stall_part_now();
            auto names = list_folder(candidate.parent_path(), nullptr); /* outside the lock */
            khdays_stall_part_add(KHDAYS_STALL_LISTS, at);
            found = names.count(leaf) != 0;
            std::lock_guard<std::mutex> lock(mods_lock);
            mods_folders.emplace(key, std::move(names));
        }
        if (found) {
            const auto utf8 = candidate.u8string();
            text.assign(utf8.begin(), utf8.end());
        }
    }
    /* kept once the index is whole: before, a folder listed alone is as good, so this is too */
    if (!text.empty() || khdays_mods_started_count() > 0) {
        std::lock_guard<std::mutex> lock(mods_lock);
        mods_known.emplace(relative, text);
    }
    return text;
}

} // namespace
#endif

#ifdef KHDAYS_SWITCH
extern "C" int khdays_mods_folder_names(const char *relative, void (*each)(void *ctx, const char *name), void *ctx)
{
    const fs::path rel = utf8_path(relative);
    int given = 0;
    for (int i = 0; i < khdays_mods_started_count(); ++i) {
        const char *mod = khdays_mods_started_path(i);
        if (mod == nullptr)
            continue;
        const std::string key = folder_key(utf8_path(mod) / rel);
        std::unordered_set<std::string> names; /* copied: `each` runs without the lock */
        {
            std::lock_guard<std::mutex> lock(mods_lock);
            if (!mods_indexed)
                return -1;
            const auto listed = mods_folders.find(key);
            if (listed != mods_folders.end())
                names = listed->second;
        }
        for (const auto &name : names) {
            each(ctx, name.c_str());
            ++given;
        }
    }
    return given;
}
#endif

extern "C" int khdays_mods_find(const char *relative, char *path, int size)
{
#ifdef KHDAYS_SWITCH
    const std::string text = switch_mods_find(relative);
    if (text.empty()) {
        return 0;
    }
#else
    const auto found = khdays::vfs::find_in_mods(utf8_path(relative));
    if (!found) {
        return 0;
    }
    const auto utf8 = found->u8string();
    const std::string text(utf8.begin(), utf8.end());
#endif
    if (text.size() + 1 > static_cast<std::size_t>(size)) {
        return 0;
    }
    std::memcpy(path, text.c_str(), text.size() + 1);
    return 1;
}
