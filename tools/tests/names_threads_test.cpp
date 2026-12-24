/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
// names.cpp asked by several threads at once (sheets_ahead.c's and room_preload.cpp's workers beside the game's): every
// file is read once, whoever asks, each reader is one thread's at a time, and each answer is the one a lone thread gets.
#include "runtime/mods/names.h"
extern "C" {
#include "runtime/core/rom.h"
}
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <thread>
#include <vector>

namespace {
constexpr int kFiles = 24;
constexpr u32 kSize = 0x30 + 0x40 * 32;
std::vector<u8> rom; // kFiles whole files, each one NCGR of 64 tiles
std::atomic<int> reads[kFiles];
std::atomic<int> failures;
void check(bool ok, const char *what)
{
    if (!ok) {
        ++failures;
        std::printf("FAILED: %s\n", what);
    }
}
void put32(std::size_t at, u32 v)
{
    for (int i = 0; i < 4; ++i)
        rom[at + static_cast<std::size_t>(i)] = static_cast<u8>(v >> (8 * i));
}
void ask(int file, bool ahead)
{
    char path[32], want[48], got[160];
    std::snprintf(path, sizeof(path), "UI/f%d", file);
    std::snprintf(want, sizeof(want), "UI/f%d/chr/0", file);
    if (ahead) {
        std::string seen;
        const int n = khdays_names_file_sheets(
            path, [](void *to, const char *name) { *static_cast<std::string *>(to) += name; }, &seen);
        check(n == 1 && seen == want, "the file's sheets");
        return;
    }
    KhdaysTileSheet s;
    check(khdays_names_tiles(path, 0x30 + 5 * 32, got, sizeof(got), &s) == 1 && std::strcmp(got, want) == 0 && s.tiles == 64 &&
              s.data[7] == static_cast<u8>(file * 3 + 7),
          "a tile's sheet");
    check(khdays_names_tiles(path, 4, got, sizeof(got), &s) == 0, "no tile there");
}
} // namespace

struct KhdaysRomReader {
    int uses = 0; // not atomic: the sanitizer sees two threads in one reader
};
extern "C" {
KhdaysRomReader *khdays_rom_reader_new(void) { return new KhdaysRomReader; }
void khdays_rom_reader_read(KhdaysRomReader *reader, u32 offset, u8 *out, u32 size)
{
    ++reader->uses;
    ++reads[offset / kSize];
    std::this_thread::sleep_for(std::chrono::milliseconds(2)); // the card
    std::memcpy(out, &rom[offset], size);
}
int khdays_rom_find(const char *path, u32 *offset, u32 *size)
{
    *offset = static_cast<u32>(std::atoi(path + 4)) * kSize;
    *size = kSize;
    return 1;
}
int khdays_rom_file_count(void) { return 0; }
int khdays_rom_file_info(int, char *, int, u32 *, u32 *) { return 0; }
int khdays_dump_allowed(const char *, char *, size_t) { return 0; }
void khdays_stall_part_add(int, unsigned long long) {}
unsigned long long khdays_stall_part_now(void) { return 0; }
int khdays_textures_write_png(const char *, const uint8_t *, int, int) { return 0; }
int khdays_textures_write_indexed_png(const char *, const uint8_t *, int, int, const uint8_t *, int, int) { return 0; }
}

int main()
{
    rom.resize(kFiles * kSize);
    for (int f = 0; f < kFiles; ++f) {
        const std::size_t at = static_cast<std::size_t>(f) * kSize;
        std::memcpy(&rom[at], "RGCN", 4);
        rom[at + 4] = 0xff, rom[at + 5] = 0xfe;
        put32(at + 8, kSize);
        std::memcpy(&rom[at + 0x10], "RAHC", 4);
        rom[at + 0x18] = 8, rom[at + 0x1a] = 8;
        put32(at + 0x1c, 3);
        put32(at + 0x28, 64 * 32);
        put32(at + 0x2c, 0x18);
        for (std::size_t i = 0; i < 64 * 32; ++i)
            rom[at + 0x30 + i] = static_cast<u8>(static_cast<std::size_t>(f) * 3 + i);
    }
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t)
        threads.emplace_back([t] {
            for (int round = 0; round < 40; ++round)
                for (int f = 0; f < kFiles; ++f)
                    ask(t & 1 ? kFiles - 1 - f : f, t >= 2);
        });
    for (auto &t : threads)
        t.join();
    for (int f = 0; f < kFiles; ++f)
        check(reads[f] == 1, "each file read once");
    std::printf(failures ? "names_threads_test: %d FAILED\n" : "names_threads_test: PASS\n", failures.load());
    return failures != 0;
}
