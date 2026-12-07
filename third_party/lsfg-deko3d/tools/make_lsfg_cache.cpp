// Copyright 2026 the Kingdom Hearts: Days Switch port contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// make-lsfg-cache: turn a Lossless Scaling Lossless.dll into the compiled shader cache the
// Switch port's frame_gen loads (frame_gen_switch.h): a Cache/ folder with manifest.bin and
// 00.dksh, 01.dksh, ... beside it. The cache is the player's own (like the ROM): this tool writes
// it outside the repository, and nothing of it is ever committed.
//
//   make-lsfg-cache <Lossless.dll> <out-dir>    writes <out-dir>/Cache/
//   make-lsfg-cache --verify <cache-dir>        reads a cache back with the library's own
//                                               cache_load: shape, module sizes, per-module sha256
//
// The heavy lifting is lsfg::prepare (PE resources -> SPIR-V -> GLSL -> uam -> dksh) and
// lsfg::cache::write. High precision (the runtime tries high first). generated_frames 1: the
// port generates one frame between two real ones.

#include <lsfg/common/cache_store.hpp>
#include <lsfg/common/prepare.hpp>
#include <lsfg/common/sha256.hpp>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

int hex_digit(unsigned v)
{
    return v < 10 ? '0' + v : 'a' + (v - 10);
}

std::string hex(const uint8_t *bytes, size_t n)
{
    std::string out;
    for (size_t i = 0; i < n; ++i) {
        out.push_back(static_cast<char>(hex_digit(bytes[i] >> 4)));
        out.push_back(static_cast<char>(hex_digit(bytes[i] & 15)));
    }
    return out;
}

int build(const char *dll_path, const char *out_dir)
{
    std::ifstream in(dll_path, std::ios::binary);
    if (!in) {
        std::fprintf(stderr, "make-lsfg-cache: cannot open %s\n", dll_path);
        return 1;
    }
    std::vector<uint8_t> image((std::istreambuf_iterator<char>(in)),
                               std::istreambuf_iterator<char>());
    if (image.empty()) {
        std::fprintf(stderr, "make-lsfg-cache: %s is empty\n", dll_path);
        return 1;
    }

    lsfg::prepare::Options options;
    options.precision = lsfg::shaders::Precision::high;
    options.graph.generated_frames = 1;
    /* Lossless Scaling's own cheap options: performance mode (half the flow's channels) and a flow
     * scale (the motion search at N/D of the picture's size), e.g. LSFG_PERFORMANCE=1 LSFG_FLOW=1/4 */
    if (const char *perf = std::getenv("LSFG_PERFORMANCE"); perf != nullptr && perf[0] == '1') {
        options.graph.performance = true;
    }
    if (const char *flow = std::getenv("LSFG_FLOW"); flow != nullptr) {
        unsigned n = 0, d = 0;
        if (std::sscanf(flow, "%u/%u", &n, &d) != 2 || n == 0 || d == 0 || n > d) {
            std::fprintf(stderr, "make-lsfg-cache: LSFG_FLOW must be N/D with 0 < N <= D (got %s)\n", flow);
            return 1;
        }
        options.graph.flow_numerator = n;
        options.graph.flow_denominator = d;
    }

    /* LSFG_DUMP_GLSL=<dir>: also write each pass's translated GLSL there (to inspect what uam compiled) */
    const char *dump = std::getenv("LSFG_DUMP_GLSL");
    options.keep_glsl = dump != nullptr;
    lsfg::prepare::Result result;
    const lsfg::ErrorCode err = lsfg::prepare::run(
        image, options, result, [dump](const lsfg::prepare::ModuleReport &r) {
            if (dump != nullptr) {
                std::ofstream(std::string(dump) + "/" + r.name + ".comp.glsl") << r.glsl;
            }
            std::printf("  module %-18s %6zu B dksh  regs %4u  scratch %6u  shared %5u%s\n",
                        r.name.c_str(), r.dksh_bytes, r.registers, r.scratch_bytes,
                        r.shared_memory_bytes,
                        r.needed_introduced_sampler ? "  (introduced sampler)" : "");
        });
    if (err != lsfg::ErrorCode::ok) {
        std::fprintf(stderr, "make-lsfg-cache: prepare failed (error %d) -- is this a supported "
                             "Lossless.dll?\n",
                     static_cast<int>(err));
        return 1;
    }

    const std::string dir = std::string(out_dir) + "/Cache";
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    const lsfg::ErrorCode written = lsfg::cache::write(dir, result.contents);
    if (written != lsfg::ErrorCode::ok) {
        std::fprintf(stderr, "make-lsfg-cache: writing %s failed (error %d)\n", dir.c_str(),
                     static_cast<int>(written));
        return 1;
    }

    std::printf("cache: %s (%zu passes)\n", dir.c_str(), result.contents.passes.size());
    std::printf("  precision high, performance %d, generated_frames %u, flow %u/%u\n",
                (int)result.contents.graph.config.performance,
                result.contents.graph.config.generated_frames,
                result.contents.graph.config.flow_numerator,
                result.contents.graph.config.flow_denominator);
    std::printf("  dll sha256 %s\n", hex(result.dll_hash.data(), result.dll_hash.size()).c_str());
    std::printf("  key %s\n", hex(result.key.data(), result.key.size()).c_str());
    std::printf("copy the Cache folder to sdmc:/switch/khdays/lsfg/ (frame_gen_switch.h)\n");
    return 0;
}

int verify(const char *dir_path)
{
    lsfg::cache::Loaded loaded;
    const lsfg::ErrorCode err = lsfg::cache::read(dir_path, loaded);
    if (err != lsfg::ErrorCode::ok) {
        std::fprintf(stderr, "verify: cache_load refused %s (error %d)\n", dir_path,
                     static_cast<int>(err));
        return 1;
    }
    const lsfg::cache::ManifestHeader &h = loaded.header;
    std::printf("verify: %s reads back through the library's cache_load\n", dir_path);
    std::printf("  magic 0x%08x abi %u extractor %u graph %u\n", h.magic, h.abi_version,
                h.extractor_version, h.graph_version);
    std::printf("  precision %u (1=high), generated_frames %u, flow %u/%u\n", h.shader_precision,
                h.generated_frames, h.flow_numerator, h.flow_denominator);
    std::printf("  passes %u slots %u images %u dispatches %u variants %u bindings %u uniforms %u\n",
                h.pass_count, h.slot_count, h.image_count, h.dispatch_count, h.variant_count,
                h.binding_count, h.uniform_buffer_count);

    int bad = 0;
    for (size_t i = 0; i < loaded.passes.size(); ++i) {
        const lsfg::cache::LoadedPass &p = loaded.passes[i];
        const std::string name = lsfg::cache::module_name(static_cast<uint32_t>(i));
        const std::string path = std::string(dir_path) + "/" + name;
        std::ifstream f(path, std::ios::binary);
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)),
                                   std::istreambuf_iterator<char>());
        lsfg::Sha256 sha;
        sha.update(std::span<const uint8_t>(bytes.data(), bytes.size()));
        const lsfg::Digest got = sha.finish();
        const bool size_ok = bytes.size() == p.entry.dksh_size && bytes.size() == p.dksh.size();
        const bool sha_ok = got == p.entry.dksh_hash;
        std::printf("  %-9s %6zu B on disk  declared %6u  scratch %6u  sha256 %s%s%s\n",
                    name.c_str(), bytes.size(), p.entry.dksh_size, p.entry.scratch_memory_bytes,
                    hex(got.data(), 8).c_str(), size_ok ? "  size OK" : "  SIZE MISMATCH",
                    sha_ok ? "  sha OK" : "  SHA MISMATCH");
        if (!size_ok || !sha_ok) {
            bad = 1;
        }
    }
    std::printf("verify: %s\n", bad != 0 ? "FAIL" : "PASS");
    return bad;
}

} // namespace

int main(int argc, char **argv)
{
    if (argc == 3 && std::strcmp(argv[1], "--verify") == 0) {
        return verify(argv[2]);
    }
    if (argc == 3) {
        return build(argv[1], argv[2]);
    }
    std::fprintf(stderr,
                 "usage: make-lsfg-cache <Lossless.dll> <out-dir>   (writes <out-dir>/Cache/)\n"
                 "       make-lsfg-cache --verify <cache-dir>\n");
    return 2;
}
