/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* DECODE_AHEAD (decode_ahead.h): the mod's HD replacement PNGs for one game file decoded when that
 * file's textures load into a bank, on a worker thread, instead of at each texture's first draw on
 * the game's thread (docs/ai-tasks/decode-bursts.md measured 17-52 ms bursts there). The paths go
 * through png_io.c's kept-picture list, whose khdays_png_read hands the first reader of that path
 * the very bytes decoded here -- the draw path and its data are unchanged (byte for byte). The
 * worker is created as model_load.cpp creates its import worker (a detached thread, the Switch's
 * pthreads -- no runtime std::thread there -- pinned to an idle core at the low priority the
 * import worker uses), and every picture past decode_ahead_mb is left to its first draw. */
#include "decode_ahead.h"

#include "names.h"
#include "../core/rom.h" /* khdays_mods_find */
#include "../../host/render/png_io.h"

extern "C" int khdays_textures_hd(void); /* mods/textures.h (C's own decl, taken alone here) */

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <set>
#include <stdio.h>
#include <string.h>
#include <string>
#include <thread>
#include <vector>

#ifdef KHDAYS_SWITCH
#include <pthread.h>
#endif

extern "C" int khdays_switch_decode_ahead_on(void); /* host/switch/compose2d_deko3d.c: the ab turn */
extern "C" int khdays_switch_decode_ahead_mb(void); /* host/switch/profile_switch.c: the byte cap */
extern "C" int khdays_switch_decode_ahead_setting(void); /* profile_switch.c: 0 when the lever is off */

#ifdef KHDAYS_SWITCH
extern "C" int khdays_switch_sys_pin(int core, const char *who);        /* switch_sys.c */
extern "C" int khdays_switch_sys_pin_spare(int fallback, const char *who); /* switch_sys.c: core 3 when granted */
extern "C" void khdays_switch_sys_raise(int steps, const char *who);      /* switch_sys.c */
extern "C" void log_present(const char *format, ...); /* host/switch's present thread's line to the SD (C linkage: a C++ declaration would not link) */
#endif

namespace {

/* The window's counts (compose2d_deko3d.c's 300-frame line): each is zeroed as it is printed. */
std::atomic<unsigned long long> done{0}, done_bytes{0}, capped{0};
/* The funnel (the same line, whole run, never zeroed): where the warm drops when it queues
 * nothing -- the hook's calls (files seen), the names listed, the forms found by mods_find, the
 * skips (already queued, past the cap) and the pictures queued and decoded. Counted whenever the
 * lever exists at all (ab's off windows count too: their files are seen but not queued). */
std::atomic<unsigned long long> fn_calls{0}, fn_nofile{0}, fn_offwindow{0}, fn_files{0}, fn_names{0},
    fn_found{0}, fn_taken{0}, fn_capped{0}, fn_queued{0}, fn_decoded{0};
/* Workers still running (khdays_decode_ahead_flush waits on it) and the files/paths already taken */
std::atomic<int> working{0};
std::mutex taken_gate;
std::set<std::string> taken_files, taken_paths;
unsigned long long reserved; /* the bytes queued ahead whole run (never released: the pictures stay
                              * as the entries'), under taken_gate, never past decode_ahead_mb */

struct Job {
    std::vector<std::string> paths;
    std::vector<std::string> palettes; /* the file's palette names (the "@..." suffixes the draw asks) */
};

/* The PNG's texels' bytes from its header alone (IHDR is the first chunk: bytes 16-23 the width and
 * height), so the cap is kept before the decode rather than after; 0 when the peek cannot read it,
 * which leaves that picture to its first draw as before. */
unsigned long long png_bytes(const char *path)
{
    static const unsigned char signature[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    unsigned char head[24];
    unsigned long long w, h;
    FILE *f = fopen(path, "rb");
    if (f == NULL) {
        return 0;
    }
    const size_t got = fread(head, 1, sizeof(head), f);
    fclose(f);
    if (got != sizeof(head) || memcmp(head, signature, sizeof(signature)) != 0 ||
        memcmp(head + 12, "IHDR", 4) != 0) {
        return 0;
    }
    w = (unsigned long long)head[16] << 24 | (unsigned long long)head[17] << 16 |
        (unsigned long long)head[18] << 8 | head[19];
    h = (unsigned long long)head[20] << 24 | (unsigned long long)head[21] << 16 |
        (unsigned long long)head[22] << 8 | head[23];
    if (w == 0 || h == 0 || w > 8192 || h > 8192) {
        return 0;
    }
    return w * h * 4u;
}

/* One name form of a texture (the mod's PNG for it as `relative` names it): resolved and queued
 * when the cap has room. replacement_for (textures.c) asks "graphics/<name>@<palette>.png" first
 * -- the form the dump writes and mods ship -- and falls back to "graphics/<name>.png"; the warm
 * queues every form a mod has, so the first draw takes the kept picture whatever the mod ships. */
void queue_form(Job *job, const char *relative)
{
    char path[512];
    unsigned long long bytes;
    if (!khdays_mods_find(relative, path, sizeof(path))) {
        return; /* no mod replaces this name: nothing to decode */
    }
    fn_found.fetch_add(1, std::memory_order_relaxed);
    bytes = png_bytes(path);
    if (bytes == 0) {
        return;
    }
    {
        std::lock_guard<std::mutex> held(taken_gate);
        if (!taken_paths.insert(path).second) {
            fn_taken.fetch_add(1, std::memory_order_relaxed);
            return; /* queued for another file already */
        }
        /* the budget: never exceeded whole-run (a picture larger than all of it is left to its
         * first draw) */
        if (reserved + bytes > (unsigned long long)khdays_switch_decode_ahead_mb() << 20) {
            capped.fetch_add(1, std::memory_order_relaxed);
            fn_capped.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        reserved += bytes;
    }
#ifdef DECODE_AHEAD_SABOTAGE
    /* the sabotage the test must catch: queued under its relative name, so khdays_png_read of
     * the resolved path takes no kept picture and decodes at first draw as if never warmed */
    job->paths.push_back(relative);
#else
    job->paths.push_back(path);
#endif
}

/* One texture name of the file (khdays_names_file_textures's each), in the palette-free form:
 * with each of the file's palette names as well (khdays_names_file_palettes), since that is what
 * textures.c's replacement_for asks first. */
void each_name(void *ctx, const char *name)
{
    Job *job = (Job *)ctx;
    char relative[256];
#ifndef DECODE_AHEAD_NAMES_SABOTAGE
    /* the name-form sabotage the test must catch: the palette-free form only, so a mod's
     * "<texture>@<palette>.png" (the form the dump writes) is never warmed */
    for (const std::string &palette : job->palettes) {
        snprintf(relative, sizeof(relative), "graphics/%s@%s.png", name, palette.c_str());
        queue_form(job, relative);
    }
#endif
    snprintf(relative, sizeof(relative), "graphics/%s.png", name);
    queue_form(job, relative);
}

/* One palette name of the file (khdays_names_file_palettes's each): kept to suffix the texture
 * names with (each_name). */
void each_palette(void *ctx, const char *name)
{
    Job *job = (Job *)ctx;
    job->palettes.push_back(name);
}

void run(Job &job)
{
    for (const std::string &path : job.paths) {
        khdays_png_preload(path.c_str());
        done.fetch_add(1, std::memory_order_relaxed);
        fn_decoded.fetch_add(1, std::memory_order_relaxed);
        done_bytes.fetch_add(png_bytes(path.c_str()), std::memory_order_relaxed);
    }
    working.fetch_sub(1, std::memory_order_release);
}

#ifdef KHDAYS_SWITCH
void *decode_main(void *arg)
{
    std::unique_ptr<Job> job(static_cast<Job *>(arg));
    /* the third core's spare time is the import worker's; this takes the idle one beside it and
     * stays below the game (model_load.cpp's import_main's pin and priority) */
    khdays_switch_sys_pin_spare(1, "decode ahead");
    khdays_switch_sys_raise(-8, "decode ahead");
    run(*job);
    return nullptr;
}
#endif

} // namespace

extern "C" void khdays_decode_ahead_file(const char *file)
{
    if (khdays_switch_decode_ahead_setting() == 0) {
        return; /* off: byte for byte today, not even the funnel is counted */
    }
    fn_calls.fetch_add(1, std::memory_order_relaxed);
    if (file == NULL) {
        fn_nofile.fetch_add(1, std::memory_order_relaxed);
        return; /* the hook saw a file it could not name (origin.c has no span for it) */
    }
    if (!khdays_switch_decode_ahead_on() || !khdays_textures_hd()) {
        fn_offwindow.fetch_add(1, std::memory_order_relaxed);
        return; /* ab's off window, or HD graphics off: seen but not queued */
    }
    {
        std::lock_guard<std::mutex> held(taken_gate);
        if (!taken_files.insert(file).second) {
            return; /* this file's textures queued before */
        }
    }
    fn_files.fetch_add(1, std::memory_order_relaxed);
    std::unique_ptr<Job> job(new Job);
    khdays_names_file_palettes(file, each_palette, job.get());
    fn_names.fetch_add((unsigned long long)khdays_names_file_textures(file, each_name, job.get()),
                       std::memory_order_relaxed);
    if (job->paths.empty()) {
        return;
    }
    fn_queued.fetch_add(job->paths.size(), std::memory_order_relaxed);
    working.fetch_add(1, std::memory_order_release);
#ifdef KHDAYS_SWITCH
    {
        pthread_attr_t attr;
        pthread_t thread;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 512 * 1024); /* stb's decode is iterative: a small stack */
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
        const bool started = pthread_create(&thread, &attr, decode_main, job.get()) == 0;
        pthread_attr_destroy(&attr);
        if (!started) {
            run(*job); /* no worker: decoded at once, as before (no path lost) */
        } else {
            job.release();
        }
    }
#else
    std::thread([raw = job.release()] {
        std::unique_ptr<Job> held(raw);
        run(*held);
    }).detach();
#endif
}

extern "C" void khdays_decode_ahead_stats_log(const char *label)
{
    const unsigned long long n = done.exchange(0, std::memory_order_relaxed);
    const unsigned long long bytes = done_bytes.exchange(0, std::memory_order_relaxed);
    const unsigned long long over = capped.exchange(0, std::memory_order_relaxed);
    /* the funnel, whole run (never zeroed): where the warm drops if it queues nothing */
    const unsigned long long calls = fn_calls.load(std::memory_order_relaxed);
    const unsigned long long nofile = fn_nofile.load(std::memory_order_relaxed);
    const unsigned long long offwindow = fn_offwindow.load(std::memory_order_relaxed);
    const unsigned long long files = fn_files.load(std::memory_order_relaxed);
    const unsigned long long names = fn_names.load(std::memory_order_relaxed);
    const unsigned long long found = fn_found.load(std::memory_order_relaxed);
    const unsigned long long taken = fn_taken.load(std::memory_order_relaxed);
    const unsigned long long past = fn_capped.load(std::memory_order_relaxed);
    const unsigned long long queued = fn_queued.load(std::memory_order_relaxed);
    const unsigned long long decoded = fn_decoded.load(std::memory_order_relaxed);
#ifdef KHDAYS_SWITCH
    log_present("decode_ahead: %s: %llu pictures (%.1f MB) decoded ahead, %llu past decode_ahead_mb left "
                "to their first draw -- funnel (whole run): %llu hook calls (%llu without a file, %llu in "
                "off windows), %llu files, %llu names, %llu found by mods_find, %llu queued (%llu already "
                "queued, %llu past the cap), %llu decoded",
                label != NULL ? label : "on", n, (double)bytes / 1048576.0, over, calls, nofile, offwindow,
                files, names, found, queued, taken, past, decoded);
#else
    fprintf(stderr,
            "decode_ahead: %s: %llu pictures (%.1f MB) decoded ahead, %llu past decode_ahead_mb -- funnel "
            "(whole run): %llu hook calls (%llu without a file, %llu in off windows), %llu files, %llu names, "
            "%llu found by mods_find, %llu queued (%llu already queued, %llu past the cap), %llu decoded\n",
            label != NULL ? label : "on", n, (double)bytes / 1048576.0, over, calls, nofile, offwindow, files,
            names, found, queued, taken, past, decoded);
#endif
}

extern "C" void khdays_decode_ahead_flush(void)
{
    while (working.load(std::memory_order_acquire) != 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}
