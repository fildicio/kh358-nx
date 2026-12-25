#include "khdays/vfs/filesystem.h"

#include <algorithm>
#include <fstream>
#include <mutex>
#include <shared_mutex>
#include <stdexcept>
#include <string>
#include <system_error>
#include <unordered_map>
#include <vector>

namespace khdays::vfs {

namespace {

std::filesystem::path g_data_root{};
std::filesystem::path g_mods_root{"mods"};
std::vector<std::filesystem::path> g_mods;  // set_mods's list, in load order
bool g_mods_set = false;
std::shared_mutex g_mods_lock;  // the three above and the listing: set on one thread while others look files up

// list_files: a tree's files by their path in it, lower case (the card's file system does not tell cases apart)
struct Tree {
    bool whole = false;  // listed to its end: a file it lacks is not there
    std::unordered_map<std::string, std::uintmax_t> files;
};
std::vector<Tree> g_mod_trees;  // each of g_mods's files/, in its order; empty: not listed
Tree g_nitrofs;

std::string tree_key(const std::filesystem::path& rel) {
    const auto text = rel.lexically_normal().generic_u8string();
    std::string key(text.begin(), text.end());
    for (char& c : key) {
        c = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    }
    return key;
}

std::filesystem::path from_utf8(const char* name) {
    const std::string text{name};
    return std::filesystem::path{std::u8string{text.begin(), text.end()}};
}

bool list_tree(const std::filesystem::path& folder, const std::filesystem::path& rel, const ListFolder& list,
               Tree& tree) {
    std::vector<std::filesystem::path> folders;
    if (!list(folder, [&](const char* name, bool is_folder, std::uintmax_t size) {
            const auto inside = rel / from_utf8(name);
            if (is_folder) {
                folders.push_back(inside);
            } else {
                tree.files.emplace(tree_key(inside), size);
            }
        })) {
        return false;
    }
    for (const auto& inside : folders) {
        if (!list_tree(folder / inside.filename(), inside, list, tree)) {
            return false;
        }
    }
    return true;
}

void forget_listing() {
    g_mod_trees.clear();
    g_nitrofs = {};
}

// Normalize a game path to a relative path: strip leading slashes, unify
// separators, and reject any component that would escape the root.
std::optional<std::filesystem::path> normalize(std::string_view game_path) {
    std::string cleaned;
    cleaned.reserve(game_path.size());
    for (const char c : game_path) {
        cleaned.push_back(c == '\\' ? '/' : c);
    }
    std::size_t start = 0;
    while (start < cleaned.size() && cleaned[start] == '/') {
        ++start;
    }
    const std::filesystem::path rel{cleaned.substr(start)};
    // A root name ("C:", "C:/...") would make `root / rel` discard the root
    // entirely, so it escapes as surely as "..".
    if (rel.empty() || rel.has_root_name() || rel.has_root_directory()) {
        return std::nullopt;
    }
    for (const auto& part : rel) {
        if (part == "..") {
            return std::nullopt;  // no traversal outside the root
        }
    }
    return rel;
}

bool is_file(const std::filesystem::path& path) {
    std::error_code ec;
    return std::filesystem::is_regular_file(path, ec);
}

}  // namespace

bool mod_ignored(const std::filesystem::path& mod) {
    const std::string name = mod.filename().string();
    std::error_code ec;
    return (!name.empty() && name[0] == '.') || std::filesystem::is_regular_file(mod / ".ignore", ec);
}

void set_mods(std::vector<std::filesystem::path> mods) {
    std::unique_lock lock(g_mods_lock);
    g_mods = std::move(mods);
    g_mods_set = true;
    forget_listing();
}

std::optional<std::filesystem::path> find_in_mods(const std::filesystem::path& rel) {
    std::error_code ec;
    std::vector<std::filesystem::path> listed;
    std::shared_lock lock(g_mods_lock);
    if (!g_mods_set) {
        if (!std::filesystem::is_directory(g_mods_root, ec)) {
            return std::nullopt;
        }
        for (const auto& entry : std::filesystem::directory_iterator(g_mods_root, ec)) {
            if (entry.is_directory(ec) && !mod_ignored(entry.path())) {
                listed.push_back(entry.path());
            }
        }
        std::sort(listed.begin(), listed.end());
    }
    const auto& mods = g_mods_set ? g_mods : listed;
    const bool in_files = !g_mod_trees.empty() && !rel.empty() && *rel.begin() == "files";
    const std::string key = in_files ? tree_key(rel.lexically_relative("files")) : std::string{};
    for (std::size_t i = 0; i < mods.size(); ++i) {
        const auto candidate = mods[i] / rel;
        if (in_files && g_mod_trees[i].whole) {
            if (g_mod_trees[i].files.count(key) != 0) {
                return candidate;
            }
            continue;
        }
        if (is_file(candidate)) {
            return candidate;
        }
    }
    return std::nullopt;
}

namespace {

// Mod overrides: mods/<Mod>/files/<rel>, mods visited in sorted order.
std::optional<std::filesystem::path> find_mod_file(const std::filesystem::path& rel) {
    return find_in_mods(std::filesystem::path("files") / rel);
}

}  // namespace

std::size_t list_files(const ListFolder& list) {
    std::unique_lock lock(g_mods_lock);
    std::size_t known = 0;
    forget_listing();
    if (g_mods_set) {
        g_mod_trees.resize(g_mods.size());
    }
    for (std::size_t i = 0; i < g_mod_trees.size(); ++i) {
        // the mod's own folder first: one without files/ is told from one whose files/ cannot be read
        bool has_files = false;
        if (!list(g_mods[i], [&](const char* name, bool is_folder, std::uintmax_t) {
                has_files = has_files || (is_folder && tree_key(from_utf8(name)) == "files");
            })) {
            continue;
        }
        g_mod_trees[i].whole = !has_files || list_tree(g_mods[i] / "files", {}, list, g_mod_trees[i]);
        known += g_mod_trees[i].files.size();
    }
    if (!g_data_root.empty()) {
        g_nitrofs.whole = list_tree(g_data_root / "nitrofs", {}, list, g_nitrofs);
        known += g_nitrofs.files.size();
    }
    return known;
}

std::optional<std::uintmax_t> listed_size(const std::filesystem::path& path) {
    std::shared_lock lock(g_mods_lock);
    if (g_nitrofs.files.empty()) {
        return std::nullopt;
    }
    const auto rel = path.lexically_relative(g_data_root / "nitrofs");
    if (rel.empty() || *rel.begin() == "..") {
        return std::nullopt;
    }
    const auto it = g_nitrofs.files.find(tree_key(rel));
    return it != g_nitrofs.files.end() ? std::optional(it->second) : std::nullopt;
}

void set_data_root(const std::filesystem::path& root) {
    std::unique_lock lock(g_mods_lock);
    forget_listing();
    g_data_root = root;
}

const std::filesystem::path& data_root() {
    return g_data_root;
}

void set_mods_root(const std::filesystem::path& root) {
    std::unique_lock lock(g_mods_lock);
    g_mods_root = root;
    forget_listing();
    g_mods.clear();
    g_mods_set = false;
}

bool autodetect_data_root(const std::filesystem::path& extracted_dir) {
    std::error_code ec;
    if (!std::filesystem::is_directory(extracted_dir, ec)) {
        return false;
    }
    for (const auto& entry : std::filesystem::directory_iterator(extracted_dir, ec)) {
        // an extraction still being made (the installer's, named <hash>.partial until it is whole)
        // is never taken
        if (entry.path().extension() == ".partial") {
            continue;
        }
        if (entry.is_directory(ec) && std::filesystem::is_directory(entry.path() / "nitrofs", ec)) {
            g_data_root = entry.path();
            return true;
        }
    }
    return false;
}

std::optional<std::filesystem::path> resolve(std::string_view game_path) {
    const auto rel = normalize(game_path);
    if (!rel) {
        return std::nullopt;
    }

    if (const auto mod = find_mod_file(*rel)) {
        return mod;
    }
    if (!g_data_root.empty()) {
        const std::filesystem::path views[] = {
            g_data_root / "decompressed" / *rel,
            g_data_root / "nitrofs" / *rel,
        };
        for (const auto& candidate : views) {
            if (is_file(candidate)) {
                return candidate;
            }
        }
    }
    return std::nullopt;
}

std::optional<std::filesystem::path> resolve_original(std::string_view game_path) {
    const auto rel = normalize(game_path);
    if (!rel) {
        return std::nullopt;
    }
    if (const auto mod = find_mod_file(*rel)) {
        return mod;
    }
    if (!g_data_root.empty()) {
        const auto raw = g_data_root / "nitrofs" / *rel;
        if (listed_size(raw) || is_file(raw)) {
            return raw;
        }
    }
    return std::nullopt;
}

bool exists(std::string_view game_path) {
    return resolve(game_path).has_value();
}

std::vector<std::uint8_t> read(std::string_view game_path) {
    const auto path = resolve(game_path);
    if (!path) {
        throw std::runtime_error("game file not found: " + std::string{game_path});
    }
    std::ifstream stream{*path, std::ios::binary};
    if (!stream) {
        throw std::runtime_error("cannot open game file: " + path->string());
    }
    stream.seekg(0, std::ios::end);
    const std::streamoff end = stream.tellg();
    std::vector<std::uint8_t> data(end > 0 ? static_cast<std::size_t>(end) : 0U);
    stream.seekg(0, std::ios::beg);
    if (!data.empty()) {
        stream.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
    }
    return data;
}

}  // namespace khdays::vfs
