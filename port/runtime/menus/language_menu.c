/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The title's language list (language_menu.h). */
#include "language_menu.h"

#include "../../host/app/host.h"
#include "../core/session_log.h"
#include "../mods/list.h"
#include "../scripts/screens.h"

#include <stdio.h>
#include <string.h>

int khdays_rom_language(int language); /* core/rom.cpp: the one the card has for it (the US card: English, French) */
int khdays_mods_find(const char *relative, char *path, int size);

#define LIST 0x7ffffff1 /* the handles of its screens (screens.h), none of a mod's; its entry's is 0 */
#define NOTE 0x7ffffff2
#define LAST 5

/* by the language: 0 unused, then the game's order */
static char *const LABELS[6] = {NULL, "Language", "Langue", "Sprache", "Lingua", "Idioma"};
static const char *const NAMES[6] = {"", "English", "Français", "Deutsch", "Italiano", "Español"};
static const char *const CONSOLE[6] = {"",
                                       "Same as the console",
                                       "Comme la console",
                                       "Wie die Konsole",
                                       "Come la console",
                                       "Como la consola"};
static const char *const NEXT_START[6] = {
    "",
    "The game will be in English the next time it starts.\nClose the game and open it again.",
    "Le jeu sera en français au prochain démarrage.\nFermez le jeu, puis rouvrez-le.",
    "Das Spiel ist beim nächsten Start auf Deutsch.\nSchließe das Spiel und öffne es wieder.",
    "Il gioco sarà in italiano al prossimo avvio.\nChiudi il gioco e riaprilo.",
    "El juego estará en español la próxima vez que se inicie.\nCierra el juego y vuelve a abrirlo.",
};
static const char *const NOT_KEPT[6] = {
    "",
    "The language could not be saved on the SD card.",
    "La langue n'a pas pu être enregistrée sur la carte SD.",
    "Die Sprache konnte nicht auf der SD-Karte gespeichert werden.",
    "Non è stato possibile salvare la lingua sulla scheda SD.",
    "No se ha podido guardar el idioma en la tarjeta SD.",
};

static int choices[LAST + 1], choice_count; /* each row's: 0 the console's, 1..5 */
static char layout[1024]; /* its layout's file, "" without: the plain look */

static int known(int language)
{
    return language >= 1 && language <= LAST ? language : 1;
}

/* The game's while it runs. */
static int now(void)
{
    return known(khdays_rom_language(khdays_settings_game_language()));
}

/* What a choice starts the game in. */
static int meant(int choice)
{
    return known(khdays_rom_language(choice != 0 ? choice : khdays_settings_language_console()));
}

static void show_list(void)
{
    char console[96];
    KhdaysScreenRow rows[LAST + 1];
    KhdaysScreen list;
    const int kept = khdays_settings_language_kept();
    memset(&list, 0, sizeof(list));
    memset(rows, 0, sizeof(rows));
    snprintf(console, sizeof(console), "%s (%s)", CONSOLE[now()], NAMES[meant(0)]);
    choice_count = 0;
    for (int l = 0; l <= LAST; ++l) {
        if (l != 0 && khdays_rom_language(l) != l) {
            continue; /* not on this card */
        }
        if (l == kept) {
            list.cursor = choice_count;
        }
        rows[choice_count].label = l == 0 ? console : (char *)NAMES[l];
        choices[choice_count++] = l;
    }
    list.kind = KHDAYS_SCREEN_LIST;
    list.title = LABELS[now()];
    list.layout = layout;
    list.rows = rows;
    list.row_count = choice_count;
    khdays_screens_show(&list, KHDAYS_SCREENS_PORT_MENU, LIST);
}

static void show_note(const char *text, int language)
{
    KhdaysScreen page;
    memset(&page, 0, sizeof(page));
    page.kind = KHDAYS_SCREEN_PAGE;
    page.title = LABELS[language];
    page.text = (char *)text;
    page.layout = layout;
    khdays_screens_show(&page, KHDAYS_SCREENS_PORT_MENU, NOTE);
}

/* The player's answer (screens.c, at the press). */
static void answered(const KhdaysScreenAnswer *a)
{
    int choice;
    if (a->kind == KHDAYS_ANSWER_ENTRY) {
        show_list();
        return;
    }
    if (a->kind != KHDAYS_ANSWER_CHOOSE || a->handle != LIST || a->index < 0 || a->index >= choice_count) {
        return; /* left, or the note read */
    }
    choice = choices[a->index];
    if (choice != khdays_settings_language_kept() && !khdays_settings_language_keep(choice)) {
        show_note(NOT_KEPT[now()], now());
        return;
    }
    if (meant(choice) != now()) {
        show_note(NEXT_START[meant(choice)], meant(choice));
    }
}

/* Its layout's file, looked for on the card itself: the mods' index (core/rom.cpp) is the last start's until some
 * ten minutes in, and does not know a folder copied since. Once, some 20 looks. */
static void find_layout(void)
{
    layout[0] = '\0';
    if (khdays_mods_find("layouts/language/language.txt", layout, (int)sizeof(layout))) {
        return;
    }
    for (int i = 0; i < khdays_mods_started_count(); ++i) {
        const char *mod = khdays_mods_started_path(i);
        FILE *file;
        const int n = mod != NULL ? snprintf(layout, sizeof(layout), "%s/layouts/language/language.txt", mod) : -1;
        if (n > 0 && n < (int)sizeof(layout) && (file = fopen(layout, "rb")) != NULL) {
            fclose(file);
            return;
        }
    }
    layout[0] = '\0';
}

const char *khdays_language_layout(void)
{
    static int looked;
    if (!looked) {
        looked = 1;
        find_layout();
    }
    return layout;
}

void khdays_language_menu_frame(int title_idle)
{
    static int made;
    if (!title_idle) {
        khdays_screens_close_owner(KHDAYS_SCREENS_PORT_MENU); /* the title went on by itself: its film */
        return;
    }
    if (made) {
        return;
    }
    made = 1;
    /* its own small layout (tools/hd/language_layout.py), else the screens' plain look: never the HD room list's,
     * whose font alone is 40 MB */
    khdays_language_layout();
    khdays_log("language: the title's list, its layout %s", layout[0] != '\0' ? layout : "not found (the plain look)");
    khdays_screens_port_menu(LABELS, layout, answered);
}
