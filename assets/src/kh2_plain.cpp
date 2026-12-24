/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
#include "khdays/assets/kh2_plain.h"

#include <cmath>
#include <map>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace khdays::assets::kh2 {

namespace {

constexpr float kUnits = 100.0F;  // KH2's units in one of Days's

bool wholly_in(const std::array<float, 6>& box, const Triangle& t) {
    for (const Vertex& v : t.corners) {
        for (std::size_t a = 0; a < 3; ++a) {
            if (v.position[a] < box[a] * kUnits || v.position[a] > box[a + 3] * kUnits)
                return false;
        }
    }
    return true;
}

Vertex between(const Vertex& a, const Vertex& b, float k) {
    Vertex v = a;
    for (std::size_t i = 0; i < 3; ++i)
        v.position[i] = a.position[i] + (b.position[i] - a.position[i]) * k;
    for (std::size_t i = 0; i < 2; ++i)
        v.uv[i] = a.uv[i] + (b.uv[i] - a.uv[i]) * k;
    for (std::size_t i = 0; i < 4; ++i) {
        const float from = a.color[i];
        v.color[i] = static_cast<std::uint8_t>(std::lround(from + (static_cast<float>(b.color[i]) - from) * k));
    }
    return v;
}

// The triangles cut along the level `y`, their facing kept.
std::vector<Triangle> cut_at(const std::vector<Triangle>& triangles, float y) {
    std::vector<Triangle> out;
    for (const Triangle& t : triangles) {
        bool under = false, over = false;
        for (const Vertex& v : t.corners) {
            under = under || v.position[1] < y;
            over = over || v.position[1] > y;
        }
        if (!under || !over) {
            out.push_back(t);
            continue;
        }
        for (const float side : {-1.0F, 1.0F}) {
            std::vector<Vertex> part;
            for (std::size_t c = 0; c < 3; ++c) {
                const Vertex& a = t.corners[c];
                const Vertex& b = t.corners[(c + 1) % 3];
                const float da = (a.position[1] - y) * side, db = (b.position[1] - y) * side;
                if (da >= 0.0F)
                    part.push_back(a);
                if ((da > 0.0F && db < 0.0F) || (da < 0.0F && db > 0.0F)) {
                    // from the lower corner always, so that two triangles sharing an edge cut it at one place
                    const bool up = a.position[1] < b.position[1];
                    const Vertex& low = up ? a : b;
                    const Vertex& high = up ? b : a;
                    Vertex v = between(low, high, (y - low.position[1]) / (high.position[1] - low.position[1]));
                    v.position[1] = y;
                    part.push_back(v);
                }
            }
            for (std::size_t c = 2; c < part.size(); ++c) {
                Triangle piece = t;
                piece.corners = {part[0], part[c - 1], part[c]};
                out.push_back(piece);
            }
        }
    }
    return out;
}

}  // namespace

PlainRoom read_plain_room(const std::string& text) {
    PlainRoom room;
    std::istringstream lines(text);
    std::string line;
    for (int number = 1; std::getline(lines, line); ++number) {
        line = line.substr(0, line.find('#'));
        std::istringstream words(line);
        std::string word;
        if (!(words >> word))
            continue;
        const auto fail = [&](const std::string& form) {
            throw std::runtime_error("line " + std::to_string(number) + ": write `" + form + "`");
        };
        const auto done = [&] { return (words >> std::ws).eof(); };
        const auto take = [&](auto& values) {
            for (float& v : values) {
                if (!(words >> v))
                    return false;
            }
            return true;
        };
        if (word == "groups") {
            if (!(words >> std::hex >> room.groups) || !done())
                fail("groups <hexadecimal>");
        } else if (word == "copy") {
            const char* form = "copy <x0 y0 z0 x1 y1 z1> <from x y z> <to x y z> <turn> [scale <x> <y> <z>]";
            PlainCopy c;
            if (!take(c.box) || !take(c.from) || !take(c.to) || !(words >> c.turn))
                fail(form);
            if (!done() && (!(words >> word) || word != "scale" || !take(c.scale) || !done()))
                fail(form);
            for (std::size_t a = 0; a < 3; ++a) {
                if (c.box[a] >= c.box[a + 3] || c.scale[a] <= 0.0F)
                    fail(std::string(form) + ", the box's least corner first, sizes over 0");
            }
            room.copies.push_back(c);
        } else if (word == "height") {
            std::array<float, 2> h{};
            if (!take(h) || !done())
                fail("height <kh2> <days>");
            if (!room.heights.empty() && (h[0] <= room.heights.back()[0] || h[1] <= room.heights.back()[1]))
                fail("height <kh2> <days>, each over the one before");
            room.heights.push_back(h);
        } else {
            throw std::runtime_error("line " + std::to_string(number) + ": `" + word + "` is not known");
        }
    }
    return room;
}

float plain_height(const std::vector<std::array<float, 2>>& heights, float y) {
    if (heights.empty())
        return y;
    if (y <= heights.front()[0])
        return y + heights.front()[1] - heights.front()[0];
    for (std::size_t i = 1; i < heights.size(); ++i) {
        const auto& a = heights[i - 1];
        const auto& b = heights[i];
        if (y <= b[0])
            return a[1] + (y - a[0]) * (b[1] - a[1]) / (b[0] - a[0]);
    }
    return y + heights.back()[1] - heights.back()[0];
}

bool is_effect(const Group& group) {
    return group.light || group.specular || (group.uv_option & 0xC0U) != 0;
}

PlainCount make_plain(Model& background, const std::vector<DrawOctreeEntry>& entries, const PlainRoom& room) {
    PlainCount count;
    std::vector<bool> shown(background.groups.size(), entries.empty());
    for (const DrawOctreeEntry& e : entries) {
        if (e.group < 0 || e.group > 63 || ((room.groups >> static_cast<unsigned>(e.group)) & 1U) == 0)
            continue;
        for (const int p : e.packets) {
            if (p >= 0 && static_cast<std::size_t>(p) < shown.size())
                shown[static_cast<std::size_t>(p)] = true;
        }
    }
    for (std::size_t g = 0; g < background.groups.size(); ++g) {
        Group& group = background.groups[g];
        if (!shown[g])
            count.hidden += group.triangles.size();
        else if (is_effect(group))
            count.effects += group.triangles.size();
        else
            continue;
        group.triangles.clear();
    }
    for (Group& group : background.groups) {
        std::vector<Triangle> made;
        for (const PlainCopy& c : room.copies) {
            const float turn = c.turn * 3.14159265F / 180.0F;
            const float cs = std::cos(turn), sn = std::sin(turn);
            for (const Triangle& t : group.triangles) {
                if (!wholly_in(c.box, t))
                    continue;
                Triangle put = t;
                for (Vertex& v : put.corners) {
                    std::array<float, 3> d{};
                    for (std::size_t a = 0; a < 3; ++a)
                        d[a] = (v.position[a] - c.from[a] * kUnits) * c.scale[a];
                    v.position = {c.to[0] * kUnits + d[0] * cs + d[2] * sn, c.to[1] * kUnits + d[1],
                                  c.to[2] * kUnits - d[0] * sn + d[2] * cs};
                }
                made.push_back(put);
            }
        }
        count.copied += made.size();
        group.triangles.insert(group.triangles.end(), made.begin(), made.end());
        for (const auto& h : room.heights)
            group.triangles = cut_at(group.triangles, h[0] * kUnits);
        for (Triangle& t : group.triangles) {
            for (Vertex& v : t.corners)
                v.position[1] = plain_height(room.heights, v.position[1] / kUnits) * kUnits;
        }
    }
    return count;
}

std::vector<std::string> effects_in(const Scene& scene) {
    std::vector<std::string> found;
    for (const SceneNode& n : scene.nodes) {
        if (n.sky)
            found.push_back("sky " + n.name);
    }
    for (const SceneMaterial& m : scene.materials) {
        if (m.scroll[0] != 0.0F || m.scroll[1] != 0.0F)
            found.push_back("moving picture " + m.name);
        if (!m.frames.empty() || !m.frame_pictures.empty())
            found.push_back("changing picture " + m.name);
        if (m.texture.find("_light.") != std::string::npos)
            found.push_back("light " + m.name);
    }
    return found;
}

}  // namespace khdays::assets::kh2
