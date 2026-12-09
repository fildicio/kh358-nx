/* pic_fast and pic_probe (port/host/switch/pic_fast.h): the rest tiles' shader chosen as settings.ini says (off,
 * on, ab in turns of 300 pictures, never without the shader loaded), and pic_probe's stamps split into parts that
 * add up to the picture's own time, refused when a stamp is missing or out of order.
 *
 * Build and run (the host's cc; no game data, no GPU), from the repository root:
 *   mkdir -p build/tests && cc -std=c11 -O2 -Wall -Wextra -I port/host/switch \
 *      -o build/tests/pic_fast_test tools/tests/pic_fast_test.c && build/tests/pic_fast_test
 * Sabotage (must print FAIL and exit 1): the same with -DPIC_FAST_SABOTAGE.
 */
#include <stdio.h>
#include <string.h>

#include "pic_fast.h"

static int failures;

#define CHECK(c)                                                                                                       \
    do {                                                                                                               \
        if (!(c)) {                                                                                                    \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);                                               \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

static void test_active(void)
{
    /* off: never; on: always; ab: its turn's; none without the shader */
    for (int turn = 0; turn < 2; ++turn) {
        CHECK(!khdays_pic_fast_active(0, turn, 1));
        CHECK(khdays_pic_fast_active(1, turn, 1));
        CHECK(khdays_pic_fast_active(2, turn, 1) == turn);
        for (int setting = 0; setting < 3; ++setting)
            CHECK(!khdays_pic_fast_active(setting, turn, 0));
    }
}

static void test_turns(void)
{
    /* ab over 1200 pictures as onescreen_deko3d.c's idle counts them: 300 off, 300 on, 300 off, 300 on */
    int turn = 0, on = 0, flips = 0;
    uint32_t timed = 0;
    for (int picture = 0; picture < 1200; ++picture) {
        const int active = khdays_pic_fast_active(2, turn, 1);
        on += active;
        CHECK(active == ((picture / KHDAYS_PIC_TURN) & 1));
        if (++timed == KHDAYS_PIC_TURN) {
            const int next = khdays_pic_next_turn(turn, timed);
            flips += next != turn;
            turn = next;
            timed = 0;
        } else {
            CHECK(khdays_pic_next_turn(turn, timed) == turn);
        }
    }
    CHECK(on == 600 && flips == 4);
}

static void put(uint64_t *words, int at, uint64_t ticks)
{
    words[at / 8] = 1; /* the report's value word, not read */
    words[at / 8 + 1] = ticks;
}

static void test_probe(void)
{
    uint64_t words[KHDAYS_PIC_STAMP_BYTES / 8], parts[4];
    memset(words, 0, sizeof(words));
    put(words, KHDAYS_PIC_AT_START, 1000000);
    put(words, KHDAYS_PIC_AT_LEAN, 1600000);
    put(words, KHDAYS_PIC_AT_WALK, 2500000);
    put(words, KHDAYS_PIC_AT_REST, 6000000);
    put(words, KHDAYS_PIC_AT_END, 6010000);
    CHECK(khdays_pic_probe_parts(words, parts));
    CHECK(parts[0] == 600000 && parts[1] == 900000 && parts[2] == 3500000 && parts[3] == 10000);
    CHECK(parts[0] + parts[1] + parts[2] + parts[3] == 6010000 - 1000000);
    /* a dispatch with no tiles: its part 0 */
    put(words, KHDAYS_PIC_AT_WALK, 1600000);
    CHECK(khdays_pic_probe_parts(words, parts) && parts[1] == 0 && parts[2] == 4400000);
    /* refused, parts untouched: a stamp not written (0), one out of order */
    memcpy(parts, (uint64_t[4]){7, 7, 7, 7}, sizeof(parts));
    put(words, KHDAYS_PIC_AT_START, 0);
    CHECK(!khdays_pic_probe_parts(words, parts) && parts[0] == 7);
    put(words, KHDAYS_PIC_AT_START, 1000000);
    put(words, KHDAYS_PIC_AT_REST, 7000000);
    CHECK(!khdays_pic_probe_parts(words, parts) && parts[2] == 7);
    /* the end's stamp keeps the picture's old place (byte 16), so the timeline's own reads are unchanged */
    CHECK(KHDAYS_PIC_AT_START == 0 && KHDAYS_PIC_AT_END == 16 && KHDAYS_PIC_STAMP_BYTES <= 0x100);
}

int main(void)
{
    test_active();
    test_turns();
    test_probe();
    if (failures != 0) {
        fprintf(stderr, "FAIL: %d checks\n", failures);
        return 1;
    }
    printf("PASS: pic_fast's way and pic_probe's parts\n");
    return 0;
}
