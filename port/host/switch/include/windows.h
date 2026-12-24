/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* windows.h for the Switch build (port/host/switch): a POSIX/libnx implementation of the small
 * Windows surface the port's portable sources use. It is only on the include path of the
 * KHDAYS_SWITCH build (-I port/host/switch/include), so the PC build keeps the real header.
 *
 * Rules: everything here must be safe to call from any thread; nothing pretends to be Windows
 * beyond what the code below it can tell. What a portable file asks for that is missing here is
 * a compile error on the Switch -- extend this file, never paper over it at the call site. */
#ifndef KHDAYS_SWITCH_WINDOWS_H
#define KHDAYS_SWITCH_WINDOWS_H

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <wchar.h>

/* --- The types --- */
typedef unsigned long DWORD;
typedef unsigned int UINT;
typedef unsigned long ULONG;
typedef int BOOL;
typedef unsigned char BOOLEAN;
typedef BOOLEAN *PBOOLEAN;
typedef unsigned char BYTE;
typedef unsigned short WORD;
typedef long LONG;
typedef long long LONGLONG;
typedef long long LONG64;
typedef unsigned long long ULONGLONG;
typedef void *HANDLE;
typedef void *PVOID;
typedef char CHAR;
typedef wchar_t WCHAR;
typedef void *LPVOID;
typedef void *LPSECURITY_ATTRIBUTES;
typedef int errno_t;
typedef void *HWND;
typedef DWORD DWORD_PTR;

#define WINAPI
#define CALLBACK
#define TRUE 1
#define FALSE 0
#define MAX_PATH 260
#define INFINITE 0xFFFFFFFFu
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)
#define CP_UTF8 65001
#define MB_ERR_INVALID_CHARS 0x00000008
#define WAIT_OBJECT_0 0u
#define WAIT_TIMEOUT 258u
#define WAIT_FAILED 0xFFFFFFFFu
#define NO_ERROR 0u
#define ERROR_COMMITMENT_LIMIT 1455u
#define ERROR_FILE_NOT_FOUND 2u
#define FILE_TYPE_UNKNOWN 0u
#define FILE_TYPE_DISK 1u
#define FILE_TYPE_CHAR 2u
#define FILE_TYPE_PIPE 3u
#define FILE_ATTRIBUTE_NORMAL 0x80u
#define FILE_ATTRIBUTE_DIRECTORY 0x10u
#define INVALID_FILE_ATTRIBUTES ((DWORD)0xFFFFFFFFu)
#define MOVEFILE_REPLACE_EXISTING 0x1u
#define MOVEFILE_WRITE_THROUGH 0x4u
#define GENERIC_WRITE 0x40000000u
#define GENERIC_READ 0x80000000u
#define CREATE_ALWAYS 2u
#define OPEN_EXISTING 3u
#define FILE_ATTRIBUTE_HIDDEN 0x2u

typedef union _LARGE_INTEGER {
    struct { DWORD LowPart; LONG HighPart; } u;
    LONGLONG QuadPart;
} LARGE_INTEGER, *PLARGE_INTEGER;

typedef union _ULARGE_INTEGER {
    struct { DWORD LowPart; DWORD HighPart; } u;
    ULONGLONG QuadPart;
} ULARGE_INTEGER, *PULARGE_INTEGER;

typedef struct _FILETIME { DWORD dwLowDateTime; DWORD dwHighDateTime; } FILETIME, *LPFILETIME;

typedef struct _SYSTEMTIME {
    WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds;
} SYSTEMTIME, *LPSYSTEMTIME;

/* The machine's memory, as the stall report asks for it (events.c): the console's, whole. */
typedef struct MEMORYSTATUSEX {
    DWORD dwLength;
    DWORD dwMemoryLoad;
    ULONGLONG ullTotalPhys;
    ULONGLONG ullAvailPhys;
    ULONGLONG ullTotalPageFile, ullAvailPageFile, ullTotalVirtual, ullAvailVirtual, ullAvailExtendedVirtual;
} MEMORYSTATUSEX, *LPMEMORYSTATUSEX;
BOOL khdays_switch_global_memory_status(MEMORYSTATUSEX *out);
#define GlobalMemoryStatusEx(out) khdays_switch_global_memory_status(out)

typedef LONG64 *PLONG64;
#define InterlockedExchange64(target, value)                                                              \
    __atomic_exchange_n((target), (value), __ATOMIC_SEQ_CST)
#define InterlockedCompareExchange64(target, exchange, compared)                                            \
    __sync_val_compare_and_swap((target), (compared), (exchange))

/* --- Atomics (MSVC's Interlocked* are full barriers; match with seq_cst) --- */
typedef LONG volatile *PLONG;
#define InterlockedExchange(target, value) __atomic_exchange_n((target), (value), __ATOMIC_SEQ_CST)
#define InterlockedExchangePointer(target, value) __atomic_exchange_n((target), (value), __ATOMIC_SEQ_CST)
#define InterlockedCompareExchange(target, exchange, compared)                                                              \
    __sync_val_compare_and_swap((target), (compared), (exchange))
#define InterlockedIncrement(target) __atomic_add_fetch((target), 1, __ATOMIC_SEQ_CST)
#define InterlockedIncrement64(target) __atomic_add_fetch((target), 1, __ATOMIC_SEQ_CST)
#define InterlockedAdd64(target, value) __atomic_add_fetch((target), (value), __ATOMIC_SEQ_CST)
#define InterlockedDecrement(target) __atomic_sub_fetch((target), 1, __ATOMIC_SEQ_CST)
#define InterlockedExchangeAdd(target, value) __atomic_fetch_add((target), (value), __ATOMIC_SEQ_CST)
#define InterlockedOr(target, value) __atomic_fetch_or((target), (value), __ATOMIC_SEQ_CST)
#define InterlockedAnd(target, value) __atomic_fetch_and((target), (value), __ATOMIC_SEQ_CST)

/* --- SRW locks: a mutex stands in (the port never relies on shared-mode concurrency here, and
 * a mutex is what a condition variable can wait on, which the sound's loader does) --- */
typedef pthread_mutex_t SRWLOCK, *PSRWLOCK;
#define SRWLOCK_INIT PTHREAD_MUTEX_INITIALIZER
#define InitializeSRWLock(lock) pthread_mutex_init((lock), NULL)
#define AcquireSRWLockShared(lock) pthread_mutex_lock(lock)
#define ReleaseSRWLockShared(lock) pthread_mutex_unlock(lock)
#define AcquireSRWLockExclusive(lock) pthread_mutex_lock(lock)
#define ReleaseSRWLockExclusive(lock) pthread_mutex_unlock(lock)
#define TryAcquireSRWLockExclusive(lock) (pthread_mutex_trylock(lock) == 0)

/* Condition variables (the sound mods' loader, the movies' decoder). */
typedef pthread_cond_t CONDITION_VARIABLE, *PCONDITION_VARIABLE;
#define CONDITION_VARIABLE_INIT PTHREAD_COND_INITIALIZER
#define InitializeConditionVariable(cond) pthread_cond_init((cond), NULL)
void khdays_switch_sleep_cond(CONDITION_VARIABLE *cond, SRWLOCK *lock, DWORD ms);
#define SleepConditionVariableSRW(cond, lock, ms, flags) khdays_switch_sleep_cond(cond, lock, ms)
#define WakeConditionVariable(cond) pthread_cond_signal(cond)
#define WakeAllConditionVariable(cond) pthread_cond_broadcast(cond)

/* --- Events, the clock, files, wide strings: implemented in win32_shim.c --- */
#ifdef __cplusplus
extern "C" {
#endif

/* libnx's own types are NOT pulled in here: the port's hal.h defines the same names, and the
 * implementations (win32_shim.c) are the only ones that need <switch.h>. */
typedef struct KhdaysSwitchEvent {
    void *event; /* a libnx UEvent, made by the implementation */
    int auto_reset;
    int refs; /* handles to it: a thread's is the caller's and the thread's own */
} KhdaysSwitchEvent;

HANDLE khdays_switch_event_create(int manual_reset);
BOOL khdays_switch_event_set(HANDLE event);
BOOL khdays_switch_event_reset(HANDLE event);
DWORD khdays_switch_wait_one(HANDLE event, DWORD ms);
void khdays_switch_event_close(HANDLE event);

#define CreateEventA(security, manual, initial, name) khdays_switch_event_create(manual)
#define CreateEventW(security, manual, initial, name) khdays_switch_event_create(manual)
#define CreateEvent(security, manual, initial, name) khdays_switch_event_create(manual)
#define SetEvent(event) khdays_switch_event_set(event)
#define ResetEvent(event) khdays_switch_event_reset(event)
#define WaitForSingleObject(event, ms) khdays_switch_wait_one(event, ms)

/* The Switch's 19.2 MHz system timer stands in for QPC. */
#define KHDAYS_SWITCH_QPF 19200000ull
BOOL khdays_switch_query_performance_counter(LARGE_INTEGER *out);
BOOL khdays_switch_query_performance_frequency(LARGE_INTEGER *out);
#define QueryPerformanceCounter(out) khdays_switch_query_performance_counter(out)
#define QueryPerformanceFrequency(out) khdays_switch_query_performance_frequency(out)

void khdays_switch_local_time(SYSTEMTIME *out);
#define GetLocalTime(out) khdays_switch_local_time(out)

/* The console (a TV has none): free handles, nothing attached. */
#define STD_INPUT_HANDLE ((DWORD)-10)
#define STD_OUTPUT_HANDLE ((DWORD)-11)
#define STD_ERROR_HANDLE ((DWORD)-12)
#define GetStdHandle(which) ((HANDLE)NULL)
#define GetConsoleWindow() ((HWND)0)
#define AttachConsole(pid) FALSE
#define FreeConsole() FALSE
#define SetConsoleOutputCP(cp) TRUE
#define SetConsoleCP(cp) TRUE
#define ATTACH_PARENT_PROCESS ((DWORD)-1)

/* Files and folders. */
DWORD khdays_switch_get_file_attributes(const char *path);
DWORD khdays_switch_create_directory(const char *path);
BOOL khdays_switch_remove_file(const char *path);
DWORD khdays_switch_get_full_path(const char *path, char *out, DWORD room);
#define GetFileAttributesA(path) khdays_switch_get_file_attributes(path)
#define CreateDirectoryA(path, security) khdays_switch_create_directory(path)
#define DeleteFileA(path) khdays_switch_remove_file(path)
#define GetFullPathNameA(path, room, out, part) khdays_switch_get_full_path(path, out, room)

/* Folder enumeration (the sound mods' loader walks a mod's folders): FindFirstFileA takes a
 * path with a `*` in its last part, FindNextFileA walks what matched, FindClose ends it. */
typedef struct WIN32_FIND_DATAA {
    DWORD dwFileAttributes;
    DWORD dwReserved0[8];
    char cFileName[MAX_PATH];
    char cAlternateFileName[14];
} WIN32_FIND_DATAA, *PWIN32_FIND_DATAA, *LPWIN32_FIND_DATAA;
HANDLE khdays_switch_find_first(const char *pattern, WIN32_FIND_DATAA *out);
BOOL khdays_switch_find_next(HANDLE find, WIN32_FIND_DATAA *out);
BOOL khdays_switch_find_close(HANDLE find);
#define FindFirstFileA(pattern, out) khdays_switch_find_first(pattern, out)
#define FindNextFileA(find, out) khdays_switch_find_next(find, out)
#define FindClose(find) khdays_switch_find_close(find)

/* Threads the Windows way: the sound mods' loader starts one. */
typedef DWORD(WINAPI *LPTHREAD_START_ROUTINE)(PVOID parameter);
HANDLE khdays_switch_create_thread(LPTHREAD_START_ROUTINE entry, PVOID parameter);
#define CreateThread(security, stack, entry, parameter, flags, id) khdays_switch_create_thread(entry, parameter)

/* UTF-8 <-> UTF-16: the port opens files as wide strings on Windows; here the file system takes
 * UTF-8, so _wfopen converts back and opens plainly. */
int khdays_switch_multibyte_to_wide(int code_page, int flags, const char *text, int text_bytes,
                                    wchar_t *out, int out_words);
int khdays_switch_wide_to_multibyte(int code_page, int flags, const wchar_t *text, int words, char *out,
                                   int out_bytes);
errno_t khdays_switch_wfopen_s(FILE **out, const wchar_t *path, const wchar_t *mode);
FILE *khdays_switch_wfopen2(const wchar_t *path, const wchar_t *mode);
errno_t khdays_switch_fopen_s(FILE **out, const char *path, const char *mode);
#define MultiByteToWideChar(code_page, flags, text, text_bytes, out, out_words)                            \
    khdays_switch_multibyte_to_wide(code_page, flags, text, text_bytes, out, out_words)
#define WideCharToMultiByte(code_page, flags, text, words, out, out_bytes, def, used)                      \
    khdays_switch_wide_to_multibyte(code_page, flags, text, words, out, out_bytes)
#define _wfopen(path, mode) khdays_switch_wfopen2(path, mode)
#define _wfopen_s(out, path, mode) khdays_switch_wfopen_s(out, path, mode)
#define fopen_s(out, path, mode) khdays_switch_fopen_s(out, path, mode)


/* Misc. */
DWORD khdays_switch_current_thread_id(void);
DWORD khdays_switch_getenv(const char *name, char *out, DWORD room);
void khdays_switch_sleep(DWORD ms);
ULONGLONG khdays_switch_tick_count_ms(void);
#define GetTickCount64() khdays_switch_tick_count_ms()
#define GetTickCount() ((DWORD)khdays_switch_tick_count_ms())
#define GetCurrentThreadId() khdays_switch_current_thread_id()
#define GetCurrentProcess() ((HANDLE)1)
#define GetCurrentThread() ((HANDLE)2)
#define GetLastError() ((DWORD)0)
#define SetLastError(code) ((void)(code))
#define GetEnvironmentVariableA(name, out, room) khdays_switch_getenv(name, out, room)
#define Sleep(ms) khdays_switch_sleep(ms)
#define ExitProcess(code) exit(code)
#define RaiseFailFastException(a, b, c) exit(3)
#define GetFileType(handle) FILE_TYPE_CHAR
#define OutputDebugStringA(text) ((void)0)
#define OutputDebugStringW(text) ((void)0)
#define CloseHandle(handle) khdays_switch_event_close(handle)
#define _wcsdup(text) khdays_switch_wcsdup(text)
wchar_t *khdays_switch_wcsdup(const wchar_t *text);
#define _atoi64(text) atoll(text)

/* The DS's clock paces itself by the screen (clock.c): on the PC that is the compositor's
 * timing (dwmapi); the Switch's display runs at a fixed 60 Hz, which the dwmapi shim says. */
#define ZeroMemory(at, bytes) memset((at), 0, (bytes))
typedef LONG HRESULT;
#define FAILED(hr) ((hr) < 0)
#define S_OK ((HRESULT)0)
typedef LONGLONG QPC_TIME;
#define timeBeginPeriod(ms) ((UINT)(ms) > 15 ? 1 : 0)
#define timeEndPeriod(ms) 0
#if defined(__aarch64__)
#define YieldProcessor() __asm__ volatile("yield" ::: "memory")
#else
#define YieldProcessor() __asm__ volatile("" ::: "memory")
#endif

/* One-time initialization (clock.c's wake event): pthread_once stands in. */
typedef pthread_once_t INIT_ONCE;
typedef INIT_ONCE *PINIT_ONCE;
#define INIT_ONCE_STATIC_INIT PTHREAD_ONCE_INIT
typedef BOOL(CALLBACK *PINIT_ONCE_FN)(PINIT_ONCE once, PVOID parameter, PVOID *context);
BOOL khdays_switch_init_once(PINIT_ONCE once, PINIT_ONCE_FN once_fn, PVOID parameter, PVOID *context);
#define InitOnceExecuteOnce(once, once_fn, parameter, context)                                              \
    khdays_switch_init_once(once, once_fn, parameter, context)

#ifdef __cplusplus
}
#endif
#endif

