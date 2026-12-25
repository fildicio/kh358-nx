// SPDX-License-Identifier: MIT
// Copyright (c) 2026 fildicio and contributors
// hide_shot_test: the camera's place got back from the matrices a room is drawn with, and the box it is looked for in.
#include "../../port/runtime/mods/hide_shot.h"
#include <cstdlib>
using namespace khdays::room;
using M = std::array<float, 16>;
static int bad;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++bad; } } while (0)
static M mul(const M &a, const M &b)
{
    M r{};
    for (int c = 0; c < 4; ++c) for (int i = 0; i < 4; ++i) for (int k = 0; k < 4; ++k) r[c * 4 + i] += a[k * 4 + i] * b[c * 4 + k];
    return r;
}
static float rnd(float s) { return s * (float(std::rand()) / float(RAND_MAX) * 2 - 1); }
int main()
{
    CHECK(!hide_shot_of("map_3") && !hide_shot_of("hide_shot 1 2 3") && !hide_shot_of(""));
    const auto box = hide_shot_of("hide_shot -0.5 2 22.49 0.5 4.4 31 #7");
    CHECK(box && (*box)[2] == 22.49f && (*box)[5] == 31.0f);
    for (int n = 0; n < 2000; ++n) {
        const float e[3] = {rnd(60), rnd(30), rnd(60)}, yaw = rnd(3.1f), tilt = rnd(1.4f), scale = 0.5f + std::fabs(rnd(2));
        const float c = std::cos(yaw), s = std::sin(yaw), a = std::cos(tilt), b = std::sin(tilt);
        const M turn{c, 0, s, 0, 0, 1, 0, 0, -s, 0, c, 0, 0, 0, 0, 1}, lean{1, 0, 0, 0, 0, a, b, 0, 0, -b, a, 0, 0, 0, 0, 1};
        const M move{scale, 0, 0, 0, 0, scale, 0, 0, 0, 0, scale, 0, -scale * e[0], -scale * e[1], -scale * e[2], 1};
        const M view = mul(lean, mul(turn, move)), proj{1.3f, 0, 0, 0, 0, 1.8f, 0, 0, 0, 0, -1.002f, -1, 0, 0, -0.2f, 0};
        const M one{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}, whole = mul(proj, view);
        const auto p = camera_in_model(view, proj.data()), q = camera_in_model(one, whole.data());
        for (int k = 0; k < 3; ++k) {
            CHECK(p && std::fabs((*p)[std::size_t(k)] - e[k]) < 0.01f);
            CHECK(q && std::fabs((*q)[std::size_t(k)] - e[k]) < 0.01f); // the camera folded into the projection
        }
        if (bad) return 1;
    }
    const M flat{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    CHECK(!camera_in_model(flat, flat.data())); // no perspective: no camera
    CHECK(in_shot(*box, {0, 3, 30.8f}) && !in_shot(*box, {0, 3, 20}) && !in_shot(*box, {2, 3, 25}));
    CHECK(cutscene_only("cutscene_only #3") && !cutscene_only("map_t2") && !hide_shot_of("cutscene_only #3"));
    const auto s = room_rise_of("room_rise scene 1.081 -1.631 #1"), t = room_rise_of("room_rise shot z 10 -5 -39 21 8 -20 -2.5 0 #2");
    CHECK(s && t && !room_rise_of("room_rise shot w 1 2 3 4 5 6 7 8") && !room_rise_of("map_t2") && !room_rise_of("room_rise shot z 1 2"));
    if (s && t) {
        const std::array<float, 3> mid{15, 0, -29.5f}, out{15, 0, -10};
        CHECK(risen(*s, 1.0812f, mid) == -1.631f && risen(*s, 0.0f, mid) == 0 && risen(*s, std::nullopt, mid) == 0);
        CHECK(std::fabs(risen(*t, 0.0f, mid) + 1.25f) < 1e-4f && risen(*t, 0.0f, out) == 0 && risen(*t, 0.0f, std::nullopt) == 0);
    }
    if (!bad) std::printf("hide_shot_test: PASS\n");
    return bad != 0;
}
