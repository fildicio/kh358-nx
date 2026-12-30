/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* calloc that can be told there is no memory (textures_idle_test.c). */
#include <stdlib.h>
extern volatile int no_memory;
static inline void *test_calloc(size_t n, size_t size) { return no_memory ? NULL : calloc(n, size); }
#define calloc test_calloc
