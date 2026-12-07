// Copyright 2026 the Kingdom Hearts: Days Switch port contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// UamBridge.h: the UamCompileGlsl surface compile_uam.cpp expects, provided here as a shim that
// runs the uam binary (devkitPro's deko3d shader compiler -- the same one the port's Switch build
// uses through scripts/gen-dksh.py) on a temporary file. The upstream library links uam's
// in-process bridge; this host tool has no such library, only the binary, and the shim keeps
// lsfg's sources untouched.

#pragma once

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum UamStage {
    UamStage_Compute = 4, /* the only stage compile_uam.cpp compiles */
} UamStage;

/* Compiles GLSL ES 3.1 compute to a deko3d shader module (.dksh bytes). Returns malloc'd module
 * bytes (the caller frees) and sets *size; on failure returns NULL. *log, when not NULL, is a
 * malloc'd compiler log the caller frees (may be set on success too: warnings). */
void *UamCompileGlsl(const char *source, UamStage stage, size_t *size, char **log);

#ifdef __cplusplus
}
#endif
