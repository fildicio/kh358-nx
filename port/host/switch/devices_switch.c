/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* devices.h on the Switch: the pad is the only device, its buttons reach the game through the
 * host snapshot (window_switch.c), and no PC bindings exist here. But the ported screens read
 * the profile the way the PC's window.c does (movie_pause's and modern_pause's language,
 * modern_pause's video.one_screen, layout_screen's input columns, reaction_command's
 * reaction_button_only), and the 3 Dec 14:10 crash was the NULL this file used to return meeting
 * one of them (khdays_movie_pause_draw's ->language, four minutes deep in the campaign's builds).
 * So this is a profile for real: a static one holding the Switch's own facts -- the language the
 * game already chose (khdays_settings_game_language, the same source the game's own text reads),
 * the one-screen present the settings picked -- and the pad's bindings by position, the same
 * physical buttons window_switch.c maps to the DS's own (KH2_BUTTONS/DS_BUTTONS there), so the
 * prompts draw the Switch pad's icons and name the right physical button (ui/button_icons.c).
 *
 * khdays_devices_switch_init runs at khdays_host_start, after the settings are read and before
 * any thread asks (the game thread reads it through reaction_command, the window thread through
 * the screens), so the static profile is complete before the first reader and never written again. */
#include "../app/devices.h"
#include "../app/host.h"
#include "../settings/settings_ui.h"
#include "../screens/ui_text.h"
#include "../../runtime/scripts/screens.h"
#include "switch_sys.h"

#include <stdio.h>
#include <string.h>

static KhdaysProfile profile;

void khdays_devices_switch_init(void)
{
    int device, layer, action, slot;
    memset(&profile, 0, sizeof(profile));
    for (device = 0; device < KHDAYS_DEVICE_COUNT; ++device) {
        for (layer = 0; layer < KHDAYS_LAYER_COUNT; ++layer) {
            for (action = 0; action < KHDAYS_ACT_COUNT; ++action) {
                for (slot = 0; slot < KHDAYS_INPUTS_PER_ACTION; ++slot) {
                    profile.input[device][layer][action][slot] = KHDAYS_NO_INPUT;
                }
            }
        }
    }
    profile.version = 1;
    profile.language = khdays_settings_game_language();
    khdays_ui_set_language(profile.language); /* the port's own words, the language the game's text has */
    khdays_screens_init(); /* the list and prompt's lock, before there are two threads */
    profile.video.one_screen = !khdays_switch_settings()->two_screens;
    /* the Switch has no volume settings: everything at full, as sound_output_switch.c plays the game
     * (the menus' cues read these: menu_cue_switch.cpp) */
    profile.sound.volume = profile.sound.music = profile.sound.effects = 100;
    profile.sound.voices = profile.sound.movies = 100;
    profile.button_icons = khdays_switch_settings()->button_icons;

    /* The pad's bindings: which physical button plays each DS button's action, the very buttons
     * window_switch.c maps to the DS's own keys (KH2_BUTTONS/DS_BUTTONS). The Switch's diamond is
     * the DS's, button for button (its A east, B south, X north, Y west), so the icons upstream's
     * mapping names by position (khdays_pad_icon_name: east is "switch_button_a") are the buttons
     * the player presses. The layouts' differences are R and the field's D-pad: the KH2 preset
     * resets the camera with R3 and lock-ons with R, ZR/ZL the next/previous target, the D-pad the
     * command menu in the field (as kh2_gamepad has them, face buttons aside -- the PC's preset
     * puts attack on the bottom button, the console on A as KH 1.5's Switch release has it). */
    {
        enum { G = KHDAYS_DEVICE_GAMEPAD, BASE = KHDAYS_LAYER_BASE, FIELD = KHDAYS_LAYER_FIELD };
        struct Binding {
            int layer, action, input;
        };
        static const struct Binding common[] = {
#ifdef SWITCH_ICONS_SABOTAGE
            {BASE, KHDAYS_ACT_A, KHDAYS_PAD_SOUTH}, /* the sabotage: the PC preset's bottom button */
#else
            {BASE, KHDAYS_ACT_A, KHDAYS_PAD_EAST},
#endif
            {BASE, KHDAYS_ACT_B, KHDAYS_PAD_SOUTH},
            {BASE, KHDAYS_ACT_X, KHDAYS_PAD_NORTH},      {BASE, KHDAYS_ACT_Y, KHDAYS_PAD_WEST},
            {BASE, KHDAYS_ACT_L, KHDAYS_PAD_LEFTSHOULDER}, {BASE, KHDAYS_ACT_START, KHDAYS_PAD_START},
            {BASE, KHDAYS_ACT_SELECT, KHDAYS_PAD_BACK},  {BASE, KHDAYS_ACT_UP, KHDAYS_PAD_DPUP},
            {BASE, KHDAYS_ACT_DOWN, KHDAYS_PAD_DPDOWN},  {BASE, KHDAYS_ACT_LEFT, KHDAYS_PAD_DPLEFT},
            {BASE, KHDAYS_ACT_RIGHT, KHDAYS_PAD_DPRIGHT}, {FIELD, KHDAYS_ACT_MENU_UP, KHDAYS_PAD_DPUP},
            {FIELD, KHDAYS_ACT_MENU_DOWN, KHDAYS_PAD_DPDOWN}, {FIELD, KHDAYS_ACT_MENU_LEFT, KHDAYS_PAD_DPLEFT},
            {FIELD, KHDAYS_ACT_MENU_RIGHT, KHDAYS_PAD_DPRIGHT},
        };
        static const struct Binding kh2[] = {
            {BASE, KHDAYS_ACT_R, KHDAYS_PAD_RIGHTSTICK},          /* R3: the DS's R (the camera's reset) */
            {BASE, KHDAYS_ACT_LOCK_ON, KHDAYS_PAD_RIGHTSHOULDER}, /* R: lock-on */
            {BASE, KHDAYS_ACT_TARGET_NEXT, KHDAYS_PAD_RIGHTTRIGGER},   /* ZR */
            {BASE, KHDAYS_ACT_TARGET_PREV, KHDAYS_PAD_LEFTTRIGGER},    /* ZL */
        };
        static const struct Binding ds[] = {
            {BASE, KHDAYS_ACT_R, KHDAYS_PAD_RIGHTSHOULDER}, /* the DS's own R */
        };
        const struct Binding *extra = khdays_switch_settings()->ds_layout ? ds : kh2;
        const int extra_n = khdays_switch_settings()->ds_layout ? (int)(sizeof(ds) / sizeof(ds[0]))
                                                               : (int)(sizeof(kh2) / sizeof(kh2[0]));
        int i;
        for (i = 0; i < (int)(sizeof(common) / sizeof(common[0])); ++i) {
            profile.input[G][common[i].layer][common[i].action][0] = (int16_t)common[i].input;
        }
        for (i = 0; i < extra_n; ++i) {
            profile.input[G][extra[i].layer][extra[i].action][0] = (int16_t)extra[i].input;
        }
    }
    /* the left stick moves (the DS's D-pad), the right one is the camera (window_switch.c) */
    profile.stick[0] = (KhdaysStick){KHDAYS_STICK_DPAD, 30, 5};
    profile.stick[1] = (KhdaysStick){KHDAYS_STICK_CAMERA, 30, 5};
    profile.enh.analog_camera = 1;
    if (!khdays_switch_settings()->ds_layout) {
        profile.enh.dpad_command_menu = 1;
        profile.enh.separate_lock_on = 1;
    }
}

const KhdaysProfile *khdays_devices_profile(void)
{
    return &profile;
}

int khdays_devices_pad_in_use(void)
{
    return 1; /* the console's own pad is what is played */
}

/* The console's pad: always there, a Nintendo one (sdl3_shim.c's SDL_GetGamepadType reports it
 * so), which the button icons' family rule follows for `button_icons = auto`. */
static char the_console_pad;

SDL_Gamepad *khdays_devices_gamepad(void)
{
    return (SDL_Gamepad *)&the_console_pad;
}

/* ---- The pad's buttons' icons (devices.h) ------------------------------ */

int khdays_pad_family_for(int button_icons, SDL_Gamepad *pad)
{
    /* the PC's devices.c rule, kept the same: the choice wins, and automatic follows the pad
     * played, whatever SDL names it */
    switch (button_icons) {
    case KHDAYS_ICONS_GENERIC: return KHDAYS_PAD_GENERIC;
    case KHDAYS_ICONS_XBOX: return KHDAYS_PAD_XBOX;
    case KHDAYS_ICONS_PLAYSTATION: return KHDAYS_PAD_PLAYSTATION;
    case KHDAYS_ICONS_SWITCH: return KHDAYS_PAD_NINTENDO;
    default: break;
    }
    switch (pad != NULL ? SDL_GetGamepadType(pad) : SDL_GAMEPAD_TYPE_UNKNOWN) {
    case SDL_GAMEPAD_TYPE_XBOX360:
    case SDL_GAMEPAD_TYPE_XBOXONE: return KHDAYS_PAD_XBOX;
    case SDL_GAMEPAD_TYPE_PS3:
    case SDL_GAMEPAD_TYPE_PS4:
    case SDL_GAMEPAD_TYPE_PS5: return KHDAYS_PAD_PLAYSTATION;
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_PRO:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_LEFT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_RIGHT:
    case SDL_GAMEPAD_TYPE_NINTENDO_SWITCH_JOYCON_PAIR:
    case SDL_GAMEPAD_TYPE_GAMECUBE: return KHDAYS_PAD_NINTENDO;
    default: return KHDAYS_PAD_GENERIC;
    }
}

int khdays_devices_icon_family(void)
{
#ifdef SWITCH_ICONS_SABOTAGE
    /* (the sabotage build the test must catch: automatic shows the generic pad, not the console's
     * own family -- the old bug the one rule fixed) */
    return KHDAYS_PAD_GENERIC;
#else
    return khdays_pad_family_for(khdays_switch_settings()->button_icons, khdays_devices_gamepad());
#endif
}

const char *khdays_pad_family_icons(int family)
{
    static const char *const words[] = {"pad", "xbox", "playstation", "switch"};
    return family >= KHDAYS_PAD_GENERIC && family <= KHDAYS_PAD_NINTENDO ? words[family] : words[KHDAYS_PAD_GENERIC];
}

const char *khdays_pad_input_name(int input)
{
    /* the input's place on every pad (profile.c's table): the names the collection's icons and the
     * labels go by */
    static const char *const names[KHDAYS_PAD_COUNT] = {
        [KHDAYS_PAD_SOUTH] = "south",
        [KHDAYS_PAD_EAST] = "east",
        [KHDAYS_PAD_WEST] = "west",
        [KHDAYS_PAD_NORTH] = "north",
        [KHDAYS_PAD_DPUP] = "dpup",
        [KHDAYS_PAD_DPDOWN] = "dpdown",
        [KHDAYS_PAD_DPLEFT] = "dpleft",
        [KHDAYS_PAD_DPRIGHT] = "dpright",
        [KHDAYS_PAD_LEFTSHOULDER] = "leftshoulder",
        [KHDAYS_PAD_RIGHTSHOULDER] = "rightshoulder",
        [KHDAYS_PAD_LEFTTRIGGER] = "lefttrigger",
        [KHDAYS_PAD_RIGHTTRIGGER] = "righttrigger",
        [KHDAYS_PAD_LEFTSTICK] = "leftstick",
        [KHDAYS_PAD_RIGHTSTICK] = "rightstick",
        [KHDAYS_PAD_START] = "start",
        [KHDAYS_PAD_BACK] = "back",
        [KHDAYS_PAD_GUIDE] = "guide",
    };
    return input >= 0 && input < KHDAYS_PAD_COUNT ? names[input] : NULL;
}

int khdays_pad_collection_icons(int family, int input, char names[2][KHDAYS_ICON_NAME])
{
    /* the PC's devices.c rule: the collection's name of the input in the family shown ("xbox:south"),
     * and for the generic pad the Xbox one after it (its D-pad, Start and Back); none for Switch's,
     * which the collection does not have (Kenney's are shown) */
    const char *input_name = khdays_pad_input_name(input);
    int n = 0;
    if (input_name == NULL || family == KHDAYS_PAD_NINTENDO) {
        return 0;
    }
    snprintf(names[n++], KHDAYS_ICON_NAME, "%s:%s", khdays_pad_family_icons(family), input_name);
    if (family == KHDAYS_PAD_GENERIC) {
        snprintf(names[n++], KHDAYS_ICON_NAME, "xbox:%s", input_name);
    }
    return n;
}

const char *khdays_pad_icon_name(int input)
{
    /* Kenney's name of the input's icon in the family shown, as the PC's settings menu names them
     * (settings_menu.cpp icon_name, its ps5 column for PlayStation): the face buttons print the
     * family's own letters, so the icon at a place is the letter's icon (the Switch's B is where
     * Xbox's A is: south is "switch_button_b"). */
    static const char *const face[][4] = {
        /* south, east, west, north */
        {"xbox_button_color_a", "xbox_button_color_b", "xbox_button_color_x", "xbox_button_color_y"},
        {"xbox_button_color_a", "xbox_button_color_b", "xbox_button_color_x", "xbox_button_color_y"},
        {"playstation_button_color_cross", "playstation_button_color_circle", "playstation_button_color_square",
         "playstation_button_color_triangle"},
        {"switch_button_b", "switch_button_a", "switch_button_y", "switch_button_x"},
    };
    static const struct {
        int input;
        const char *xbox, *playstation, *nintendo;
    } icons[] = {
        {KHDAYS_PAD_DPUP, "xbox_dpad_up", "playstation_dpad_up", "switch_dpad_up"},
        {KHDAYS_PAD_DPDOWN, "xbox_dpad_down", "playstation_dpad_down", "switch_dpad_down"},
        {KHDAYS_PAD_DPLEFT, "xbox_dpad_left", "playstation_dpad_left", "switch_dpad_left"},
        {KHDAYS_PAD_DPRIGHT, "xbox_dpad_right", "playstation_dpad_right", "switch_dpad_right"},
        {KHDAYS_PAD_LEFTSHOULDER, "xbox_lb", "playstation_trigger_l1", "switch_button_l"},
        {KHDAYS_PAD_RIGHTSHOULDER, "xbox_rb", "playstation_trigger_r1", "switch_button_r"},
        {KHDAYS_PAD_LEFTTRIGGER, "xbox_lt", "playstation_trigger_l2", "switch_button_zl"},
        {KHDAYS_PAD_RIGHTTRIGGER, "xbox_rt", "playstation_trigger_r2", "switch_button_zr"},
        {KHDAYS_PAD_LEFTSTICK, "xbox_stick_l_press", "playstation_button_l3", "switch_stick_l_press"},
        {KHDAYS_PAD_RIGHTSTICK, "xbox_stick_r_press", "playstation_button_r3", "switch_stick_r_press"},
        {KHDAYS_PAD_START, "xbox_button_menu", "playstation5_button_options", "switch_button_plus"},
        {KHDAYS_PAD_BACK, "xbox_button_view", "playstation5_button_create", "switch_button_minus"},
        {KHDAYS_PAD_GUIDE, "xbox_guide", NULL, "switch_button_home"},
    };
    const int family = khdays_devices_icon_family();
    if (input >= KHDAYS_PAD_SOUTH && input <= KHDAYS_PAD_NORTH) {
        return face[family][input - KHDAYS_PAD_SOUTH];
    }
    for (unsigned i = 0; i < sizeof(icons) / sizeof(icons[0]); ++i) {
        if (icons[i].input == input) {
            return family == KHDAYS_PAD_NINTENDO ? icons[i].nintendo
                   : family == KHDAYS_PAD_PLAYSTATION ? icons[i].playstation
                                                      : icons[i].xbox;
        }
    }
    return NULL;
}
