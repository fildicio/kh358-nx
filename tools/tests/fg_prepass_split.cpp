/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
// frame_gen_prepass_only's offline proof: with a real picture whose generated frame will not be shown,
// the host runs only the graph's prepass stage (stage 0). That is safe only if
//  (a) no prepass dispatch reads an image any later stage writes (else the prepass would read a
//      skipped run's stale result), and
//  (b) every image a later stage reads is either written by the prepass, written earlier in the same
//      stage of the same run, a history picture, or never written by anyone (a constant, e.g. black).
// Checked over every frame phase of the graph's variant cycle, for both configs the Switch can use.
// Build: c++ -std=c++20 -I third_party/lsfg-deko3d/include tools/tests/fg_prepass_split.cpp \
//        third_party/lsfg-deko3d/src/image_graph.cpp -o /tmp/fg_prepass_split && /tmp/fg_prepass_split
#include <lsfg/common/image_graph.hpp>

#include <cstdio>
#include <set>
#include <vector>

using namespace lsfg::graph;

static int check(bool performance, unsigned num, unsigned den)
{
    Config config;
    config.performance = performance;
    config.generated_frames = 1;
    config.flow_numerator = num;
    config.flow_denominator = den;
    Graph g;
    if (build(config, g) != lsfg::ErrorCode::ok) {
        std::printf("build failed\n");
        return 1;
    }
    std::set<unsigned> written_by_prepass, written_by_later, written_any;
    unsigned cycle = 1;
    for (const DispatchEntry &d : g.dispatches) {
        cycle = cycle * d.variant_count / std::gcd(cycle, (unsigned)d.variant_count);
    }
    for (const DispatchEntry &d : g.dispatches) {
        for (unsigned v = 0; v < d.variant_count; ++v) {
            const VariantEntry &ve = g.variants[d.variant_first + v];
            for (unsigned i = 0; i < ve.storage_count; ++i) {
                const unsigned img = g.bindings[ve.binding_first + ve.texture_count + i];
                (d.stage == prepass_stage ? written_by_prepass : written_by_later).insert(img);
                written_any.insert(img);
            }
        }
    }
    int bad = 0;
    unsigned prepass_n = 0;
    for (unsigned frame = 0; frame < cycle; ++frame) {
        std::set<unsigned> run_written;
        for (unsigned di = 0; di < g.dispatches.size(); ++di) {
            const DispatchEntry &d = g.dispatches[di];
            const VariantEntry &ve = g.variants[d.variant_first + frame % d.variant_count];
            if (frame == 0 && d.stage == prepass_stage) {
                ++prepass_n;
            }
            for (unsigned i = 0; i < ve.texture_count; ++i) {
                const unsigned img = g.bindings[ve.binding_first + i];
                const auto role = static_cast<ImageRole>(g.images[img].role);
                if (d.stage == prepass_stage) {
                    if (written_by_later.count(img)) {
                        std::printf("  (a) frame %u dispatch %u (prepass) reads image %u a later stage writes\n",
                                    frame, di, img);
                        ++bad;
                    }
                } else if (role != ImageRole::history && written_any.count(img) &&
                           !written_by_prepass.count(img) && !run_written.count(img)) {
                    std::printf("  (b) frame %u dispatch %u (stage %u) reads image %u before this run wrote it\n",
                                frame, di, (unsigned)d.stage, img);
                    ++bad;
                }
            }
            for (unsigned i = 0; i < ve.storage_count; ++i) {
                run_written.insert(g.bindings[ve.binding_first + ve.texture_count + i]);
            }
        }
    }
    std::printf("performance %d flow %u/%u: %zu dispatches (%u prepass), cycle %u: %s\n", (int)performance, num,
                den, g.dispatches.size(), prepass_n, cycle, bad ? "FAIL" : "PASS");
    return bad != 0;
}

int main()
{
    int fail = 0;
    fail |= check(true, 1, 4);
    fail |= check(true, 1, 2);
    fail |= check(false, 1, 4);
    fail |= check(false, 1, 1);
    return fail;
}
