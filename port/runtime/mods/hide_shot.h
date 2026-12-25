/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* hide_shot: a piece of a mod's room left out while a cutscene's camera stands in a box. A KH2 room has walls, doors
 * and posts where Days's room has nothing, and Days's cutscenes film from there: Beast's Castle's first shot flies in
 * through a shut door. The piece's material is named "hide_shot x0 y0 z0 x1 y1 z1", the camera's box in the model's own
 * space. tools/tests/hide_shot_test.sh.
 * Two more by name: "cutscene_only", a piece drawn while an event runs alone (a street's floor a cutscene's characters
 * stand level with); and "room_rise ...", a piece never drawn that tells how much higher the whole room is drawn in a
 * cutscene, where KH2's ground is not at Days's height: "room_rise scene <placed y> <by>" while the game has the room at
 * that height, "room_rise shot <x|y|z> <camera box> <by> <by>" while the camera is in the box, by the first at the
 * axis's low end, the second at its high end, evenly between. */
#ifndef KHDAYS_HIDE_SHOT_H
#define KHDAYS_HIDE_SHOT_H

#include <array>
#include <cmath>
#include <cstdio>
#include <optional>
#include <string>

namespace khdays::room {
using ShotBox = std::array<float, 6>; // low x y z, high x y z

inline std::optional<ShotBox> hide_shot_of(const std::string &material)
{
    ShotBox b{};
    if (std::sscanf(material.c_str(), "hide_shot %f %f %f %f %f %f", &b[0], &b[1], &b[2], &b[3], &b[4], &b[5]) != 6)
        return std::nullopt;
    return b;
}

// The camera's place in the model's space: the one point the whole transform (model to clip, column-major) puts at
// x = y = w = 0. The camera may be in the model's matrix or folded into the projection: the product is the same.
// None for a picture without perspective.
inline std::optional<std::array<float, 3>> camera_in_model(const std::array<float, 16> &model,
                                                           const float *projection)
{
    double m[3][4]; // the product's rows x, y and w
    const int rows[3] = {0, 1, 3};
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 4; ++c) {
            m[r][c] = 0;
            for (int k = 0; k < 4; ++k)
                m[r][c] += double(projection[k * 4 + rows[r]]) * double(model[std::size_t(c * 4 + k)]);
        }
    const auto det = [&m](int a, int b, int c) {
        return m[0][a] * (m[1][b] * m[2][c] - m[1][c] * m[2][b]) - m[0][b] * (m[1][a] * m[2][c] - m[1][c] * m[2][a]) +
               m[0][c] * (m[1][a] * m[2][b] - m[1][b] * m[2][a]);
    };
    const double d = det(0, 1, 2);
    if (!(std::fabs(d) > 1e-12))
        return std::nullopt;
    return std::array<float, 3>{float(-det(3, 1, 2) / d), float(-det(0, 3, 2) / d), float(-det(0, 1, 3) / d)};
}

inline bool in_shot(const ShotBox &b, const std::array<float, 3> &p)
{
#ifdef HIDE_SHOT_SABOTAGE
    return false;
#endif
    return p[0] >= b[0] && p[1] >= b[1] && p[2] >= b[2] && p[0] <= b[3] && p[1] <= b[4] && p[2] <= b[5];
}
inline bool cutscene_only(const std::string &material)
{
    return material.rfind("cutscene_only", 0) == 0;
}

struct RoomRise {
    int axis = -1; // of the camera's box; -1: by the room's height `at`
    float at = 0;
    ShotBox box{};
    float low = 0, high = 0;
};

inline std::optional<RoomRise> room_rise_of(const std::string &material)
{
    RoomRise r;
    char axis = 0;
    if (std::sscanf(material.c_str(), "room_rise scene %f %f", &r.at, &r.low) == 2)
        return r;
    if (std::sscanf(material.c_str(), "room_rise shot %c %f %f %f %f %f %f %f %f", &axis, &r.box[0], &r.box[1], &r.box[2],
                    &r.box[3], &r.box[4], &r.box[5], &r.low, &r.high) != 9 ||
        axis < 'x' || axis > 'z')
        return std::nullopt;
    r.axis = axis - 'x';
    return r;
}

// How much higher by this line, the room placed at height `placed` (none: not known) and the camera at `eye` in it
inline float risen(const RoomRise &r, const std::optional<float> &placed, const std::optional<std::array<float, 3>> &eye)
{
#ifdef HIDE_SHOT_SABOTAGE
    return 0;
#endif
    if (r.axis < 0) // (a hundredth tells the height: the scene's own number)
        return placed && std::fabs(*placed - r.at) < 0.01f ? r.low : 0.0f;
    if (!eye || !in_shot(r.box, *eye))
        return 0;
    const auto a = std::size_t(r.axis);
    return r.low + (r.high - r.low) * ((*eye)[a] - r.box[a]) / std::fmax(r.box[a + 3] - r.box[a], 1e-3f);
}
} // namespace khdays::room
#endif
