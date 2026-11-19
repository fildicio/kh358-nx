/* devices.h on the Switch: the pad is the only device, its buttons reach the game through the
 * host snapshot (window_switch.c), and no profile of the PC's bindings exists here -- so the
 * gamepad is named for what it is and button_icons.c draws its own prompts (ui/button_icons.c
 * handles a NULL profile: the icons stay the DS's own words). */
#include "../app/devices.h"

const KhdaysProfile *khdays_devices_profile(void)
{
    return NULL; /* no bindings to show: the DS's own words name the buttons */
}

int khdays_devices_pad_in_use(void)
{
    return 0; /* the pad's type is nothing the prompts need */
}

SDL_Gamepad *khdays_devices_gamepad(void)
{
    return NULL;
}
