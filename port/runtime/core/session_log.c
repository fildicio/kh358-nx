/* The session log (session_log.h). */
#include "session_log.h"
#include "../../host/app/instance.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__SWITCH__)
#include <unistd.h> /* fsync */
#endif
#include <windows.h>

static FILE *file;
static SRWLOCK lock = SRWLOCK_INIT;
static LARGE_INTEGER started, frequency;
static volatile LONG frame;
static u32 flushed_frame;
static u32 marks;
static volatile LONG wanted;   /* the settings ask for it */
static int opened_for_setting; /* this log was opened because they did */

#if defined(__SWITCH__)
/* On the Switch a write to the SD card takes 35-60 ms, and whoever logs when stdio's buffer fills (the
 * game thread, mostly) waited it out: a stutter whenever a scene loads. So lines gather in memory
 * (`queued`, under `lock`) and a writer thread takes them to the file every 200 ms. `write_lock` is held
 * around each write and around closing the file, always taken before `lock`. */
static SRWLOCK write_lock = SRWLOCK_INIT;
static char *queued, *spare;
static size_t queued_len, queued_cap, spare_cap;
static int writer_started;

static void queue_v(const char *format, va_list args)
{
    va_list again;
    va_copy(again, args);
    const int n = vsnprintf(NULL, 0, format, again);
    va_end(again);
    if (n < 0) {
        return;
    }
    if (queued_len + (size_t)n + 1 > queued_cap) {
        size_t cap = queued_cap != 0 ? queued_cap : 65536;
        while (queued_len + (size_t)n + 1 > cap) {
            cap *= 2;
        }
        char *grown = realloc(queued, cap);
        if (grown == NULL) {
            return; /* the line is lost, not the game */
        }
        queued = grown;
        queued_cap = cap;
    }
    vsnprintf(queued + queued_len, (size_t)n + 1, format, args);
    queued_len += (size_t)n;
}

static void queue(const char *format, ...)
{
    va_list args;
    va_start(args, format);
    queue_v(format, args);
    va_end(args);
}

/* Writes what has gathered; `lock` is held only to swap the buffers. Call with write_lock held. */
static void write_queued(void)
{
    AcquireSRWLockExclusive(&lock);
    char *text = queued;
    const size_t len = queued_len, cap = queued_cap;
    queued = spare;
    queued_cap = spare_cap;
    queued_len = 0;
    spare = text;
    spare_cap = cap;
    FILE *to = file;
    ReleaseSRWLockExclusive(&lock);
    if (to != NULL && len != 0) {
        fwrite(text, 1, len, to);
        fflush(to);
    }
}

static DWORD WINAPI writer(LPVOID unused)
{
    (void)unused;
#if defined(__SWITCH__)
    unsigned ticks = 0, synced_tick = 0;
    LONG synced_frame = 0;
#endif
    for (;;) {
        Sleep(200);
        AcquireSRWLockExclusive(&write_lock);
        write_queued();
#if defined(__SWITCH__)
        /* every 2 s the files' data and sizes made the card's own (fsync: the SD's file flush): a Switch put to
         * sleep or switched off with the game open lost the logs' last minutes, which fflush alone leaves to
         * the file system */
        /* ...but only every 10 s and only while the game runs smoothly (its frame counter moved on at least 110 of
         * the 120 VBlanks of the last 2 s): an fsync during a load made the game's own reads from the card wait
         * (22 Dec: the first world load ~2 s slower, the HUD's face late) */
        if (++ticks % 10u == 0u) {
            const LONG now_frame = frame;
            const int smooth = (unsigned long)(now_frame - synced_frame) >= 110ul * 5ul;
            if (ticks - synced_tick >= 50u && smooth) {
                if (file != NULL) {
                    fsync(fileno(file));
                }
                fflush(stderr);
                fsync(fileno(stderr));
                synced_tick = ticks;
            }
            if (ticks - synced_tick >= 50u || synced_tick == ticks)
                synced_frame = now_frame;
        }
#endif
        ReleaseSRWLockExclusive(&write_lock);
    }
    return 0;
}
#endif

/* The port's own messages (stderr) when nothing takes them -- the game opened from its shortcut has no
 * console, and a stop of the port's (an update returning no function, a register it does not model, the
 * sound driver's) says why only there, the session log just ending -- go to stderr-<the log's time>.log
 * beside it (buffered: exit(), which those stops call, writes the buffer out). Run from a console or with
 * stderr redirected, they go where they went. 1 when they were sent to `path`. */
static int keep_stderr(const char *path)
{
    static int done;
    const HANDLE h = GetStdHandle(STD_ERROR_HANDLE);
    if (done) {
        return 0;
    }
    done = 1;
    if (h != NULL && h != INVALID_HANDLE_VALUE && GetFileType(h) != FILE_TYPE_UNKNOWN) {
        return 0;
    }
    if (freopen(path, "w", stderr) == NULL) {
        return 0;
    }
    setvbuf(stderr, NULL, _IOFBF, 16384);
    return 1;
}

static void open_now(void)
{
    char path[160], err_path[160];
    SYSTEMTIME now;
    /* saves/logs -- a further player's copy on the PC: saves/player<N>/logs */
    const char *folder = khdays_host_user_folder();
    CreateDirectoryA("saves", NULL);
    CreateDirectoryA(folder, NULL);
    snprintf(path, sizeof(path), "%s/logs", folder);
    CreateDirectoryA(path, NULL);
    GetLocalTime(&now);
    snprintf(path, sizeof(path), "%s/logs/session-%04u%02u%02u-%02u%02u%02u.log", folder, now.wYear, now.wMonth,
             now.wDay, now.wHour, now.wMinute, now.wSecond);
    file = fopen(path, "w");
    if (file == NULL) {
        fprintf(stderr, "log: cannot write %s\n", path);
        return;
    }
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&started);
    snprintf(err_path, sizeof(err_path), "%s/logs/stderr-%04u%02u%02u-%02u%02u%02u.log", folder, now.wYear, now.wMonth,
             now.wDay, now.wHour, now.wMinute, now.wSecond);
    const int kept = keep_stderr(err_path);
    fprintf(stderr, "log: this session's log is %s (F12 marks it)\n", path);
    fprintf(file, "khdays-native session log, %04u-%02u-%02u %02u:%02u:%02u\n", now.wYear, now.wMonth, now.wDay,
            now.wHour, now.wMinute, now.wSecond);
    {
        MEMORYSTATUSEX memory;
        memory.dwLength = sizeof(memory);
        if (GlobalMemoryStatusEx(&memory)) {
            fprintf(file, "memory: the PC has %llu MB, %llu MB of them free\n",
                    (unsigned long long)(memory.ullTotalPhys >> 20), (unsigned long long)(memory.ullAvailPhys >> 20));
        }
    }
    if (kept) {
        fprintf(file, "log: the port's messages (stderr, its stops' reasons among them) go to %s\n", err_path);
    }
    fflush(file);
#if defined(__SWITCH__)
    if (!writer_started) {
        writer_started = CreateThread(NULL, 0, writer, NULL, 0, NULL) != NULL;
    }
#endif
}

void khdays_log_open(void)
{
    static int registered;
    const char *setting = getenv("KHDAYS_LOG");
    int on = InterlockedCompareExchange(&wanted, 0, 0) != 0;
#if defined(_DEBUG)
    on = on || setting == NULL || strcmp(setting, "0") != 0;
#else
    on = on || (setting != NULL && strcmp(setting, "1") == 0);
#endif
    if (!registered) {
        registered = 1;
        atexit(khdays_log_close);
    }
    AcquireSRWLockExclusive(&lock);
    if (file == NULL && on) {
        open_now();
        opened_for_setting = 0;
    }
    ReleaseSRWLockExclusive(&lock);
}

void khdays_log_want(int on)
{
    InterlockedExchange(&wanted, on != 0);
#if defined(__SWITCH__)
    AcquireSRWLockExclusive(&write_lock);
    write_queued();
#endif
    AcquireSRWLockExclusive(&lock);
    if (on && file == NULL) {
        open_now();
        opened_for_setting = 1;
    } else if (!on && file != NULL && opened_for_setting) {
        fprintf(file, "log: turned off in the settings\n");
        fclose(file);
        file = NULL;
        opened_for_setting = 0;
        fprintf(stderr, "log: turned off in the settings\n");
    }
    ReleaseSRWLockExclusive(&lock);
#if defined(__SWITCH__)
    ReleaseSRWLockExclusive(&write_lock);
#endif
}

int khdays_log_on(void)
{
    return file != NULL;
}

void khdays_log_frame(u32 value)
{
    InterlockedExchange(&frame, (LONG)value);
#if defined(__SWITCH__)
    return; /* the writer thread writes the lines out */
#endif
    if (file != NULL && value - flushed_frame >= 60) {
        flushed_frame = value;
        AcquireSRWLockExclusive(&lock);
        if (file != NULL) {
            fflush(file);
        }
        ReleaseSRWLockExclusive(&lock);
    }
}

void khdays_log(const char *format, ...)
{
    LARGE_INTEGER now;
    va_list args;
    if (file == NULL) {
        return;
    }
    QueryPerformanceCounter(&now);
    AcquireSRWLockExclusive(&lock);
    if (file != NULL) {
#if defined(__SWITCH__)
        queue("%9.3f f%-6ld ", (double)(now.QuadPart - started.QuadPart) / (double)frequency.QuadPart, (long)frame);
        va_start(args, format);
        queue_v(format, args);
        va_end(args);
        queue("\n");
#else
        fprintf(file, "%9.3f f%-6ld ", (double)(now.QuadPart - started.QuadPart) / (double)frequency.QuadPart,
                (long)frame);
        va_start(args, format);
        vfprintf(file, format, args);
        va_end(args);
        fputc('\n', file);
#endif
    }
    ReleaseSRWLockExclusive(&lock);
}

void khdays_log_mark(void)
{
    if (file == NULL) {
        return;
    }
    ++marks;
    khdays_log("mark %u (F12)", marks);
#if defined(__SWITCH__)
    AcquireSRWLockExclusive(&write_lock);
    write_queued();
    ReleaseSRWLockExclusive(&write_lock);
#endif
    AcquireSRWLockExclusive(&lock);
    fflush(file);
    ReleaseSRWLockExclusive(&lock);
    fprintf(stderr, "log: mark %u\n", marks);
}

u32 khdays_log_marks(void)
{
    return marks;
}

void khdays_log_close(void)
{
    /* a crash may come inside a line, the lock held: then only flushed */
#if defined(__SWITCH__)
    const BOOLEAN writing = TryAcquireSRWLockExclusive(&write_lock);
#endif
    const BOOLEAN locked = TryAcquireSRWLockExclusive(&lock);
    if (file != NULL) {
#if defined(__SWITCH__)
        if (writing && queued_len != 0) {
            fwrite(queued, 1, queued_len, file);
            queued_len = 0;
        }
#endif
        fflush(file);
#if defined(__SWITCH__)
        if (locked && writing) { /* else the writer thread is still writing to it */
#else
        if (locked) {
#endif
            fclose(file);
            file = NULL;
        }
    }
    if (locked) {
        ReleaseSRWLockExclusive(&lock);
    }
#if defined(__SWITCH__)
    if (writing) {
        ReleaseSRWLockExclusive(&write_lock);
    }
#endif
}
