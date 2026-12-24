/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
// mod_prep: an offline host tool that rewrites a mods tree's glTF models so the Switch loads and draws them sooner,
// with the same triangles. Per triangle primitive it welds the vertices that are bit-identical in every attribute
// (meshopt_generateVertexRemapMulti), orders the triangles for the vertex cache (meshopt_optimizeVertexCache; not
// for BLEND materials, whose triangle order is their drawing order) and the vertices for fetching
// (meshopt_optimizeVertexFetchRemap: optimizeVertexFetch for separate attribute streams). The rest of the file
// (materials, images, nodes, skins, animations, extras, names) is kept as its JSON text; accessors, bufferViews
// and buffers are rewritten. The binary goes to <stem>.bin beside the .gltf (cgltf reads it with one fread
// instead of decoding base64; --embed keeps base64). tools/tests/mod_prep_test.cpp proves the result through
// assets/src/gltf.cpp's import_gltf.
//
// Usage: mod_prep [--in DIR] [--out DIR] [--embed] [--with-assets] [--merge] [--merge-cell SIZE]
//                 [--simplify RATIO] [--simplify-error E] [Mod...]
//   --in           the mods tree to read (default: build-switch/package/sdmc/switch/khdays/mods)
//   --out          where the mirrored copies go (default: out-mods, gitignored)
//   --embed        keep the binary in the .gltf as base64
//   --with-assets  also clone every other file (PNGs, .kbc, ...): the output is then a whole mods tree
//   --merge        batch primitives into fewer meshes (off by default): primitives of the same material, attribute
//                  formats and skin (or, unskinned, the same static node chain: same transforms, same extras, nothing
//                  animated, no joint) whose centres fall in the same grid cell become one; BLEND materials never
//                  (their order is drawn). A model with a <stem>.bones.txt (hide_mesh & co. count meshes) is left.
//   --merge-cell   the grid cell's size in the model's units (default: its largest extent / 8)
//   --simplify     LOSSY, off by default: meshopt_simplify each welded primitive to RATIO of its triangles
//                  (meshopt_SimplifyLockBorder), at most --simplify-error (default 0.01) of its size
//   Mod...         only these mods (default: all)
// The output also holds mod_prep.json: each rewritten file and its source's FNV-1a 64 hash, which
// scripts/stage-switch-mods.py --mods-dir checks before laying a copy over the staged one.
//
// Build: tools/mod_prep/build.sh

#include "../../third_party/meshoptimizer/src/meshoptimizer.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#if defined(__APPLE__)
#include <sys/clonefile.h>
#endif

namespace fs = std::filesystem;

namespace {

// ---- a JSON tree that keeps numbers and strings as their text: what it does not change it writes back as read

struct Json {
    enum class Kind { null, boolean, number, string, array, object };
    Kind kind = Kind::null;
    std::string text;  // boolean/number: the literal; string: the characters between the quotes, escapes kept
    std::vector<Json> items;
    std::vector<std::pair<std::string, Json>> members;  // keys as written (escapes kept)

    static Json number(long long v) {
        Json j;
        j.kind = Kind::number;
        j.text = std::to_string(v);
        return j;
    }
    static Json number_text(std::string t) {
        Json j;
        j.kind = Kind::number;
        j.text = std::move(t);
        return j;
    }
    static Json string(std::string s) {
        Json j;
        j.kind = Kind::string;
        j.text = std::move(s);
        return j;
    }
    static Json array() {
        Json j;
        j.kind = Kind::array;
        return j;
    }
    static Json object() {
        Json j;
        j.kind = Kind::object;
        return j;
    }
    Json* find(const std::string& key) {
        if (kind != Kind::object) return nullptr;
        for (auto& [k, v] : members)
            if (k == key) return &v;
        return nullptr;
    }
    const Json* find(const std::string& key) const { return const_cast<Json*>(this)->find(key); }
    void set(const std::string& key, Json value) {
        if (Json* old = find(key)) *old = std::move(value);
        else members.emplace_back(key, std::move(value));
    }
    void erase(const std::string& key) {
        members.erase(std::remove_if(members.begin(), members.end(), [&](auto& m) { return m.first == key; }),
                      members.end());
    }
    long long integer() const {
        if (kind != Kind::number) throw std::runtime_error("a number expected");
        return std::stoll(text);
    }
    long long integer(const std::string& key, long long fallback) const {
        const Json* v = find(key);
        return v != nullptr ? v->integer() : fallback;
    }
};

struct Parser {
    const std::string& s;
    std::size_t at = 0;

    [[noreturn]] void fail(const char* what) const {
        throw std::runtime_error(std::string("JSON: ") + what + " at byte " + std::to_string(at));
    }
    char peek() const { return at < s.size() ? s[at] : '\0'; }
    void space() {
        while (at < s.size() && (s[at] == ' ' || s[at] == '\t' || s[at] == '\n' || s[at] == '\r')) ++at;
    }
    void expect(char c) {
        space();
        if (peek() != c) fail("unexpected character");
        ++at;
    }
    std::string string_body() {
        space();
        if (peek() != '"') fail("a string expected");
        const std::size_t start = ++at;
        while (at < s.size() && s[at] != '"') at += s[at] == '\\' ? 2 : 1;
        if (at >= s.size()) fail("an unterminated string");
        return s.substr(start, at++ - start);
    }
    Json value() {
        space();
        Json j;
        const char c = peek();
        if (c == '{') {
            j.kind = Json::Kind::object;
            ++at;
            space();
            if (peek() == '}') {
                ++at;
                return j;
            }
            for (;;) {
                std::string key = string_body();
                expect(':');
                j.members.emplace_back(std::move(key), value());
                space();
                if (peek() == ',') {
                    ++at;
                    continue;
                }
                expect('}');
                return j;
            }
        }
        if (c == '[') {
            j.kind = Json::Kind::array;
            ++at;
            space();
            if (peek() == ']') {
                ++at;
                return j;
            }
            for (;;) {
                j.items.push_back(value());
                space();
                if (peek() == ',') {
                    ++at;
                    continue;
                }
                expect(']');
                return j;
            }
        }
        if (c == '"') {
            j.kind = Json::Kind::string;
            j.text = string_body();
            return j;
        }
        const auto literal = [&](const char* word, Json::Kind kind) {
            const std::size_t n = std::strlen(word);
            if (s.compare(at, n, word) != 0) fail("an unknown literal");
            j.kind = kind;
            j.text = word;
            at += n;
        };
        if (c == 't') literal("true", Json::Kind::boolean);
        else if (c == 'f') literal("false", Json::Kind::boolean);
        else if (c == 'n') literal("null", Json::Kind::null);
        else {
            const std::size_t start = at;
            while (at < s.size() && std::strchr("+-0123456789.eE", s[at]) != nullptr) ++at;
            if (at == start) fail("a value expected");
            j.kind = Json::Kind::number;
            j.text = s.substr(start, at - start);
        }
        return j;
    }
};

void write_json(const Json& j, std::string& out) {
    switch (j.kind) {
    case Json::Kind::null: out += "null"; break;
    case Json::Kind::boolean:
    case Json::Kind::number: out += j.text; break;
    case Json::Kind::string:
        out += '"';
        out += j.text;
        out += '"';
        break;
    case Json::Kind::array:
        out += '[';
        for (std::size_t i = 0; i < j.items.size(); ++i) {
            if (i != 0) out += ',';
            write_json(j.items[i], out);
        }
        out += ']';
        break;
    case Json::Kind::object:
        out += '{';
        for (std::size_t i = 0; i < j.members.size(); ++i) {
            if (i != 0) out += ',';
            out += '"';
            out += j.members[i].first;
            out += "\":";
            write_json(j.members[i].second, out);
        }
        out += '}';
        break;
    }
}

std::string text_of(const Json* j) {
    std::string out;
    if (j != nullptr) write_json(*j, out);
    return out;
}

// ---- files, base64, hashes

std::string read_text(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) throw std::runtime_error("cannot read " + p.string());
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

void write_bytes(const fs::path& p, const void* data, std::size_t size) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
    if (!f) throw std::runtime_error("cannot write " + p.string());
}

std::uint64_t fnv1a64(const std::string& bytes) {
    std::uint64_t h = 0xcbf29ce484222325ULL;
    for (const unsigned char c : bytes) h = (h ^ c) * 0x100000001b3ULL;
    return h;
}

const char* const kBase64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::vector<std::uint8_t> base64_decode(const std::string& s, std::size_t from) {
    int table[256];
    std::fill(std::begin(table), std::end(table), -1);
    for (int i = 0; i < 64; ++i) table[static_cast<unsigned char>(kBase64[i])] = i;
    std::vector<std::uint8_t> out;
    out.reserve((s.size() - from) * 3 / 4);
    unsigned acc = 0;
    int bits = 0;
    for (std::size_t i = from; i < s.size(); ++i) {
        const int v = table[static_cast<unsigned char>(s[i])];
        if (v < 0) continue;  // '=' padding
        acc = (acc << 6) | static_cast<unsigned>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<std::uint8_t>(acc >> bits));
        }
    }
    return out;
}

std::string base64_encode(const std::vector<std::uint8_t>& b) {
    std::string out;
    out.reserve((b.size() + 2) / 3 * 4);
    for (std::size_t i = 0; i < b.size(); i += 3) {
        const unsigned n = (static_cast<unsigned>(b[i]) << 16) | (i + 1 < b.size() ? b[i + 1] << 8 : 0U) |
                           (i + 2 < b.size() ? b[i + 2] : 0U);
        out += kBase64[(n >> 18) & 63];
        out += kBase64[(n >> 12) & 63];
        out += i + 1 < b.size() ? kBase64[(n >> 6) & 63] : '=';
        out += i + 2 < b.size() ? kBase64[n & 63] : '=';
    }
    return out;
}

std::string uri_encode(const std::string& name) {
    std::string out;
    for (const unsigned char c : name) {
        if (std::isalnum(c) != 0 || std::strchr("-._~", c) != nullptr) {
            out += static_cast<char>(c);
        } else {
            char hex[4];
            std::snprintf(hex, sizeof hex, "%%%02X", c);
            out += hex;
        }
    }
    return out;
}

std::string uri_decode(const std::string& s) {
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            out += static_cast<char>(std::stoi(s.substr(i + 1, 2), nullptr, 16));
            i += 2;
        } else {
            out += s[i];
        }
    }
    return out;
}

void clone_file(const fs::path& from, const fs::path& to) {
    fs::create_directories(to.parent_path());
    fs::remove(to);
#if defined(__APPLE__)
    if (clonefile(from.c_str(), to.c_str(), 0) == 0) return;  // APFS copy-on-write: no space, no time
#endif
    fs::copy_file(from, to, fs::copy_options::overwrite_existing);
}

// ---- the glTF

int component_size(long long type) {
    switch (type) {
    case 5120:
    case 5121: return 1;
    case 5122:
    case 5123: return 2;
    case 5125:
    case 5126: return 4;
    default: throw std::runtime_error("an unknown componentType");
    }
}

int component_count(const std::string& type) {
    static const std::map<std::string, int> n = {{"SCALAR", 1}, {"VEC2", 2}, {"VEC3", 3}, {"VEC4", 4},
                                                 {"MAT2", 4},   {"MAT3", 9}, {"MAT4", 16}};
    const auto it = n.find(type);
    if (it == n.end()) throw std::runtime_error("an unknown accessor type");
    return it->second;
}

// An accessor's elements copied out tightly (elem bytes each).
struct Elements {
    std::size_t elem = 0, count = 0;
    std::vector<std::uint8_t> bytes;
};

struct Options {
    bool embed = false;
    bool merge = false;
    double merge_cell = 0.0;
    double simplify = 0.0;
    float simplify_error = 0.01F;
};

struct Stats {
    std::size_t vertices_before = 0, vertices_after = 0, triangles_before = 0, triangles_after = 0;
    std::size_t primitives_before = 0, primitives_after = 0, welded = 0, left = 0;
};

// A primitive read for welding: its attribute streams (by name, the file's order) and its triangles.
struct Gathered {
    std::size_t mesh = 0, index = 0;  // meshes[mesh].primitives[index]
    std::vector<std::string> names;
    std::vector<std::size_t> accessors;
    std::vector<Elements> streams;
    std::vector<std::uint32_t> indices;
    bool blend = false;
};

class Model {
public:
    Model(const fs::path& path, const Options& options) : options_(options) {
        const std::string text = read_text(path);
        Parser parser{text};
        root_ = parser.value();
        if (root_.kind != Json::Kind::object) throw std::runtime_error("not a glTF object");
        if (const Json* used = root_.find("extensionsUsed"); used != nullptr && !used->items.empty())
            throw std::runtime_error("left as it is: it uses extensions");
        if (Json* buffers = root_.find("buffers")) {
            for (const Json& b : buffers->items) {
                const Json* uri = b.find("uri");
                if (uri == nullptr) throw std::runtime_error("left as it is: a buffer without a uri (a .glb's)");
                if (uri->text.rfind("data:", 0) == 0) {
                    const std::size_t comma = uri->text.find(',');
                    if (comma == std::string::npos || uri->text.find(";base64,") == std::string::npos)
                        throw std::runtime_error("a data URI that is not base64");
                    buffers_.push_back(base64_decode(uri->text, comma + 1));
                } else {
                    const std::string file = read_text(path.parent_path() / uri_decode(uri->text));
                    buffers_.emplace_back(file.begin(), file.end());
                }
                const auto length = static_cast<std::size_t>(b.integer("byteLength", 0));
                if (buffers_.back().size() < length) throw std::runtime_error("a buffer shorter than its byteLength");
            }
        }
        merge_ = options.merge;
        if (merge_) {
            fs::path bones = path;
            bones.replace_extension(".bones.txt");
            if (fs::exists(bones)) {
                merge_ = false;  // its hide_mesh/limit_*_mesh/mesh_scale lines count the file's meshes
                notes_.push_back("not merged: " + bones.filename().string() + " numbers its meshes");
            }
        }
    }

    Stats optimise() {
        Stats stats;
        std::vector<Gathered> all;
        if (Json* meshes = root_.find("meshes")) {
            refs_ = accessor_references();
            for (std::size_t m = 0; m < meshes->items.size(); ++m) {
                Json* primitives = meshes->items[m].find("primitives");
                if (primitives == nullptr) continue;
                for (std::size_t p = 0; p < primitives->items.size(); ++p) {
                    ++stats.primitives_before;
                    Gathered g;
                    if (gather(m, p, g)) all.push_back(std::move(g));
                    else ++stats.left;
                }
            }
        }
        std::vector<std::vector<std::size_t>> groups =
            merge_ && !all.empty() ? merge_groups(all) : singles(all.size());
        std::set<std::pair<std::size_t, std::size_t>> dropped;  // primitives merged into another
        for (const auto& group : groups) {
            Gathered& first = all[group[0]];
            for (std::size_t k = 1; k < group.size(); ++k) {
                Gathered& other = all[group[k]];
                const auto base = static_cast<std::uint32_t>(first.streams[0].count);
                for (std::size_t s = 0; s < first.streams.size(); ++s) {
                    first.streams[s].bytes.insert(first.streams[s].bytes.end(), other.streams[s].bytes.begin(),
                                                  other.streams[s].bytes.end());
                    first.streams[s].count += other.streams[s].count;
                }
                for (const std::uint32_t i : other.indices) first.indices.push_back(base + i);
                dropped.insert({other.mesh, other.index});
                merged_away_accessors_.insert(other.accessors.begin(), other.accessors.end());
                if (const Json* ix = primitive_at(other.mesh, other.index).find("indices"))
                    merged_away_accessors_.insert(static_cast<std::size_t>(ix->integer()));
            }
            weld(first, stats);
        }
        if (!dropped.empty()) drop_primitives(dropped);
        stats.primitives_after = stats.primitives_before - dropped.size();
        repack();
        return stats;
    }

    // Writes the model to `out` (and its .bin); returns the bytes written.
    std::size_t write(const fs::path& out) {
        const std::string bin = out.stem().string() + ".bin";
        Json buffer = Json::object();
        if (const Json* old = root_.find("buffers"); old != nullptr && !old->items.empty()) {
            if (const Json* name = old->items[0].find("name")) buffer.set("name", *name);
        }
        buffer.set("byteLength", Json::number(static_cast<long long>(packed_.size())));
        buffer.set("uri", Json::string(options_.embed ? "data:application/octet-stream;base64," + base64_encode(packed_)
                                                      : uri_encode(bin)));
        Json buffers = Json::array();
        if (!packed_.empty()) buffers.items.push_back(std::move(buffer));
        if (buffers.items.empty()) root_.erase("buffers");
        else root_.set("buffers", std::move(buffers));
        std::string text;
        write_json(root_, text);
        write_bytes(out, text.data(), text.size());
        std::size_t size = text.size();
        fs::remove(out.parent_path() / bin);
        if (writes_bin()) {
            write_bytes(out.parent_path() / bin, packed_.data(), packed_.size());
            size += packed_.size();
        }
        return size;
    }

    bool writes_bin() const { return !options_.embed && !packed_.empty(); }
    const std::vector<std::string>& notes() const { return notes_; }

private:
    Options options_;
    bool merge_ = false;
    Json root_;
    std::vector<std::vector<std::uint8_t>> buffers_;
    std::vector<int> refs_;
    std::map<std::size_t, Elements> replaced_;  // accessors rewritten: their new elements, tight
    std::set<std::size_t> replaced_indices_;    // which of them are index accessors
    std::set<std::size_t> merged_away_accessors_;
    std::vector<std::uint8_t> packed_;
    std::vector<std::string> notes_;

    Json& array(const char* key) {
        Json* a = root_.find(key);
        if (a == nullptr) throw std::runtime_error(std::string("no ") + key);
        return *a;
    }
    Json& accessor(std::size_t i) { return array("accessors").items.at(i); }
    Json& primitive_at(std::size_t m, std::size_t p) {
        return array("meshes").items.at(m).find("primitives")->items.at(p);
    }

    // Every place an accessor is named (primitives, morph targets, skins, animation samplers).
    void each_accessor_reference(const std::function<void(Json&)>& visit) {
        const auto ref = [&](Json* v) {
            if (v != nullptr) visit(*v);
        };
        if (Json* meshes = root_.find("meshes")) {
            for (Json& mesh : meshes->items) {
                Json* primitives = mesh.find("primitives");
                if (primitives == nullptr) continue;
                for (Json& p : primitives->items) {
                    if (Json* a = p.find("attributes"))
                        for (auto& [k, v] : a->members) ref(&v);
                    ref(p.find("indices"));
                    if (Json* targets = p.find("targets"))
                        for (Json& t : targets->items)
                            for (auto& [k, v] : t.members) ref(&v);
                }
            }
        }
        if (Json* skins = root_.find("skins"))
            for (Json& s : skins->items) ref(s.find("inverseBindMatrices"));
        if (Json* animations = root_.find("animations"))
            for (Json& a : animations->items)
                if (Json* samplers = a.find("samplers"))
                    for (Json& s : samplers->items) {
                        ref(s.find("input"));
                        ref(s.find("output"));
                    }
    }

    std::vector<int> accessor_references() {
        const Json* accessors = root_.find("accessors");
        std::vector<int> refs(accessors != nullptr ? accessors->items.size() : 0, 0);
        each_accessor_reference([&](Json& v) { refs.at(static_cast<std::size_t>(v.integer()))++; });
        return refs;
    }

    Elements read(std::size_t index) {
        const Json& a = accessor(index);
        if (a.find("sparse") != nullptr) throw std::runtime_error("sparse");
        Elements e;
        const int csize = component_size(a.integer("componentType", 0));
        e.elem = static_cast<std::size_t>(csize * component_count(a.find("type")->text));
        e.count = static_cast<std::size_t>(a.integer("count", 0));
        e.bytes.assign(e.elem * e.count, 0);
        const Json* view_index = a.find("bufferView");
        if (view_index == nullptr) return e;  // all zeros
        const Json& view = array("bufferViews").items.at(static_cast<std::size_t>(view_index->integer()));
        const auto& buffer = buffers_.at(static_cast<std::size_t>(view.integer("buffer", 0)));
        const auto stride = static_cast<std::size_t>(view.integer("byteStride", static_cast<long long>(e.elem)));
        const auto start = static_cast<std::size_t>(view.integer("byteOffset", 0)) +
                           static_cast<std::size_t>(a.integer("byteOffset", 0));
        if (e.count != 0 && start + stride * (e.count - 1) + e.elem > buffer.size())
            throw std::runtime_error("an accessor past its buffer");
        for (std::size_t i = 0; i < e.count; ++i)
            std::memcpy(&e.bytes[i * e.elem], &buffer[start + i * stride], e.elem);
        return e;
    }

    static std::uint32_t index_at(const Elements& e, std::size_t i) {
        const std::uint8_t* p = &e.bytes[i * e.elem];
        if (e.elem == 1) return p[0];
        if (e.elem == 2) {
            std::uint16_t v;
            std::memcpy(&v, p, 2);
            return v;
        }
        std::uint32_t v;
        std::memcpy(&v, p, 4);
        return v;
    }

    const Json* material_of(const Json& primitive) {
        const Json* m = primitive.find("material");
        const Json* materials = root_.find("materials");
        if (m == nullptr || materials == nullptr) return nullptr;
        return &materials->items.at(static_cast<std::size_t>(m->integer()));
    }

    // Reads a primitive if it can be welded: triangles, no morph targets or extensions, accessors its own.
    bool gather(std::size_t m, std::size_t p, Gathered& g) {
        const Json& primitive = primitive_at(m, p);
        const Json* attributes = primitive.find("attributes");
        if (primitive.integer("mode", 4) != 4 || primitive.find("targets") != nullptr ||
            primitive.find("extensions") != nullptr || attributes == nullptr || attributes->find("POSITION") == nullptr)
            return false;
        g.mesh = m;
        g.index = p;
        for (const auto& [k, v] : attributes->members) {
            g.names.push_back(k);
            g.accessors.push_back(static_cast<std::size_t>(v.integer()));
        }
        const Json* indices_ref = primitive.find("indices");
        for (const std::size_t a : g.accessors)
            if (refs_.at(a) != 1) return false;  // shared with another primitive or a skin: left as it is
        if (indices_ref != nullptr && refs_.at(static_cast<std::size_t>(indices_ref->integer())) != 1) return false;
        try {
            for (const std::size_t a : g.accessors) g.streams.push_back(read(a));
        } catch (const std::runtime_error&) {
            return false;  // sparse
        }
        const std::size_t vertex_count = g.streams[0].count;
        for (const Elements& s : g.streams)
            if (s.count != vertex_count) return false;
        if (indices_ref != nullptr) {
            const Elements e = read(static_cast<std::size_t>(indices_ref->integer()));
            g.indices.resize(e.count);
            for (std::size_t i = 0; i < e.count; ++i) g.indices[i] = index_at(e, i);
        } else {
            g.indices.resize(vertex_count);
            for (std::size_t i = 0; i < vertex_count; ++i) g.indices[i] = static_cast<std::uint32_t>(i);
        }
        if (g.indices.empty() || g.indices.size() % 3 != 0) return false;
        for (const std::uint32_t i : g.indices)
            if (i >= vertex_count) return false;
        const Json* material = material_of(primitive);
        const Json* mode = material != nullptr ? material->find("alphaMode") : nullptr;
        g.blend = mode != nullptr && mode->text == "BLEND";
        return true;
    }

    static std::vector<std::vector<std::size_t>> singles(std::size_t n) {
        std::vector<std::vector<std::size_t>> out(n);
        for (std::size_t i = 0; i < n; ++i) out[i] = {i};
        return out;
    }

    // --merge: which gathered primitives become one. A primitive can join others when its mesh is on one node only
    // and that node is either skinned (its transform is ignored: the key is its skin) or static (no node from it to
    // the root is animated or a joint, the key the chain's transforms and extras, which make its world matrix and
    // its sky flag). The material (by index), the attribute names and formats and the grid cell of its centre (in
    // its own space: the same key, the same transform) must match too. BLEND materials are never merged.
    std::vector<std::vector<std::size_t>> merge_groups(const std::vector<Gathered>& all) {
        Json* nodes = root_.find("nodes");
        const std::size_t node_count = nodes != nullptr ? nodes->items.size() : 0;
        std::vector<long long> parent(node_count, -1);
        std::vector<int> mesh_users(array("meshes").items.size(), 0);
        std::vector<long long> mesh_node(mesh_users.size(), -1);
        for (std::size_t n = 0; n < node_count; ++n) {
            if (const Json* children = nodes->items[n].find("children"))
                for (const Json& c : children->items) parent.at(static_cast<std::size_t>(c.integer())) = static_cast<long long>(n);
            if (const Json* mesh = nodes->items[n].find("mesh")) {
                const auto m = static_cast<std::size_t>(mesh->integer());
                ++mesh_users.at(m);
                mesh_node[m] = static_cast<long long>(n);
            }
        }
        std::vector<bool> moving(node_count, false);  // animated or a joint
        if (const Json* animations = root_.find("animations"))
            for (const Json& a : animations->items)
                if (const Json* channels = a.find("channels"))
                    for (const Json& c : channels->items)
                        if (const Json* target = c.find("target"))
                            if (const Json* node = target->find("node")) moving.at(static_cast<std::size_t>(node->integer())) = true;
        if (const Json* skins = root_.find("skins"))
            for (const Json& s : skins->items)
                if (const Json* joints = s.find("joints"))
                    for (const Json& j : joints->items) moving.at(static_cast<std::size_t>(j.integer())) = true;

        const auto context = [&](std::size_t n, bool skinned) -> std::string {
            const Json& node = nodes->items[n];
            std::string key;
            if (skinned) key = "skin " + text_of(node.find("skin")) + ";";
            for (long long up = static_cast<long long>(n); up >= 0; up = parent[static_cast<std::size_t>(up)]) {
                const Json& u = nodes->items[static_cast<std::size_t>(up)];
                if (!skinned && moving[static_cast<std::size_t>(up)]) return {};
                key += text_of(u.find("extras")) + "|";
                if (!skinned)
                    for (const char* t : {"matrix", "translation", "rotation", "scale"}) key += text_of(u.find(t)) + "|";
                key += ";";
            }
            return key;
        };

        // the cell size: the model's largest extent / 8 unless given
        std::vector<std::array<float, 3>> centre(all.size());
        std::vector<bool> can(all.size(), false);
        float low[3] = {INFINITY, INFINITY, INFINITY}, high[3] = {-INFINITY, -INFINITY, -INFINITY};
        for (std::size_t i = 0; i < all.size(); ++i) {
            const Gathered& g = all[i];
            const std::size_t pos =
                static_cast<std::size_t>(std::find(g.names.begin(), g.names.end(), "POSITION") - g.names.begin());
            const Json& acc = accessor(g.accessors[pos]);
            if (acc.integer("componentType", 0) != 5126 || g.streams[pos].elem != 12) continue;
            float lo[3] = {INFINITY, INFINITY, INFINITY}, hi[3] = {-INFINITY, -INFINITY, -INFINITY};
            for (const std::uint32_t v : g.indices) {
                float p[3];
                std::memcpy(p, &g.streams[pos].bytes[v * 12], 12);
                for (int c = 0; c < 3; ++c) {
                    lo[c] = std::min(lo[c], p[c]);
                    hi[c] = std::max(hi[c], p[c]);
                }
            }
            for (int c = 0; c < 3; ++c) {
                centre[i][c] = (lo[c] + hi[c]) * 0.5F;
                low[c] = std::min(low[c], lo[c]);
                high[c] = std::max(high[c], hi[c]);
            }
            can[i] = std::isfinite(centre[i][0]) && std::isfinite(centre[i][1]) && std::isfinite(centre[i][2]);
        }
        double cell = options_.merge_cell;
        if (cell <= 0.0) cell = std::max({high[0] - low[0], high[1] - low[1], high[2] - low[2]}) / 8.0;
        if (!(cell > 0.0) || !std::isfinite(cell)) cell = 1.0;

        std::map<std::string, std::vector<std::size_t>> by_key;
        std::vector<std::vector<std::size_t>> groups;
        for (std::size_t i = 0; i < all.size(); ++i) {
            const Gathered& g = all[i];
            const Json& primitive = primitive_at(g.mesh, g.index);
            const Json& mesh = array("meshes").items[g.mesh];
            std::string key;
            if (can[i] && !g.blend && primitive.find("extras") == nullptr && mesh.find("extras") == nullptr &&
                mesh.find("weights") == nullptr && mesh_users[g.mesh] == 1) {
                const auto n = static_cast<std::size_t>(mesh_node[g.mesh]);
                key = context(n, nodes->items[n].find("skin") != nullptr);
            }
            if (key.empty()) {
                groups.push_back({i});
                continue;
            }
            key += "material " + text_of(primitive.find("material")) + ";";
            for (std::size_t s = 0; s < g.names.size(); ++s) {
                const Json& a = accessor(g.accessors[s]);
                key += g.names[s] + " " + text_of(a.find("componentType")) + " " + text_of(a.find("type")) + " " +
                       text_of(a.find("normalized")) + ";";
            }
            for (int c = 0; c < 3; ++c) key += std::to_string(static_cast<long long>(std::floor(centre[i][c] / cell))) + " ";
            by_key[key].push_back(i);
        }
        for (auto& [k, members] : by_key) groups.push_back(members);
        std::sort(groups.begin(), groups.end());  // by their first primitive: the file's order kept
        return groups;
    }

    void weld(Gathered& g, Stats& stats) {
        const std::size_t vertex_count = g.streams[0].count;
        std::vector<std::uint32_t>& indices = g.indices;

        // weld: one vertex for every set of bit-identical ones (all attributes)
        std::vector<meshopt_Stream> desc;
        for (const Elements& s : g.streams) desc.push_back({s.bytes.data(), s.elem, s.elem});
        std::vector<unsigned int> remap(vertex_count);
        std::size_t unique = meshopt_generateVertexRemapMulti(remap.data(), indices.data(), indices.size(),
                                                              vertex_count, desc.data(), desc.size());
        meshopt_remapIndexBuffer(indices.data(), indices.data(), indices.size(), remap.data());
        for (Elements& s : g.streams) {
            std::vector<std::uint8_t> to(unique * s.elem);
            meshopt_remapVertexBuffer(to.data(), s.bytes.data(), vertex_count, s.elem, remap.data());
            s.bytes = std::move(to);
            s.count = unique;
        }
        stats.triangles_before += indices.size() / 3;
        if (options_.simplify > 0.0) simplify(g);

        if (!g.blend) meshopt_optimizeVertexCache(indices.data(), indices.data(), indices.size(), unique);
        std::vector<unsigned int> fetch(unique);
        const std::size_t used = meshopt_optimizeVertexFetchRemap(fetch.data(), indices.data(), indices.size(), unique);
        meshopt_remapIndexBuffer(indices.data(), indices.data(), indices.size(), fetch.data());
        for (Elements& s : g.streams) {
            std::vector<std::uint8_t> to(used * s.elem);
            meshopt_remapVertexBuffer(to.data(), s.bytes.data(), unique, s.elem, fetch.data());
            s.bytes = std::move(to);
            s.count = used;
        }
        unique = used;

        stats.vertices_before += vertex_count;
        stats.vertices_after += unique;
        stats.triangles_after += indices.size() / 3;
        ++stats.welded;

        for (std::size_t i = 0; i < g.accessors.size(); ++i) replaced_[g.accessors[i]] = std::move(g.streams[i]);

        // indices: the smallest of u16/u32 that holds them (glTF keeps a type's largest value for restarts)
        Elements e;
        const long long type = unique < 65535 ? 5123 : 5125;
        e.elem = static_cast<std::size_t>(component_size(type));
        e.count = indices.size();
        e.bytes.resize(e.elem * e.count);
        for (std::size_t i = 0; i < e.count; ++i) {
            if (e.elem == 2) {
                const auto v = static_cast<std::uint16_t>(indices[i]);
                std::memcpy(&e.bytes[i * 2], &v, 2);
            } else {
                std::memcpy(&e.bytes[i * 4], &indices[i], 4);
            }
        }
        Json& primitive = primitive_at(g.mesh, g.index);
        std::size_t index_accessor;
        if (const Json* ix = primitive.find("indices")) {
            index_accessor = static_cast<std::size_t>(ix->integer());
        } else {
            Json a = Json::object();
            a.set("componentType", Json::number(type));
            a.set("count", Json::number(0));
            a.set("type", Json::string("SCALAR"));
            Json& accessors = array("accessors");
            accessors.items.push_back(std::move(a));
            index_accessor = accessors.items.size() - 1;
            primitive.set("indices", Json::number(static_cast<long long>(index_accessor)));
        }
        accessor(index_accessor).set("componentType", Json::number(type));
        replaced_[index_accessor] = std::move(e);
        replaced_indices_.insert(index_accessor);
    }

    void simplify(Gathered& g) {
        const std::size_t p =
            static_cast<std::size_t>(std::find(g.names.begin(), g.names.end(), "POSITION") - g.names.begin());
        if (accessor(g.accessors[p]).integer("componentType", 0) != 5126 || g.streams[p].elem != 12) return;
        const auto target = static_cast<std::size_t>(static_cast<double>(g.indices.size() / 3) * options_.simplify) * 3;
        std::vector<unsigned int> out(g.indices.size());
        const std::size_t n = meshopt_simplify(out.data(), g.indices.data(), g.indices.size(),
                                               reinterpret_cast<const float*>(g.streams[p].bytes.data()),
                                               g.streams[p].count, 12, target, options_.simplify_error,
                                               meshopt_SimplifyLockBorder, nullptr);
        if (n != 0) {
            out.resize(n);
            g.indices = std::move(out);
        }
    }

    // Takes the merged-away primitives out, then the meshes left empty (their nodes keep their place, without a
    // mesh), then the accessors nothing reads any more.
    void drop_primitives(const std::set<std::pair<std::size_t, std::size_t>>& dropped) {
        Json& meshes = array("meshes");
        for (std::size_t m = 0; m < meshes.items.size(); ++m) {
            Json* primitives = meshes.items[m].find("primitives");
            std::vector<Json> kept;
            for (std::size_t p = 0; p < primitives->items.size(); ++p)
                if (dropped.count({m, p}) == 0) kept.push_back(std::move(primitives->items[p]));
            primitives->items = std::move(kept);
        }
        std::vector<long long> mesh_renumber(meshes.items.size(), -1);
        std::vector<Json> kept_meshes;
        for (std::size_t m = 0; m < meshes.items.size(); ++m) {
            if (meshes.items[m].find("primitives")->items.empty()) continue;
            mesh_renumber[m] = static_cast<long long>(kept_meshes.size());
            kept_meshes.push_back(std::move(meshes.items[m]));
        }
        meshes.items = std::move(kept_meshes);
        if (Json* nodes = root_.find("nodes")) {
            for (Json& node : nodes->items) {
                Json* mesh = node.find("mesh");
                if (mesh == nullptr) continue;
                const long long to = mesh_renumber.at(static_cast<std::size_t>(mesh->integer()));
                if (to >= 0) {
                    *mesh = Json::number(to);
                } else {
                    node.erase("mesh");
                    node.erase("skin");  // a skin is a mesh's (the model's skins stay listed)
                }
            }
        }
        // the accessors no one reads: out, the others renumbered
        const std::vector<int> refs = accessor_references();
        Json& accessors = array("accessors");
        std::vector<long long> renumber(accessors.items.size(), -1);
        std::vector<Json> kept;
        std::map<std::size_t, Elements> replaced;
        std::set<std::size_t> replaced_indices;
        for (std::size_t i = 0; i < accessors.items.size(); ++i) {
            if (refs[i] == 0 && merged_away_accessors_.count(i) != 0) continue;
            renumber[i] = static_cast<long long>(kept.size());
            if (auto it = replaced_.find(i); it != replaced_.end()) replaced[kept.size()] = std::move(it->second);
            if (replaced_indices_.count(i) != 0) replaced_indices.insert(kept.size());
            kept.push_back(std::move(accessors.items[i]));
        }
        accessors.items = std::move(kept);
        replaced_ = std::move(replaced);
        replaced_indices_ = std::move(replaced_indices);
        each_accessor_reference([&](Json& v) { v = Json::number(renumber.at(static_cast<std::size_t>(v.integer()))); });
    }

    static std::string number_text(const std::uint8_t* p, long long type) {
        switch (type) {
        case 5120: return std::to_string(static_cast<int>(static_cast<std::int8_t>(*p)));
        case 5121: return std::to_string(static_cast<int>(*p));
        case 5122: {
            std::int16_t v;
            std::memcpy(&v, p, 2);
            return std::to_string(v);
        }
        case 5123: {
            std::uint16_t v;
            std::memcpy(&v, p, 2);
            return std::to_string(v);
        }
        case 5125: {
            std::uint32_t v;
            std::memcpy(&v, p, 4);
            return std::to_string(v);
        }
        default: {
            float v;
            std::memcpy(&v, p, 4);
            char buf[32];
            std::snprintf(buf, sizeof buf, "%.9g", static_cast<double>(v));  // round-trips a float exactly
            return buf;
        }
        }
    }

    // min/max of the new elements, for accessors that had them
    static void bounds(Json& a, const Elements& e) {
        if (a.find("min") == nullptr && a.find("max") == nullptr) return;
        const long long type = a.integer("componentType", 0);
        const auto csize = static_cast<std::size_t>(component_size(type));
        const std::size_t n = e.elem / csize;
        Json lo = Json::array(), hi = Json::array();
        for (std::size_t c = 0; c < n; ++c) {
            double low = INFINITY, high = -INFINITY;
            std::size_t lo_at = 0, hi_at = 0;
            for (std::size_t i = 0; i < e.count; ++i) {
                const double v = std::stod(number_text(&e.bytes[i * e.elem + c * csize], type));
                if (v < low) low = v, lo_at = i;
                if (v > high) high = v, hi_at = i;
            }
            lo.items.push_back(Json::number_text(number_text(&e.bytes[lo_at * e.elem + c * csize], type)));
            hi.items.push_back(Json::number_text(number_text(&e.bytes[hi_at * e.elem + c * csize], type)));
        }
        if (a.find("min") != nullptr) a.set("min", std::move(lo));
        if (a.find("max") != nullptr) a.set("max", std::move(hi));
    }

    void pad(std::size_t to_multiple, std::size_t residue = 0) {
        while (packed_.size() % to_multiple != residue) packed_.push_back(0);
    }

    // One buffer: the old bufferViews still read (by accessors not rewritten, by images), as they were, then a
    // view per rewritten accessor.
    void repack() {
        Json* views = root_.find("bufferViews");
        Json* accessors = root_.find("accessors");
        Json* images = root_.find("images");
        const std::size_t old_views = views != nullptr ? views->items.size() : 0;
        std::vector<bool> live(old_views, false);
        const auto mark = [&](const Json* v) {
            if (v != nullptr) live.at(static_cast<std::size_t>(v->integer())) = true;
        };
        if (accessors != nullptr) {
            for (std::size_t i = 0; i < accessors->items.size(); ++i) {
                const Json& a = accessors->items[i];
                if (replaced_.count(i) == 0) mark(a.find("bufferView"));
                if (const Json* sparse = a.find("sparse")) {
                    mark(sparse->find("indices")->find("bufferView"));
                    mark(sparse->find("values")->find("bufferView"));
                }
            }
        }
        if (images != nullptr)
            for (const Json& image : images->items) mark(image.find("bufferView"));

        Json new_views = Json::array();
        std::vector<long long> renumber(old_views, -1);
        for (std::size_t v = 0; v < old_views; ++v) {
            if (!live[v]) continue;
            Json view = views->items[v];
            const auto& buffer = buffers_.at(static_cast<std::size_t>(view.integer("buffer", 0)));
            const auto offset = static_cast<std::size_t>(view.integer("byteOffset", 0));
            const auto length = static_cast<std::size_t>(view.integer("byteLength", 0));
            if (offset + length > buffer.size()) throw std::runtime_error("a bufferView past its buffer");
            pad(16, offset % 16);  // the accessors' own offsets inside keep their alignment
            view.set("buffer", Json::number(0));
            if (!packed_.empty() || view.find("byteOffset") != nullptr)
                view.set("byteOffset", Json::number(static_cast<long long>(packed_.size())));
            packed_.insert(packed_.end(), buffer.begin() + static_cast<std::ptrdiff_t>(offset),
                           buffer.begin() + static_cast<std::ptrdiff_t>(offset + length));
            renumber[v] = static_cast<long long>(new_views.items.size());
            new_views.items.push_back(std::move(view));
        }
        const auto fix = [&](Json* v) {
            if (v != nullptr) *v = Json::number(renumber.at(static_cast<std::size_t>(v->integer())));
        };
        if (accessors != nullptr) {
            for (std::size_t i = 0; i < accessors->items.size(); ++i) {
                Json& a = accessors->items[i];
                if (replaced_.count(i) == 0) fix(a.find("bufferView"));
                if (Json* sparse = a.find("sparse")) {
                    fix(sparse->find("indices")->find("bufferView"));
                    fix(sparse->find("values")->find("bufferView"));
                }
            }
        }
        if (images != nullptr)
            for (Json& image : images->items) fix(image.find("bufferView"));

        for (auto& [i, e] : replaced_) {
            const bool index = replaced_indices_.count(i) != 0;
            // a vertex attribute's elements start on 4 bytes (glTF): a 3-byte one gets a stride of 4
            const std::size_t stride = index ? e.elem : (e.elem + 3) / 4 * 4;
            pad(4);
            Json view = Json::object();
            view.set("buffer", Json::number(0));
            if (!packed_.empty()) view.set("byteOffset", Json::number(static_cast<long long>(packed_.size())));
            const std::size_t length = e.count == 0 ? 0 : stride * (e.count - 1) + e.elem;
            view.set("byteLength", Json::number(static_cast<long long>(length)));
            if (stride != e.elem) view.set("byteStride", Json::number(static_cast<long long>(stride)));
            view.set("target", Json::number(index ? 34963 : 34962));
            const std::size_t start = packed_.size();
            packed_.resize(start + length, 0);
            for (std::size_t k = 0; k < e.count; ++k)
                std::memcpy(&packed_[start + k * stride], &e.bytes[k * e.elem], e.elem);
            Json& a = accessors->items[i];
            a.set("bufferView", Json::number(static_cast<long long>(new_views.items.size())));
            a.erase("byteOffset");
            a.set("count", Json::number(static_cast<long long>(e.count)));
            bounds(a, e);
            new_views.items.push_back(std::move(view));
        }
        pad(4);
        if (new_views.items.empty()) root_.erase("bufferViews");
        else root_.set("bufferViews", std::move(new_views));
    }
};

std::string hex64(std::uint64_t v) {
    char buf[17];
    std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(v));
    return buf;
}

std::string json_escape(const std::string& s) {
    std::string out;
    for (const char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    return out;
}

}  // namespace

int main(int argc, char** argv) {
    fs::path in = "build-switch/package/sdmc/switch/khdays/mods", out = "out-mods";
    Options options;
    bool with_assets = false;
    std::set<std::string> only;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        const auto next = [&]() -> std::string {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "%s needs a value\n", a.c_str());
                std::exit(2);
            }
            return argv[++i];
        };
        if (a == "--in") in = next();
        else if (a == "--out") out = next();
        else if (a == "--embed") options.embed = true;
        else if (a == "--with-assets") with_assets = true;
        else if (a == "--merge") options.merge = true;
        else if (a == "--merge-cell") options.merge_cell = std::stod(next());
        else if (a == "--simplify") options.simplify = std::stod(next());
        else if (a == "--simplify-error") options.simplify_error = std::stof(next());
        else if (a == "-h" || a == "--help") {
            std::printf("usage: mod_prep [--in DIR] [--out DIR] [--embed] [--with-assets] [--merge] [--merge-cell SIZE] "
                        "[--simplify RATIO] [--simplify-error E] [Mod...]\n");
            return 0;
        } else if (!a.empty() && a[0] == '-') {
            std::fprintf(stderr, "unknown option %s\n", a.c_str());
            return 2;
        } else {
            only.insert(a);
        }
    }
    if (!fs::is_directory(in)) {
        std::fprintf(stderr, "no mods tree at %s\n", in.c_str());
        return 1;
    }
    if (fs::exists(out) && fs::equivalent(in, out)) {
        std::fprintf(stderr, "--out must not be --in\n");
        return 1;
    }
    if (options.simplify > 0.0)
        std::printf("--simplify %.3f: LOSSY, the triangles are no longer the same\n", options.simplify);

    std::vector<fs::path> files;
    for (const auto& entry : fs::recursive_directory_iterator(in)) {
        if (!entry.is_regular_file()) continue;
        const fs::path rel = fs::relative(entry.path(), in);
        if (!only.empty() && only.count(rel.begin()->string()) == 0) continue;
        files.push_back(rel);
    }
    std::sort(files.begin(), files.end());

    std::string manifest = "{\"version\":1,\"files\":{";
    bool first = true;
    Stats total;
    std::size_t rewritten = 0, kept = 0, failed = 0, bytes_before = 0, bytes_after = 0;
    std::set<fs::path> written;
    for (const fs::path& rel : files) {
        if (rel.extension() != ".gltf") continue;
        const fs::path source = in / rel, target = out / rel;
        const std::string text = read_text(source);
        try {
            Model model(source, options);
            const Stats s = model.optimise();
            const std::size_t size = model.write(target);
            written.insert(target);
            const fs::path bin = target.parent_path() / (target.stem().string() + ".bin");
            if (model.writes_bin()) written.insert(bin);
            std::size_t before = text.size();
            if (const fs::path b = source.parent_path() / (source.stem().string() + ".bin"); fs::exists(b))
                before += static_cast<std::size_t>(fs::file_size(b));
            bytes_before += before;
            bytes_after += size;
            total.vertices_before += s.vertices_before;
            total.vertices_after += s.vertices_after;
            total.triangles_before += s.triangles_before;
            total.triangles_after += s.triangles_after;
            total.primitives_before += s.primitives_before;
            total.primitives_after += s.primitives_after;
            total.welded += s.welded;
            total.left += s.left;
            ++rewritten;
            std::printf("%s: %zu -> %zu vertices, %zu triangles, %zu -> %zu primitives (%zu left), %zu -> %zu bytes\n",
                        rel.c_str(), s.vertices_before, s.vertices_after, s.triangles_after, s.primitives_before,
                        s.primitives_after, s.left, before, size);
            for (const std::string& note : model.notes()) std::printf("  %s\n", note.c_str());
            manifest += std::string(first ? "" : ",") + "\"" + json_escape(rel.generic_string()) +
                        "\":{\"source_fnv1a64\":\"" + hex64(fnv1a64(text)) + "\",\"bin\":" +
                        (model.writes_bin() ? "\"" + json_escape(bin.filename().string()) + "\"" : "null") + "}";
            first = false;
        } catch (const std::exception& error) {
            const bool on_purpose = std::string(error.what()).rfind("left as it is", 0) == 0;
            std::printf("%s: %s%s\n", rel.c_str(), on_purpose ? "" : "FAILED, left as it is: ", error.what());
            ++(on_purpose ? kept : failed);
            if (with_assets) {
                clone_file(source, target);
                written.insert(target);
            }
        }
    }
    if (with_assets) {
        for (const fs::path& rel : files)
            if (rel.extension() != ".gltf" && written.count(out / rel) == 0) clone_file(in / rel, out / rel);
    }
    manifest += "}}\n";
    write_bytes(out / "mod_prep.json", manifest.data(), manifest.size());
    std::printf("%zu glTF rewritten (%zu left as they are, %zu failed): %zu -> %zu vertices, %zu -> %zu triangles, "
                "%zu -> %zu primitives (%zu welded), %.1f -> %.1f MB\n",
                rewritten, kept, failed, total.vertices_before, total.vertices_after, total.triangles_before,
                total.triangles_after, total.primitives_before, total.primitives_after, total.welded,
                static_cast<double>(bytes_before) / 1048576.0, static_cast<double>(bytes_after) / 1048576.0);
    return failed != 0 ? 1 : 0;
}
