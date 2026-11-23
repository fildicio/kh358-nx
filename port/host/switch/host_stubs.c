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

int khdays_game_pause_kh2_ready(void)
{
    return 0; /* the Menu Overhaul's KH2 pause: not on the Switch */
}

void khdays_game_pause_publish(int shown, int rows, const int *keys, int row, int question, int language)
{
    (void)shown;
    (void)rows;
    (void)keys;
    (void)row;
    (void)question;
    (void)language;
}

void khdays_game_over_publish(int shown, int rows, const int *keys, int row, int question, int language)
{
    (void)shown;
    (void)rows;
    (void)keys;
    (void)row;
    (void)question;
    (void)language;
}

void khdays_movie_subtitles_load(const char *movie, int language)
{
    (void)movie; /* the subtitles go with the HD videos, which the DS's own movies replace */
    (void)language;
}

/* The camp's and the Moogle Shop's own screens (camp_screen.c, shop_screen.c), drawn against the
 * PC's SDL_Renderer: their draw calls stay the DKGL track's (PORTING_PLAN.md Phase 3). The
 * one-screen picture (host/render/onescreen.c, now compiled in) asks only the questions below, and
 * every answer is "none of it": the camp's window, the shop's card and the shop's screens composed
 * apart are not drawn, and the picture falls back to its own composition of the game's screens --
 * the DS's camp and shop pages as the game drew them, one screen. */
#include "../screens/camp_screen.h"
#include "../screens/shop_screen.h"

int khdays_camp_screen_model(KhdaysCampModel *out)
{
    (void)out;
    return 0; /* no window for the game's model: the camp's menu stays the DS's pages */
}

void khdays_camp_screen_applied(int yes)
{
    (void)yes;
}

void khdays_camp_screen_upper(const uint32_t *pixels)
{
    (void)pixels; /* no Files page card to compose the DS's upper screen onto */
}

int khdays_camp_screen_upper_wanted(int *scale)
{
    if (scale != NULL) {
        *scale = 0;
    }
    return 0;
}

void khdays_camp_screen_panels_upper(const uint32_t *pixels)
{
    (void)pixels;
}

int khdays_camp_screen_panels_listed(int *scale)
{
    if (scale != NULL) {
        *scale = 0;
    }
    return 0;
}

int khdays_shop_screen_model(KhdaysShopModel *out)
{
    (void)out;
    return 0; /* the shop keeps the DS's screens: no card, no list composed apart */
}

void khdays_shop_screen_applied(int yes)
{
    (void)yes;
}

int khdays_shop_screen_request(KhdaysShopRequest *out)
{
    (void)out;
    return 0; /* never a list up: the shop's compose thread is never asked for anything */
}

void khdays_shop_screen_card(unsigned wants[2], int fade[2], int *scale)
{
    if (wants != NULL) {
        wants[0] = wants[1] = 0;
    }
    if (fade != NULL) {
        fade[0] = fade[1] = 0;
    }
    if (scale != NULL) {
        *scale = 0;
    }
}

void khdays_shop_screen_results(const uint32_t *upper, const uint32_t *lower, const uint32_t *upper_cut,
                                const uint32_t *lower_cut)
{
    (void)upper;
    (void)lower;
    (void)upper_cut;
    (void)lower_cut;
}

int khdays_gfx_render_shop_made(int lower, int variant)
{
    (void)lower;
    (void)variant;
    return 0; /* nothing is ever composed apart, so nothing was made */
}
