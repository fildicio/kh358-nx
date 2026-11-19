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
