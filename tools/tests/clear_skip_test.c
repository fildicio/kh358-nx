/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* clear_skip.h on the host: a repeat clear with nothing drawn is skipped; a draw, a different value/area/target
 * set or a reset makes it sent. -DKH_CS_SABOTAGE (draws do not disarm) must FAIL. */
#include <stdio.h>
#include "clear_skip.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("FAIL %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

typedef struct { float v[4]; uint32_t w, h, outputs, depth; } Key;

int main(void)
{
    KhClearSkip s;
    Key a = {{0, 0, 0, 1}, 512, 384, 0x3f, 0xffffff}, b = a;
    memset(&s, 0, sizeof(s));
    CHECK(kh_cs_clear(&s, &a, sizeof(a)) == 0, "first clear is sent");
    CHECK(kh_cs_clear(&s, &a, sizeof(a)) == 1, "repeat with no draw is skipped");
    CHECK(kh_cs_clear(&s, &a, sizeof(a)) == 1, "and again");
    kh_cs_drawn(&s);
    CHECK(kh_cs_clear(&s, &a, sizeof(a)) == 0, "after a draw it is sent");
    CHECK(kh_cs_clear(&s, &a, sizeof(a)) == 1, "armed again");
    b.v[0] = 0.5f;
    CHECK(kh_cs_clear(&s, &b, sizeof(b)) == 0, "another colour is sent");
    CHECK(kh_cs_clear(&s, &a, sizeof(a)) == 0, "and the first colour again is sent (one armed at a time)");
    b = a; b.h = 192;
    CHECK(kh_cs_clear(&s, &b, sizeof(b)) == 0, "another area is sent");
    b = a; b.outputs = 0x1f;
    CHECK(kh_cs_clear(&s, &b, sizeof(b)) == 0, "another target set is sent");
    kh_cs_reset(&s);
    CHECK(kh_cs_clear(&s, &b, sizeof(b)) == 0, "after a reset it is sent");
    CHECK(kh_cs_clear(&s, &b, sizeof(b) - 4) == 0, "another size is sent");
    {
        uint8_t big[KH_CS_KEY_MAX + 1] = {0};
        CHECK(kh_cs_clear(&s, big, sizeof(big)) == 0 && kh_cs_clear(&s, big, sizeof(big)) == 0, "too long a key arms nothing");
    }
    CHECK(s.skipped == 3 && s.sent == 10, "counts: skipped %llu sent %llu", (unsigned long long)s.skipped, (unsigned long long)s.sent);
    if (failures) { printf("clear_skip_test: %d failure(s)\n", failures); return 1; }
    printf("clear_skip_test: PASS\n");
    return 0;
}
