/* The PC's overlay screens that the Switch build has not drawn yet, each stubbed at its own
 * header's contract: the pause-picture hooks answer "not ready" (the game's own pause stays),
 * the pad's input names answer NULL (the DS's own words are used), the theater's subtitles and
 * the update check do nothing. Each of these is a real screen to port, not a permanent shape;
 * PORTING_PLAN.md Phase 3 lists the settings menu as the first of them. */
#include "../app/profile.h"
#include "../movies/movie_subtitles.h"
#include "../screens/game_pause.h"
#include "../settings/settings_ui.h"

/* The pad icons are the settings menu's embedded PNGs (settings_menu.cpp); the HD text draws
 * its own prompts without them, so they answer NULL, which every caller takes. */
const unsigned char *khdays_pad_icon_png(const char *name, unsigned *size)
{
    (void)name;
    if (size != NULL) {
        *size = 0;
    }
    return NULL;
}

const char *khdays_pad_icon_name(int input)
{
    (void)input;
    return NULL;
}

const char *khdays_pad_input_name(int input)
{
    (void)input;
    return NULL; /* no profile's bindings: the game's own words name the inputs */
}

int khdays_pad_input_from_name(const char *name)
{
    (void)name;
    return -1;
}

const char *khdays_mouse_input_name(int input)
{
    (void)input;
    return NULL; /* there is no mouse */
}

/* The game's pause is modern_pause.c's now (compiled in with the screens): its publishers and
 * khdays_game_pause_kh2_ready are its. The pause PICTURE in KH2's look stays the PC's until its
 * own port: modern_pause's own drawing gates on it, and the game's DS pause keeps drawing. */

void khdays_movie_subtitles_load(const char *movie, int language)
{
    (void)movie; /* the subtitles go with the HD videos, which the DS's own movies replace */
    (void)language;
}

/* The camp's and the Moogle Shop's own screens are drawn now (camp_screen.c, shop_screen.c,
 * overhaul_camp_screen.c and the rest of host/screens, on deko3d by screens_deko3d.cpp): their
 * Q&A that onescreen.c asks is theirs, and the stubs that answered "none of it" are gone. What
 * stays a stub is the PC's composer of the shop's DS screens with HD tiles (gpu_present.c's
 * khdays_gfx_render_shop, an SDL GPU pass): the callers draw the CPU-composed screens without it,
 * and a deko3d composer of them is its own task. */
#include "../screens/camp_screen.h"
#include "../screens/shop_screen.h"

SDL_Texture *khdays_gfx_render_shop(SDL_Renderer *renderer, int screen, int variant, int *scale,
                                   unsigned *made)
{
    (void)renderer;
    (void)screen;
    (void)variant;
    if (scale != NULL) {
        *scale = 1;
    }
    if (made != NULL) {
        *made = 0; /* the screens draw the CPU-composed DS screens without the card's HD tiles */
    }
    return NULL;
}

int khdays_gfx_render_shop_made(int lower, int variant)
{
    (void)lower;
    (void)variant;
    return 0; /* nothing is ever composed apart, so nothing was made */
}

/* The settings menu is the PC's own (settings_menu.cpp); the Switch's settings are its ini. The
 * one question the overlay screens ask of it. */
int khdays_settings_is_open(void)
{
    return 0;
}

/* The PC's pad mapping (devices.c): the room list's own event handler asks which of its inputs a
 * gamepad button is. No SDL events reach the Switch (the game's own DS input drives the list),
 * so no button is ever one -- the handler's callers take the answer as "not mine". */
SDL_GamepadButton khdays_devices_sdl_button(int input)
{
    (void)input;
    return SDL_GAMEPAD_BUTTON_INVALID;
}
