/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "khdays/assets/gltf_export.h"  // Scene
#include "khdays/assets/kh2_map.h"      // Model, DrawOctree

// A KH2 map made into a plain room: its shapes and pictures alone, for a port that draws none of KH2's own effects
// (the Switch's). Left out: the skies, the lights and glows added over the model, the specular's reflections, moving
// and changing pictures. The fog is an entry of the map's that nothing here reads, and a glTF has no place for one.
namespace khdays::assets::kh2 {

// A part of the map drawn a second time: its triangles wholly in `box` (least corner, then greatest) sized and turned
// about `from`, then put with `from` at `to`.
struct PlainCopy final {
    std::array<float, 6> box{};
    std::array<float, 3> from{};
    std::array<float, 3> to{};
    float turn = 0.0F;  // degrees about the up axis
    std::array<float, 3> scale{1.0F, 1.0F, 1.0F};
};

// Settings of a plain room, in Days's units (a hundredth of KH2's). The lines, `#` starting a comment:
//   groups <hexadecimal>          the map's groups drawn, bit n group n (all when not said)
//   copy <x0 y0 z0 x1 y1 z1> <from x y z> <to x y z> <turn> [scale <x> <y> <z>]
//   height <kh2> <days>           what stands at the first height in the map put at the second; between two lines
//                                 evenly, past the ends moved as the nearest is. Rising in both.
struct PlainRoom final {
    std::uint64_t groups = ~std::uint64_t{0};
    std::vector<PlainCopy> copies;
    std::vector<std::array<float, 2>> heights;
};

// Throws std::runtime_error naming the line it cannot read: none is passed over in silence.
PlainRoom read_plain_room(const std::string& text);

// Where `heights` put a height (any unit, the lines' own).
float plain_height(const std::vector<std::array<float, 2>>& heights, float y);

// What of a plain room's background was taken out, by why (triangles).
struct PlainCount final {
    std::size_t hidden = 0;   // of groups not shown, or in no draw entry
    std::size_t effects = 0;  // lights, glows, reflections
    std::size_t copied = 0;
};

// Whether a chain is one of KH2's effects: light added to or taken from what is behind it, or a reflection.
bool is_effect(const Group& group);

// The background as the plain room has it: its groups and effects taken out (`entries` its draw octree's; empty: all
// shown), its copies made, then the heights, triangles cut where the heights bend.
PlainCount make_plain(Model& background, const std::vector<DrawOctreeEntry>& entries, const PlainRoom& room);

// The effects a scene still holds, each named; a plain room's has none.
std::vector<std::string> effects_in(const Scene& scene);

}  // namespace khdays::assets::kh2
