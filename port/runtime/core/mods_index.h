/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
#pragma once
/* The Switch's mods' index kept between starts (rom.cpp's walk_mods): listing every mod folder on the SD took 14 s with
 * the card to itself and 26 s against the first world's own reads (22 Dec: 4330 folders, 34431 names), for names that
 * hardly ever change. A text file: a first line with the version, `key` (the started mods, in order) under it, each
 * folder as "/" + its key and each of its names as "=" + the name, and a last line with both counts: a file cut short,
 * of another version or of other mods is not read. Pure C++: tools/tests/mods_index_test.cpp. */
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

namespace khdays::mods_index {

using Folders = std::unordered_map<std::string, std::unordered_set<std::string>>;
constexpr const char *VERSION = "khdays mods index 1";

inline bool plain(std::string_view text) { return text.find_first_of("\r\n") == std::string_view::npos; }

/* "" when a name cannot be written in it */
inline std::string write(const std::string &key, const Folders &folders)
{
    std::string out = std::string(VERSION) + "\n" + key + "\n";
    std::size_t names = 0;
    if (!plain(key))
        return {};
    for (const auto &[folder, inside] : folders) {
        if (!plain(folder))
            return {};
        out += "/" + folder + "\n";
        for (const auto &name : inside) {
            if (!plain(name))
                return {};
            out += "=" + name + "\n";
            ++names;
        }
    }
    return out + "end " + std::to_string(folders.size()) + " " + std::to_string(names) + "\n";
}

inline bool read(std::string_view text, const std::string &key, Folders &folders)
{
    Folders all;
    std::unordered_set<std::string> *inside = nullptr;
    std::size_t names = 0, line = 0;
    while (!text.empty()) {
        const std::size_t end = text.find('\n');
        if (end == std::string_view::npos)
            return false;
        const std::string_view l = text.substr(0, end);
        text.remove_prefix(end + 1);
        if (line == 0 ? l != VERSION : line == 1 ? l != key : false)
            return false;
        if (line++ < 2)
            continue;
        if (l.empty())
            return false;
        if (l[0] == '/') {
            inside = &all[std::string(l.substr(1))];
        } else if (l[0] == '=' && inside != nullptr) {
            names += inside->emplace(l.substr(1)).second;
        } else {
            if (l != "end " + std::to_string(all.size()) + " " + std::to_string(names) || !text.empty() || all.empty())
                return false;
            folders = std::move(all);
            return true;
        }
    }
    return false;
}

} // namespace khdays::mods_index
