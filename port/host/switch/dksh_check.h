/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* dksh_check.h -- the pure part of loading a .dksh into a code block (shader_harden), host-testable:
 * no deko3d call here. raster3d_deko3d.c's khdays_nx_load_shader uses it on the Switch,
 * tools/tests/dksh_check_test.c on the host.
 *
 * A .dksh is: a 6-word header (magic, header_sz, control_sz, code_sz, programs_off, num_programs), the control
 * section (control_sz bytes, header included), then the code (code_sz bytes). A shader's code goes at a
 * DK_SHADER_CODE_ALIGNMENT boundary and the GPU may fetch past its last instruction, so the next shader (and
 * the block's end) starts DK_SHADER_CODE_UNUSABLE_SIZE after it. */
#ifndef KHDAYS_DKSH_CHECK_H
#define KHDAYS_DKSH_CHECK_H

#include <stdint.h>
#include <stddef.h>

#ifndef DK_SHADER_CODE_ALIGNMENT
#define DK_SHADER_CODE_ALIGNMENT 0x100 /* deko3d.h 0.5.0 */
#endif
#ifndef DK_SHADER_CODE_UNUSABLE_SIZE
#define DK_SHADER_CODE_UNUSABLE_SIZE 0x400 /* deko3d.h 0.5.0 */
#endif

typedef struct KhDkshLayout {
    uint32_t control_sz, code_sz;
} KhDkshLayout;

enum { KH_DKSH_OK = 0, KH_DKSH_SHORT, KH_DKSH_HEADER, KH_DKSH_SIZES, KH_DKSH_PROGRAMS, KH_DKSH_ROOM };

#ifdef KH_DKSH_SABOTAGE /* the test's sabotage: a 32-bit sum (wraps) and no unusable tail */
#define SUM(a, b) ((uint32_t)((a) + (b)))
#define KH_RESERVE 0
#else
#define SUM(a, b) ((uint64_t)(a) + (b))
#define KH_RESERVE 1
#endif

static inline uint32_t kh_dksh_word(const unsigned char *p, int i)
{
    return (uint32_t)p[i * 4] | (uint32_t)p[i * 4 + 1] << 8 | (uint32_t)p[i * 4 + 2] << 16 |
           (uint32_t)p[i * 4 + 3] << 24;
}

/* the module's sizes all inside its `size` bytes (64-bit sums: a huge word cannot wrap) */
static inline int khdays_dksh_layout(const unsigned char *dksh, unsigned size, KhDkshLayout *out)
{
    uint32_t header_sz, control_sz, code_sz, programs_off, programs;
    if (dksh == NULL || size < 24u) {
        return KH_DKSH_SHORT;
    }
    header_sz = kh_dksh_word(dksh, 1);
    control_sz = kh_dksh_word(dksh, 2);
    code_sz = kh_dksh_word(dksh, 3);
    programs_off = kh_dksh_word(dksh, 4);
    programs = kh_dksh_word(dksh, 5);
    if (header_sz < 24u || header_sz > control_sz) {
        return KH_DKSH_HEADER;
    }
    if (code_sz == 0u || (control_sz & 3u) != 0u || SUM(control_sz, code_sz) > size) {
        return KH_DKSH_SIZES;
    }
    if (programs == 0u || programs_off < 24u || programs_off > control_sz) {
        return KH_DKSH_PROGRAMS;
    }
    out->control_sz = control_sz;
    out->code_sz = code_sz;
    return KH_DKSH_OK;
}

static inline uint32_t kh_dksh_align(uint32_t v)
{
    return (v + DK_SHADER_CODE_ALIGNMENT - 1u) & ~(uint32_t)(DK_SHADER_CODE_ALIGNMENT - 1u);
}

/* Where a shader of `code_sz` goes in a block of `block_sz` bytes whose cursor is `*code_at`: the cursor is
 * aligned up first; with `reserve` the code plus the unusable tail must fit the block, without it the code
 * alone (the old rule). On KH_DKSH_OK *at is the shader's offset and *next the cursor after it (aligned, past
 * the reserve when `reserve`). */
static inline int khdays_dksh_place(uint32_t code_at, uint32_t code_sz, uint32_t block_sz, int reserve,
                                    uint32_t *at, uint32_t *next)
{
    const uint64_t start = kh_dksh_align(code_at);
    const uint64_t end = start + code_sz;
    const uint64_t tail = (reserve && KH_RESERVE) ? end + DK_SHADER_CODE_UNUSABLE_SIZE : end;
    if (code_at > 0xFFFF0000u || tail > block_sz) {
        return KH_DKSH_ROOM;
    }
    *at = (uint32_t)start;
    *next = (uint32_t)((tail + DK_SHADER_CODE_ALIGNMENT - 1u) & ~(uint64_t)(DK_SHADER_CODE_ALIGNMENT - 1u));
    return KH_DKSH_OK;
}

#endif
