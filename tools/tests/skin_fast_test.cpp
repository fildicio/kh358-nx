// skin_fast's proof (port/runtime/mods/skin_fast.h): the single-weight fast path writes bit for bit
// what the reference blend (models.cpp's skin_blend, the code the game falls back to) would have
// written. Both paths live in the header, so this compares the game's two paths against each other
// over vertices built to break a shortcut: weights of zero and minus zero (skipped), negatives
// (skipped), denormals, sums below and above 1 (the reference divides a sum off one back), a NaN
// weight (a live weight there -- NaN <= 0 is false -- so one here), joints past the palette (the
// unskinned matrix takes their place), matrices and positions holding infinities and signed zeros
// (where only the sign of a zero can tell two paths apart), a sky's turn-instead-of-move, and the
// normal's pass taken and skipped. Every output is compared as raw bits.
//
// Built with -DSKIN_FAST_SABOTAGE (the fast path taken where it does not apply: a two-weight blend
// loses its second weight) this must fail.
//   c++ -std=c++20 -O2 -Wall -Wextra -I port/runtime/mods -o build/tests/skin_fast_test \
//      tools/tests/skin_fast_test.cpp && build/tests/skin_fast_test
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "skin_fast.h"

static std::uint32_t seed = 0x1234567u;
static float rnd(float lo, float hi) {
    seed = seed * 1664525u + 1013904223u;
    return lo + (hi - lo) * (float)(seed >> 8) / 16777216.0f;
}

/* The values a shortcut mishandles: signs of zero, denormals, the far floats, and NaN/Inf payloads. */
static const float specials[] = {0.0f,
                                 -0.0f,
                                 1.0f,
                                 -1.0f,
                                 0.5f,
                                 -0.25f,
                                 1e-38f,
                                 0x1p-149f,
                                 -0x1p-149f,
                                 1e30f,
                                 -1e30f,
                                 3.402823e38f,
                                 __builtin_inf(),
                                 -__builtin_inf(),
                                 __builtin_nanf("1"),
                                 -__builtin_nanf("42")};
static float special() {
    return specials[(seed = seed * 1664525u + 1013904223u) >> 28 & 15u];
}

static std::uint32_t bits(float f) {
    std::uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}

int main(void) {
    using khdays::skin_fast::Mat16;
    Mat16 skin[8], unskinned;
    for (int i = 0; i < 8; ++i)
        for (int c = 0; c < 16; ++c)
            skin[i][static_cast<std::size_t>(c)] = rnd(-2.0f, 2.0f);
    for (int c = 0; c < 16; ++c)
        unskinned[static_cast<std::size_t>(c)] = rnd(-2.0f, 2.0f);

    int trial, bad = 0, handled = 0, declined = 0;
    for (trial = 0; trial < 400000; ++trial) {
        /* matrices and positions: mostly ordinary, sometimes one of the specials */
        for (int i = 0; i < 8; ++i)
            for (int c = 0; c < 16; ++c)
                if ((trial & 31) == 0)
                    skin[i][static_cast<std::size_t>(c)] = special();
        for (int c = 0; c < 16; ++c)
            if ((trial & 31) == 0)
                unskinned[static_cast<std::size_t>(c)] = special();

        float weights[4];
        std::uint32_t joints[4];
        std::array<float, 3> position{}, normal{};
        for (int w = 0; w < 4; ++w) {
            /* a live weight (the reference's own predicate counts it) or a skipped one */
            const float pick = rnd(-2.0f, 2.0f);
            weights[static_cast<std::size_t>(w)] = (seed >> 3 & 1u) ? pick : (pick < 0.0f ? pick : -pick);
            if ((trial & 7) == 0)
                weights[static_cast<std::size_t>(w)] = special();
            joints[static_cast<std::size_t>(w)] = (seed >> 5 & 7u) == 0 ? 99u : (std::uint32_t)(seed >> 7 & 7u);
        }
        if ((trial & 63) == 0) { /* a NaN weight alone: one live weight of another kind */
            for (int w = 1; w < 4; ++w)
                weights[static_cast<std::size_t>(w)] = 0.0f;
            weights[0] = __builtin_nanf("7");
        }
        for (int c = 0; c < 3; ++c) {
            position[static_cast<std::size_t>(c)] = (trial & 15) == 0 ? special() : rnd(-1000.0f, 1000.0f);
            normal[static_cast<std::size_t>(c)] = (trial & 15) == 0 ? special() : rnd(-1.0f, 1.0f);
        }
        const bool sky = (trial & 1) != 0, lit = (trial & 2) != 0;

        /* the live weights' count, as the reference's own walk counts them */
        int live = 0;
        for (int w = 0; w < 4; ++w)
            if (!(weights[static_cast<std::size_t>(w)] <= 0.0f))
                ++live;

        std::array<float, 3> pref{}, nref{}, pfast{}, nfast{};
        const std::size_t skin_n = (std::size_t)(trial >> 4 & 7u);
        khdays::skin_fast::blend_ref(sky, skin, skin_n, unskinned, weights, joints, position, normal, lit, pref, nref);
        const bool took = khdays::skin_fast::blend_fast(sky, skin, skin_n, unskinned, weights, joints, position, normal,
                                                        lit, pfast, nfast);

        /* the contract: the fast path is taken for a one-live-weight vertex alone */
        if (took != (live == 1)) {
            printf("FAIL trial %d: %s a vertex of %d live weights\n", trial, took ? "took" : "declined", live);
            bad = 1;
            break;
        }
        if (took) {
            ++handled;
            /* the bits: what the fast path wrote is what the reference writes */ for (int c = 0; c < 3; ++c) {
                if (bits(pref[static_cast<std::size_t>(c)]) != bits(pfast[static_cast<std::size_t>(c)]) ||
                    bits(nref[static_cast<std::size_t>(c)]) != bits(nfast[static_cast<std::size_t>(c)])) {
                    printf(
                        "FAIL trial %d: p[%d] %.9g (%08x) vs %.9g (%08x), nrm %.9g vs %.9g (w %.9g %.9g %.9g %.9g)\n",
                        trial, c, (double)pref[static_cast<std::size_t>(c)], bits(pref[static_cast<std::size_t>(c)]),
                        (double)pfast[static_cast<std::size_t>(c)], bits(pfast[static_cast<std::size_t>(c)]),
                        (double)nref[static_cast<std::size_t>(c)], (double)nfast[static_cast<std::size_t>(c)],
                        (double)weights[0], (double)weights[1], (double)weights[2], (double)weights[3]);
                    bad = 1;
                    break;
                }
            }
        } else {
            ++declined;
        }
        if (bad)
            break;
    }
    if (handled < trial / 10 || declined < trial / 10) {
        printf("FAIL coverage: %d handled, %d declined of %d\n", handled, declined, trial);
        bad = 1;
    }
    /* the setting's own truth table: off never, on always, ab one turn of two */
    for (int turn = 0; turn <= 1; ++turn) {
        if (khdays::skin_fast::fast_active(0, turn) || !khdays::skin_fast::fast_active(1, turn) ||
            khdays::skin_fast::fast_active(2, turn) != (turn != 0)) {
            printf("FAIL fast_active: setting 0/1/2 at turn %d is not off/on/ab\n", turn);
            bad = 1;
        }
    }
    if (bad)
        return 1;
    printf("PASS skin_fast: %d single-weight blends bit-identical (%d declined as not one)\n", handled, declined);
    return 0;
}
