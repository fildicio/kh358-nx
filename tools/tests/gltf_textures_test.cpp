/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
// The model-texture path, offline against a staged mod: every material of every .gltf a mod
// model_load.cpp takes (its mesh's texture_name and its texture_frames' pictures, tagged by the
// material's alpha treatment as add_meshes tags them) is given to the real khdays_textures_add_kbc
// (port/runtime/mods/textures.c) beside its real PNG and .kbc, and what comes back is checked
// against the identity rule the .kbc's own header decides (a run is wrong where they differ).
//
// What it settles: which materials take their .kbc (BC1/BC3, hd_bc on), which fall back to the
// PNG's texels and why (no .kbc beside it, its size not the PNG's, its alpha not the treatment's),
// and that with hd_bc off nothing takes a .kbc. Run it against the staged package (the .kbc live
// there) and against a mod that was not staged (every material falls back).
//
// Build (macOS/Linux; the same sources the Switch build uses, the DS side stubbed):
//   cc -std=c11 -c -I port -I port/host/switch/include -include khdays_gcc.h \
//      port/runtime/mods/textures.c port/gfx/mips.c
//   c++ -std=c++20 -O1 -I assets/include -I port -I port/host/switch/include -include khdays_gcc.h \
//       tools/tests/gltf_textures_test.cpp assets/src/gltf.cpp assets/src/image.cpp \
//       textures.o mips.o -o /tmp/gltf_textures_test
//   /tmp/gltf_textures_test /path/to/staged/mods-root [/path/to/unstaged-root]
// Exit 0: every material went where the rule says. The per-material lines and per-model
// "N materials" summary are the same the Switch build logs per world.

#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "khdays/assets/gltf.h"

extern "C" {
#include "runtime/mods/textures.h"
}

namespace fs = std::filesystem;

static int hd_bc_on = 1;

// --- the DS side and the card, stubbed (textures.c links; none of this runs) -----------------

extern "C" {
int khdays_host_graphics_flags(void)
{
    return hd_bc_on ? 0x40 /* KHDAYS_HOST_HD_BC */ : 0;
}

int khdays_mods_find(const char *relative, char *path, int size)
{
    (void)relative;
    (void)path;
    (void)size;
    return 0;
}
int khdays_names_texture(const char *file, uint32_t offset, int format, const char *pltt_file, uint32_t pltt_offset,
                         char *out, int size)
{
    (void)file;
    (void)offset;
    (void)format;
    (void)pltt_file;
    (void)pltt_offset;
    (void)out;
    (void)size;
    return 0;
}
int khdays_origin_of_bank(int bank, uint32_t offset, const char **file, uint32_t *file_offset, uint32_t *run)
{
    (void)bank;
    (void)offset;
    (void)file;
    (void)file_offset;
    (void)run;
    return 0;
}
uint32_t khdays_origin_bank_changes(int bank)
{
    (void)bank;
    return 0;
}
unsigned long long khdays_phase_start(void)
{
    return 0;
}
void khdays_phase_end(int phase, unsigned long long started)
{
    (void)phase;
    (void)started;
}
uint8_t *khdays_png_read(const char *path, int *width, int *height, const char **error)
{
    (void)path;
    (void)width;
    (void)height;
    (void)error;
    return nullptr;
}
const char *khdays_png_write(const char *path, const uint8_t *rgba, int width, int height)
{
    (void)path;
    (void)rgba;
    (void)width;
    (void)height;
    return "stub";
}
const char *khdays_png_write_indexed(const char *path, const uint8_t *indices, int width, int height,
                                     const uint8_t *palette)
{
    (void)path;
    (void)indices;
    (void)width;
    (void)height;
    (void)palette;
    return "stub";
}
void khdays_png_free(uint8_t *pixels)
{
    (void)pixels;
}
unsigned long khdays_switch_create_directory(const char *path)
{
    (void)path;
    return 0;
}
struct KhdaysVramPages;
void khdays_tex_decode(const KhdaysVramPages *vram, uint32_t param, uint32_t pltt, uint32_t *out)
{
    (void)vram;
    (void)param;
    (void)pltt;
    (void)out;
}
int32_t khdays_texture_banks_replacement(int32_t bank, uint32_t param, uint32_t pltt)
{
    (void)bank;
    (void)param;
    (void)pltt;
    return -1;
}
const uint8_t *khdays_vram_bank(int bank)
{
    (void)bank;
    return nullptr;
}
const KhdaysVramPages *khdays_vram_pages(void)
{
    return nullptr;
}
const uint32_t khdays_vram_bank_size[] = {0, 0, 0, 0, 0, 0, 0, 0};
}

// --- the .kbc's header, read here to predict what add_kbc must answer ------------------------

struct Kbc {
    bool there = false;
    uint32_t w = 0, h = 0, format = 0, flags = 0;
};

static Kbc read_kbc(const std::string &png)
{
    Kbc k;
    std::string path = png;
    const auto dot = path.rfind('.');
    if (dot == std::string::npos)
        return k;
    path.replace(dot, std::string::npos, ".kbc");
    std::ifstream f(path, std::ios::binary);
    unsigned char head[20];
    if (!f.read(reinterpret_cast<char *>(head), 20) || std::memcmp(head, "KBC1", 4) != 0)
        return k;
    auto word = [&](int at) {
        return (uint32_t)head[at] | (uint32_t)head[at + 1] << 8 | (uint32_t)head[at + 2] << 16 |
               (uint32_t)head[at + 3] << 24;
    };
    k.there = true;
    k.w = word(4);
    k.h = word(8);
    k.format = word(12);
    k.flags = word(16);
    return k;
}

// add_kbc's identity rule, stated again from the header alone: what it must answer
// (0 PNG fallback, 1 BC1, 3 BC3).
static int expected_of(const Kbc &k, int alpha, int least, int width, int height)
{
    if (!k.there)
        return 0;
    if ((int)k.w != width || (int)k.h != height)
        return 0;
    if (alpha == 1 && k.format != 1)
        return 0;
    if (alpha == 2 && k.format != 1 && !((k.flags & 1u) != 0 && least >= 1 && least <= 255))
        return 0;
    return k.format == 1 ? 1 : 3;
}

// --- the run ---------------------------------------------------------------------------------

static int seen = 0, wrong = 0, took_bc1 = 0, took_bc3 = 0, fell_png = 0, missed = 0;

static std::string tag_of(khdays::assets::NeutralMesh::AlphaMode mode, float cutoff)
{
    return mode == khdays::assets::NeutralMesh::AlphaMode::opaque   ? "@opaque"
           : mode == khdays::assets::NeutralMesh::AlphaMode::mask   ? "@mask" + std::to_string(cutoff)
                                                                   : "";
}

// One model's materials, exactly the set add_meshes gives texture_for: every mesh's texture_name
// and every texture_frames picture, once per (key, tag). Prints one line per material and returns
// the summary counts.
static void model_materials(const std::string &root, const fs::path &gltf)
{
    khdays::assets::ImportedModel mod;
    try {
        mod = khdays::assets::import_gltf(gltf);
    } catch (const std::exception &e) {
        std::printf("  %s: cannot be read (%s)\n", gltf.filename().string().c_str(), e.what());
        return;
    }
    const std::string name = fs::relative(gltf, root).replace_extension().generic_string();
    const fs::path dir = gltf.parent_path();
    std::map<std::string, const khdays::assets::DecodedTexture *> texture_of;
    for (const auto &[key, texture] : mod.textures)
        texture_of[key] = &texture;
    std::set<std::string> done;
    int m_bc1 = 0, m_bc3 = 0, m_png = 0, m_none = 0;
    for (const auto &mesh : mod.model.meshes) {
        std::vector<std::string> keys;
        if (!mesh.texture_name.empty())
            keys.push_back(mesh.texture_name);
        for (const auto &[picture, length] : mesh.texture_frames)
            keys.push_back(picture);
        for (const auto &key : keys) {
            const std::string tag = tag_of(mesh.alpha_mode, mesh.alpha_cutoff);
            if (!done.insert(key + tag).second)
                continue;
            ++seen;
            const auto t = texture_of.find(key);
            if (t == texture_of.end()) { /* texture_for's none: nothing of its own is drawn */
                ++missed;
                ++m_none;
                std::printf("  %-28s%-12s MISS (no such texture %s)\n", key.c_str(), tag.c_str(), key.c_str());
                continue;
            }
            const khdays::assets::DecodedTexture &texture = *t->second;
            const int alpha = mesh.alpha_mode == khdays::assets::NeutralMesh::AlphaMode::opaque  ? 1
                              : mesh.alpha_mode == khdays::assets::NeutralMesh::AlphaMode::mask  ? 2
                                                                                                 : 0;
            const int least =
                (int)(float)(std::fmin(255.0F, std::fmax(0.0F, std::ceil(mesh.alpha_cutoff * 255.0F))));
            const std::string png = !texture.source.empty() ? texture.source : (dir / key).string();
            const Kbc k = read_kbc(png);
            const int want = hd_bc_on ? expected_of(k, alpha, least, texture.width, texture.height) : 0;
            const int id =
                khdays_textures_add_kbc((name + "/" + key + tag).c_str(), png.c_str(), texture.width, texture.height,
                                        alpha, least);
            const int got = id < 0              ? 0
                            : (khdays_textures_replacement(id)->info & KHDAYS_REPLACEMENT_BC1) != 0 ? 1
                                                                                                    : 3;
            if (got != want) {
                ++wrong;
                std::printf("  %-28s%-12s WRONG: %s, rule says %s\n", key.c_str(), tag.c_str(),
                            got == 0 ? "PNG" : got == 1 ? "BC1" : "BC3", want == 0 ? "PNG" : want == 1 ? "BC1" : "BC3");
            } else if (got == 0) {
                ++fell_png;
                ++m_png;
                std::printf("  %-28s%-12s PNG  (%s)\n", key.c_str(), tag.c_str(),
                            !hd_bc_on                ? "hd_bc off"
                            : !k.there               ? "no .kbc beside it"
                            : (int)k.w != texture.width || (int)k.h != texture.height ? "not the PNG's size"
                            : alpha == 1             ? "its alpha, but the material is all opaque"
                            : alpha == 2             ? "its alpha is not 0 or 255 at that cut"
                                                     : "hd_bc off");
            } else {
                (got == 1 ? took_bc1 : took_bc3)++;
                (got == 1 ? m_bc1 : m_bc3)++;
                std::printf("  %-28s%-12s BC%d  (%dx%d, id %d%s)\n", key.c_str(), tag.c_str(), got, texture.width,
                            texture.height, id, k.there && (k.flags & 1u) != 0 ? ", binary alpha" : "");
                /* the identity rule's premise: BC1's blocks never clear (bc_encode.py writes them only
                 * for a PNG with no alpha), and a binary-flagged BC3's alphas are 0 or 255. The PNG
                 * beside the blocks must say so too, else a masked or opaque material draws wrong. */
                if (!texture.rgba.empty()) {
                    bool opaque = true, binary = true;
                    for (std::size_t i = 3; i < texture.rgba.size(); i += 4) {
                        opaque = opaque && texture.rgba[i] == 255;
                        binary = binary && (texture.rgba[i] == 0 || texture.rgba[i] == 255);
                    }
                    const bool ok = got == 1 ? opaque : (k.flags & 1u) != 0 ? binary : true;
                    if (!ok) {
                        ++wrong;
                        std::printf("  %-28s%-12s CONTRACT: BC%d taken but the PNG's alphas are not %s\n",
                                    key.c_str(), tag.c_str(), got, got == 1 ? "all opaque" : "0 or 255");
                    }
                }
            }
        }
    }
    std::printf("%s: %d materials: %d BC1, %d BC3, %d PNG, %d with no texture\n",
                gltf.filename().string().c_str(), m_bc1 + m_bc3 + m_png + m_none, m_bc1, m_bc3, m_png, m_none);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        std::fprintf(stderr, "use: %s /path/to/mods-root [/path/to/unstaged-root]\n", argv[0]);
        return 2;
    }
    const fs::path root = argv[1];
    std::vector<fs::path> gltfs;
    for (const auto &e : fs::recursive_directory_iterator(root))
        if (e.is_regular_file() && e.path().extension() == ".gltf")
            gltfs.push_back(e.path());
    std::sort(gltfs.begin(), gltfs.end());
    std::printf("== hd_bc on: %zu models under %s\n", gltfs.size(), root.string().c_str());
    for (const auto &g : gltfs) {
        std::printf("%s\n", fs::relative(g, root).generic_string().c_str());
        model_materials(root.string(), g);
    }
    std::printf("== %d materials: %d BC1, %d BC3, %d PNG, %d with no texture, %d wrong\n", seen, took_bc1, took_bc3,
                fell_png, missed, wrong);

    // again with hd_bc off: every material must fall back to the PNG's texels
    if (argc > 2) {
        hd_bc_on = 0;
        const fs::path root2 = argv[2];
        gltfs.clear();
        for (const auto &e : fs::recursive_directory_iterator(root2))
            if (e.is_regular_file() && e.path().extension() == ".gltf")
                gltfs.push_back(e.path());
        std::sort(gltfs.begin(), gltfs.end());
        std::printf("== hd_bc off (or not staged): %zu models under %s\n", gltfs.size(), root2.string().c_str());
        for (const auto &g : gltfs) {
            std::printf("%s\n", fs::relative(g, root2).generic_string().c_str());
            model_materials(root2.string(), g);
        }
        std::printf("== %d materials: %d BC1, %d BC3, %d PNG, %d with no texture, %d wrong\n", seen, took_bc1,
                    took_bc3, fell_png, missed, wrong);
    }
    return wrong == 0 ? 0 : 1;
}
