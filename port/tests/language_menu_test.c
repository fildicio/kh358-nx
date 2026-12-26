/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* The title's language list (runtime/menus/language_menu.c) with the real screens.c, the presses as input.c gives them;
 * the file it is kept in (host/switch/profile_switch.c's part, cut out by the script); a window's thread reading all
 * the while. Built and run by tools/tests/language_menu_test.sh. */
#include "../host/app/files.h"
#include "../host/screens/ui_text.h"
#include "../runtime/menus/language_menu.h"
#include "../runtime/scripts/screens.h"

#include <SDL3/SDL.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint64_t u64;
static int fails, checks;
#define CHECK(c) (++checks, (c) ? 0 : (++fails, printf("FAIL line %d: %s\n", __LINE__, #c)))
enum { A = 1, B = 2, UP = 0x40, DOWN = 0x80, Y = 0x800 };

/* --- the console and the card --- */
static char file[256];
static long file_size = -1; /* -1: none */
static int card_fails, writes;
static u64 console_code;
static int set_fails;
long khdays_host_read_file(const char *path, void *data, size_t room)
{
    (void)path;
    if (file_size < 0) return -1;
    {
        const size_t n = (size_t)file_size < room ? (size_t)file_size : room;
        memcpy(data, file, n);
        return (long)n;
    }
}
int khdays_host_write_file_atomic(const char *path, const void *data, size_t size)
{
    CHECK(strcmp(path, "sdmc:/switch/khdays/language.txt") == 0);
    if (card_fails) return 0;
    memcpy(file, data, size);
    file_size = (long)size;
    ++writes;
    return 1;
}
void log_present(const char *format, ...)
{
    char line[400];
    va_list v;
    va_start(v, format);
    vsnprintf(line, sizeof(line), format, v);
    va_end(v);
}
#define R_SUCCEEDED(r) ((r) == 0)
static int setInitialize(void) { return set_fails; }
static void setExit(void) {}
static int setGetSystemLanguage(u64 *c) { *c = console_code; return 0; }
static int appletGetDesiredLanguage(u64 *c) { *c = console_code; return 0; }
static const char *const codes5[] = {"system", "en", "fr", "de", "it", "es"};
const char *khdays_language_code(int l) { return codes5[l >= 0 && l <= 5 ? l : 0]; }
int khdays_language_from_code(const char *c)
{
    for (int l = 1; c != NULL && l <= 5; ++l)
        if (strncasecmp(c, codes5[l], 2) == 0) return l;
    return 0;
}
#include KEPT /* the two statics and the five functions, `static int cached`, `console` made resettable */

static int us_card;
int khdays_rom_language(int l) { return us_card && l != 1 && l != 2 ? 1 : l; }
void khdays_log(const char *format, ...) { (void)format; }
static const char *found;
/* LANGUAGE_MOD: a mod whose folder the kept index does not know (copied since the last start) */
static char want_layout[1100];
int khdays_mods_started_count(void) { return 3; }
const char *khdays_mods_started_path(int i) { return i == 0 ? NULL : i == 1 ? "/nowhere" : getenv("LANGUAGE_MOD"); }
int khdays_mods_find(const char *relative, char *path, int size)
{
    CHECK(strcmp(relative, "layouts/language/language.txt") == 0);
    if (found == NULL) return 0;
    snprintf(path, (size_t)size, "%s", found);
    return 1;
}

/* --- the game's thread --- */
static int idle = 1;
static uint16_t frame(uint16_t b)
{
    khdays_language_menu_frame(idle);
    return khdays_screens_shown() == 0 && khdays_screens_entry_count() == 0
               ? b : khdays_screens_buttons(b, idle, khdays_settings_game_language());
}
static uint16_t tap(uint16_t b) { const uint16_t got = frame(b); frame(0); return got; }
static int kind(void) { return khdays_screens_current()->kind; }
static void start_game(const char *text)
{
    language_kept = -1; cached = 0; console = 0;
    if (text != NULL) { file_size = (long)strlen(text); memcpy(file, text, (size_t)file_size); }
    while (khdays_screens_shown() != 0) tap(B);
}

static _Atomic int stop;
static int SDLCALL window(void *unused)
{
    unsigned long sum = 0;
    (void)unused;
    while (!stop) {
        khdays_screens_lock();
        {
            const KhdaysScreen *s = khdays_screens_current();
            const char *p = khdays_screens_prompt(), *l = khdays_screens_prompt_layout();
            sum += (p ? strlen(p) : 0) + (l ? strlen(l) : 0) + (s->title ? strlen(s->title) : 0);
            for (int i = 0; i < s->row_count; ++i) sum += strlen(s->rows[i].label);
            if (s->text) sum += strlen(s->text);
        }
        khdays_screens_unlock();
    }
    return (int)(sum & 1);
}

int main(void)
{
    if (getenv("LANGUAGE_MOD") != NULL)
        snprintf(want_layout, sizeof(want_layout), "%s/layouts/language/language.txt", getenv("LANGUAGE_MOD"));

    SDL_Thread *t;
    khdays_screens_init();
    /* what the file says */
    static const struct { const char *text; int kept; } said[] = {
        {"it\n", 4}, {"es", 5}, {"en\r\n", 1}, {"fr\n", 2}, {"de", 3}, {"console\n", 0}, {"", 1}, {"xx", 1}, {"italian", 1},
        {"\xef\xbb\xbfit", 1}, {"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", 1}, {"0", 1}, {"IT", 1}, {"\0", 1}};
    file_size = -1; start_game(NULL);
    console_code = 0x0074692d5449ull; /* anything */
    CHECK(khdays_settings_language_kept() == 1 && khdays_settings_game_language() == 1); /* none: English as ever */
    for (size_t i = 0; i < sizeof(said) / sizeof(*said); ++i) {
        start_game(said[i].text);
        if (khdays_settings_language_kept() != said[i].kept) printf("  \"%s\" -> %d\n", said[i].text, khdays_settings_language_kept());
        CHECK(khdays_settings_language_kept() == said[i].kept);
    }
    /* the console's codes, as libnx gives them: the letters in a word */
    static const struct { char code[9]; int l; } consoles[] = {
        {"it", 4}, {"fr", 2}, {"fr-CA", 2}, {"de", 3}, {"es", 5}, {"es-419", 5}, {"en-US", 1}, {"en-GB", 1}, {"ja", 1},
        {"pt-BR", 1}, {"ru", 1}, {"", 1}};
    for (int f = 0; f < 2; ++f)
        for (size_t i = 0; i < sizeof(consoles) / sizeof(*consoles); ++i) {
            set_fails = f; start_game("console");
            memcpy(&console_code, consoles[i].code, 8);
            CHECK(khdays_settings_game_language() == consoles[i].l);
        }
    set_fails = 0;
    memcpy(&console_code, "it\0\0\0\0\0", 8);

    t = SDL_CreateThread(window, "window", NULL);
    /* the prompt, off the title and on it */
    file_size = -1; start_game(NULL); idle = 0;
    CHECK(tap(Y) == Y && tap(A) == A && khdays_screens_entry_count() == 0); /* nothing off the title: the buttons are the game's */
    idle = 1; frame(0);
    CHECK(khdays_screens_entry_count() == 1 && strcmp(khdays_screens_prompt(), "Language") == 0);
    CHECK(strcmp(khdays_screens_prompt_layout(), want_layout) == 0); /* no layout file: plain, never the 40 MB one */
    CHECK(tap(A) == A && tap(UP) == UP && tap(DOWN) == DOWN && tap(B) == B && kind() == 0); /* the title's own menu untouched */
    /* the list opens; the game gets nothing */
    CHECK(tap(Y) == 0 && kind() == KHDAYS_SCREEN_LIST && khdays_screens_current()->row_count == 6);
    CHECK(khdays_screens_current()->cursor == 1); /* on English */
    CHECK(strcmp(khdays_screens_current()->rows[0].label, "Same as the console (Italiano)") == 0);
    CHECK(strcmp(khdays_screens_current()->layout, want_layout) == 0);
    CHECK(tap(DOWN) == 0 && tap(UP) == 0 && tap(UP) == 0 && khdays_screens_current()->cursor == 0);
    CHECK(tap(UP) == 0 && khdays_screens_current()->cursor == 5); /* round */
    /* B: nothing kept, and B is not the title's until let go */
    CHECK(frame(B) == 0 && kind() == 0 && frame(B) == 0 && frame(0) == 0 && frame(B) == B && frame(0) == 0 && writes == 0);
    /* the same one again: closed, nothing written */
    tap(Y); CHECK(frame(A) == 0 && frame(A) == 0 && kind() == 0 && writes == 0); frame(0);
    /* Italian: kept, the note in Italian, the running game still English */
    tap(Y); tap(DOWN); tap(DOWN); tap(DOWN);
    CHECK(frame(A) == 0 && kind() == KHDAYS_SCREEN_PAGE && strstr(khdays_screens_current()->text, "italiano") != NULL);
    CHECK(frame(A) == 0 && kind() == KHDAYS_SCREEN_PAGE); /* the A held does not close it */
    CHECK(frame(0) == 0 && frame(A) == 0 && kind() == 0 && frame(A) == 0 && frame(0) == 0);
    CHECK(writes == 1 && file_size == 3 && memcmp(file, "it\n", 3) == 0);
    CHECK(khdays_settings_game_language() == 1 && khdays_settings_language_kept() == 4);
    tap(Y); CHECK(khdays_screens_current()->cursor == 4); /* where it is now */
    tap(UP); tap(UP); tap(UP); CHECK(tap(A) == 0 && kind() == 0 && writes == 2); /* back to English: no note needed */
    start_game("it\n"); frame(0);
    CHECK(khdays_settings_game_language() == 4 && strcmp(khdays_screens_prompt(), "Lingua") == 0);
    tap(Y); tap(UP); tap(UP); tap(UP); tap(UP);
    CHECK(tap(A) == 0 && kind() == 0 && memcmp(file, "console\n", 8) == 0); /* the console's is Italian too: no note */
    /* the card full or gone */
    start_game("en"); card_fails = 1; tap(Y); tap(DOWN);
    CHECK(tap(A) == 0 && kind() == KHDAYS_SCREEN_PAGE && strstr(khdays_screens_current()->text, "SD") != NULL);
    CHECK(khdays_settings_language_kept() == 1); tap(B); card_fails = 0;
    /* Y with A in one frame: the list opens and the title does not get the A */
    CHECK(frame(Y | A) == 0 && kind() == KHDAYS_SCREEN_LIST && frame(Y | A) == 0 && kind() == KHDAYS_SCREEN_LIST);
    CHECK(frame(0) == 0); tap(B);
    /* the title goes on by itself (its film): the list goes with it, the held button not the film's */
    tap(Y); idle = 0; CHECK(frame(A) == 0 || kind() == 0); CHECK(kind() == 0 && khdays_screens_prompt() == NULL);
    frame(0); CHECK(frame(A) == A); frame(0); idle = 1; frame(0); CHECK(khdays_screens_entry_count() == 1);
    /* the US card: English and French */
    us_card = 1; start_game("de"); tap(Y);
    CHECK(khdays_screens_current()->row_count == 3 && strcmp(khdays_screens_current()->rows[2].label, "Français") == 0); tap(B); us_card = 0;
    /* a mod's own entry beside it: the mods' list has both, and ours still opens */
    {
        static char *const other[6] = {(char *)"Endless"};
        KhdaysScreenAnswer a;
        start_game("en"); khdays_screens_add_entry(7, 1, other); frame(0);
        CHECK(khdays_screens_prompt_layout() == NULL && strcmp(khdays_screens_prompt(), "") == 0);
        tap(Y); CHECK(khdays_screens_current()->row_count == 2); tap(A);
        CHECK(kind() == KHDAYS_SCREEN_LIST && khdays_screens_current()->row_count == 6 && !khdays_screens_take(&a)); tap(B);
        tap(Y); tap(DOWN); tap(A); CHECK(khdays_screens_take(&a) && a.owner == 7 && a.kind == KHDAYS_ANSWER_ENTRY);
        khdays_screens_forget_owner(7); frame(0); CHECK(khdays_screens_entry_count() == 1);
    }
    /* anything pressed, for a long while */
    srand(5);
    for (int i = 0; i < 300000; ++i) {
        if (rand() % 400 == 0) idle = !idle;
        if (rand() % 5000 == 0) card_fails = !card_fails;
        frame((uint16_t)(rand() % 3 ? 0 : (rand() & (A | B | UP | DOWN | Y))));
        if (!idle && kind() != 0) { CHECK(0); break; }
    }
    stop = 1; SDL_WaitThread(t, NULL);
    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "PASS", checks, fails);
    return fails != 0;
}
