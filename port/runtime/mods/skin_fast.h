/* skin_fast (models.cpp's skin_blend): the per-vertex blend's single-weight fast path. A vertex the
 * model's rig gives one matrix to -- a rigid part, most of a room piece or a held object -- walks
 * one live slot of the four the blend scans; the fast path is exactly that walk and nothing else,
 * so its bits are the reference's for every input (the test proves it bitwise: the same IEEE
 * operations in the same order, signed zeros and NaNs included). Everything else -- a two-weight
 * blend, a vertex with no live weight at all -- is declined and the reference runs.
 *
 * The reference lives here beside it (the very code models.cpp falls back to), so the test compares
 * the game's two paths against each other rather than against a copy that could drift.
 *
 * The setting's way (settings.ini [graphics] gpu_skin_fast): 0 off (the reference alone, as the
 * blend has always run), 1 on (the fast path where it applies), 2 ab (the turn's own: 1 on). A turn
 * is 300 model draws (the diagnostic sample's own window), so the `phases:` beats' "sk slim" and
 * "sk records" compare the two ways side by side.
 *
 * Build and run (the host's c++; no game data, no GPU), from the repository root:
 *   mkdir -p build/tests && c++ -std=c++20 -O2 -Wall -Wextra -I port/runtime/mods \
 *      -o build/tests/skin_fast_test tools/tests/skin_fast_test.cpp && build/tests/skin_fast_test
 * Sabotage (must print FAIL and exit 1): the same with -DSKIN_FAST_SABOTAGE (the fast path taken
 * where it does not apply: a two-weight blend loses its second weight).
 */
#ifndef KHDAYS_SKIN_FAST_H
#define KHDAYS_SKIN_FAST_H

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace khdays {
namespace skin_fast {

/* The matrices a blend reads: model_parts.h's Mat (column-major, for column vectors) beside their
 * count. The helpers below are model_parts.h's own point and vec, kept here so the header stands
 * alone for its test (the same arithmetic, word for word). */
using Mat16 = std::array<float, 16>;

inline std::array<float, 3> point(const Mat16 &m, const std::array<float, 3> &p)
{
    return {m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12], m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13],
            m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14]};
}

inline std::array<float, 3> vec(const Mat16 &m, const std::array<float, 3> &v)
{
    return {m[0] * v[0] + m[4] * v[1] + m[8] * v[2], m[1] * v[0] + m[5] * v[1] + m[9] * v[2],
            m[2] * v[0] + m[6] * v[1] + m[10] * v[2]};
}

/* The reference: models.cpp's skin_blend exactly as it has always run (its pieces passed in). One
 * place to read the contract: for each of the four weights above zero, the joint's matrix (the
 * model's unskinned one where the weight names no joint) takes the vertex's position (the normal
 * too, when lit -- a sky is turned, not moved) and what it gives is weighted into the sum; a vertex
 * with no live weight takes the unskinned matrix outright, and a sum not of weight 1 is divided
 * back to one. */
inline void blend_ref(bool sky, const Mat16 *skin, std::size_t skin_n, const Mat16 &unskinned, const float weights[4],
                      const std::uint32_t joints[4], const std::array<float, 3> &position,
                      const std::array<float, 3> &normal, bool lit, std::array<float, 3> &p, std::array<float, 3> &nrm)
{
    p = {0, 0, 0};
    nrm = {0, 0, 0};
    float total = 0.0F;
    for (int w = 0; w < 4; ++w) {
        const float weight = weights[static_cast<std::size_t>(w)];
        if (weight <= 0.0F)
            continue;
        const std::uint32_t jt = joints[static_cast<std::size_t>(w)];
        const Mat16 &s = jt < skin_n ? skin[jt] : unskinned;
        const auto q = sky ? vec(s, position) : point(s, position);
        for (int c = 0; c < 3; ++c)
            p[static_cast<std::size_t>(c)] += weight * q[static_cast<std::size_t>(c)];
        if (lit) {
            const auto n = vec(s, normal);
            for (int c = 0; c < 3; ++c)
                nrm[static_cast<std::size_t>(c)] += weight * n[static_cast<std::size_t>(c)];
        }
        total += weight;
    }
    if (total <= 0.0F) {
        p = sky ? vec(unskinned, position) : point(unskinned, position);
        if (lit)
            nrm = vec(unskinned, normal);
    } else if (std::fabs(total - 1.0F) > 1e-4F) {
        for (int c = 0; c < 3; ++c)
            p[static_cast<std::size_t>(c)] /= total;
    }
}

/* The fast path, for a vertex of exactly one live weight (the reference's own predicate: a weight
 * above zero, or a NaN -- both count there, so both count here). Its slot's walk is the reference's
 * own one live iteration and its tail, statement for statement, so what it writes is what the
 * reference would have written -- bit for bit. False when the vertex is not one of those and the
 * reference must run. */
inline bool blend_fast(bool sky, const Mat16 *skin, std::size_t skin_n, const Mat16 &unskinned, const float weights[4],
                       const std::uint32_t joints[4], const std::array<float, 3> &position,
                       const std::array<float, 3> &normal, bool lit, std::array<float, 3> &p, std::array<float, 3> &nrm)
{
    int sole = -1, live = 0;
    for (int w = 0; w < 4; ++w) {
        if (weights[static_cast<std::size_t>(w)] <= 0.0F)
            continue;
        sole = w;
        ++live;
    }
#ifdef SKIN_FAST_SABOTAGE
    if (live >= 1) /* the condition loosened: a two-weight blend loses its second weight */
#else
    if (live == 1)
#endif
    {
        p = {0, 0, 0};
        nrm = {0, 0, 0};
        float total = 0.0F;
        const float weight = weights[static_cast<std::size_t>(sole)];
        const std::uint32_t jt = joints[static_cast<std::size_t>(sole)];
        const Mat16 &s = jt < skin_n ? skin[jt] : unskinned;
        const auto q = sky ? vec(s, position) : point(s, position);
        for (int c = 0; c < 3; ++c)
            p[static_cast<std::size_t>(c)] += weight * q[static_cast<std::size_t>(c)];
        if (lit) {
            const auto n = vec(s, normal);
            for (int c = 0; c < 3; ++c)
                nrm[static_cast<std::size_t>(c)] += weight * n[static_cast<std::size_t>(c)];
        }
        total += weight;
        if (total <= 0.0F) {
            p = sky ? vec(unskinned, position) : point(unskinned, position);
            if (lit)
                nrm = vec(unskinned, normal);
        } else if (std::fabs(total - 1.0F) > 1e-4F) {
            for (int c = 0; c < 3; ++c)
                p[static_cast<std::size_t>(c)] /= total;
        }
        return true;
    }
    return false;
}

/* gpu_skin_fast's way this turn (the setting's 0 off, 1 on, 2 ab): whether the fast path is taken
 * where it applies. A turn is 300 model draws (khdays_skin_sample_turn's own window). */
inline bool fast_active(int setting, int turn)
{
#ifdef SKIN_FAST_SABOTAGE
    return setting != 0; /* ab collapses to always on: the beats no longer compare two ways */
#else
    return setting == 1 || (setting == 2 && turn != 0);
#endif
}

} /* namespace skin_fast */
} /* namespace khdays */

#endif
