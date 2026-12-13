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

#ifdef KHDAYS_SWITCH
extern "C" int khdays_switch_sys_pin(int core, const char *who);        /* switch_sys.c */
extern "C" void khdays_switch_sys_raise(int steps, const char *who);      /* switch_sys.c */
extern "C" void log_present(const char *format, ...); /* host/switch's present thread's line to the SD (C linkage: a C++ declaration would not link) */
#endif

namespace {

/* The window's counts (compose2d_deko3d.c's 300-frame line): each is zeroed as it is printed. */
std::atomic<unsigned long long> done{0}, done_bytes{0}, capped{0};
/* Workers still running (khdays_decode_ahead_flush waits on it) and the files/paths already taken */
std::atomic<int> working{0};
std::mutex taken_gate;
std::set<std::string> taken_files, taken_paths;
unsigned long long reserved; /* the bytes queued ahead whole run (never released: the pictures stay
                              * as the entries'), under taken_gate, never past decode_ahead_mb */

struct Job {
    std::vector<std::string> paths;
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

/* One texture name of the file (khdays_names_file_textures's each): the mod's PNG for it, as
 * replacement_for's own fallback names it ("graphics/<name>.png" without the palette's "@..."), is
 * queued when the cap has room. */
void each_name(void *ctx, const char *name)
{
    Job *job = (Job *)ctx;
    char relative[256], path[512];
    unsigned long long bytes;
    snprintf(relative, sizeof(relative), "graphics/%s.png", name);
    if (!khdays_mods_find(relative, path, sizeof(path))) {
        return; /* no mod replaces this texture: nothing to decode */
    }
    bytes = png_bytes(path);
    if (bytes == 0) {
        return;
    }
    {
        std::lock_guard<std::mutex> held(taken_gate);
        if (!taken_paths.insert(path).second) {
            return; /* queued for another file already */
        }
        /* the budget: never exceeded whole-run (a picture larger than all of it is left to its
         * first draw) */
        if (reserved + bytes > (unsigned long long)khdays_switch_decode_ahead_mb() << 20) {
            capped.fetch_add(1, std::memory_order_relaxed);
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

void run(Job &job)
{
    for (const std::string &path : job.paths) {
        khdays_png_preload(path.c_str());
        done.fetch_add(1, std::memory_order_relaxed);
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
    khdays_switch_sys_pin(1, "decode ahead");
    khdays_switch_sys_raise(-8, "decode ahead");
    run(*job);
    return nullptr;
}
#endif

} // namespace

extern "C" void khdays_decode_ahead_file(const char *file)
{
    if (file == NULL || !khdays_switch_decode_ahead_on() || !khdays_textures_hd()) {
        return;
    }
    {
        std::lock_guard<std::mutex> held(taken_gate);
        if (!taken_files.insert(file).second) {
            return; /* this file's textures queued before */
        }
    }
    std::unique_ptr<Job> job(new Job);
    khdays_names_file_textures(file, each_name, job.get());
    if (job->paths.empty()) {
        return;
    }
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
#ifdef KHDAYS_SWITCH
    log_present("decode_ahead: %s: %llu pictures (%.1f MB) decoded ahead, %llu past decode_ahead_mb left "
                "to their first draw",
                label != NULL ? label : "on", n, (double)bytes / 1048576.0, over);
#else
    fprintf(stderr, "decode_ahead: %s: %llu pictures (%.1f MB) decoded ahead, %llu past decode_ahead_mb\n",
            label != NULL ? label : "on", n, (double)bytes / 1048576.0, over);
#endif
}

extern "C" void khdays_decode_ahead_flush(void)
{
    while (working.load(std::memory_order_acquire) != 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}
