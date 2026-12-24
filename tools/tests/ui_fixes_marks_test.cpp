/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
// UIFIXES problem 2 host test: the mark gates (kh2_portrait_hud, kh2_hud_labels, kh2_enemy_hud) keep
// today's every-frame KHDAYS_UI_HUD mark with ui_fixes off, and with it on fire only when what each
// part draws from changed -- a playing portrait, a moved native layer, a taken hit mark every frame,
// nothing else does. The sabotage build (-DUI_FIXES_SABOTAGE) breaks each gate's motion clause: the
// playing portrait, the moved tiles and the moving gauge go silent, and the expectations fail.
//
// The portrait fixture's sequences play real 60 frame clips (their animations end at 59), so a player
// advance every call is a picture change the gate must follow. The scenarios freeze time (the same
// frame number) where they need a still picture and step it where they need motion -- a moving gauge
// whose numbers hold still only marks through the gate's animating clause, which is exactly what the
// sabotage drops.
#define main kh2_portrait_test_main
#include "../../port/tests/kh2_portrait_test.cpp"
#undef main

static int marks = 0;
static int lever = 1;
/* The game's RAM the enemy gauge reads its sample from (fake, KHDAYS_W addresses it by reference). */
static unsigned char ram[0x2200000]; /* reference r reads ram[r]: no pointer arithmetic on the window */
static const unsigned context = 0x02100000u;

extern "C" {
/* counted instead of parts.c's registry write */
void khdays_ui_part_mark(int part)
{
    (void)part;
    ++marks;
}
/* host/switch/compose2d_deko3d.c's ui_fixes lever, driven by the test */
int khdays_switch_ui_fixes_on(void)
{
    return lever;
}
unsigned khdays_link_scene(unsigned *)
{
    return 2;
}
int khdays_overlay_loaded(int)
{
    return 1;
}
int khdays_link_hud_seat(int slot)
{
    return slot;
}
int khdays_link_player_hp(int *hp, int *max)
{
    *hp = 186;
    *max = 372;
    return 1;
}
int khdays_link_player_low_hp(void)
{
    return 0;
}
int khdays_link_player_limit_hp(void)
{
    return 0;
}
int khdays_link_player_limit_clock(struct KhdaysLinkLimitClock *)
{
    return 0;
}
unsigned Session_GetLocalPlayerIndex(void)
{
    return 0;
}
int Ov002_GetSeatHpGauge(int)
{
    return 0;
}
void khdays_ui_kh2_enemy_frame(unsigned);
}
unsigned char *khdays_window = ram;

static void put_word(unsigned at, unsigned v)
{
    std::memcpy(ram + at, &v, 4);
}
static void put_half(unsigned at, unsigned short v)
{
    std::memcpy(ram + at, &v, 2);
}

/* How many slots mark per frame today (lever off): the baseline the gated counts scale with. */
static int slots = 0;

static void marks_portrait()
{
    test_party = false;
    present = 1;
    paused = 0;
    hp = 186;
    unsigned n = 1000;
    for (int i = 0; i < 3; ++i)
        khdays_ui_kh2_portrait_frame(n); /* settle */
    lever = 0;
    marks = 0;
    khdays_ui_kh2_portrait_frame(n);
    slots = marks;
    expect(slots > 0, "portrait marks nothing today (fixture broken)");
    lever = 1;
    marks = 0;
    for (int i = 0; i < 3; ++i)
        khdays_ui_kh2_portrait_frame(n); /* the same frame: nothing moves */
    expect(marks == 0, "portrait mark gate marks with nothing changed (ui_fixes on)");
    hp = 50; /* a taken hit, time still frozen */
    marks = 0;
    khdays_ui_kh2_portrait_frame(n);
    expect(marks == slots, "portrait mark gate missed a changed input");
    marks = 0;
    for (int i = 0; i < 10; ++i)
        khdays_ui_kh2_portrait_frame(++n); /* the portraits play their damage clips */
    expect(marks == 10 * slots, "portrait mark gate missed the playing portraits");
}

static void marks_labels()
{
    test_labels = true;
    limit_tiles = true;
    paused = 0;
    unsigned n = 2000;
    for (int i = 0; i < 3; ++i)
        khdays_ui_kh2_labels_frame(n); /* settle */
    marks = 0;
    for (int i = 0; i < 3; ++i)
        khdays_ui_kh2_labels_frame(n); /* the same frame: nothing moves */
    expect(marks == 0, "labels mark gate marks with nothing changed (ui_fixes on)");
    limit_tiles = false; /* the native layer the labels are cut from moves */
    marks = 0;
    khdays_ui_kh2_labels_frame(n);
    expect(marks == 1, "labels mark gate missed the moved native layer");
    limit_tiles = true;
    marks = 0;
    khdays_ui_kh2_labels_frame(n);
    expect(marks == 1, "labels mark gate missed the moved native layer (back)");
}

static void marks_enemy()
{
    /* The enemy gauge's own config; the fixture's gauge.json has none (it drives the party gauges). */
    text(directory / "gauge.json",
         R"({"enemy":{"enabled":true,"archive":"gauge.archive","texture":"portrait.DDS","entry":"img"}})");
    int values[KHDAYS_OPT_COUNT];
    khdays_hud_settings_default(values);
    values[KHDAYS_OPT_ENEMY_HP] = 1;
    khdays_hud_settings_publish(values);
    /* The enemy gauge's tank spacing lives in its tank_empty clip's parameters[4]; the fixture's
     * gauge archive fills the 180 clips it needs with zeroes. */
    {
        std::ifstream input(directory / "gauge.archive", std::ios::binary);
        std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(input)), {});
        word(bytes, 112 + 692 + 45 * 36 + 32, 16);
        write(directory / "gauge.archive", bytes);
    }
    /* A battle's gauge: units 2 (bar capacity 500), a full 375 point bar whose mirrors still show it. */
    
    put_word(0x0207f618u, context);
    put_word(context + 0x44, 2);
    put_word(context + 0x48, 1); /* the gauge scene's active bit */
    put_half(context + 0xec, 375);
    put_half(context + 0xee, 375);
    put_word(context + 0x144, 0);
    put_word(context + 0x160, 0);
    put_half(context + 0x12e, 375 * 46 / 500);
    put_half(context + 0x14a, 375 * 46 / 500);
    paused = 1;
    unsigned n = 3000;
    for (int i = 0; i < 3; ++i)
        khdays_ui_kh2_enemy_frame(n); /* settle (paused: nothing moves) */
    lever = 0;
    marks = 0;
    khdays_ui_kh2_enemy_frame(n);
    expect(marks == 1, "enemy marks nothing today (fixture broken)");
    lever = 1;
    marks = 0;
    for (int i = 0; i < 3; ++i)
        khdays_ui_kh2_enemy_frame(n);
    expect(marks == 0, "enemy mark gate marks with nothing changed (ui_fixes on)");
    paused = 0; /* the fight runs: its gauge may move */
    put_half(context + 0xee, 125); /* a taken hit, the bar's mirrors not caught up: its flash plays */
    marks = 0;
    khdays_ui_kh2_enemy_frame(n);
    expect(marks == 1, "enemy mark gate missed a changed input");
    marks = 0;
    for (int i = 0; i < 5; ++i)
        khdays_ui_kh2_enemy_frame(n); /* time stands still; only the gate's animating clause marks */
    expect(marks == 5, "enemy mark gate missed the moving gauge");
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    directory = std::filesystem::temp_directory_path() /
                ("khdays-marks-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    try {
        std::filesystem::create_directories(directory);
        assets();
        configuration();
        playback();
        runtime();
        party_runtime();
        labels_runtime();
    } catch (const std::exception &e) {
        std::printf("fixture step failed: %s (masked %d %d %d %d, emitted %d)\n", e.what(), masked[0], masked[1],
                    masked[2], masked[3], int(emitted.size()));
        return 1;
    }
    int failed = 0;
    for (const auto step : {&marks_portrait, &marks_labels, &marks_enemy})
        try {
            step();
        } catch (const std::exception &e) {
            std::fprintf(stderr, "marks: %s\n", e.what());
            ++failed;
        }
    std::filesystem::remove_all(directory);
    std::printf("ui_fixes marks: ok\n");
    return failed ? 1 : 0;
}
