/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* ICONS's host test for the Switch's button icons (port/host/switch/devices_switch.c): the family
 * `button_icons` resolves to -- automatic follows the console's own pad, a Nintendo one, so the
 * prompts draw the Switch pad's icons by default, and every explicit value picks its family -- the
 * Kenney names of the pad's inputs by POSITION (the Switch's east button is "switch_button_a"),
 * and the prompt bindings naming the physical buttons window_switch.c maps the DS's own to
 * (KH2_BUTTONS/DS_BUTTONS there: the KH2 preset's R3, R, ZR/ZL and the DS layout's R).
 * The -DSWITCH_ICONS_SABOTAGE build (automatic shows the generic pad, and the DS's A is bound to
 * the bottom button as the PC's preset has it) must FAIL the run.
 *     tools/tests/switch_icons_test.sh
 */
#include "../../port/host/switch/include/switch_sys.h"
#include "../../port/host/app/devices.h"
#include "../../port/host/app/host.h"
#include "../../port/host/app/profile.h"
#include "../../port/host/settings/settings_ui.h"

#include <stdio.h>
#include <string.h>

void khdays_devices_switch_init(void); /* window_switch.c declares it the same way */

/* The console's own facts the test stands in for: the settings the ini parsed (profile_switch.c),
 * the language the game chose, and the pad SDL reports -- a Nintendo one, as sdl3_shim.c has it. */
static KhdaysSwitchSettings settings;
static int pad_type = SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO;

const KhdaysSwitchSettings *khdays_switch_settings(void)
{
    return &settings;
}

int khdays_settings_game_language(void)
{
    return 4;
}

/* what the start does before there are threads: the port's words in the game's language, the lists' lock made */
static int words_language, screens_made;
void khdays_ui_set_language(int language)
{
    words_language = language;
}
void khdays_screens_init(void)
{
    ++screens_made;
}

SDL_GamepadType SDL_GetGamepadType(SDL_Gamepad *pad)
{
    (void)pad;
    return (SDL_GamepadType)pad_type;
}

static int failures;

#define CHECK(condition)                                                                                               \
    do {                                                                                                               \
        if (!(condition)) {                                                                                            \
            fprintf(stderr, "%s:%d: failed: %s\n", __FILE__, __LINE__, #condition);                                    \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

enum { G = KHDAYS_DEVICE_GAMEPAD, BASE = KHDAYS_LAYER_BASE, FIELD = KHDAYS_LAYER_FIELD };

static void check_icon(int layer, int action, const char *name)
{
    const KhdaysProfile *p = khdays_devices_profile();
    const int input = p->input[G][layer][action][0];
    const char *got = khdays_pad_icon_name(input);
    CHECK(got != NULL && strcmp(got, name) == 0);
}

/* Each value of `button_icons` picks its family; automatic follows the pad, whatever it is. */
static void test_families(void)
{
    static const int want[] = {KHDAYS_PAD_NINTENDO, KHDAYS_PAD_GENERIC, KHDAYS_PAD_XBOX, KHDAYS_PAD_PLAYSTATION,
                               KHDAYS_PAD_NINTENDO};
    SDL_Gamepad *const pad = (SDL_Gamepad *)&settings; /* any pointer: the stub names its type */
    int icons;
    for (icons = 0; icons < KHDAYS_ICONS_COUNT; ++icons) {
        settings.button_icons = icons;
        CHECK(khdays_devices_icon_family() == want[icons]);
    }
    /* automatic on a Nintendo pad picks the Switch family (the case the console lives in) */
    pad_type = SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO;
    CHECK(khdays_pad_family_for(KHDAYS_ICONS_AUTO, pad) == KHDAYS_PAD_NINTENDO);
    pad_type = SDL_GAMEPAD_TYPE_XBOXONE;
    CHECK(khdays_pad_family_for(KHDAYS_ICONS_AUTO, pad) == KHDAYS_PAD_XBOX);
    pad_type = SDL_GAMEPAD_TYPE_PS5;
    CHECK(khdays_pad_family_for(KHDAYS_ICONS_AUTO, pad) == KHDAYS_PAD_PLAYSTATION);
    pad_type = SDL_GAMEPAD_TYPE_UNKNOWN;
    CHECK(khdays_pad_family_for(KHDAYS_ICONS_AUTO, pad) == KHDAYS_PAD_GENERIC);
    /* an explicit value wins over whatever is connected */
    pad_type = SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO;
    for (icons = KHDAYS_ICONS_GENERIC; icons < KHDAYS_ICONS_COUNT; ++icons) {
        CHECK(khdays_pad_family_for(icons, pad) == want[icons]);
    }
    /* the family's word in the icons' names */
    CHECK(strcmp(khdays_pad_family_icons(KHDAYS_PAD_GENERIC), "pad") == 0);
    CHECK(strcmp(khdays_pad_family_icons(KHDAYS_PAD_XBOX), "xbox") == 0);
    CHECK(strcmp(khdays_pad_family_icons(KHDAYS_PAD_PLAYSTATION), "playstation") == 0);
    CHECK(strcmp(khdays_pad_family_icons(KHDAYS_PAD_NINTENDO), "switch") == 0);
}

/* The collection's names (the HD PACK's layouts): none for Switch's, the generic pad's own then
 * the Xbox one for what it lacks. */
static void test_collection_names(void)
{
    char names[2][KHDAYS_ICON_NAME];
    int n;
    CHECK(khdays_pad_collection_icons(KHDAYS_PAD_NINTENDO, KHDAYS_PAD_SOUTH, names) == 0);
    n = khdays_pad_collection_icons(KHDAYS_PAD_GENERIC, KHDAYS_PAD_SOUTH, names);
    CHECK(n == 2 && strcmp(names[0], "pad:south") == 0 && strcmp(names[1], "xbox:south") == 0);
    n = khdays_pad_collection_icons(KHDAYS_PAD_GENERIC, KHDAYS_PAD_DPUP, names);
    CHECK(n == 2 && strcmp(names[0], "pad:dpup") == 0 && strcmp(names[1], "xbox:dpup") == 0);
    n = khdays_pad_collection_icons(KHDAYS_PAD_XBOX, KHDAYS_PAD_SOUTH, names);
    CHECK(n == 1 && strcmp(names[0], "xbox:south") == 0);
    n = khdays_pad_collection_icons(KHDAYS_PAD_PLAYSTATION, KHDAYS_PAD_SOUTH, names);
    CHECK(n == 1 && strcmp(names[0], "playstation:south") == 0);
}

/* Kenney's names of the inputs in each family, by position: the Switch's south button is B
 * (input_test.c's rows; settings_menu.cpp icon_name is the PC's answer). */
static void test_icon_names(void)
{
    static const int of_family[] = {KHDAYS_ICONS_GENERIC, KHDAYS_ICONS_XBOX, KHDAYS_ICONS_PLAYSTATION,
                                    KHDAYS_ICONS_SWITCH};
    static const char *const south[] = {"xbox_button_color_a", "xbox_button_color_a",
                                        "playstation_button_color_cross", "switch_button_b"};
    static const char *const start[] = {"xbox_button_menu", "xbox_button_menu", "playstation5_button_options",
                                        "switch_button_plus"};
    int f;
    for (f = 0; f < 4; ++f) {
        const char *icon;
        settings.button_icons = of_family[f];
        icon = khdays_pad_icon_name(KHDAYS_PAD_SOUTH);
        CHECK(icon != NULL && strcmp(icon, south[f]) == 0);
        icon = khdays_pad_icon_name(KHDAYS_PAD_START);
        CHECK(icon != NULL && strcmp(icon, start[f]) == 0);
    }
    /* the Switch's diamond: A east, X north, Y west (its B south, checked above) */
    settings.button_icons = KHDAYS_ICONS_SWITCH;
    CHECK(strcmp(khdays_pad_icon_name(KHDAYS_PAD_EAST), "switch_button_a") == 0);
    CHECK(strcmp(khdays_pad_icon_name(KHDAYS_PAD_NORTH), "switch_button_x") == 0);
    CHECK(strcmp(khdays_pad_icon_name(KHDAYS_PAD_WEST), "switch_button_y") == 0);
    CHECK(khdays_pad_icon_name(KHDAYS_PAD_COUNT) == NULL);
}

/* The prompts name the physical button the player presses: the bindings are window_switch.c's
 * (its KH2_BUTTONS maps the Switch's A to the DS's A, STICK_R to the DS's R, R to lock-on, ZR/ZL
 * to the next/previous target; DS_BUTTONS maps R to the DS's R). */
static void test_prompt_bindings(void)
{
    /* the default: the PC's KH2 preset by position, attack/confirm on the console's A */
    memset(&settings, 0, sizeof(settings));
    khdays_devices_switch_init();
    CHECK(words_language == 4 && khdays_devices_profile()->language == 4 && screens_made > 0);
    check_icon(BASE, KHDAYS_ACT_A, "switch_button_a");
    check_icon(BASE, KHDAYS_ACT_B, "switch_button_b");
    check_icon(BASE, KHDAYS_ACT_X, "switch_button_x");
    check_icon(BASE, KHDAYS_ACT_Y, "switch_button_y");
    check_icon(BASE, KHDAYS_ACT_L, "switch_button_l");
    check_icon(BASE, KHDAYS_ACT_R, "switch_stick_r_press"); /* R3: the camera's reset, the DS's R */
    check_icon(BASE, KHDAYS_ACT_START, "switch_button_plus");
    check_icon(BASE, KHDAYS_ACT_SELECT, "switch_button_minus");
    check_icon(BASE, KHDAYS_ACT_LOCK_ON, "switch_button_r");        /* R: lock-on */
    check_icon(BASE, KHDAYS_ACT_TARGET_NEXT, "switch_button_zr");   /* ZR: the next target */
    check_icon(BASE, KHDAYS_ACT_TARGET_PREV, "switch_button_zl");   /* ZL: the previous one */
    check_icon(BASE, KHDAYS_ACT_UP, "switch_dpad_up");
    check_icon(FIELD, KHDAYS_ACT_MENU_DOWN, "switch_dpad_down");    /* the field's command menu */
    CHECK(khdays_devices_profile()->enh.dpad_command_menu == 1);
    CHECK(khdays_devices_profile()->enh.separate_lock_on == 1);
    CHECK(khdays_devices_profile()->stick[0].role == KHDAYS_STICK_DPAD);
    CHECK(khdays_devices_profile()->stick[1].role == KHDAYS_STICK_CAMERA);

    /* pad_layout = ds: the DS's own, R is R, ZL/ZR do nothing (window_switch.c's DS_BUTTONS maps
     * neither) and the D-pad is no command menu */
    memset(&settings, 0, sizeof(settings));
    settings.ds_layout = 1;
    khdays_devices_switch_init();
    check_icon(BASE, KHDAYS_ACT_A, "switch_button_a");
    check_icon(BASE, KHDAYS_ACT_R, "switch_button_r");
    CHECK(khdays_devices_profile()->input[G][BASE][KHDAYS_ACT_TARGET_NEXT][0] == KHDAYS_NO_INPUT);
    CHECK(khdays_devices_profile()->enh.dpad_command_menu == 0);
    CHECK(khdays_devices_profile()->enh.separate_lock_on == 0);
}

int main(void)
{
    test_families();
    test_collection_names();
    test_icon_names();
    test_prompt_bindings();
    if (failures != 0) {
        fprintf(stderr, "switch_icons_test: %d FAILURES\n", failures);
        return 1;
    }
    printf("switch_icons_test: PASS\n");
    return 0;
}
