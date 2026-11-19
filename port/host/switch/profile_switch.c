/* The settings the game reads from the player's side (host.h): on the PC they are profile.c's
 * file, written by the settings menu. The Switch has no settings menu yet, so the language is
 * read the same way the PC reads it without a file: KHDAYS_LANGUAGE if it is set, else the
 * system's, else English. The multiplayer's server and nickname are empty (its session is off,
 * net_stub.c). */
#include "../app/host.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

int khdays_settings_game_language(void)
{
    static const struct {
        u64 code;
        int language;
    } codes[] = {
        {0x0000000000000065ull, 2}, /* fr-FR */
        {0x0000000000000064ull, 3}, /* de-DE */
        {0x0000000000000069ull, 4}, /* it-IT */
        {0x0000000000000073ull, 5}, /* es-ES/es-MX */
    };
    static int cached = -1;
    if (cached < 0) {
        const char *set = getenv("KHDAYS_LANGUAGE");
        cached = set != NULL ? atoi(set) : 0;
        if (cached < 1 || cached > 5) {
            u64 code = 0;
            cached = 1; /* English */
            if (R_SUCCEEDED(appletGetDesiredLanguage(&code))) {
                for (size_t i = 0; i < sizeof(codes) / sizeof(codes[0]); ++i) {
                    if ((code & 0xffff) == codes[i].code) {
                        cached = codes[i].language;
                        break;
                    }
                }
            }
        }
    }
    return cached;
}

void khdays_settings_nickname(char *nickname, int size)
{
    snprintf(nickname, (size_t)size, ""); /* an automatic one (instance.h) */
}

int khdays_settings_server(char *server, int size)
{
    (void)server;
    (void)size;
    return 0; /* no multiplayer server */
}
