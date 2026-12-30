/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
#ifndef KHDAYS_SKIN_LIST_H
#define KHDAYS_SKIN_LIST_H
/* skin_list (skin_deko3d.c, models.cpp): a room piece asks the GPU for the triangles of its cells in the view alone. It asked
 * for all of them, three rows each, and three in four were never drawn: a meeting in the castle's tower (30 Dec) filled the
 * rows' memory and 31 pieces a frame went back to the CPU, 37 ms a frame, 20 pictures a second for its half minute.
 * The kernel reads a request's triangles where its table says (E_INDICES), so the kept ones are written one after another
 * in the batch's own part of the index memory: the k-th kept triangle's rows are the request's 3k-th. tools/tests/skin_list_test.sh. */
#include <stdint.h>

/* The triangles of `indices` that `out` (one byte a triangle, 1: left out) keeps, in their order, into `to`; how many.
 * `most` at most are written (a count that would not fit is the caller's mistake: more is returned, and it must not be used). */
static inline uint32_t khdays_skin_list(uint32_t *to, uint32_t most, const uint32_t *indices, const unsigned char *out,
                                        uint32_t triangles)
{
    uint32_t n = 0;
    for (uint32_t t = 0; t < triangles; ++t) {
        if (out[t] != 0) {
            continue;
        }
        if (n < most) {
            to[n * 3u] = indices[t * 3u];
            to[n * 3u + 1u] = indices[t * 3u + 1u];
            to[n * 3u + 2u] = indices[t * 3u + 2u];
        }
        ++n;
    }
    return n;
}

/* The draw's side: the row (from the request's first) triangle `t` has, `next` the walk's count of kept ones so far. Called
 * for every triangle in order, the left-out ones too (theirs is never drawn). */
static inline int32_t khdays_skin_list_row(int listed, int left, int32_t t, int32_t *next)
{
    const int32_t at = listed ? *next * 3 : t * 3;
#ifndef SKIN_LIST_SABOTAGE
    *next += left ? 0 : 1;
#else
    *next += 1;
#endif
    return at;
}
#endif
