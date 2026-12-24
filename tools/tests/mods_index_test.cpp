/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* mods_index.h: what is written is read back; a file cut short anywhere, of other mods, of another version or with a
 * line changed is refused (the card is then listed as before). c++ -std=c++20 -I. tools/tests/mods_index_test.cpp */
#include "../../port/runtime/core/mods_index.h"
#include <cassert>
int main()
{
    using namespace khdays::mods_index;
    const Folders all = {{"sdmc:/mods/a", {"files", "x y.png", "=odd", "/odd"}}, {"sdmc:/mods/a/files", {}}, {"sdmc:/mods/b", {"end 3 5"}}};
    const std::string key = "sdmc:/mods/a|sdmc:/mods/b|", text = write(key, all);
    Folders back;
    assert(read(text, key, back) && back == all);
    for (std::size_t n = 0; n < text.size(); ++n) {
        Folders none;
        assert(!read(std::string_view(text).substr(0, n), key, none) && none.empty());
    }
    Folders none;
    assert(!read(text, key + "c|", none) && !read(text + "=more\n", key, none));
    assert(!read("khdays mods index 0" + text.substr(text.find('\n')), key, none));
    std::string less = text;
    less.erase(less.find("=x y.png\n"), 9);
    assert(!read(less, key, none) && none.empty());
    assert(write(key, {{"a", {"b\nc"}}}).empty());
    std::puts("mods_index_test: PASS");
}
