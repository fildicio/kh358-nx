/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* hide_shot: a piece of a mod's room left out while a cutscene's camera stands in a box. A KH2 room has walls, doors
 * and posts where Days's room has nothing, and Days's cutscenes film from there: Beast's Castle's first shot flies in
 * through a shut door. The piece's material is named "hide_shot x0 y0 z0 x1 y1 z1", the camera's box in the model's own
 * space. tools/tests/hide_shot_test.sh. */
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
} // namespace khdays::room
#endif
