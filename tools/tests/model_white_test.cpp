// SPDX-License-Identifier: MIT
// Copyright (c) 2026 fildicio and contributors
// A KH2 model read while the console's memory is full and in small pieces (30 Dec: the Organization's heads white after
// two hours, their coats not). What the model's own pictures are decoded through was one block of 4 MB: with no such
// block left the pictures were left out and their meshes drawn white. Here every block of 1 MB or more is refused, and
// the picture and the face's parts must be the ones read with all of the memory; then too little even for a small
// piece, which must be said (short_of_memory: model_load.cpp makes room and reads again).
//     tools/tests/model_white_test.sh
#define main mdlx_main
#include "../../assets/tests/test_kh2_mdlx.cpp"
#undef main

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <new>

namespace {
std::atomic<std::size_t> refused_from{~std::size_t{0}};
struct Refuse final { // from `bytes` on, no block is given while this lives
    explicit Refuse(std::size_t bytes) { refused_from = bytes; }
    ~Refuse() { refused_from = ~std::size_t{0}; }
};
} // namespace

void *operator new(std::size_t n)
{
    void *p = n >= refused_from ? nullptr : std::malloc(n != 0 ? n : 1);
    if (p == nullptr)
        throw std::bad_alloc();
    return p;
}
void operator delete(void *p) noexcept { std::free(p); }
void operator delete(void *p, std::size_t) noexcept { std::free(p); }

static int failures;
#define CHECK(c) ((c) ? (void)0 : (void)(++failures, std::printf("line %d: %s\n", __LINE__, #c)))

int main()
{
    const Bytes file = bar({{0x04, model(true)}, {0x07, textures_with_face()}});
    const auto read = [&](std::size_t from) {
        const Refuse full(from);
        return kh2::import_mdlx(file.data(), file.size(), "head");
    };
    const auto whole = read(~std::size_t{0});
    CHECK(whole.textures.size() == 1 && whole.texture_animations.size() == 1 && !whole.short_of_memory);

    const auto pieces = read(std::size_t{1} << 20U);
    CHECK(!pieces.short_of_memory && pieces.missing_textures.empty());
    CHECK(pieces.textures.size() == 1 && pieces.textures[0].second.rgba == whole.textures[0].second.rgba);
    CHECK(pieces.texture_animations.size() == 1 &&
          pieces.texture_animations[0].sprites == whole.texture_animations[0].sprites);

    const auto none = read(32U * 1024U);
    CHECK(none.short_of_memory && none.textures.empty() && !none.missing_textures.empty());
    CHECK(!none.missing_textures.empty() && none.missing_textures[0].second == "no memory");
    CHECK(!read(~std::size_t{0}).short_of_memory); // and whole again with the memory back
    if (failures == 0)
        std::puts("model_white ok");
    return failures != 0;
}
