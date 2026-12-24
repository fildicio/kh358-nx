/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* dksh_check.h (shader_harden's pure rules) on the host: a .dksh whose sizes lie is refused, a shader is placed
 * on the alignment with the unusable tail reserved, a block too small says no. -DKH_DKSH_SABOTAGE (32-bit sum,
 * no tail) must FAIL. tools/tests/dksh_check_test.sh runs both. */
#include <stdio.h>
#include <string.h>
#include "dksh_check.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("FAIL %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void put(unsigned char *b, int i, uint32_t v) { for (int k = 0; k < 4; ++k) b[i * 4 + k] = (unsigned char)(v >> (8 * k)); }
static void make(unsigned char *b, uint32_t control, uint32_t code, uint32_t poff, uint32_t progs)
{
    memset(b, 0, 512);
    put(b, 0, 0x48534B44u); put(b, 1, 24); put(b, 2, control); put(b, 3, code); put(b, 4, poff); put(b, 5, progs);
}

int main(void)
{
    unsigned char b[512];
    KhDkshLayout l;
    uint32_t at, next;
    make(b, 128, 256, 24, 1);
    CHECK(khdays_dksh_layout(b, 384, &l) == KH_DKSH_OK && l.control_sz == 128 && l.code_sz == 256, "good module");
    CHECK(khdays_dksh_layout(b, 383, &l) == KH_DKSH_SIZES, "one byte short");
    CHECK(khdays_dksh_layout(b, 20, &l) == KH_DKSH_SHORT, "short");
    make(b, 128, 0xFFFFFF80u, 24, 1); /* 128 + this wraps 32 bits to 0 */
    CHECK(khdays_dksh_layout(b, 400, &l) == KH_DKSH_SIZES, "wrapping sum refused");
    make(b, 128, 0, 24, 1);
    CHECK(khdays_dksh_layout(b, 400, &l) == KH_DKSH_SIZES, "empty code");
    make(b, 130, 16, 24, 1);
    CHECK(khdays_dksh_layout(b, 400, &l) == KH_DKSH_SIZES, "control not 4-aligned");
    make(b, 128, 16, 24, 0);
    CHECK(khdays_dksh_layout(b, 400, &l) == KH_DKSH_PROGRAMS, "no program");
    make(b, 128, 16, 200, 1);
    CHECK(khdays_dksh_layout(b, 400, &l) == KH_DKSH_PROGRAMS, "program table past the control");
    make(b, 16, 16, 24, 1);
    CHECK(khdays_dksh_layout(b, 400, &l) == KH_DKSH_HEADER, "control smaller than header");

    CHECK(khdays_dksh_place(0, 0x180, 0x2000, 1, &at, &next) == KH_DKSH_OK && at == 0 && next == 0x600, "first: next %x", next);
    CHECK(khdays_dksh_place(0x601, 0x10, 0x2000, 1, &at, &next) == KH_DKSH_OK && at == 0x700, "cursor aligned up: %x", at);
    CHECK(at % DK_SHADER_CODE_ALIGNMENT == 0 && next % DK_SHADER_CODE_ALIGNMENT == 0 && next >= at + 0x10 + 0x400, "tail kept");
    CHECK(khdays_dksh_place(0, 0x100, 0x4FF, 1, &at, &next) == KH_DKSH_ROOM, "no room for the tail");
    CHECK(khdays_dksh_place(0, 0x100, 0x500, 1, &at, &next) == KH_DKSH_OK, "exact room");
    CHECK(khdays_dksh_place(0, 0x100, 0x100, 0, &at, &next) == KH_DKSH_OK && next == 0x100, "old rule: no tail");
    CHECK(khdays_dksh_place(0xFFFFFF00u, 0x100, 0x2000, 1, &at, &next) == KH_DKSH_ROOM, "cursor near 4 GB");
    if (failures) { printf("dksh_check_test: %d failure(s)\n", failures); return 1; }
    printf("dksh_check_test: PASS\n");
    return 0;
}
