/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The implementation behind port/host/switch/include/windows.h. */
#include <errno.h>
#include <limits.h>
#include <malloc.h>
#include <stdatomic.h>
#include <pthread.h>
#include <sys/stat.h>
#include <unistd.h>

#include <switch.h> /* the events, the clock's timer, the memory, the services this implements */

#include "include/dwmapi.h"
#include "include/windows.h"

/* --- Events: libnx UEvents --- */
HANDLE khdays_switch_event_create(int manual_reset)
{
    KhdaysSwitchEvent *e = (KhdaysSwitchEvent *)calloc(1, sizeof(*e));
    if (e == NULL) {
        return NULL;
    }
    e->event = calloc(1, sizeof(UEvent));
    if (e->event == NULL) {
        free(e);
        return NULL;
    }
    ueventCreate((UEvent *)e->event, !manual_reset);
    e->auto_reset = !manual_reset;
    e->refs = 1;
    return (HANDLE)e;
}

BOOL khdays_switch_event_set(HANDLE event)
{
    KhdaysSwitchEvent *e = (KhdaysSwitchEvent *)event;
    if (e == NULL) {
        return FALSE;
    }
    ueventSignal((UEvent *)e->event);
    return TRUE;
}

BOOL khdays_switch_event_reset(HANDLE event)
{
    KhdaysSwitchEvent *e = (KhdaysSwitchEvent *)event;
    if (e == NULL) {
        return FALSE;
    }
    ueventClear((UEvent *)e->event);
    return TRUE;
}

DWORD khdays_switch_wait_one(HANDLE event, DWORD ms)
{
    KhdaysSwitchEvent *e = (KhdaysSwitchEvent *)event;
    s64 timeout = ms == INFINITE ? -1 : (s64)ms * 1000000ll;
    if (e == NULL) {
        return WAIT_FAILED;
    }
    /* a time out is not a wake: every wait used to say WAIT_OBJECT_0 */
    return R_SUCCEEDED(waitSingle(waiterForUEvent((UEvent *)e->event), timeout)) ? WAIT_OBJECT_0 : WAIT_TIMEOUT;
}

/* An event's or a thread's handle. A thread's is shared with the thread itself: the last of the two frees it. */
void khdays_switch_event_close(HANDLE event)
{
    KhdaysSwitchEvent *e = (KhdaysSwitchEvent *)event;
    if (e == NULL || __atomic_sub_fetch(&e->refs, 1, __ATOMIC_ACQ_REL) != 0) {
        return;
    }
    free(e->event);
    free(e);
}

/* --- The clock --- */
BOOL khdays_switch_query_performance_counter(LARGE_INTEGER *out)
{
    out->QuadPart = (LONGLONG)armGetSystemTick();
    return TRUE;
}

BOOL khdays_switch_query_performance_frequency(LARGE_INTEGER *out)
{
    out->QuadPart = (LONGLONG)KHDAYS_SWITCH_QPF;
    return TRUE;
}

void khdays_switch_local_time(SYSTEMTIME *out)
{
    time_t now = time(NULL);
    struct tm local;
    memset(out, 0, sizeof(*out));
    if (localtime_r(&now, &local) == NULL) {
        return;
    }
    out->wYear = (WORD)(local.tm_year + 1900);
    out->wMonth = (WORD)(local.tm_mon + 1);
    out->wDayOfWeek = (WORD)local.tm_wday;
    out->wDay = (WORD)local.tm_mday;
    out->wHour = (WORD)local.tm_hour;
    out->wMinute = (WORD)local.tm_min;
    out->wSecond = (WORD)local.tm_sec;
}

/* --- Files and folders --- */
DWORD khdays_switch_get_file_attributes(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0) {
        return INVALID_FILE_ATTRIBUTES;
    }
    return (st.st_mode & S_IFDIR) != 0 ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
}

DWORD khdays_switch_create_directory(const char *path)
{
    return mkdir(path, 0777) == 0 || errno == EEXIST ? TRUE : FALSE;
}

BOOL khdays_switch_remove_file(const char *path)
{
    return unlink(path) == 0 ? TRUE : FALSE;
}

DWORD khdays_switch_get_full_path(const char *path, char *out, DWORD room)
{
    char resolved[PATH_MAX];
    if (realpath(path, resolved) == NULL) {
        /* the path may not exist yet (a file about to be written): make it absolute as it is */
        if (path[0] != '/') {
            char cwd[PATH_MAX];
            if (getcwd(cwd, sizeof(cwd)) == NULL || (size_t)snprintf(resolved, sizeof(resolved), "%s/%s", cwd, path) >= sizeof(resolved)) {
                return 0;
            }
        } else if (snprintf(resolved, sizeof(resolved), "%s", path) >= (int)sizeof(resolved)) {
            return 0;
        }
    }
    if (strlen(resolved) + 1 > room) {
        return 0;
    }
    memcpy(out, resolved, strlen(resolved) + 1);
    return (DWORD)strlen(resolved);
}

/* --- UTF-8 <-> UTF-16 (paths and modes only: correctness over edge cases) --- */
int khdays_switch_multibyte_to_wide(int code_page, int flags, const char *text, int text_bytes,
                                    wchar_t *out, int out_words)
{
    int words = 0;
    (void)code_page;
    if (out == NULL) {
        /* count: out_words stays 0; walk the text (NUL-terminated when text_bytes < 0) */
        int i = 0;
        while (text_bytes < 0 ? text[i] != 0 : i < text_bytes) {
            unsigned char c = (unsigned char)text[i];
            const int bytes = c < 0xc0 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
            ++i;
            /* a broken character ends where its bytes do: never past the text's end */
            for (int k = 1; k < bytes && (text_bytes < 0 || i < text_bytes) && ((unsigned char)text[i] & 0xc0) == 0x80;
                 ++k) {
                ++i;
            }
            words += bytes == 4 ? 2 : 1; /* a pair past U+FFFF, as the conversion below writes */
        }
        return words + 1; /* with the terminator */
    }
    {
        int i = 0;
        while (text_bytes < 0 ? text[i] != 0 : i < text_bytes) {
            unsigned int cp;
            unsigned char c = (unsigned char)text[i];
            int extra;
            if (c < 0x80) {
                cp = c;
                extra = 0;
            } else if ((c & 0xe0) == 0xc0) {
                cp = c & 0x1f;
                extra = 1;
            } else if ((c & 0xf0) == 0xe0) {
                cp = c & 0x0f;
                extra = 2;
            } else if ((c & 0xf8) == 0xf0) {
                cp = c & 0x07;
                extra = 3;
            } else {
                if (flags & MB_ERR_INVALID_CHARS) {
                    return 0;
                }
                cp = 0xfffd;
                extra = 0;
            }
            for (int k = 0; k < extra; ++k) {
                const unsigned char cc = text_bytes >= 0 && i + 1 + k >= text_bytes ? 0 : (unsigned char)text[i + 1 + k];
                if ((cc & 0xc0) != 0x80) {
                    if (flags & MB_ERR_INVALID_CHARS) {
                        return 0;
                    }
                    cp = 0xfffd;
                    extra = k; /* the next character starts here, not past the text's end */
                    break;
                }
                cp = (cp << 6) | (cc & 0x3f);
            }
            i += 1 + extra;
            if (cp >= 0x10000) {
                if (words + 2 > out_words - 1) {
                    break;
                }
                cp -= 0x10000;
                out[words++] = (wchar_t)(0xd800 | (cp >> 10));
                out[words++] = (wchar_t)(0xdc00 | (cp & 0x3ff));
            } else {
                if (words + 1 > out_words - 1) {
                    break;
                }
                out[words++] = (wchar_t)cp;
            }
        }
        out[words] = 0;
    }
    return words + 1;
}

int khdays_switch_wide_to_multibyte(int code_page, int flags, const wchar_t *text, int words, char *out,
                                    int out_bytes)
{
    int bytes = 0;
    int i = 0;
    (void)code_page;
    (void)flags;
    if (out == NULL) {
        return 0; /* not asked for the size by the code this serves */
    }
    while (words < 0 ? text[i] != 0 : i < words) {
        unsigned int cp = (unsigned int)text[i];
        if (cp >= 0xd800 && cp < 0xdc00 && text[i + 1] >= 0xdc00 && text[i + 1] < 0xe000) {
            cp = 0x10000 + ((cp - 0xd800) << 10) + ((unsigned int)text[i + 1] - 0xdc00);
            ++i;
        }
        if (cp < 0x80) {
            if (bytes + 1 >= out_bytes) {
                break;
            }
            out[bytes++] = (char)cp;
        } else if (cp < 0x800) {
            if (bytes + 2 >= out_bytes) {
                break;
            }
            out[bytes++] = (char)(0xc0 | (cp >> 6));
            out[bytes++] = (char)(0x80 | (cp & 0x3f));
        } else if (cp < 0x10000) {
            if (bytes + 3 >= out_bytes) {
                break;
            }
            out[bytes++] = (char)(0xe0 | (cp >> 12));
            out[bytes++] = (char)(0x80 | ((cp >> 6) & 0x3f));
            out[bytes++] = (char)(0x80 | (cp & 0x3f));
        } else {
            if (bytes + 4 >= out_bytes) {
                break;
            }
            out[bytes++] = (char)(0xf0 | (cp >> 18));
            out[bytes++] = (char)(0x80 | ((cp >> 12) & 0x3f));
            out[bytes++] = (char)(0x80 | ((cp >> 6) & 0x3f));
            out[bytes++] = (char)(0x80 | (cp & 0x3f));
        }
        ++i;
        if (words < 0 && text[i] == 0) {
            break;
        }
    }
    out[bytes] = 0;
    return bytes;
}

/* _wfopen: the wide name is the port's UTF-8 name come back; open it plainly. */
static FILE *wide_fopen(const wchar_t *path, const wchar_t *mode)
{
    char narrow[1024], narrow_mode[8];
    if (path == NULL || mode == NULL) {
        return NULL;
    }
    if (khdays_switch_wide_to_multibyte(CP_UTF8, 0, path, -1, narrow, sizeof(narrow)) <= 0 ||
        khdays_switch_wide_to_multibyte(CP_UTF8, 0, mode, -1, narrow_mode, sizeof(narrow_mode)) <= 0) {
        return NULL;
    }
    return fopen(narrow, narrow_mode);
}

errno_t khdays_switch_wfopen_s(FILE **out, const wchar_t *path, const wchar_t *mode)
{
    *out = wide_fopen(path, mode);
    return *out == NULL ? errno : 0;
}

FILE *khdays_switch_wfopen2(const wchar_t *path, const wchar_t *mode)
{
    return wide_fopen(path, mode);
}

errno_t khdays_switch_fopen_s(FILE **out, const char *path, const char *mode)
{
    *out = fopen(path, mode);
    return *out == NULL ? errno : 0;
}

int khdays_switch_freopen_s(void **out, const char *path, const char *mode, void *stream)
{
    *out = freopen(path, mode, (FILE *)stream);
    return *out == NULL ? errno : 0;
}

/* --- Misc --- */
static pthread_key_t thread_id_key;
static pthread_once_t thread_id_once = PTHREAD_ONCE_INIT;
static _Atomic int next_thread_id;

static void thread_id_alloc(void)
{
    pthread_key_create(&thread_id_key, NULL);
}

DWORD khdays_switch_current_thread_id(void)
{
    void *value;
    pthread_once(&thread_id_once, thread_id_alloc);
    value = pthread_getspecific(thread_id_key);
    if (value == NULL) {
        value = (void *)(intptr_t)(atomic_fetch_add(&next_thread_id, 1) + 1);
        pthread_setspecific(thread_id_key, value);
    }
    return (DWORD)(intptr_t)value;
}

DWORD khdays_switch_getenv(const char *name, char *out, DWORD room)
{
    const char *value = getenv(name);
    DWORD length;
    if (value == NULL) {
        return 0;
    }
    length = (DWORD)strlen(value);
    if (length + 1 > room) {
        return length + 1;
    }
    memcpy(out, value, length + 1);
    return length;
}

void khdays_switch_sleep(DWORD ms)
{
    svcSleepThread((uint64_t)ms * 1000000ull);
}

ULONGLONG khdays_switch_tick_count_ms(void)
{
    return armTicksToNs(armGetSystemTick()) / 1000000ull;
}

wchar_t *khdays_switch_wcsdup(const wchar_t *text)
{
    const size_t words = wcslen(text) + 1;
    wchar_t *copy = (wchar_t *)malloc(words * sizeof(wchar_t));
    if (copy != NULL) {
        wmemcpy(copy, text, words);
    }
    return copy;
}

/* MSVC's checked string functions (see the header): truncation is _TRUNCATE's own. */
#define _TRUNCATE_VALUE ((size_t)-1)

int khdays_switch_strncpy_s(char *dst, size_t room, const char *src, size_t count)
{
    size_t length = strlen(src);
    if (count == _TRUNCATE_VALUE) {
        count = length;
    }
    if (count > length) {
        count = length;
    }
    if (count + 1 > room) {
        if (room > 0) {
            memcpy(dst, src, room - 1);
            dst[room - 1] = 0;
        }
        return (int)count; /* what did not fit, as strncpy_s's ERANGE tells it */
    }
    memcpy(dst, src, count);
    dst[count] = 0;
    return 0;
}

int khdays_switch_strncat_s(char *dst, size_t room, const char *src, size_t count)
{
    const size_t have = strnlen(dst, room);
    size_t length = strlen(src);
    if (have == room) {
        return (int)count;
    }
    if (count > length) {
        count = length;
    }
    if (have + count + 1 > room) {
        dst[room - 1] = 0;
        return (int)count;
    }
    memcpy(dst + have, src, count);
    dst[have + count] = 0;
    return 0;
}

char *khdays_switch_strtok_s(char *text, const char *delimiters, char **context)
{
    return strtok_r(text, delimiters, context);
}

/* --- One-time initialization (clock.c's wake event): pthread_once stands in --- */
static PINIT_ONCE_FN init_once_fn;
static PVOID init_once_parameter;
static PVOID *init_once_context;

static void init_once_run(void)
{
    init_once_fn((PINIT_ONCE)&init_once_fn, init_once_parameter, init_once_context);
}

BOOL khdays_switch_init_once(PINIT_ONCE once, PINIT_ONCE_FN once_fn, PVOID parameter, PVOID *context)
{
    init_once_fn = once_fn;
    init_once_parameter = parameter;
    init_once_context = context;
    pthread_once(once, init_once_run);
    return TRUE;
}

/* --- The machine's memory (the stall report): the console's, as the service tells it --- */
extern char *fake_heap_start, *fake_heap_end; /* libnx's heap, claimed whole at boot */

/* The process's memory: libnx claims the whole heap at boot, so the kernel's "used" counts it all;
 * the free memory is the heap's bytes malloc has not handed out, plus what is still unclaimed. */
BOOL khdays_switch_global_memory_status(MEMORYSTATUSEX *out)
{
    u64 total = 0, used = 0;
    memset(out, 0, sizeof(*out));
    out->dwLength = sizeof(*out);
    if (R_FAILED(svcGetInfo(&total, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0)) ||
        R_FAILED(svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0)) || used > total) {
        return FALSE;
    }
    const u64 heap = (u64)(fake_heap_end - fake_heap_start), taken = (u64)mallinfo().uordblks;
    const u64 available = (total - used) + (heap > taken ? heap - taken : 0);
    out->ullTotalPhys = total;
    out->ullAvailPhys = available < total ? available : total;
    out->dwMemoryLoad = (DWORD)((total - out->ullAvailPhys) * 100 / total);
    return TRUE;
}

/* --- The composition timing (dwmapi.h): the console's display, a fixed 60 Hz --- */
HRESULT DwmGetCompositionTimingInfo(void *unused, DWM_TIMING_INFO *info)
{
    LARGE_INTEGER now;
    const LONGLONG period = (LONGLONG)KHDAYS_SWITCH_QPF / 60;
    (void)unused;
    if (info == NULL || info->cbSize < sizeof(*info)) {
        return (HRESULT)0x80070057l; /* E_INVALIDARG */
    }
    khdays_switch_query_performance_counter(&now);
    info->rateRefreshUiNumerator = 60000;
    info->rateRefreshUiDenominator = 1000;
    info->qpcRefreshPeriod = period;
    info->compositionRate = 60;
    info->qpcVBlank = now.QuadPart - now.QuadPart % period;
    return S_OK;
}

/* --- Condition variables: waited with an SRW lock (a mutex here) --- */
void khdays_switch_sleep_cond(CONDITION_VARIABLE *cond, SRWLOCK *lock, DWORD ms)
{
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    if (ms != INFINITE) {
        until.tv_sec += ms / 1000;
        until.tv_nsec += (long)(ms % 1000) * 1000000L;
        if (until.tv_nsec >= 1000000000L) {
            until.tv_sec += 1;
            until.tv_nsec -= 1000000000L;
        }
        pthread_cond_timedwait(cond, lock, &until);
    } else {
        pthread_cond_wait(cond, lock);
    }
}

/* --- Folder enumeration: FindFirstFileA's `dir/*` over opendir --- */
#include <dirent.h>

struct KhdaysSwitchFind {
    DIR *dir;
    char folder[PATH_MAX]; /* where the entries come from, for their attributes */
    char *prefix;  /* the part before a `*`, or NULL for any */
    char *suffix;  /* the part after it */
};

static void find_fill(WIN32_FIND_DATAA *out, const struct dirent *entry, const char *folder)
{
    char path[PATH_MAX];
    struct stat st;
    memset(out, 0, sizeof(*out));
    snprintf(out->cFileName, sizeof(out->cFileName), "%s", entry->d_name);
    if (snprintf(path, sizeof(path), "%s/%s", folder, entry->d_name) < (int)sizeof(path) &&
        stat(path, &st) == 0) {
        out->dwFileAttributes = (st.st_mode & S_IFDIR) != 0 ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
    }
}

static BOOL find_matches(struct KhdaysSwitchFind *find, WIN32_FIND_DATAA *out)
{
    const struct dirent *entry;
    while ((entry = readdir(find->dir)) != NULL) {
        if (entry->d_name[0] == '.' && (entry->d_name[1] == '\0' ||
                                       (entry->d_name[1] == '.' && entry->d_name[2] == '\0'))) {
            continue; /* Windows' find does not report them either */
        }
        if (find->prefix != NULL && strncmp(entry->d_name, find->prefix, strlen(find->prefix)) != 0) {
            continue;
        }
        if (find->suffix != NULL &&
            (strlen(entry->d_name) < strlen(find->suffix) ||
             strcmp(entry->d_name + strlen(entry->d_name) - strlen(find->suffix), find->suffix) != 0)) {
            continue;
        }
        find_fill(out, entry, find->folder);
        return TRUE;
    }
    return FALSE;
}

HANDLE khdays_switch_find_first(const char *pattern, WIN32_FIND_DATAA *out)
{
    char folder[PATH_MAX];
    struct KhdaysSwitchFind *find;
    const char *last_slash = strrchr(pattern, '/');
    const char *last_back = strrchr(pattern, '\\');
    const char *split = last_slash != NULL && (last_back == NULL || last_slash > last_back)
                           ? last_slash
                           : last_back;
    const char *part;
    if (split == NULL || split == pattern || (size_t)(split - pattern) >= sizeof(folder)) {
        return INVALID_HANDLE_VALUE;
    }
    memcpy(folder, pattern, (size_t)(split - pattern));
    folder[split - pattern] = '\0';
    for (char *c = folder; *c != '\0'; ++c) { /* the sound mods ask with Windows' separators: the card knows only '/' */
        if (*c == '\\') {
            *c = '/';
        }
    }
    part = split + 1;
    find = calloc(1, sizeof(*find));
    if (find == NULL) {
        return INVALID_HANDLE_VALUE;
    }
    find->dir = opendir(folder);
    if (find->dir == NULL) {
        free(find);
        return INVALID_HANDLE_VALUE;
    }
    snprintf(find->folder, sizeof(find->folder), "%s", folder);
    {
        const char *star = strchr(part, '*');
        if (star != NULL) {
            find->prefix = calloc(1, (size_t)(star - part) + 1);
            if (find->prefix != NULL && star > part) {
                memcpy(find->prefix, part, (size_t)(star - part));
            }
            if (star[1] != '\0') {
                find->suffix = strdup(star + 1);
            }
        }
    }
    if (!find_matches(find, out)) {
        khdays_switch_find_close(find);
        return INVALID_HANDLE_VALUE;
    }
    return find;
}

BOOL khdays_switch_find_next(HANDLE find, WIN32_FIND_DATAA *out)
{
    return find_matches((struct KhdaysSwitchFind *)find, out);
}

BOOL khdays_switch_find_close(HANDLE find)
{
    struct KhdaysSwitchFind *real = (struct KhdaysSwitchFind *)find;
    if (real == NULL || real == (struct KhdaysSwitchFind *)INVALID_HANDLE_VALUE) {
        return FALSE;
    }
    closedir(real->dir);
    free(real->prefix);
    free(real->suffix);
    free(real);
    return TRUE;
}

/* --- Threads the Windows way --- */
struct KhdaysSwitchThread {
    KhdaysSwitchEvent done; /* first: a thread's handle is waited and closed as an event's, set when it ends */
    pthread_t thread;
    LPTHREAD_START_ROUTINE entry;
    PVOID parameter;
};

static void *thread_run(void *data)
{
    struct KhdaysSwitchThread *thread = (struct KhdaysSwitchThread *)data;
    void khdays_switch_sys_thread_watch(const char *who); /* switch_sys.c: CPU2's census row */
    khdays_switch_sys_thread_watch("a game thread (win32)");
    thread->entry(thread->parameter);
    ueventSignal((UEvent *)thread->done.event);
    khdays_switch_event_close(thread);
    return NULL;
}

HANDLE khdays_switch_create_thread(LPTHREAD_START_ROUTINE entry, PVOID parameter)
{
    struct KhdaysSwitchThread *thread = calloc(1, sizeof(*thread));
    if (thread == NULL) {
        return NULL;
    }
    thread->done.event = calloc(1, sizeof(UEvent));
    if (thread->done.event == NULL) {
        free(thread);
        return NULL;
    }
    ueventCreate((UEvent *)thread->done.event, false); /* stays set: any wait after the end returns at once */
    thread->done.refs = 2;                             /* the caller's handle and the thread's own */
    thread->entry = entry;
    thread->parameter = parameter;
    if (pthread_create(&thread->thread, NULL, thread_run, thread) != 0) {
        free(thread->done.event);
        free(thread);
        return NULL;
    }
    /* thread->thread is written by pthread_create, maybe after a short thread has ended: this handle keeps it */
    pthread_detach(thread->thread);
    return thread;
}
