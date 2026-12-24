/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* thread_prio.h on the host: the window thread comes first, helpers sink to 0x3B, the exempt threads stay.
 * -DKH_PRIO_SABOTAGE (helpers raised to the render priority) must FAIL. */
#include <stdio.h>
#include "thread_prio.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("FAIL %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

int main(void)
{
    CHECK(kh_thread_prio_target("the window thread", 0x3B) == 0x2C, "window raised");
    CHECK(kh_thread_prio_target("the window thread", 0x2C) == 0x2C, "window kept");
    CHECK(kh_thread_prio_target("the window thread", 0x20) == 0x20, "window already better: left");
    CHECK(kh_thread_prio_target("the HUD's worker", 0x2C) == 0x3B, "helper lowered");
    CHECK(kh_thread_prio_target("the compose helper", 0x2C) == 0x3B, "compose helper lowered");
    CHECK(kh_thread_prio_target("an SDL thread", 0x3B) == 0x3B, "helper at 0x3B stays");
    CHECK(kh_thread_prio_target("a model's import", 0x3B) < 0x3C, "never past 0x3B");
    CHECK(kh_thread_prio_target("the sound thread", 0x2C) == 0x2C, "sound untouched");
    CHECK(kh_thread_prio_target("the music's feed", 0x2C) == 0x2C, "music untouched");
    CHECK(kh_thread_prio_target("the HD video's decoder", 0x2C) == 0x2C, "video untouched");
    CHECK(kh_thread_prio_target("the log's thread", 0x2C) == 0x2C, "log untouched");
    CHECK(kh_thread_prio_target("the game's thread", 0x2C) == 0x2C, "game thread untouched");
    if (failures) { printf("thread_prio_test: %d failure(s)\n", failures); return 1; }
    printf("thread_prio_test: PASS\n");
    return 0;
}
