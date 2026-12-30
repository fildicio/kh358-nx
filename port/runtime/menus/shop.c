/* The Moogle Shop (shop.h): the story's (ov026) and Mission Mode's (ov008, the same code) read while its object
 * runs. Its context's fields: docs/MENU_OVERHAUL.md, "The Moogle Shop". */
#include "shop.h"

#include "../core/io.h"
#include "../core/session_log.h"
#include "../core/game_memory.h"
#include "../mods/installed.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

extern int GetLanguage(void);
int khdays_language_wanted(void); /* language.c */
u32 khdays_events_vblank_count(void);
int khdays_overlay_loaded(int id); /* overlays.c */

#define STORY_CONTEXT 0x02091368u   /* data_ov026_02091368 */
#define MISSION_CONTEXT 0x02090facu /* data_ov008_02090fac */
#define GAME_STATE 0x0204be18u
#define MUNNY 0x8u
#define HEARTS 0xcu
#define TAB 0xc250u
#define MUNNY_CHANGE 0xc31cu
#define HEARTS_CHANGE 0xc320u
#define CURSOR 0xc3b0u
#define QUANTITY_STAGE 0xc4e4u
#define QUANTITY_CHOICE 0xc4e7u
#define RECIPE 0xc51cu
#define SYNTHESIS_STAGE 0xc534u
#define SYNTHESIS_CHOICE 0xc53cu
#define SYNTHESIS_OFFERED 0xc5f0u
#define REDEEM_OFFERED 0xc5f4u
#define MODEL 0xbff0u
#define MODEL_FLAGS 0x00u
#define MODEL_TURN 0x7cu
#define MODEL_REBUILD 0x20u
#define SEEN_FRAMES 8u /* the shop gone when none of its steps ran so long */
#define OV_SHOP 26
#define OV_CAMP 8

/* the shop's steps: each overlay's own function for each */
#define SHOP_STEPS(X)                                                                                                  \
    X(EnterSelectionScreen, KHDAYS_SHOP_OPENING)                                                                       \
    X(SelectionFadeInTick, KHDAYS_SHOP_OPENING)                                                                        \
    X(ShopEnterTabSelectWhenReady, KHDAYS_SHOP_MENU)                                                                   \
    X(ShopTabSelectTick, KHDAYS_SHOP_MENU)                                                                             \
    X(ShopFadeOutThenConfirm, KHDAYS_SHOP_TO_LIST)                                                                     \
    X(ConfirmSelection, KHDAYS_SHOP_TO_LIST)                                                                           \
    X(RebuildTabList, KHDAYS_SHOP_LIST) /* (also after a dialog: the list stays) */                                    \
    X(SelectionIdleTick, KHDAYS_SHOP_LIST)                                                                             \
    X(ShopListInput, KHDAYS_SHOP_LIST)                                                                                 \
    X(ShopFadeOutThenSelection, KHDAYS_SHOP_FROM_LIST)                                                                 \
    X(SelectionTick, KHDAYS_SHOP_FROM_LIST)                                                                            \
    X(EnterDetailView, KHDAYS_SHOP_QUANTITY)                                                                           \
    X(Shop_QuantityDialogTick, KHDAYS_SHOP_QUANTITY)                                                                   \
    X(ResetPanelAndRebuildTabs, KHDAYS_SHOP_LIST)                                                                      \
    X(ShopOpenDetailStep, KHDAYS_SHOP_SYNTHESIS)                                                                       \
    X(ShopDetailConfirmTick, KHDAYS_SHOP_SYNTHESIS)                                                                    \
    X(Shop_ReturnToList, KHDAYS_SHOP_LIST)                                                                             \
    X(Shop_OpenBuy, KHDAYS_SHOP_REWARD)                                                                                \
    X(Shop_WaitDialogClose, KHDAYS_SHOP_REWARD)                                                                        \
    X(ShopConfirmPurchase, KHDAYS_SHOP_REWARD)                                                                         \
    X(CommitSelection, KHDAYS_SHOP_REWARD)                                                                             \
    X(FadeToBlackStep, KHDAYS_SHOP_CLOSING)

#define DECLARE(name, step)                                                                                            \
    extern void Ov026_##name(void);                                                                                    \
    extern void Ov008_##name(void);
SHOP_STEPS(DECLARE)
#undef DECLARE

static const struct {
    void (*story)(void), (*mission)(void);
    int step;
} STEPS[] = {
#define ENTRY(name, step) {Ov026_##name, Ov008_##name, step},
    SHOP_STEPS(ENTRY)
#undef ENTRY
};

static SRWLOCK lock = SRWLOCK_INIT;
static KhdaysShopView shown;
static int seen;
static u32 seen_at;
static volatile LONG turn_milli; /* thousandths of a degree: the shop's screen sets it (host) */
static int turned;               /* the moogle turned at this visit: put back when the turn is 0 */
static int restore = -1;         /* the menu's option to put the cursor back on (the list just left), -1 none */

static int in_ram(u32 address)
{
    return khdays_game_ram(address);
}

/* A screen's master brightness: -16 black .. 16 white. */
static int16_t brightness(u32 reg)
{
    const u16 bright = IO16(reg);
    const int mode = bright >> 14, factor = (bright & 0x1f) > 16 ? 16 : bright & 0x1f;
    return (int16_t)(mode == 1 ? factor : mode == 2 ? -factor : 0);
}

void khdays_shop_set_turn(float degrees)
{
    InterlockedExchange(&turn_milli, (LONG)lroundf(degrees * 1000.0f));
}

/* The moogle turned to the viewer's left: its angle about Y written each frame, its rotation made again
 * from it at its next draw (Scene_DrawNode: MTX_RotY33; nothing in the shop writes it after its load:
 * 0, facing the camera). In the NitroSDK's row vectors a model's front (+Z, the camera's side) goes to
 * (sin, 0, cos): to the left is a negative angle. A turn of 0 puts it back (the two screens' shop). */
static void turn_moogle(u32 ctx)
{
    const u32 model = ctx + MODEL;
    const int angle = (int)lroundf(-(float)turn_milli / 1000.0f * 65536.0f / 360.0f);
    const u16 want = (u16)(angle & 0xffff);
    if (rd16(model + MODEL_TURN) != want) {
        wr16(model + MODEL_TURN, want);
        wr16(model + MODEL_FLAGS, (u16)(rd16(model + MODEL_FLAGS) | MODEL_REBUILD));
    }
}

#ifdef KHDAYS_SWITCH
/* The list's drawing timed for hitch_text's line, and its words kept while they are the same (shop_text.h; setting
 * shop_text_keep): the generated code's routes (references/emit.py) go through these once the shop first runs. */
#include "../../ui/hitch_text.h"
#include "shop_text.h"

extern void log_present(const char *format, ...);
volatile int khdays_shop_text_keep = 1; /* profile_switch.c */

#define SURFACE 0xc160u      /* the list's text surface in the shop's context */
#define SURFACE_CANVAS 0x18u /* its object: the canvas is 8 bytes in */
#define SURFACE_FONT 0x20u
#define TEXT_MOST 512u

static _Thread_local int dry; /* this thread's drawing only says what it would write */
static _Thread_local uint64_t dry_hash;
static ShopTextKeep rows_kept, about_kept;
static unsigned text_kept, text_drawn;

extern void (*khdays_route_Obj_InvokeInnerVtable8)(u32 surface, int x, int y, int w, int h);
extern void khdays_impl_Obj_InvokeInnerVtable8(u32 surface, int x, int y, int w, int h);
extern int (*khdays_route_Obj_ForwardInnerPayload)(u32 surface, int x, int y, int colour, unsigned short letter);
extern int khdays_impl_Obj_ForwardInnerPayload(u32 surface, int x, int y, int colour, unsigned short letter);

static void dry_five(u32 a, u32 b, u32 c, u32 d, u32 e)
{
    dry_hash = shop_text_put(shop_text_put(shop_text_put(shop_text_put(shop_text_put(dry_hash, a), b), c), d), e);
}

static void dry_font(u32 surface)
{
    dry_hash = shop_text_put(dry_hash, in_ram(surface + SURFACE_FONT) ? rd32(surface + SURFACE_FONT) : 0);
}

static void kept_clear(u32 surface, int x, int y, int w, int h)
{
    if (!dry) {
        khdays_impl_Obj_InvokeInnerVtable8(surface, x, y, w, h);
        return;
    }
    dry_five(surface, (u32)x, (u32)y, (u32)w, (u32)h);
}

static int kept_letter(u32 surface, int x, int y, int colour, unsigned short letter)
{
    if (!dry)
        return khdays_impl_Obj_ForwardInnerPayload(surface, x, y, colour, letter);
    dry_five(surface, (u32)x, (u32)y, (u32)colour, letter);
    dry_font(surface);
    return 1; /* (the pen: the letters' own widths follow from the letters and the font) */
}

/* The rows' strings and prices: each overlay's own */
#define KEPT_ROWS(ov)                                                                                                  \
    extern void (*khdays_route_##ov##_DrawStringShadowed)(int, int, int, int, int, unsigned int);                       \
    extern void khdays_impl_##ov##_DrawStringShadowed(int, int, int, int, int, unsigned int);                           \
    extern void (*khdays_route_##ov##_BuildTable9AndDelegate)(int, unsigned int, int, int, int);                        \
    extern void khdays_impl_##ov##_BuildTable9AndDelegate(int, unsigned int, int, int, int);                            \
    static void kept_string_##ov(int surface, int text, int x, int y, int style, unsigned int flags)                    \
    {                                                                                                                  \
        if (!dry) {                                                                                                    \
            khdays_impl_##ov##_DrawStringShadowed(surface, text, x, y, style, flags);                                   \
            return;                                                                                                    \
        }                                                                                                              \
        dry_five((u32)surface, (u32)x, (u32)y, (u32)style, flags);                                                     \
        dry_font((u32)surface);                                                                                        \
        dry_hash = shop_text_string(dry_hash,                                                                          \
                                    in_ram((u32)text) && in_ram((u32)text + TEXT_MOST * 2u)                            \
                                        ? (const uint16_t *)KHDAYS_W((u32)text) : NULL, TEXT_MOST);                    \
        dry_hash = shop_text_put(dry_hash, (u32)text);                                                                 \
    }                                                                                                                  \
    static void kept_number_##ov(int surface, unsigned int value, int x, int y, int style)                             \
    {                                                                                                                  \
        if (!dry) {                                                                                                    \
            khdays_impl_##ov##_BuildTable9AndDelegate(surface, value, x, y, style);                                     \
            return;                                                                                                    \
        }                                                                                                              \
        dry_five((u32)surface, value, (u32)x, (u32)y, (u32)style);                                                     \
        dry_font((u32)surface);                                                                                        \
    }
KEPT_ROWS(Ov026)
KEPT_ROWS(Ov008)

/* The canvas's lines of characters from `top` to `bottom` (pixels): NNSG2dCharCanvas (ui/text.c's DsCanvas). */
static const void *canvas_lines(u32 ctx, int top, int bottom, uint32_t *bytes)
{
    const u32 surface = ctx + SURFACE;
    u32 canvas, base, from, line;
    *bytes = 0;
    if (!in_ram(ctx) || !in_ram(surface + SURFACE_FONT))
        return NULL;
    canvas = rd32(surface + SURFACE_CANVAS);
    if (!in_ram(canvas) || !in_ram(canvas + 0x20u))
        return NULL;
    canvas += 8u;
    base = rd32(canvas);
    if (rd8(canvas + 0xcu) != 4 && rd8(canvas + 0xcu) != 8)
        return NULL;
    line = rd32(canvas + 0x10u) * 8u * rd8(canvas + 0xcu);
    if (line == 0 || line > 4096u || rd32(canvas + 8u) * 8u < (u32)bottom)
        return NULL;
    from = base + line * (u32)(top / 8);
    *bytes = line * (u32)((bottom - top) / 8);
    if (!in_ram(from) || !in_ram(from + *bytes - 1u)) {
        *bytes = 0;
        return NULL;
    }
    return KHDAYS_W(from);
}

/* Before a drawing: 1 when a dry run left nothing to draw. After it: what it left (`hash`). */
static uint64_t kept_hash(void)
{
    return dry_hash;
}
static int kept_same(ShopTextKeep *k, uint64_t hash, u32 ctx, int top, int bottom)
{
    uint32_t bytes;
    const void *pixels = canvas_lines(ctx, top, bottom, &bytes);
    if (pixels == NULL || !shop_text_same(k, hash, pixels, bytes))
        return 0;
    ++text_kept;
    return 1;
}
static void kept_drawn(ShopTextKeep *k, uint64_t hash, u32 ctx, int top, int bottom)
{
    uint32_t bytes;
    const void *pixels = canvas_lines(ctx, top, bottom, &bytes);
    shop_text_drawn(k, hash, pixels, bytes);
    ++text_drawn;
}

/* any other step of the shop (its fades, dialogs, tabs): the next list drawn whole */
static void kept_forget(void)
{
    if (text_kept + text_drawn != 0)
        log_present("shop_text_keep: %u of the list's drawings kept, %u drawn", text_kept, text_drawn);
    text_kept = text_drawn = 0;
    rows_kept.valid = about_kept.valid = 0;
}

#define TIMED(name, timer, arguments, call, keep, ctx, top, bottom)                                                    \
    extern void(*khdays_route_##name) arguments;                                                                      \
    extern void khdays_impl_##name arguments;                                                                         \
    static void timed_##name arguments                                                                                \
    {                                                                                                                  \
        const uint64_t from = khdays_hitch_now_us();                                                                   \
        if (khdays_shop_text_keep) {                                                                                   \
            uint64_t hash;                                                                                             \
            dry = 1;                                                                                                   \
            dry_hash = 1;                                                                                              \
            khdays_impl_##name call;                                                                                   \
            dry = 0;                                                                                                   \
            hash = kept_hash();                                                                                        \
            if (!kept_same(keep, hash, rd32(ctx), top, bottom)) {                                                      \
                khdays_impl_##name call;                                                                               \
                kept_drawn(keep, hash, rd32(ctx), top, bottom);                                                        \
            }                                                                                                          \
        } else {                                                                                                       \
            khdays_impl_##name call;                                                                                   \
        }                                                                                                              \
        khdays_hitch_add_us(timer, khdays_hitch_now_us() - from);                                                      \
    }
#define TIMED_LIST(ov, ctx)                                                                                            \
    TIMED(ov##_ShowShopRows, KHT_MS_SHOP_ROWS, (u32 rows, u32 count, int first), (rows, count, first), &rows_kept,     \
          ctx, 0x18, 0xa0)                                                                                             \
    TIMED(ov##_DrawDescriptionText, KHT_MS_SHOP_ABOUT, (u32 text, u32 icon), (text, icon), &about_kept, ctx, 0xa0,     \
          0xc0)                                                                                                        \
    extern void (*khdays_route_##ov##_ShopRefreshSelection)(void);                                                     \
    extern void khdays_impl_##ov##_ShopRefreshSelection(void);                                                         \
    static void timed_##ov##_ShopRefreshSelection(void)                                                                \
    {                                                                                                                  \
        const uint64_t from = khdays_hitch_now_us();                                                                   \
        khdays_impl_##ov##_ShopRefreshSelection();                                                                     \
        khdays_hitch_add_us(KHT_MS_SHOP, khdays_hitch_now_us() - from);                                                \
        khdays_hitch_count(KHT_SHOP);                                                                                  \
    }
TIMED_LIST(Ov026, STORY_CONTEXT)
TIMED_LIST(Ov008, MISSION_CONTEXT)

#define ROUTE(name, to)                                                                                                \
    if (khdays_route_##name == khdays_impl_##name)                                                                    \
        khdays_route_##name = to;
#define ROUTE_LIST(ov)                                                                                                 \
    ROUTE(ov##_DrawStringShadowed, kept_string_##ov)                                                                   \
    ROUTE(ov##_BuildTable9AndDelegate, kept_number_##ov)                                                               \
    ROUTE(ov##_ShowShopRows, timed_##ov##_ShowShopRows)                                                                \
    ROUTE(ov##_DrawDescriptionText, timed_##ov##_DrawDescriptionText)                                                  \
    ROUTE(ov##_ShopRefreshSelection, timed_##ov##_ShopRefreshSelection)

static void time_list(void)
{
    static int done;
    if (done)
        return;
    done = 1;
    ROUTE(Obj_InvokeInnerVtable8, kept_clear)
    ROUTE(Obj_ForwardInnerPayload, kept_letter)
    /* a drawing kept must have had every call of it dry: the four or none */
    if (khdays_route_Obj_InvokeInnerVtable8 != kept_clear || khdays_route_Obj_ForwardInnerPayload != kept_letter)
        khdays_shop_text_keep = 0;
    ROUTE_LIST(Ov026)
    ROUTE_LIST(Ov008)
    if (khdays_route_Ov026_DrawStringShadowed != kept_string_Ov026 ||
        khdays_route_Ov026_BuildTable9AndDelegate != kept_number_Ov026 ||
        khdays_route_Ov008_DrawStringShadowed != kept_string_Ov008 ||
        khdays_route_Ov008_BuildTable9AndDelegate != kept_number_Ov008)
        khdays_shop_text_keep = 0;
}
#endif

void khdays_shop_update_ran(uintptr_t update)
{
    KhdaysShopView v;
    int step = KHDAYS_SHOP_NONE, mission = 0;
    u32 ctx, game;
    for (size_t i = 0; i < sizeof(STEPS) / sizeof(STEPS[0]); ++i) {
        if (update == (uintptr_t)STEPS[i].story && khdays_overlay_loaded(OV_SHOP)) {
            step = STEPS[i].step;
            break;
        }
        if (update == (uintptr_t)STEPS[i].mission && khdays_overlay_loaded(OV_CAMP)) {
            step = STEPS[i].step;
            mission = 1;
            break;
        }
    }
    if (step == KHDAYS_SHOP_NONE) {
        if (seen && khdays_events_vblank_count() - seen_at > SEEN_FRAMES) {
            seen = 0;
            AcquireSRWLockExclusive(&lock);
            shown.shown = 0;
            ++shown.serial;
            ReleaseSRWLockExclusive(&lock);
        }
        return;
    }
#ifdef KHDAYS_SWITCH
    time_list();
    if (update != (uintptr_t)Ov026_ShopListInput && update != (uintptr_t)Ov008_ShopListInput)
        kept_forget();
#endif
    ctx = rd32(mission ? MISSION_CONTEXT : STORY_CONTEXT);
    game = rd32(GAME_STATE);
    if (!in_ram(ctx) || !in_ram(ctx + 0xc600u)) {
        return;
    }
    if (!seen) {
        restore = -1;
    }
    /* the Menu Overhaul's cursor memory: back from a list, the menu's cursor on its option again (the game's
     * EnterSelectionScreen puts it on Buy: InitFilterRows), through the fade in and the menu's first frame */
    if (!khdays_mod_installed(KHDAYS_MOD_MENU_OVERHAUL)) {
        restore = -1;
    } else if (step == KHDAYS_SHOP_FROM_LIST) {
        const int tab = (int)rd32(ctx + TAB);
        restore = tab >= 0 && tab < 4 ? tab : -1;
    } else if (restore >= 0 && (step == KHDAYS_SHOP_OPENING || step == KHDAYS_SHOP_MENU)) {
        const int offered = (restore != KHDAYS_SHOP_SYNTHESIZE || rd32(ctx + SYNTHESIS_OFFERED) != 0) &&
                            (restore != KHDAYS_SHOP_REDEEM || rd32(ctx + REDEEM_OFFERED) != 0);
        if (offered) {
            wr32(ctx + CURSOR, (u32)restore);
        }
        if (step == KHDAYS_SHOP_MENU) {
            restore = -1;
        }
    } else if (step != KHDAYS_SHOP_OPENING) {
        restore = -1;
    }
    memset(&v, 0, sizeof(v));
    v.shown = 1;
    v.mission = mission;
    v.step = step;
    v.cursor = (int)rd32(ctx + CURSOR);
    v.options[KHDAYS_SHOP_BUY] = v.options[KHDAYS_SHOP_SELL] = v.options[KHDAYS_SHOP_EXIT] = 1;
    v.options[KHDAYS_SHOP_SYNTHESIZE] = rd32(ctx + SYNTHESIS_OFFERED) != 0;
    v.options[KHDAYS_SHOP_REDEEM] = rd32(ctx + REDEEM_OFFERED) != 0;
    v.tab = (int)rd32(ctx + TAB);
    v.quantity_stage = (int16_t)rd16(ctx + QUANTITY_STAGE);
    v.quantity_choice = rd8(ctx + QUANTITY_CHOICE);
    v.synthesis_stage = (int16_t)rd16(ctx + SYNTHESIS_STAGE);
    v.synthesis_choice = (int)rd32(ctx + SYNTHESIS_CHOICE);
    v.recipe = v.tab == KHDAYS_SHOP_SYNTHESIZE && rd32(ctx + RECIPE) != 0;
    if (in_ram(game)) {
        v.munny = rd32(game + MUNNY);
        v.hearts = rd32(game + HEARTS);
    }
    v.munny_change = (int32_t)rd32(ctx + MUNNY_CHANGE);
    v.hearts_change = (int32_t)rd32(ctx + HEARTS_CHANGE);
    v.language = khdays_language_wanted() != 0 ? khdays_language_wanted() : GetLanguage();
    v.master_upper = brightness(0x006c);
    v.master_lower = brightness(0x106c);
    if (!seen) {
        turned = 0;
    }
    if (turn_milli != 0 || turned) {
        turn_moogle(ctx);
        turned = turn_milli != 0;
    }
    if (!seen || shown.step != step) {
        khdays_log("shop: %s, step %d, cursor %d, tab %d", mission ? "ov008" : "ov026", step, v.cursor, v.tab);
    }
    seen = 1;
    seen_at = khdays_events_vblank_count();
    AcquireSRWLockExclusive(&lock);
    v.serial = shown.serial + 1u;
    shown = v;
    ReleaseSRWLockExclusive(&lock);
}

void khdays_shop_view(KhdaysShopView *out)
{
    AcquireSRWLockShared(&lock);
    *out = shown;
    ReleaseSRWLockShared(&lock);
}
