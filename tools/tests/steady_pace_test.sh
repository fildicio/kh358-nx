#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# steady_pace: input.c's own press pace code in the game's paced loop (main.c, prepare.py's patch), presses at every
# moment of a frame. On, every frame stands 2 VBlanks; off, the 3-VBlank frame that gives a VBlank back is there, as
# before. The sabotage (the setting not looked at) must FAIL.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd); out="$root/build/tests"; mkdir -p "$out"
{
    sed -n '/^#define PACE_QUIET/,/^void khdays_input_pad_sample/p' "$root/port/runtime/input/input.c" | sed '$d'
} > "$out/pace_part.inc"
cat > "$out/steady_pace.c" <<'C'
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
typedef uint16_t u16; typedef uint32_t u32; typedef uint8_t u8;
#define KHDAYS_SWITCH
#define FRAME_RATE_MODE 0
static struct { int ui_open; } snapshot;
static u16 script_keys; static int script_move[2]; static unsigned pad_samples;
static int steady, half; /* the time in half VBlanks */
static int press_at, let_go_at;
int khdays_switch_steady_pace(void) { return SETTING; }
static int khdays_net_in_session(void) { return 0; }
static u16 khdays_host_buttons(void) { return half >= press_at && half < let_go_at; }
static void khdays_host_movement(int *x, int *y) { *x = *y = 0; }
static void khdays_runtime_wait_or(int (*stop)(void)) { if (!stop()) ++half; }
static unsigned VBlank_GetCount(void) { return (unsigned)half / 2u; }
static int ready; /* another of the game's threads waits for its turn */
int khdays_thread_waits_turn(void) { return ready; }
static void OS_WaitVBlankIntr(void) { half = (half / 2 + 1) * 2; }
#include "pace_part.inc"
/* the longest and shortest frame, in VBlanks, of 40 with a press at half VBlank `at`, let go `held` later */
static void run(int at, int held, int *most, int *least)
{
    unsigned target, last;
    half = 0; press_at = at; let_go_at = at + held; pace_owed = pace_quiet = pace_paying = 0; pace_buttons = 0; pace_heading = -1;
    OS_WaitVBlankIntr(); target = last = VBlank_GetCount(); *most = 0; *least = 99;
    for (int f = 0; f < 40; ++f) {
        pace_sampled(); ++pad_samples;
        ++half; /* its work: half a VBlank */
        target = VBlank_GetCount() > target ? VBlank_GetCount() : target;
        target += 2;
        target = khdays_press_pace_target(target);
        while (VBlank_GetCount() < target) {
            const int paced = khdays_press_pace_wait(VBlank_GetCount, target);
            if (paced == 2) { OS_WaitVBlankIntr(); break; } /* the frame ends at the coming VBlank */
            if (paced == 0) OS_WaitVBlankIntr();
        }
        target = VBlank_GetCount();
        const int stood = (int)(VBlank_GetCount() - last);
        last = VBlank_GetCount();
        *most = stood > *most ? stood : *most; *least = stood < *least ? stood : *least;
    }
}
int main(void)
{
    int long_on = 0, long_off = 0, uneven_on = 0;
    for (steady = 1; steady >= 0; --steady)
        for (int at = 20; at < 28; ++at)
            for (int held = 1; held < 30; ++held) {
                int most, least;
                run(at, held, &most, &least);
                if (steady) { long_on += most > 2; uneven_on += most != 2 || least != 2; } else long_off += most > 2;
            }
    printf("presses 232: a 50 ms frame after %d with steady_pace on, %d off\n", long_on, long_off);
    /* a thread that is ready gets its turn: the pace hands the wait to the game's own sleep at once */
    half = 0; steady = 0; press_at = let_go_at = 1000; ready = 1;
    const int gave = khdays_press_pace_wait(VBlank_GetCount, 2) == 0 && half == 0;
    ready = 0;
    const int kept = khdays_press_pace_wait(VBlank_GetCount, 2) != 0;
    printf("a ready thread: %s\n", gave && kept ? "given its turn" : "FAIL");
    if (!gave || !kept) return 1;
    return !(long_on == 0 && uneven_on == 0 && long_off > 0);
}
C
cc -std=gnu11 -DSETTING=steady -I "$out" -o "$out/steady_pace" "$out/steady_pace.c" && "$out/steady_pace"
cc -std=gnu11 -DSETTING=0 -I "$out" -o "$out/steady_pace_s" "$out/steady_pace.c"
if "$out/steady_pace_s" > /dev/null; then echo "FAIL: the sabotage was not caught"; exit 1; fi
echo "steady_pace_test.sh: PASS (sabotage caught)"
