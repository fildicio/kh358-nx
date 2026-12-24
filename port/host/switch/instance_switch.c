/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* instance.h on the Switch: one player, one copy, its folder the package's. The PC's further
 * copies (a second player with its own save and settings) have no folder structure here, and
 * the multiplayer the names serve is not on the Switch yet (net_stub.c). */
#include "../app/instance.h"

#include <stdio.h>
#include <string.h>

int khdays_host_player_slot(void)
{
    return 0; /* this copy is the first player */
}

int khdays_host_player_slot_taken(void)
{
    return 0;
}

const char *khdays_host_user_folder(void)
{
    return "sdmc:/switch/khdays";
}

int khdays_host_other_copies(void)
{
    return 0;
}

void khdays_host_automatic_name(char *out, size_t size)
{
    snprintf(out, size, "Sora");
}

int khdays_host_player_name(const char *nickname, unsigned short *name, int room)
{
    /* the firmware's user settings keep the name UTF-16; the automatic one is all they get here */
    static const char automatic[] = "Sora";
    const char *take = nickname != NULL && nickname[0] != '\0' ? nickname : automatic;
    int used = 0;
    for (; take[used] != '\0' && used < room - 1; ++used) {
        name[used] = (unsigned short)(unsigned char)take[used];
    }
    name[used] = 0;
    return used;
}
