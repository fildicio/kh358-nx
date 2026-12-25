/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
// A letter's first painting (runtime/mods/font_raster.cpp) against the version before it was made cheaper: random
// artwork (white, coloured, with coloured clear texels), sizes, phases, fits, tints and clips, every byte the same;
// then the time of each letter's first painting by both. -DFONT_FAST_SABOTAGE paints one a little aside: must FAIL.
#include "../../port/runtime/mods/font_raster.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <random>
namespace khdays::hd_fonts_old {
using namespace khdays::hd_fonts;
bool draw_glyph_old(const Atlas &, const GlyphPaint &, std::uint8_t *, int, int, int, int);
}
using namespace khdays::hd_fonts;
int main()
{
    std::mt19937 r(5);
    auto n = [&](int a, int b) { return a + static_cast<int>(r() % static_cast<unsigned>(b - a + 1)); };
    auto f = [&] { return (r() % 10000) / 10000.0; };
    long bytes = 0, bad = 0, painted = 0;
    double ms[2] = {0, 0};
    for (int k = 0; k < 6000; ++k) {
        auto atlas = std::make_unique<Atlas>();
        const int kind = n(0, 3), gw = n(3, 60), gh = n(3, 70);
        atlas->width = gw + 9;
        atlas->height = gh + 7;
        atlas->rgba.resize(static_cast<std::size_t>(atlas->width) * atlas->height * 4);
        for (std::size_t i = 0; i < atlas->rgba.size(); i += 4) {
            const int a = n(0, 2) == 0 ? n(0, 255) : n(0, 1) * 255;
            for (int c = 0; c < 3; ++c)
                atlas->rgba[i + c] = kind == 0 ? 255 : kind == 1 ? (a ? 255 : n(0, 255)) : n(0, 255);
            atlas->rgba[i + 3] = static_cast<std::uint8_t>(a);
        }
        Glyph g{};
        g.image_x = n(0, 1) ? 4 : 4 * f();
        g.image_y = n(0, 1) ? 3 : 3 * f();
        g.image_w = n(0, 1) ? gw : gw - f();
        g.image_h = n(0, 1) ? gh : gh - f();
        g.w = gw; g.h = gh; g.width = n(3, 14);
        atlas->glyphs.push_back(g);
        atlas->sized = n(0, 1);
        atlas->scale = .2 + f() * .4;
        atlas->cell_width = gw; atlas->cell_height = gh;
        GlyphPaint p;
        p.glyph_index = 0;
        p.x = n(0, 2) ? 5 + 9 * f() : n(2, 9);
        p.y = n(0, 2) ? 5 + 9 * f() : n(2, 9);
        p.x_scale = n(0, 1) ? 1 : .5 + f() / 2;
        p.logical_width = n(4, 16); p.logical_height = n(6, 18);
        const int tint = n(0, 3); // any colour, white, black, a grey
        p.red = tint == 1 ? 255 : tint == 2 ? 0 : n(0, 255);
        p.green = tint ? p.red : n(0, 255);
        p.blue = tint ? p.red : n(0, 255);
        p.alpha = n(0, 1) ? 255 : n(0, 255);
        const int scale = n(1, 4), w = 48 * scale, h = 48 * scale;
        std::vector<std::uint8_t> a(static_cast<std::size_t>(w) * h * 4);
        if (const int under = n(0, 3); under) // over nothing, over anything, over solid, over greys
            for (std::size_t i = 0; i < a.size(); i += 4) {
                const auto grey = static_cast<std::uint8_t>(n(0, 255));
                for (int c = 0; c < 4; ++c)
                    a[i + c] = c == 3 && under == 2 ? 255 : c < 3 && under == 3 ? grey : static_cast<std::uint8_t>(n(0, 255));
            }
        auto b = a;
        auto t0 = std::chrono::steady_clock::now();
        const bool ra = khdays::hd_fonts_old::draw_glyph_old(*atlas, p, a.data(), w, h, w * 4, scale);
        auto t1 = std::chrono::steady_clock::now();
#ifdef FONT_FAST_SABOTAGE
        if (k >= 700 && k < 740) p.x += .05;
#endif
        const bool rb = draw_glyph(*atlas, p, b.data(), w, h, w * 4, scale);
        auto t2 = std::chrono::steady_clock::now();
        ms[0] += std::chrono::duration<double, std::milli>(t1 - t0).count();
        ms[1] += std::chrono::duration<double, std::milli>(t2 - t1).count();
        painted += ra;
        bad += ra != rb;
        for (std::size_t i = 0; i < a.size(); ++i) bad += a[i] != b[i];
        bytes += static_cast<long>(a.size());
        static std::vector<std::unique_ptr<Atlas>> kept; // the cache is keyed by the atlas's address
        kept.push_back(std::move(atlas));
    }
    printf("font_fast_test: %ld letters, %ld bytes, %ld different; %.1f us a letter before, %.1f now\n", painted, bytes, bad,
           ms[0] * 1000 / 6000, ms[1] * 1000 / 6000);
    return bad != 0 || painted < 5000;
}
