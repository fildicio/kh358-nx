/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
// room_cache: a mod model file's import kept beside it (import_cache.h).
#include "import_cache.h"

#include <sys/stat.h>

#include <cstdio>
#include <cstring>
#include <optional>
#include <type_traits>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <set>
#include <thread>

#include "khdays/assets/image.h"

namespace khdays::import_cache {
namespace {

namespace assets = khdays::assets;

// Raise it whenever a cached struct gains, loses or changes a field (model_import.h, mesh.h, texture.h).
constexpr std::uint32_t kVersion = 2;

struct Head {
    char magic[4];
    std::uint32_t version, options, path_length; // path: the model file's name, without its folder
    std::uint64_t size;
    std::int64_t mtime;
    std::uint64_t file_hash; // the model file's bytes: its stand-in where the time differs (a copied file)
    std::uint64_t body, hash;
};
static_assert(sizeof(Head) == 56, "the .kmc header is 56 bytes, no padding");

// A path inside the model's folder is kept as this byte and the rest of the path, so the cache made on a PC
// reads back on the Switch (whose card path differs).
constexpr char kHere = '\x01';
static_assert(std::is_trivially_copyable_v<assets::NeutralVertex> && sizeof(assets::NeutralVertex) == 68,
              "a vertex is copied as its 68 bytes (no padding)");

// FNV-1a over 8-byte words: a torn or flipped body is refused, cheaply (one multiply per 8 bytes).
std::uint64_t checksum(const std::uint8_t *p, std::size_t n)
{
    std::uint64_t h = 1469598103934665603ULL;
    std::size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        std::uint64_t w;
        std::memcpy(&w, p + i, 8);
        h = (h ^ w) * 1099511628211ULL;
    }
    for (; i < n; ++i)
        h = (h ^ p[i]) * 1099511628211ULL;
    return h;
}

std::string folder_of(const std::string &file)
{
    const std::size_t slash = file.find_last_of("/\\");
    return slash == std::string::npos ? std::string() : file.substr(0, slash + 1);
}

std::string name_of(const std::string &file)
{
    return file.substr(folder_of(file).size());
}

// The whole file read in one go; false when it cannot be.
bool read_whole(const std::string &file, std::vector<std::uint8_t> &bytes)
{
    std::FILE *f = std::fopen(file.c_str(), "rb");
    if (f == nullptr)
        return false;
    std::setvbuf(f, nullptr, _IONBF, 0); // one big read straight into `bytes`, not the stream's small buffer
    bool ok = std::fseek(f, 0, SEEK_END) == 0;
    const long size = ok ? std::ftell(f) : -1;
    ok = size >= 0 && std::fseek(f, 0, SEEK_SET) == 0;
    if (ok) {
        try {
            bytes.resize(static_cast<std::size_t>(size));
        } catch (const std::exception &) {
            ok = false;
        }
    }
    ok = ok && std::fread(bytes.data(), 1, bytes.size(), f) == bytes.size();
    std::fclose(f);
    return ok;
}

bool stat_file(const std::string &file, std::uint64_t &size, std::int64_t &mtime)
{
    struct stat st;
    if (::stat(file.c_str(), &st) != 0)
        return false;
    size = static_cast<std::uint64_t>(st.st_size);
    mtime = static_cast<std::int64_t>(st.st_mtime);
    return true;
}

// The plain types copied as their bytes, vectors of them in one go.
template <class T>
constexpr bool flat = (std::is_arithmetic_v<T> && !std::is_same_v<T, bool>) || std::is_same_v<T, assets::NeutralVertex> ||
                      std::is_same_v<T, std::array<float, 16>> || std::is_same_v<T, std::array<float, 9>>;

struct Out {
    std::vector<std::uint8_t> b;
    std::string folder; // kHere's
    static constexpr bool reading = false;
    void raw(const void *p, std::size_t n)
    {
        const auto *c = static_cast<const std::uint8_t *>(p);
        b.insert(b.end(), c, c + n);
    }
    std::uint64_t count(std::uint64_t n, std::size_t) { raw(&n, 8); return n; }
};

struct In {
    std::string folder; // kHere's
    const std::uint8_t *p = nullptr;
    std::size_t n = 0, at = 0;
    bool ok = true;
    static constexpr bool reading = true;
    void raw(void *d, std::size_t k)
    {
        if (!ok || n - at < k) {
            ok = false;
            std::memset(d, 0, k);
            return;
        }
        std::memcpy(d, p + at, k);
        at += k;
    }
    // A vector's length, refused when its least bytes (`each` per element) would run past the body's end.
    std::uint64_t count(std::uint64_t, std::size_t each)
    {
        std::uint64_t c = 0;
        raw(&c, 8);
        if (ok && each != 0 && c > (n - at) / each)
            ok = false;
        return ok ? c : 0;
    }
};

template <class IO> void field(IO &io, std::string &s);
template <class IO> void place(IO &io, std::string &path);
template <class IO, class T> void field(IO &io, std::vector<T> &v);
template <class IO, class A, class B> void field(IO &io, std::pair<A, B> &v);
template <class IO> void field(IO &io, std::optional<std::string> &v);
template <class IO> void field(IO &io, assets::NeutralMesh &m);
template <class IO> void field(IO &io, assets::DecodedTexture &t);
template <class IO> void field(IO &io, assets::ImportedJoint &j);
template <class IO> void field(IO &io, assets::ImportedNode &n);
template <class IO> void field(IO &io, assets::ImportedTrack &t);
template <class IO> void field(IO &io, assets::ImportedAnimation &a);
template <class IO> void field(IO &io, assets::ImportedTextureAnimation::Step &s);
template <class IO> void field(IO &io, assets::ImportedTextureAnimation &a);

template <class IO, class T> std::enable_if_t<flat<T> || std::is_enum_v<T>> field(IO &io, T &v) { io.raw(&v, sizeof v); }

template <class IO> void field(IO &io, bool &v)
{
    std::uint8_t b = v ? 1 : 0;
    io.raw(&b, 1);
    v = b != 0;
}

template <class IO, class T, std::size_t N> std::enable_if_t<!flat<std::array<T, N>>> field(IO &io, std::array<T, N> &a)
{
    for (T &e : a)
        field(io, e);
}

template <class IO> void field(IO &io, std::string &s)
{
    const std::uint64_t n = io.count(s.size(), 1);
    if constexpr (IO::reading)
        s.resize(static_cast<std::size_t>(n));
    if (n != 0)
        io.raw(s.data(), static_cast<std::size_t>(n));
}

// A path, kHere standing for the model's folder (written) or replaced by it (read).
template <class IO> void place(IO &io, std::string &path)
{
    if constexpr (IO::reading) {
        field(io, path);
        if (!path.empty() && path[0] == kHere)
            path = io.folder + path.substr(1);
    } else {
        std::string kept = path;
        if (!io.folder.empty() && kept.compare(0, io.folder.size(), io.folder) == 0)
            kept = kHere + kept.substr(io.folder.size());
        field(io, kept);
    }
}

template <class IO, class T> void field(IO &io, std::vector<T> &v)
{
    const std::uint64_t n = io.count(v.size(), flat<T> ? sizeof(T) : 1);
    if constexpr (IO::reading)
        v.resize(static_cast<std::size_t>(n));
    if constexpr (flat<T>) {
        if (n != 0)
            io.raw(v.data(), static_cast<std::size_t>(n) * sizeof(T));
    } else {
        for (T &e : v)
            field(io, e);
    }
}

template <class IO, class A, class B> void field(IO &io, std::pair<A, B> &v)
{
    field(io, v.first);
    field(io, v.second);
}

template <class IO> void field(IO &io, std::optional<std::string> &v)
{
    bool has = v.has_value();
    field(io, has);
    if constexpr (IO::reading) {
        if (has)
            v.emplace();
        else
            v.reset();
    }
    if (has)
        field(io, *v);
}

template <class IO> void field(IO &io, assets::NeutralMesh &m)
{
    field(io, m.list_offset);
    field(io, m.name);
    field(io, m.texture_name);
    field(io, m.material_name);
    field(io, m.material_alpha);
    field(io, m.double_sided);
    field(io, m.alpha_mode);
    field(io, m.alpha_cutoff);
    field(io, m.repeat);
    field(io, m.mirror);
    field(io, m.scroll);
    field(io, m.texture_frames);
    field(io, m.texture_frames_loop);
    std::uint64_t from = m.texture_frames_loop_from;
    field(io, from);
    m.texture_frames_loop_from = static_cast<std::size_t>(from);
    field(io, m.sky);
    field(io, m.kh2_part);
    field(io, m.vertices);
    field(io, m.indices);
}

template <class IO> void field(IO &io, assets::DecodedTexture &t)
{
    field(io, t.name);
    field(io, t.palette_name);
    field(io, t.format_name);
    field(io, t.width); // a deferred picture's too: import_gltf scaled the UVs by it
    field(io, t.height);
    field(io, t.color_zero_transparent);
    field(io, t.rgba);
    place(io, t.source);
    field(io, t.deferred);
}

template <class IO> void field(IO &io, assets::ImportedJoint &j)
{
    field(io, j.palette_index);
    field(io, j.name);
    field(io, j.inverse_bind);
    field(io, j.world);
    field(io, j.parent);
    field(io, j.no_envelope);
    field(io, j.length);
    field(io, j.node);
}

template <class IO> void field(IO &io, assets::ImportedNode &n)
{
    field(io, n.name);
    field(io, n.parent);
    field(io, n.translation);
    field(io, n.rotation);
    field(io, n.scale);
    field(io, n.local);
}

template <class IO> void field(IO &io, assets::ImportedTrack &t)
{
    field(io, t.node);
    field(io, t.path);
    field(io, t.step);
    field(io, t.times);
    field(io, t.values);
}

template <class IO> void field(IO &io, assets::ImportedAnimation &a)
{
    field(io, a.name);
    field(io, a.duration);
    field(io, a.loop);
    field(io, a.loop_from);
    field(io, a.tracks);
}

template <class IO> void field(IO &io, assets::ImportedTextureAnimation::Step &s)
{
    field(io, s.kind);
    field(io, s.jump);
    field(io, s.min_frames);
    field(io, s.max_frames);
    field(io, s.sprite);
}

template <class IO> void field(IO &io, assets::ImportedTextureAnimation &a)
{
    field(io, a.texture);
    field(io, a.x);
    field(io, a.y);
    field(io, a.width);
    field(io, a.height);
    field(io, a.sprites);
    field(io, a.scripts);
    field(io, a.default_script);
    field(io, a.first_slot);
    field(io, a.slot_script);
}

template <class IO> void body(IO &io, assets::ImportedModel &m, Blocks &blocks)
{
    assets::NeutralModel &g = m.model;
    field(io, g.name);
    field(io, g.meshes);
    field(io, g.palette);
    field(io, g.object_matrices);
    field(io, g.object_names);
    field(io, g.object_parents);
    field(io, g.palette_bones);
    field(io, g.header_vertex_count);
    field(io, m.textures);
    field(io, m.joints);
    field(io, m.missing_textures);
    field(io, m.notes);
    field(io, m.nodes);
    field(io, m.animations);
    field(io, m.texture_animations);
    const std::uint64_t n = io.count(blocks.size(), 16);
    if constexpr (IO::reading) {
        for (std::uint64_t i = 0; i < n && io.ok; ++i) {
            std::pair<std::string, std::vector<std::uint8_t>> e;
            place(io, e.first);
            field(io, e.second);
            blocks.emplace(std::move(e.first), std::move(e.second));
        }
    } else {
        for (auto &[k, v] : blocks) {
            std::string key = k;
            place(io, key);
            field(io, v);
        }
    }
}

void say(std::string *why, const std::string &what)
{
    if (why != nullptr)
        *why = what;
}

} // namespace

std::string cache_path(const std::string &file)
{
    return file + ".kmc";
}

Blocks read_blocks(const assets::ImportedModel &model)
{
    Blocks blocks;
    for (const auto &[key, texture] : model.textures) {
        const std::string &png = texture.source;
        const std::size_t dot = png.rfind('.'), slash = png.rfind('/');
        if (png.empty() || dot == std::string::npos || (slash != std::string::npos && dot < slash) ||
            blocks.count(png) != 0)
            continue;
        std::FILE *f = std::fopen((png.substr(0, dot) + ".kbc").c_str(), "rb");
        if (f == nullptr)
            continue;
        std::setvbuf(f, nullptr, _IONBF, 0); // as read_whole's
        std::vector<std::uint8_t> bytes;
        if (std::fseek(f, 0, SEEK_END) == 0) {
            const long size = std::ftell(f);
            if (size > 0 && std::fseek(f, 0, SEEK_SET) == 0) {
                bytes.resize(static_cast<std::size_t>(size));
                if (std::fread(bytes.data(), 1, bytes.size(), f) != bytes.size())
                    bytes.clear();
            }
        }
        std::fclose(f);
        if (!bytes.empty())
            blocks.emplace(png, std::move(bytes));
    }
    return blocks;
}

namespace {

// Whether add_meshes (model_load.cpp texture_for) will need this deferred picture's texels: a face's, an unknown
// material's (its `partial`), or one no .kbc stands for -- none beside it, or one textures.c take_kbc refuses (a
// BC3 for an opaque material, or for a cut-out whose blocks' alphas are not all 0 or 255). A blend material's
// never (room_cache does not decode it: it is translucent whatever its alphas).
bool needs_texels(const assets::NeutralMesh &mesh, const assets::DecodedTexture &texture, const Blocks &blocks,
                  bool face)
{
    using AlphaMode = assets::NeutralMesh::AlphaMode;
    if (face || mesh.alpha_mode == AlphaMode::unknown)
        return true;
    if (mesh.alpha_mode == AlphaMode::blend)
        return false;
    const auto kept = blocks.find(texture.source);
    if (kept == blocks.end() || kept->second.size() < 20)
        return true;
    const std::uint8_t *head = kept->second.data();
    const std::uint32_t format = head[12] | head[13] << 8 | head[14] << 16 | std::uint32_t{head[15]} << 24;
    const bool soft = (head[16] & 1U) == 0;
    const float least = std::ceil(mesh.alpha_cutoff * 255.0F);
    return format != 1 && (mesh.alpha_mode == AlphaMode::opaque || soft || least < 1.0F || least > 255.0F);
}

} // namespace

int prepare(assets::ImportedModel &model, const Blocks &blocks, const std::string &file)
{
    std::set<std::string> faces;
    for (const auto &a : model.texture_animations)
        if (!a.sprites.empty() && !a.scripts.empty())
            faces.insert(a.texture);
    std::map<std::string, assets::DecodedTexture *> texture_of; // add_meshes' lookup: the last of a key
    for (auto &[key, texture] : model.textures)
        texture_of[key] = &texture;
    std::vector<std::pair<const std::string *, assets::DecodedTexture *>> jobs;
    std::set<const assets::DecodedTexture *> queued;
    for (const auto &mesh : model.model.meshes) {
        const auto t = texture_of.find(mesh.texture_name);
        if (t == texture_of.end() || !t->second->deferred || queued.count(t->second) != 0 ||
            !needs_texels(mesh, *t->second, blocks, faces.count(mesh.texture_name) != 0))
            continue;
        queued.insert(t->second);
        jobs.push_back({&t->first, t->second});
    }
    std::atomic<std::size_t> next{0};
    std::atomic<int> decoded{0};
    const auto work = [&] {
        for (std::size_t j = next++; j < jobs.size(); j = next++) {
            assets::DecodedTexture &texture = *jobs[j].second;
            const std::string source = !texture.source.empty() ? texture.source : folder_of(file) + *jobs[j].first;
            try {
                assets::DecodedTexture loaded = assets::read_image(source);
                texture.rgba = std::move(loaded.rgba);
                texture.width = loaded.width;
                texture.height = loaded.height;
                texture.deferred = false;
                ++decoded;
            } catch (const std::exception &) {
                // left deferred: add_meshes reads it as it always did, and says why it cannot
            }
        }
    };
    const unsigned threads =
        std::max(1U, std::min({std::thread::hardware_concurrency(), 4U, static_cast<unsigned>(jobs.size())}));
    std::vector<std::thread> pool;
    for (unsigned i = 1; i < threads && jobs.size() > 1; ++i)
        pool.emplace_back(work);
    work();
    for (std::thread &t : pool)
        t.join();
    return decoded;
}

bool write(const std::string &cache, const std::string &file, std::uint32_t options, const assets::ImportedModel &model,
           const Blocks &blocks, std::string *why)
{
    if (model.model.skinning != nullptr) {
        say(why, "a skinning program is not cached");
        return false;
    }
    const std::string name = name_of(file);
    Head head{};
    std::memcpy(head.magic, "KMC1", 4);
    head.version = kVersion;
    head.options = options;
    head.path_length = static_cast<std::uint32_t>(name.size());
    std::vector<std::uint8_t> source;
    if (!stat_file(file, head.size, head.mtime) || !read_whole(file, source) || source.size() != head.size) {
        say(why, "the model file cannot be read");
        return false;
    }
    head.file_hash = checksum(source.data(), source.size());
    Out out;
    out.folder = folder_of(file);
    body(out, const_cast<assets::ImportedModel &>(model), const_cast<Blocks &>(blocks));
    head.body = out.b.size();
    head.hash = checksum(out.b.data(), out.b.size());
    const std::string tmp = cache + ".tmp";
    std::FILE *f = std::fopen(tmp.c_str(), "wb");
    if (f == nullptr) {
        say(why, "cannot create " + tmp);
        return false;
    }
    bool ok = std::fwrite(&head, sizeof head, 1, f) == 1 && std::fwrite(name.data(), 1, name.size(), f) == name.size() &&
              std::fwrite(out.b.data(), 1, out.b.size(), f) == out.b.size();
    ok = std::fclose(f) == 0 && ok;
    if (!ok) {
        std::remove(tmp.c_str());
        say(why, "cannot write " + tmp + " (card full?)");
        return false;
    }
    std::remove(cache.c_str()); // a rename over an existing file fails on the Switch's card
    if (std::rename(tmp.c_str(), cache.c_str()) != 0) {
        std::remove(tmp.c_str());
        say(why, "cannot rename " + tmp);
        return false;
    }
    return true;
}

bool read(const std::string &cache, const std::string &file, std::uint32_t options, assets::ImportedModel &model,
          Blocks &blocks, std::string *why)
{
    model = {};
    blocks.clear();
    std::vector<std::uint8_t> bytes; // the whole .kmc: one open, one read
    if (!read_whole(cache, bytes)) {
        say(why, "none yet");
        return false;
    }
    const auto refuse = [&](const char *what) {
        model = {};
        blocks.clear();
        say(why, what);
        return false;
    };
    Head head{};
    if (bytes.size() < sizeof head)
        return refuse("truncated");
    std::memcpy(&head, bytes.data(), sizeof head);
    if (std::memcmp(head.magic, "KMC1", 4) != 0)
        return refuse("not a .kmc");
    if (head.version != kVersion)
        return refuse("another version");
    if (head.options != options)
        return refuse("made with other settings");
    const std::string name = name_of(file);
    if (head.path_length != name.size() || bytes.size() - sizeof head < name.size() ||
        std::memcmp(bytes.data() + sizeof head, name.data(), name.size()) != 0)
        return refuse("another model file's");
    const std::size_t start = sizeof head + name.size();
    if (bytes.size() - start != head.body)
        return refuse("truncated");
    std::uint64_t size = 0;
    std::int64_t mtime = 0;
    if (!stat_file(file, size, mtime) || size != head.size)
        return refuse("stale: the model file changed");
    bool restamp = false;
    if (mtime != head.mtime) {
        // a copied file (staged, or the .kmc made on a PC): the same bytes stand, its time then noted for next time
        std::vector<std::uint8_t> source;
        if (!read_whole(file, source) || source.size() != size ||
            checksum(source.data(), source.size()) != head.file_hash)
            return refuse("stale: the model file changed");
        restamp = true;
    }
    if (checksum(bytes.data() + start, head.body) != head.hash)
        return refuse("corrupt: its checksum differs");
    In in;
    in.folder = folder_of(file);
    in.p = bytes.data() + start;
    in.n = head.body;
    try {
        body(in, model, blocks);
    } catch (const std::exception &) {
        in.ok = false;
    }
    if (!in.ok || in.at != in.n)
        return refuse("corrupt: its fields run past its end");
    if (restamp) {
        head.mtime = mtime;
        if (std::FILE *f = std::fopen(cache.c_str(), "r+b")) {
            std::fwrite(&head, sizeof head, 1, f);
            std::fclose(f);
        }
        say(why, "its model file's time noted");
    }
    return true;
}

} // namespace khdays::import_cache
