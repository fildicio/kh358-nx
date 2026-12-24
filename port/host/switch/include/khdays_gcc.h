/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* GCC standing in for MSVC's __declspec: the three forms the port's portable sources and the
 * decompilation's rewritten sources use (checked over both). Force-included by the Switch build
 * (port/switch/CMakeLists.txt), so MSVC's own builds never see it.
 *
 * The section placement it maps is what the PC relies on: .khdi$m (each data initializer the
 * runtime copies to its DS address), .khfr$m (each function's native address, by its DS address),
 * .khrt$m (each function's routing record). On the Switch the generation renames them to one
 * name each (khdi/khfr/khrt: scripts/normalize-gen-gcc.py), which GNU ld merges contiguously and
 * bounds with its own __start_/__stop_ symbols -- the PC's $a/$z markers are its linker's
 * alphabetical grouping, which GNU ld has no counterpart of. */
#ifndef KHDAYS_GCC_DECLSPEC_H
#define KHDAYS_GCC_DECLSPEC_H

#include <stddef.h> /* NULL, the portable sources' own headers use it through Windows' chain */
#if defined(__GNUC__) && !defined(_MSC_VER)
#ifndef KHDAYS_GCC_DECLSPEC_DEFINED
#define KHDAYS_GCC_DECLSPEC_DEFINED
#define __declspec(...) __khdays_declspec_##__VA_ARGS__
#define __khdays_declspec_allocate(name) __attribute__((section(name)))
#define __khdays_declspec_noreturn __attribute__((noreturn))
#define __khdays_declspec_thread __thread
#endif
#endif

/* MSVC's checked string functions, for the sources that use them: every call in the compiled
 * set is one of these shapes (sizes numeric, or _TRUNCATE), so each maps to its plain C twin
 * with the same result convention (implemented in win32_shim.c). The declarations name only
 * types the compiler itself knows (__SIZE_TYPE__, void): this header is force-included before
 * everything, and no system header may be pulled in here -- the game's rewritten sources
 * define types of their own (va_list among them) that the system's would collide with. */
#define _TRUNCATE ((size_t)-1)
#ifdef __cplusplus
extern "C" {
#endif
int khdays_switch_strncpy_s(char *dst, __SIZE_TYPE__ room, const char *src, __SIZE_TYPE__ count);
int khdays_switch_strncat_s(char *dst, __SIZE_TYPE__ room, const char *src, __SIZE_TYPE__ count);
char *khdays_switch_strtok_s(char *text, const char *delimiters, char **context);
int khdays_switch_freopen_s(void **out, const char *path, const char *mode, void *stream);
#ifdef __cplusplus
}
#endif

#define strncpy_s(dst, room, src, count) khdays_switch_strncpy_s(dst, room, src, count)
#define strncat_s(dst, room, src, count) khdays_switch_strncat_s(dst, room, src, count)
#define strtok_s(text, delimiters, context) khdays_switch_strtok_s(text, delimiters, context)
#define sscanf_s(...) sscanf(__VA_ARGS__)
#define freopen_s(out, path, mode, stream) khdays_switch_freopen_s((void **)(out), path, mode, (void *)(stream))

/* MSVC's own spellings of the C library's, which the portable sources use. */
#if !defined(_strdup)
#define _strdup strdup
#endif
#if !defined(_stricmp)
#define _stricmp strcasecmp
#define _strnicmp strncasecmp
#endif
#if !defined(_snprintf)
#define _snprintf snprintf
#endif

#endif
