// Copyright 2026 the Kingdom Hearts: Days Switch port contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// UamCompileGlsl (UamBridge.h) through the uam binary: the source goes to a temporary .glsl, the
// module comes back from a temporary .dksh. The binary is the devkitPro image's
// /opt/devkitpro/tools/bin/uam (override with UAM); the stage uam calls compute is "comp".

#include "UamBridge.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unistd.h>
#include <vector>

namespace {

bool run(const std::string &cmd)
{
    return std::system(cmd.c_str()) == 0;
}

std::string temp_path(const char *suffix)
{
    std::string path = std::getenv("TMPDIR") ? std::getenv("TMPDIR") : "/tmp";
    path += "/lsfg-uam-XXXXXX";
    std::vector<char> writable(path.begin(), path.end());
    writable.push_back('\0');
    const int fd = mkstemp(writable.data());
    if (fd < 0) {
        return {};
    }
    close(fd);
    std::string out(writable.data());
    out += suffix;
    std::rename(writable.data(), out.c_str());
    return out;
}

} // namespace

extern "C" void *UamCompileGlsl(const char *source, UamStage stage, size_t *size, char **log)
{
    if (source == nullptr || size == nullptr || stage != UamStage_Compute) {
        return nullptr;
    }
    *size = 0;
    if (log != nullptr) {
        *log = nullptr;
    }
    const std::string glsl = temp_path(".glsl");
    const std::string dksh = temp_path(".dksh");
    const std::string text = temp_path(".log");
    if (glsl.empty() || dksh.empty() || text.empty()) {
        return nullptr;
    }
    const char *uam = std::getenv("UAM");
    if (uam == nullptr || *uam == '\0') {
        uam = "/opt/devkitpro/tools/bin/uam";
    }
    FILE *f = std::fopen(glsl.c_str(), "wb");
    if (f == nullptr) {
        return nullptr;
    }
    std::fwrite(source, 1, std::strlen(source), f);
    std::fclose(f);

    const std::string cmd = std::string(uam) + " '" + glsl + "' -s comp -o '" + dksh + "' > '" +
                            text + "' 2>&1";
    const bool ok = run(cmd);

    FILE *lf = std::fopen(text.c_str(), "rb");
    std::string log_text;
    if (lf != nullptr) {
        char buf[4096];
        size_t n;
        while ((n = std::fread(buf, 1, sizeof buf, lf)) != 0) {
            log_text.append(buf, n);
        }
        std::fclose(lf);
    }
    if (log != nullptr && !log_text.empty()) {
        *log = static_cast<char *>(std::malloc(log_text.size() + 1));
        if (*log != nullptr) {
            std::memcpy(*log, log_text.c_str(), log_text.size() + 1);
        }
    }

    void *out = nullptr;
    if (ok) {
        FILE *df = std::fopen(dksh.c_str(), "rb");
        if (df != nullptr) {
            std::fseek(df, 0, SEEK_END);
            const long len = std::ftell(df);
            std::fseek(df, 0, SEEK_SET);
            if (len > 0) {
                out = std::malloc(static_cast<size_t>(len));
                if (out != nullptr && std::fread(out, 1, static_cast<size_t>(len), df) !=
                                          static_cast<size_t>(len)) {
                    std::free(out);
                    out = nullptr;
                } else if (out != nullptr) {
                    *size = static_cast<size_t>(len);
                }
            }
            std::fclose(df);
        }
    }
    std::remove(glsl.c_str());
    std::remove(dksh.c_str());
    std::remove(text.c_str());
    return out;
}
