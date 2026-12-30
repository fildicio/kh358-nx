/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* runtime/menus/shop.c's kept list (shop_text_keep), the real code cut out by shop_text_test.sh (cut.h), over a small
 * shop: rows of a name, a price and a unit, a description. After any change the canvas is the one a shop without the
 * keeping draws; the same frame again draws nothing; the icons run at each pass. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint32_t u32;
static unsigned char ram[0x40000];
#define KHDAYS_W(r) ((void *)(ram + (u32)(r)))
static int in_ram(u32 a) { return a != 0 && a < sizeof(ram); }
static u32 rd32(u32 a) { u32 v; memcpy(&v, ram + a, 4); return v; }
static unsigned rd8(u32 a) { return ram[a]; }
static void wr32(u32 a, u32 v) { memcpy(ram + a, &v, 4); }
#define STORY_CONTEXT 0x100u
#define MISSION_CONTEXT 0x104u
#define CTX 0x1000u
#define SURF (CTX + 0xc160u)
#define INNER 0x200u
#define PIXELS 0x20000u
#define NAMES 0x10u /* below: strings from 0x18000 */
static int calls, icons, version_ = 0;

/* the game's own, drawing for true: every pixel of a call depends on all of it */
static void ink(int x, int y, int w, int h, u32 v)
{
    ++calls;
    for (int j = y; j < y + h; ++j)
        for (int i = x; i < x + w && i < 256; ++i) {
            const u32 at = PIXELS + (u32)((j / 8 * 32 + i / 8) * 32 + (j & 7) * 4 + (i & 7) / 2);
            ram[at] = (unsigned char)(v == 0 ? 0 : ram[at] * 31u + v);
        }
}
void khdays_impl_Obj_InvokeInnerVtable8(u32 s, int x, int y, int w, int h) { (void)s; ink(x, y, w, h, 0); }
int khdays_impl_Obj_ForwardInnerPayload(u32 s, int x, int y, int c, unsigned short l)
{
    ink(x, y, 6, 12, (u32)(l * 7 + c) + rd32(s + 0x20) | 1u);
    return 7;
}
#define GAME(ov)                                                                                                       \
    void khdays_impl_##ov##_DrawStringShadowed(int s, int text, int x, int y, int style, unsigned int flags)           \
    {                                                                                                                  \
        const uint16_t *t = (const uint16_t *)KHDAYS_W(text);                                                          \
        for (int i = 0; t[i]; ++i) ink(x + i * 6, y, 6, 11, (u32)(t[i] * 5 + style * 3) + flags + rd32((u32)s + 0x20) | 1u); \
    }                                                                                                                  \
    void khdays_impl_##ov##_BuildTable9AndDelegate(int s, unsigned int v, int x, int y, int style)                     \
    {                                                                                                                  \
        ink(x, y, 24, 11, (u32)(v * 9 + (u32)style) + rd32((u32)s + 0x20) | 1u);                                       \
    }                                                                                                                  \
    void khdays_impl_##ov##_ShowShopRows(u32 rows, u32 count, int first);                                              \
    void khdays_impl_##ov##_DrawDescriptionText(u32 text, u32 icon);                                                   \
    void khdays_impl_##ov##_ShopRefreshSelection(void);                                                                \
    void (*khdays_route_##ov##_DrawStringShadowed)(int, int, int, int, int, unsigned int) = khdays_impl_##ov##_DrawStringShadowed; \
    void (*khdays_route_##ov##_BuildTable9AndDelegate)(int, unsigned int, int, int, int) = khdays_impl_##ov##_BuildTable9AndDelegate; \
    void (*khdays_route_##ov##_ShowShopRows)(u32, u32, int) = khdays_impl_##ov##_ShowShopRows;                         \
    void (*khdays_route_##ov##_DrawDescriptionText)(u32, u32) = khdays_impl_##ov##_DrawDescriptionText;                \
    void (*khdays_route_##ov##_ShopRefreshSelection)(void) = khdays_impl_##ov##_ShopRefreshSelection;
void (*khdays_route_Obj_InvokeInnerVtable8)(u32, int, int, int, int) = khdays_impl_Obj_InvokeInnerVtable8;
int (*khdays_route_Obj_ForwardInnerPayload)(u32, int, int, int, unsigned short) = khdays_impl_Obj_ForwardInnerPayload;
GAME(Ov026)
GAME(Ov008)

static struct { u32 text, price; int style; } rows_[12];
static u32 about, unit;
static int first_row, small_font;
#define SHOP(ov)                                                                                                       \
    void khdays_impl_##ov##_ShowShopRows(u32 rows, u32 count, int first)                                               \
    {                                                                                                                  \
        (void)rows;                                                                                                    \
        khdays_route_Obj_InvokeInnerVtable8(SURF, 0x20, 0x18, 0xc0, 0x80);                                             \
        for (int i = 0; i < 8 && first + i < (int)count; ++i) {                                                        \
            const int y = i * 16 + 0x1b;                                                                               \
            ++icons;                                                                                                   \
            khdays_route_##ov##_DrawStringShadowed((int)SURF, (int)rows_[first + i].text, 0x3a, y, rows_[first + i].style, 8); \
            khdays_route_##ov##_BuildTable9AndDelegate((int)SURF, rows_[first + i].price, 0xac, y, rows_[first + i].style); \
            wr32(SURF + 0x20, small_font ? 0x33 : 0x22);                                                               \
            khdays_route_##ov##_DrawStringShadowed((int)SURF, (int)unit, 0xae, y + 2, 2, 8);                           \
            wr32(SURF + 0x20, 0x11);                                                                                   \
        }                                                                                                              \
    }                                                                                                                  \
    void khdays_impl_##ov##_DrawDescriptionText(u32 text, u32 icon)                                                    \
    {                                                                                                                  \
        const uint16_t *t = (const uint16_t *)KHDAYS_W(text);                                                          \
        int x = 8;                                                                                                     \
        (void)icon;                                                                                                    \
        khdays_route_Obj_InvokeInnerVtable8(SURF, 0, 0xa0, 0x100, 0x20);                                               \
        for (; *t; ++t) x += khdays_route_Obj_ForwardInnerPayload(SURF, x, 0xa4, 4, *t);                               \
        ++icons;                                                                                                       \
    }                                                                                                                  \
    void khdays_impl_##ov##_ShopRefreshSelection(void)                                                                 \
    {                                                                                                                  \
        khdays_route_##ov##_ShowShopRows(0x300, 12, first_row);                                                        \
        khdays_route_##ov##_DrawDescriptionText(about, 3);                                                             \
    }
SHOP(Ov026)
SHOP(Ov008)

/* what cut.h names of the port */
#define KHDAYS_SHOP_TEXT_TEST 1
volatile int khdays_hitch_text;
uint64_t khdays_hitch_now_us(void) { return 0; }
void khdays_hitch_add_us(int w, uint64_t u) { (void)w; (void)u; }
void khdays_hitch_count(int w) { (void)w; }
void log_present(const char *f, ...) { (void)f; }
#include "cut.h"

static u32 string(int n, const char *s)
{
    const u32 at = 0x18000u + (u32)n * 128u;
    int i = 0;
    for (; s[i]; ++i) { ram[at + i * 2] = (unsigned char)s[i]; ram[at + i * 2 + 1] = 0; }
    ram[at + i * 2] = ram[at + i * 2 + 1] = 0;
    return at;
}
static int bad;
static void frame(const char *what, int mission, int want_drawn)
{
    static unsigned char kept[0x6000];
    void (*refresh)(void) = mission ? khdays_route_Ov008_ShopRefreshSelection : khdays_route_Ov026_ShopRefreshSelection;
    unsigned char before[0x6000];
    int drew;
    memcpy(before, ram + PIXELS, sizeof(before));
    calls = icons = 0;
    refresh();
    drew = calls;
    if (icons < 9) { printf("%s: %d icons\n", what, icons); bad = 1; }
    if ((drew != 0) != want_drawn) { printf("%s: %d drawings\n", what, drew); bad = 1; }
    memcpy(kept, ram + PIXELS, sizeof(kept));
    memcpy(ram + PIXELS, before, sizeof(before));
    khdays_shop_text_keep = 0;
    refresh(); /* the DS's way */
    khdays_shop_text_keep = 1;
    if (memcmp(kept, ram + PIXELS, sizeof(kept))) { printf("%s: another picture\n", what); bad = 1; }
}
int main(void)
{
    wr32(STORY_CONTEXT, CTX); wr32(MISSION_CONTEXT, CTX);
    wr32(SURF + 0x18, INNER); wr32(SURF + 0x20, 0x11);
    wr32(INNER + 8, PIXELS); wr32(INNER + 12, 32); wr32(INNER + 16, 24); ram[INNER + 20] = 4; wr32(INNER + 24, 32);
    for (int i = 0; i < 12; ++i) { char n[24]; snprintf(n, sizeof(n), "Item %d", i); rows_[i].text = string(i, n); rows_[i].price = 100u + (u32)i; rows_[i].style = 4; }
    about = string(20, "A panel."); unit = string(21, "M");
    time_list();
    for (int m = 0; m < 2; ++m) {
        kept_forget();
        frame("the first", m, 1); frame("the same", m, 0); frame("the same again", m, 0);
        about = string(22, "Another one."); frame("the description", m, 1); frame("after it", m, 0);
        string(22, "Another ome."); frame("a letter in place", m, 1); frame("after it", m, 0);
        rows_[3].style = 6; frame("a price too high", m, 1); frame("after it", m, 0);
        rows_[2].price = 7; frame("a price", m, 1); string(4, "Item X"); frame("a name in place", m, 1);
        first_row = 2; frame("a scroll", m, 1); frame("after it", m, 0);
        small_font ^= 1; frame("a font", m, 1); frame("after it", m, 0);
        ram[PIXELS + 32 * 32 * 6 + 200] ^= 0x10; frame("the canvas's rows written by another", m, 1); frame("after it", m, 0);
        ram[PIXELS + 32 * 32 * 21 + 9] ^= 0x10; frame("the canvas's description written", m, 1); frame("after it", m, 0);
        kept_forget(); frame("another step between", m, 1);
        first_row = 0; rows_[3].style = 4; rows_[2].price = 102; string(4, "Item 4"); about = string(20, "A panel."); frame("back", m, 1);
    }
    if (!bad) printf("shop_text_test: the list drawn when a word, a price, a font or its canvas changed, kept otherwise\n");
    return bad;
}
