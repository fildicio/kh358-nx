/* devices.h on the Switch: the pad is the only device, its buttons reach the game through the
 * host snapshot (window_switch.c), and no PC bindings exist here. But the ported screens read
 * the profile the way the PC's window.c does (movie_pause's and modern_pause's language,
 * modern_pause's video.one_screen, layout_screen's input columns, reaction_command's
 * reaction_button_only), and the 3 Dec 14:10 crash was the NULL this file used to return meeting
 * one of them (khdays_movie_pause_draw's ->language, four minutes deep in the campaign's builds).
 * So this is a profile for real: a static one holding the Switch's own facts -- the language the
 * game already chose (khdays_settings_game_language, the same source the game's own text reads),
 * the one-screen present the settings picked -- and no bindings: every input slot
 * KHDAYS_NO_INPUT, so the prompts stay the DS's own words (ui/button_icons.c and
 * layout_screen.c treat empty slots exactly the way they used to treat the NULL).
 *
 * khdays_devices_switch_init runs at khdays_host_start, after the settings are read and before
 * any thread asks (the game thread reads it through reaction_command, the window thread through
 * the screens), so the static profile is complete before the first reader and never written again. */
#include "../app/devices.h"
#include "../app/host.h"
#include "switch_sys.h"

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
    profile.video.one_screen = !khdays_switch_settings()->two_screens;
    /* the Switch has no volume settings: everything at full, as sound_output_switch.c plays the game
     * (the menus' cues read these: menu_cue_switch.cpp) */
    profile.sound.volume = profile.sound.music = profile.sound.effects = 100;
    profile.sound.voices = profile.sound.movies = 100;
}

const KhdaysProfile *khdays_devices_profile(void)
{
    return &profile;
}

int khdays_devices_pad_in_use(void)
{
    return 0; /* the pad's type is nothing the prompts need */
}

SDL_Gamepad *khdays_devices_gamepad(void)
{
    return NULL;
}
