/* The two engines' 2D on the Switch's GPU (Phase 3, step 2): the PC's own compose2d.hlsl (made GLSL for
 * uam by scripts/gen-switch-compute.py) composes each engine's screen in the split form the one-screen
 * pass reads (compose_cpu.c's khdays_gfx_compose_cpu_split: K in bits 0-23, 1 + F x 254 in 24-31), the
 * same as the CPU does: KDF_SPLIT | KDF_FINE, the DS's 256 columns (KD_WIDE 0), engine A's 3D the
 * package's own 256-wide layer3d (source3d 1). The upload follows host/render/gfx_render.c's: each
 * engine's description, then its palettes, its elements and the parts they leave out; each area of the
 * 2D memory in a buffer of its own, followed by its HD tiles' map (the package's hd2d: the mods' HD 2D,
 * which the HD picture's 2D, composed at its N, shows sharp).
 *
 * The elements' images are read from hd_deko3d.c's buffer (compose2d.hlsl's KD_EL_TEXEL), which
 * onescreen_switch.c fills before handing the frame.
 *
 * Asynchronous: khdays_compose2d_nx_submit hands both dispatches to a queue of their own and returns,
 * so the CPU draws the 3D meanwhile; khdays_compose2d_nx_wait waits on the fence (100 ms at most;
 * past that the GPU route is given up for the rest of the run). The GPU writes the images, which are
 * copied into memory the CPU reads cached, after invalidating its cache. */
#include "compose2d_deko3d.h"

#include <deko3d.h>
#include <switch.h>

#include <stdlib.h>
#include <string.h>

#include "../../gfx/elements.h"
#include "../../gfx/frame.h"
#include "compose2d_comp_dksh.h"
#include "hd_deko3d.h"
#include "switch_sys.h"
#include "bench_switch.h"

DkDevice khdays_present_device(void); /* present_deko3d.cpp's */
DkMemBlock khdays_nx_make_block(DkDevice device, uint32_t size, uint32_t flags);       /* raster3d_deko3d.c's */
int khdays_nx_load_shader(DkMemBlock code, const unsigned char *dksh, unsigned size, DkShader *shader,
                          uint32_t *code_at);
void log_present(const char *format, ...);

#define W 256
#define H 192
#define PAGE KHDAYS_FRAME_VRAM_PAGE
#define SCREEN_BYTES (W * H * 4u)
#define CMD_BYTES 0x10000u
/* compose2d.hlsl's passes (`part` bits 24-25): every output pixel, or each DS dot once (verdicts in `pre`) and
 * then the output pixels by them (docs/RENDERING.md, "The 2D once a DS dot"); from 3x, as gfx_render.c */
#define PASS_EACH 0u
#define PASS_DOTS 1u
#define PASS_READ 2u
#define ONCE_SCALE_LEAST 3 /* at 2x its pass at the DS size costs more than it saves (hd_2d_ab: 26 ms with it, 21 without) */
#define IMAGES 5 /* the dummy, the two screens, the two engines' verdicts */
#define DESC_BYTES (KHDAYS_DESC_WORDS * 4u + 0x400u) /* the description, then the palettes */
#define ROW_WORDS (192u * 4u + 192u * 2u) /* hd_2d_rows: a row's 128 sprites in four words, then its first 64 elements in two */

/* hd_2d_ab: hd_2d_once and hd_2d_rows taken in turn, all four ways, a timing log line (300 frames) each */
static unsigned ab_turn;

static int rows_on(void)
{
    const KhdaysSwitchSettings *settings = khdays_switch_settings();
    return settings->hd_2d_ab ? (ab_turn & 2u) != 0 : settings->hd_2d_rows;
}

/* hd_2d_probe = ab: a part of the 2D left out this turn, to time what it costs. Done on the CPU (the
 * description and HD maps uploaded), so the shader stays the same. */
#define PROBE_NO_ELEMENTS 1u
#define PROBE_NO_HD_TILES 2u
#define PROBE_NO_SPRITES 3u
static unsigned probe_turn;
static uint32_t probe_kind(void)
{
    if (khdays_bench_step() != NULL) {
        return (uint32_t)khdays_bench_step()->probe2d;
    }
    return khdays_switch_settings()->hd_2d_probe == 2 ? probe_turn & 3u : 0u;
}
static uint64_t element_sum[2]; /* the engines' elements over the timed frames */

/* Fix 4's question (HANDOFF.md "2D as GPU quads"): could an element be drawn as a quad over the composed picture and
 * look the same? QUAD_SAFE: in a BG layer's slot, direct colour, that layer the topmost shown (no layer or
 * overlapping sprite above it), no blend effect on it, no window, no master brightness. Else the first reason. */
enum { QUAD_SAFE, QUAD_SPRITE_SLOT, QUAD_INDEXED, QUAD_LAYER_ABOVE, QUAD_SPRITE_ABOVE, QUAD_BLEND, QUAD_WINDOW,
       QUAD_BRIGHTNESS, QUAD_KINDS };
static uint64_t quad_sum[QUAD_KINDS];

static int quad_kind(const uint32_t *desc, const uint32_t *r)
{
    const uint32_t slot = r[KE_SLOT], b = slot & KES_NUMBER_MASK, flags = desc[KD_FLAGS];
    const uint32_t prio = (desc[KD_LAYERS + b * KD_LAYER_WORDS + KDL_KIND] >> 8) & 3u;
    float ex, ey, ew, eh;
    if (slot & KES_SPRITES) {
        return QUAD_SPRITE_SLOT;
    }
    if (!(slot & KES_DIRECT)) {
        return QUAD_INDEXED;
    }
    for (uint32_t o = 0; o < 4u; ++o) {
        const uint32_t op = (desc[KD_LAYERS + o * KD_LAYER_WORDS + KDL_KIND] >> 8) & 3u;
        if (o != b && (flags >> (KDF_BG_ON_SHIFT + o)) & 1u && (op < prio || (op == prio && o < b))) {
            return QUAD_LAYER_ABOVE;
        }
    }
    memcpy(&ex, &r[KE_X], 4);
    memcpy(&ey, &r[KE_Y], 4);
    memcpy(&ew, &r[KE_W], 4);
    memcpy(&eh, &r[KE_H], 4);
    for (uint32_t i = 0; (flags & KDF_OBJ_ON) && i < 128u; ++i) {
        const uint32_t base = KD_SPRITES + i * KD_SPRITE_WORDS, size = desc[base + KDS_SIZE], box = desc[base + KDS_BOX];
        const float sx = (float)(int32_t)desc[base + KDS_X], sy = (float)(box & 0xffu);
        if (!(size & KDS_SHOWN) || ((size >> KDS_PRIO_SHIFT) & 3u) > prio || ((size >> KDS_MODE_SHIFT) & 3u) == 2u) {
            continue;
        }
        if (sx < ex + ew && sx + (float)((box >> 8) & 0xffu) > ex && sy < ey + eh &&
            sy + (float)((box >> 16) & 0xffu) > ey) {
            return QUAD_SPRITE_ABOVE;
        }
    }
    if (((desc[KD_BLEND] >> 16) & 3u) != 0u && (desc[KD_BLEND] >> b) & 1u) {
        return QUAD_BLEND;
    }
    if ((flags >> KDF_WIN_ON_SHIFT) & 7u) {
        return QUAD_WINDOW;
    }
    if ((desc[KD_MASTER] & 31u) != 0u && ((desc[KD_MASTER] >> 14) & 3u) != 0u) {
        return QUAD_BRIGHTNESS;
    }
    return QUAD_SAFE;
}

static int once_on(void)
{
    const KhdaysSwitchSettings *settings = khdays_switch_settings();
    return settings->hd_2d_ab ? (ab_turn & 1u) != 0 : settings->hd_2d_once;
}
#define DESC_ROOM 0x40000u                           /* ... then the elements and the parts left out */
#define WAIT_NS 100000000ll

#define ALIGN(v, a) (((v) + (a) - 1u) & ~((a) - 1u))

/* compose2d.hlsl's constant buffer, register for register (gfx_render.c's Compose2dParams) */
typedef struct Compose2dParams {
    uint32_t scale, width, height, source3d, disp3dcnt, swap_params, clear_color, clear_depth;
    uint32_t fog_color, fog_offset, fine, offset3d;
    uint32_t edge_colors[4];
    uint32_t fog_table[8];
    uint32_t scale3d, width3d, height3d, smooth3d;
    uint32_t hud3d, hud_width, hud_height;
    uint32_t part;
} Compose2dParams;

/* The areas of the package's 2D memory, each in a buffer of its own (gfx_render.c's). */
enum { ABG, AOBJ, BBG, BOBJ, ABGEXT, AOBJEXT, BBGEXT, BOBJEXT, VRAM, AREAS };
static const struct {
    int first, pages;
} area[AREAS] = {
    {KHDAYS_2D_ABG, 32},    {KHDAYS_2D_AOBJ, 16},  {KHDAYS_2D_BBG, 8},     {KHDAYS_2D_BOBJ, 8}, {KHDAYS_2D_ABGEXT, 2},
    {KHDAYS_2D_AOBJEXT, 1}, {KHDAYS_2D_BBGEXT, 2}, {KHDAYS_2D_BOBJEXT, 1}, {KHDAYS_2D_VRAM, 8},
};

/* An area's buffer: its pages, then a word per 32 bytes of them (the HD tiles' map: the package's hd2d
 * for the engines' BG and OBJ areas, zero for the rest). The VRAM display's also has room past a bank shown from its last 32 KB (KD_VRAM16 reads
 * 96 KB from the bank's start), zero as well. */
static uint32_t area_bytes(int a)
{
    const uint32_t pages = (uint32_t)area[a].pages * PAGE;
    return ALIGN(pages + pages / 8u + (a == VRAM ? 0x10000u : 0u), 0x100u);
}

/* The fixed pool's pieces, by offset. */
enum {
    AT_PARAMS = 0, /* engine A's, then B's, 0x100 apart; then their PASS_DOTS's (hd_2d_once) */
    AT_DESCRIPTORS = 0x400,
    AT_CMD = 0x1000,
    AT_LAYER3D = AT_CMD + CMD_BYTES,
    AT_DESC = AT_LAYER3D + SCREEN_BYTES, /* engine A's, then B's, DESC_ROOM apart */
    AT_AREAS = AT_DESC + 2 * DESC_ROOM,
};

static struct {
    int state; /* 0 not tried, 1 ready, -1 given up */
    int pending;
    DkDevice device;
    DkQueue queue;
    DkCmdBuf cmdbuf;
    DkMemBlock code, fixed, images, screens;
    DkShader compose;
    DkImage dummy, out[2], pre[2];
    DkFence fence;
    uint32_t area_at[AREAS], fixed_bytes;
    uint32_t version[KHDAYS_FRAME_2D_PAGES];
    uint32_t hd_version[KHDAYS_FRAME_HD2D_PAGES], hd_entries;
    uint8_t hd_used[KHDAYS_FRAME_HD2D_PAGES]; /* a map page with a tile replaced */
    int version_valid;
    int largest, scale; /* the images' N (made for), the pending composition's */
    unsigned dispatched; /* the engines the pending submit composes (0: both reused, no fence) */
} nx;

/* What each engine's image was composed from: its description buffer, its pages' versions, the HD
 * pictures' changes (when it has elements) and engine A's layer3d -- all equal, the image is reused. */
static struct {
    int valid, scale;
    uint32_t bytes, hd_changes;
    uint32_t pages[KHDAYS_FRAME_2D_PAGES];
    uint32_t hd_pages[KHDAYS_FRAME_HD2D_PAGES];
    uint8_t desc[DESC_ROOM];
} made[2];
static uint8_t built[DESC_ROOM];
static uint8_t layer3d_made[SCREEN_BYTES];
static int layer3d_valid;

void khdays_compose2d_nx_largest(int scale)
{
    if (nx.state == 0 && scale > nx.largest) {
        nx.largest = scale;
    }
}

static void give_up(const char *why)
{
    nx.state = -1;
    nx.pending = 0;
    log_present("gpu2d: %s; the CPU composes the 2D from now on", why);
}

static int open_nx(void)
{
    DkQueueMaker queue;
    DkCmdBufMaker cmdbuf;
    DkImageLayoutMaker maker;
    DkImageLayout dummy_layout, out_layout, pre_layout;
    uint32_t code_at = 0, at = AT_AREAS, dummy_bytes, out_bytes, pre_bytes, align;
    const uint32_t *header = (const uint32_t *)compose2d_comp_dksh;
    /* the .dksh's program entry: its 6th word the scratch memory a warp needs (24 KB for compose2d) */
    const uint32_t scratch = ((const uint32_t *)(compose2d_comp_dksh + header[4]))[5];
    nx.device = khdays_present_device();
    if (nx.device == NULL) {
        return 0;
    }
    for (int a = 0; a < AREAS; ++a) {
        nx.area_at[a] = at;
        at += area_bytes(a);
    }
    nx.fixed_bytes = at;
    dkQueueMakerDefaults(&queue, nx.device);
    queue.flags = DkQueueFlags_Compute | DkQueueFlags_MediumPrio;
    queue.perWarpScratchMemorySize = ALIGN(scratch, DK_PER_WARP_SCRATCH_MEM_ALIGNMENT);
    nx.queue = dkQueueCreate(&queue);
    dkCmdBufMakerDefaults(&cmdbuf, nx.device);
    nx.cmdbuf = dkCmdBufCreate(&cmdbuf);
    nx.code = khdays_nx_make_block(nx.device, compose2d_comp_dksh_size + DK_SHADER_CODE_ALIGNMENT,
                                   DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code);
    nx.fixed =
        khdays_nx_make_block(nx.device, nx.fixed_bytes, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    nx.screens = khdays_nx_make_block(nx.device, 2 * SCREEN_BYTES + 48u,
                                      DkMemBlockFlags_CpuCached | DkMemBlockFlags_GpuUncached);
    if (nx.queue == NULL || nx.cmdbuf == NULL || nx.code == NULL || nx.fixed == NULL || nx.screens == NULL) {
        return 0;
    }
    if (!khdays_nx_load_shader(nx.code, compose2d_comp_dksh, compose2d_comp_dksh_size, &nx.compose, &code_at)) {
        return 0;
    }
    /* the two screens (rgba8: the word R | G << 8 | B << 16 | A << 24), and a small r32ui image for the
     * 3D's and the pass's images, which a split composition from layer3d (PASS_EACH) never reads */
    dkImageLayoutMakerDefaults(&maker, nx.device);
    maker.flags = DkImageFlags_UsageLoadStore;
    maker.format = DkImageFormat_R32_Uint;
    maker.dimensions[0] = 8;
    maker.dimensions[1] = 8;
    dkImageLayoutInitialize(&dummy_layout, &maker);
    maker.dimensions[0] = 2 * W; /* a DS dot's verdict, then its colour */
    maker.dimensions[1] = H;
    dkImageLayoutInitialize(&pre_layout, &maker);
    maker.format = DkImageFormat_RGBA8_Unorm;
    if (nx.largest < 1) {
        nx.largest = 1;
    }
    maker.dimensions[0] = W * (uint32_t)nx.largest;
    maker.dimensions[1] = H * (uint32_t)nx.largest;
    dkImageLayoutInitialize(&out_layout, &maker);
    align = dkImageLayoutGetAlignment(&out_layout);
    align = dkImageLayoutGetAlignment(&dummy_layout) > align ? dkImageLayoutGetAlignment(&dummy_layout) : align;
    align = dkImageLayoutGetAlignment(&pre_layout) > align ? dkImageLayoutGetAlignment(&pre_layout) : align;
    dummy_bytes = ALIGN((uint32_t)dkImageLayoutGetSize(&dummy_layout), align);
    out_bytes = ALIGN((uint32_t)dkImageLayoutGetSize(&out_layout), align);
    pre_bytes = ALIGN((uint32_t)dkImageLayoutGetSize(&pre_layout), align);
    nx.images = khdays_nx_make_block(nx.device, dummy_bytes + 2 * out_bytes + 2 * pre_bytes,
                                     DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image);
    if (nx.images == NULL) {
        return 0;
    }
    dkImageInitialize(&nx.dummy, &dummy_layout, nx.images, 0);
    dkImageInitialize(&nx.out[0], &out_layout, nx.images, dummy_bytes);
    dkImageInitialize(&nx.out[1], &out_layout, nx.images, dummy_bytes + out_bytes);
    dkImageInitialize(&nx.pre[0], &pre_layout, nx.images, dummy_bytes + 2 * out_bytes);
    dkImageInitialize(&nx.pre[1], &pre_layout, nx.images, dummy_bytes + 2 * out_bytes + pre_bytes);
    {
        uint8_t *fixed = (uint8_t *)dkMemBlockGetCpuAddr(nx.fixed);
        const DkImage *image[IMAGES] = {&nx.dummy, &nx.out[0], &nx.out[1], &nx.pre[0], &nx.pre[1]};
        memset(fixed, 0, nx.fixed_bytes); /* the HD maps and the VRAM display's room stay zero */
        for (int i = 0; i < IMAGES; ++i) {
            DkImageView view;
            dkImageViewDefaults(&view, image[i]);
            dkImageDescriptorInitialize(
                (DkImageDescriptor *)(fixed + AT_DESCRIPTORS + i * DK_IMAGE_DESCRIPTOR_ALIGNMENT), &view, true, false);
        }
    }
    return 1;
}

/* Engine `e`'s description buffer, built in `built`: the description as the CPU's split composes it, the
 * palettes, the elements, the parts left out. Returns its bytes; 0: no room. */
static uint32_t write_desc(const KhdaysFramePackage *p, int e)
{
    uint8_t *const out = built;
    const uint32_t count = p->elements[e].records != NULL ? p->elements[e].count : 0u;
    const int left = p->desc2d[e][KD_LEFT_OUT] != 0, rows = rows_on();
    uint32_t n = 0, desc[KHDAYS_DESC_WORDS];
    if (DESC_BYTES + count * KE_WORDS * 4u + (left ? (KE_LEFT_CELL_WORDS + KE_LEFT_OBJ_WORDS) * 4u : 0u) +
            (rows ? ROW_WORDS * 4u : 0u) >
        DESC_ROOM) {
        return 0;
    }
    memcpy(desc, p->desc2d[e], sizeof(desc));
    desc[KD_FLAGS] |= KDF_SPLIT | KDF_FINE; /* onescreen_switch.c's compose_engine */
    desc[KD_WIDE] = 0;                      /* the CPU's split reads the DS's 256 columns of layer3d */
    if (probe_kind() == PROBE_NO_ELEMENTS) {
        desc[KD_ELEMENTS] = 0;
    } else if (probe_kind() == PROBE_NO_SPRITES) {
        desc[KD_FLAGS] &= ~KDF_OBJ_ON;
    }
    memcpy(out, desc, sizeof(desc));
    n += KHDAYS_DESC_WORDS * 4u;
    memcpy(out + n, p->palette2d + 0x400 * e, 0x400);
    n += 0x400;
    if (count != 0) {
        uint32_t *records = (uint32_t *)(out + n);
        memcpy(records, p->elements[e].records, count * KE_WORDS * 4u);
        for (uint32_t k = 0; k < count; ++k) {
            uint32_t *r = records + k * KE_WORDS;
            if (!khdays_hd_nx_holds(r[KE_IMAGE], r[KE_IW], r[KE_IH])) {
                r[KE_IW] = 0; /* its image not on the GPU (no texels): drawn transparent, not another's */
                r[KE_IH] = 0;
            }
            if (desc[KD_ELEMENTS] != 0u) {
                ++quad_sum[quad_kind(desc, r)];
            }
        }
        n += count * KE_WORDS * 4u;
    }
    if (left) {
        memcpy(out + n, p->left_out_cells[e], KE_LEFT_CELL_WORDS * 4u);
        n += KE_LEFT_CELL_WORDS * 4u;
        memcpy(out + n, p->left_out_obj[e], KE_LEFT_OBJ_WORDS * 4u);
        n += KE_LEFT_OBJ_WORDS * 4u;
    }
    if (rows) {
        /* hd_2d_rows: each row's sprites (compose.h's KD_SPRITE_ROW), as kd_sprites' first test picks them,
         * so a pixel visits those, not all 128 */
        uint32_t *mask = (uint32_t *)(out + n);
        memset(mask, 0, ROW_WORDS * 4u);
        for (uint32_t i = 0; i < 128u; ++i) {
            const uint32_t base = KD_SPRITES + i * KD_SPRITE_WORDS, box = desc[base + KDS_BOX];
            if (!(desc[base + KDS_SIZE] & KDS_SHOWN)) {
                continue;
            }
            for (uint32_t d = 0; d < ((box >> 16) & 0xffu); ++d) {
                const uint32_t row = ((box & 0xffu) + d) & 0xffu;
                if (row < H) {
                    mask[row * 4u + (i >> 5)] |= 1u << (i & 31u);
                }
            }
        }
        /* each row's elements (KD_ELEMENT_ROW), as kd_element_texel's first test picks them; one that never
         * shows split (a one-screen picture) or without texels left out */
        uint32_t *el = mask + 192u * 4u;
        const uint32_t *records = (const uint32_t *)(out + KHDAYS_DESC_WORDS * 4u + 0x400);
        const uint32_t listed = desc[KD_ELEMENTS] < 64u ? desc[KD_ELEMENTS] : 64u;
        for (uint32_t k = 0; k < listed; ++k) {
            const uint32_t *r = records + k * KE_WORDS;
            float ey, eh;
            memcpy(&ey, &r[KE_Y], 4);
            memcpy(&eh, &r[KE_H], 4);
            if ((r[KE_SLOT] & KES_PICTURE) || r[KE_IW] == 0u || r[KE_IH] == 0u) {
                continue;
            }
            for (uint32_t row = 0; row < 192u; ++row) {
                if (!((float)row + 1.0f <= ey || (float)row >= ey + eh)) {
                    el[row * 2u + (k >> 5)] |= 1u << (k & 31u);
                }
            }
        }
        n += ROW_WORDS * 4u;
    }
    return n;
}

/* The engines' areas, each engine's own and the VRAM display both bind. */
static const int engine_areas[2][5] = {{ABG, AOBJ, ABGEXT, AOBJEXT, VRAM}, {BBG, BOBJ, BBGEXT, BOBJEXT, VRAM}};

/* Whether engine `e`'s image, composed from made[e], is what package `p` composes (its description
 * buffer already in `built`, `bytes` long). */
static int engine_same(const KhdaysFramePackage *p, int e, uint32_t bytes, int layer3d_same, int scale)
{
    if (!made[e].valid || made[e].scale != scale || made[e].bytes != bytes || (e == 0 && !layer3d_same)) {
        return 0;
    }
    int hd_used = p->desc2d[e][KD_ELEMENTS] != 0;
    for (int k = 0; k < 2; ++k) {
        const int a = engine_areas[e][k];
        for (int n = 0; n < area[a].pages; ++n) {
            hd_used |= nx.hd_used[area[a].first + n];
        }
    }
    /* the pictures moved: an element's image or an HD tile's may read others */
    if (hd_used && made[e].hd_changes != khdays_hd_nx_changes()) {
        return 0;
    }
    for (int k = 0; k < 5; ++k) {
        const int a = engine_areas[e][k];
        for (int n = 0; n < area[a].pages; ++n) {
            if (made[e].pages[area[a].first + n] != p->mem2d_version[area[a].first + n]) {
                return 0;
            }
            if (a <= BOBJ && made[e].hd_pages[area[a].first + n] != p->hd2d_version[area[a].first + n]) {
                return 0;
            }
        }
    }
    return memcmp(made[e].desc, built, bytes) == 0;
}

int khdays_compose2d_nx_submit(const KhdaysFramePackage *p, unsigned want, unsigned *current, int scale)
{
    uint8_t *fixed;
    DkGpuAddr fixed_gpu;
    uint32_t desc_bytes[2];
    unsigned dispatch = 0;
    int layer3d_same;
    const DkBufExtents hd = khdays_hd_nx_buffer();
    *current = 0;
    if (nx.state < 0 || hd.size == 0 || scale < 1) {
        return 0;
    }
    {
        static uint32_t made_kind; /* hd_2d_probe: the kind the kept images were composed with */
        if (probe_kind() != made_kind) {
            made[0].valid = made[1].valid = 0;
            made_kind = probe_kind();
        }
    }
    if (nx.state == 0) {
        if (!open_nx()) {
            give_up("the GPU's 2D would not set up");
            return 0;
        }
        nx.state = 1;
        log_present("gpu2d: the GPU composes the 2D (compose2d.comp, %u bytes of code), up to %dx",
                    compose2d_comp_dksh_size, nx.largest);
    }
    if (scale > nx.largest) {
        return 0;
    }
    if (nx.pending && !khdays_compose2d_nx_wait(NULL, NULL)) {
        return 0;
    }
    fixed = (uint8_t *)dkMemBlockGetCpuAddr(nx.fixed);
    fixed_gpu = dkMemBlockGetGpuAddr(nx.fixed);

    layer3d_same = layer3d_valid && memcmp(layer3d_made, p->layer3d, SCREEN_BYTES) == 0;
    for (int e = 0; e < 2; ++e) {
        desc_bytes[e] = write_desc(p, e);
        if (desc_bytes[e] == 0) {
            made[0].valid = made[1].valid = 0; /* what an engine's image is made of no longer known */
            return 0; /* more elements than the room: the CPU composes this frame */
        }
        if (engine_same(p, e, desc_bytes[e], layer3d_same, scale)) {
            *current |= 1u << e; /* its image is this package's already */
        } else if (want & (1u << e)) {
            /* composed now: what it is made from kept, its description handed to the GPU */
            dispatch |= 1u << e;
            *current |= 1u << e;
            made[e].valid = 1;
            made[e].scale = scale;
            made[e].bytes = desc_bytes[e];
            made[e].hd_changes = khdays_hd_nx_changes();
            memcpy(made[e].desc, built, desc_bytes[e]);
            memcpy(made[e].pages, p->mem2d_version, sizeof(made[e].pages));
            memcpy(made[e].hd_pages, p->hd2d_version, sizeof(made[e].hd_pages));
            memcpy(fixed + AT_DESC + (size_t)e * DESC_ROOM, built, desc_bytes[e]);
        }
    }
    nx.dispatched = dispatch;
    nx.scale = scale;
    nx.pending = 1;
    if (dispatch == 0) {
        return 1; /* nothing to compose: the images (and their copies) are this package's */
    }

    /* the 2D memory's pages that changed, each into its area's buffer */
    for (int a = 0; a < AREAS; ++a) {
        for (int n = 0; n < area[a].pages; ++n) {
            const int page = area[a].first + n;
            if (!nx.version_valid || nx.version[page] != p->mem2d_version[page]) {
                memcpy(fixed + nx.area_at[a] + (size_t)n * PAGE, p->mem2d + (size_t)page * PAGE, PAGE);
                nx.version[page] = p->mem2d_version[page];
            }
        }
    }
    /* the HD tiles' maps that changed, after their areas' pages (gfx_render.c's); a picture past the
     * GPU's table read as none (its tile the DS's own) */
    {
        static int maps_off; /* hd_2d_probe: the maps uploaded as none */
        const uint32_t entries = khdays_hd_nx_entries();
        const int off = probe_kind() == PROBE_NO_HD_TILES;
        const int all = !nx.version_valid || entries != nx.hd_entries || off != maps_off;
        nx.hd_entries = entries;
        maps_off = off;
        for (int a = 0; a <= BOBJ; ++a) {
            for (int n = 0; n < area[a].pages; ++n) {
                const int page = area[a].first + n;
                if (all || nx.hd_version[page] != p->hd2d_version[page]) {
                    const uint32_t *from = p->hd2d + (size_t)page * KHDAYS_FRAME_HD2D_PAGE_WORDS;
                    uint32_t *to = (uint32_t *)(fixed + nx.area_at[a] + (size_t)area[a].pages * PAGE) +
                                   (size_t)n * KHDAYS_FRAME_HD2D_PAGE_WORDS;
                    uint32_t used = 0;
                    for (uint32_t k = 0; k < KHDAYS_FRAME_HD2D_PAGE_WORDS; ++k) {
                        const uint32_t word = from[k];
                        to[k] = off || (word != 0u && (word >> 20) - 1u >= entries) ? 0u : word;
                        used |= to[k];
                    }
                    nx.hd_version[page] = p->hd2d_version[page];
                    nx.hd_used[page] = used != 0u;
                }
            }
        }
    }
    nx.version_valid = 1;
    if ((dispatch & 1u) && !layer3d_same) {
        memcpy(fixed + AT_LAYER3D, p->layer3d, SCREEN_BYTES);
        memcpy(layer3d_made, p->layer3d, SCREEN_BYTES);
        layer3d_valid = 1;
    }

    const int once = once_on() && scale >= ONCE_SCALE_LEAST;
    {
        static int said;
        if (once && !said) {
            said = 1;
            log_present("gpu2d: each DS dot composed once, then at %dx only where its place can matter (hd_2d_once)",
                        scale);
        }
    }
    for (int e = 0; e < 2; ++e) {
        Compose2dParams cp;
        memset(&cp, 0, sizeof(cp));
        cp.scale = (uint32_t)scale;
        cp.width = W * (uint32_t)scale;
        cp.height = H * (uint32_t)scale;
        cp.source3d = e == 0 ? 1u : 0u; /* the CPU's: engine A's layer3d, B none */
        cp.fine = 1;
        cp.scale3d = 1;
        cp.width3d = W;
        cp.height3d = H;
        const uint32_t rows = rows_on() ? 1u << 26 : 0u; /* compose2d.hlsl's KD_SPRITE_ROW */
        element_sum[e] += p->desc2d[e][KD_ELEMENTS];
        khdays_bench_scene(BENCH_ELEMS, (double)p->desc2d[e][KD_ELEMENTS]);
        if (khdays_bench_step() != NULL) { /* the bench's other scene marker: the sprites the engine shows */
            uint32_t shown = 0;
            for (uint32_t i = 0; i < 128u; ++i) {
                shown += (p->desc2d[e][KD_SPRITES + i * KD_SPRITE_WORDS + KDS_SIZE] & KDS_SHOWN) != 0u;
            }
            khdays_bench_scene(BENCH_SPRITES, (double)shown);
        }
        cp.part = (once ? PASS_READ : PASS_EACH) << 24 | rows; /* from the top-left */
        memcpy(fixed + AT_PARAMS + (size_t)e * 0x100u, &cp, sizeof(cp));
        cp.part = PASS_DOTS << 24 | rows;
        memcpy(fixed + AT_PARAMS + (size_t)(2 + e) * 0x100u, &cp, sizeof(cp));
    }

    dkCmdBufClear(nx.cmdbuf);
    dkCmdBufAddMemory(nx.cmdbuf, nx.fixed, AT_CMD, CMD_BYTES);
    {
        const DkShader *compose[] = {&nx.compose};
        const uint32_t bank = p->desc2d[0][KD_VRAM] & 3u; /* compose_cpu.c's kd_vram16: 32 KB a bank */
        dkCmdBufBarrier(nx.cmdbuf, DkBarrier_None,
                        DkInvalidateFlags_Shader | DkInvalidateFlags_Descriptors | DkInvalidateFlags_Image |
                            DkInvalidateFlags_L2Cache);
        dkCmdBufBindImageDescriptorSet(nx.cmdbuf, fixed_gpu + AT_DESCRIPTORS, IMAGES);
        dkCmdBufReportCounter(nx.cmdbuf, DkCounter_Timestamp, dkMemBlockGetGpuAddr(nx.screens) + 2 * SCREEN_BYTES);
        dkCmdBufBindShaders(nx.cmdbuf, DkStageFlag_Compute, compose, 1);
        /* once: both engines' DS dots first, then (after their verdicts are written) their output pixels */
        for (int step = once ? 0 : 1; step < 2; ++step)
        for (int e = 0; e < 2; ++e) {
            const int b = e != 0, dots = step == 0;
            if (!(dispatch & (1u << e))) {
                continue;
            }
            if (once && !dots && e == (dispatch & 1u ? 0 : 1)) {
                dkCmdBufBarrier(nx.cmdbuf, DkBarrier_Full, DkInvalidateFlags_Image); /* the verdicts written */
                dkCmdBufReportCounter(nx.cmdbuf, DkCounter_Timestamp,
                                      dkMemBlockGetGpuAddr(nx.screens) + 2 * SCREEN_BYTES + 32u); /* the dots' end */
            }
            const DkResHandle dummy = dkMakeImageHandle(0);
            const DkResHandle images[6] = {dummy, dummy, dkMakeImageHandle(1 + (uint32_t)e), dummy, dummy,
                                           once ? dkMakeImageHandle(3 + (uint32_t)e) : dummy};
            const DkBufExtents params = {fixed_gpu + AT_PARAMS + (DkGpuAddr)(dots ? 2 + e : e) * 0x100u, 0x100};
            const DkBufExtents inputs[8] = {
                {fixed_gpu + AT_DESC + (DkGpuAddr)e * DESC_ROOM, desc_bytes[e]},
                {fixed_gpu + nx.area_at[b ? BBG : ABG], area_bytes(b ? BBG : ABG)},
                {fixed_gpu + nx.area_at[b ? BOBJ : AOBJ], area_bytes(b ? BOBJ : AOBJ)},
                {fixed_gpu + nx.area_at[b ? BBGEXT : ABGEXT], area_bytes(b ? BBGEXT : ABGEXT)},
                {fixed_gpu + nx.area_at[b ? BOBJEXT : AOBJEXT], area_bytes(b ? BOBJEXT : AOBJEXT)},
                {fixed_gpu + nx.area_at[VRAM] + bank * 0x8000u, area_bytes(VRAM) - bank * 0x8000u},
                {fixed_gpu + AT_LAYER3D, SCREEN_BYTES},
                hd,
            };
            dkCmdBufBindStorageBuffers(nx.cmdbuf, DkStage_Compute, 0, inputs, 8);
            dkCmdBufBindUniformBuffers(nx.cmdbuf, DkStage_Compute, 0, &params, 1);
            dkCmdBufBindImages(nx.cmdbuf, DkStage_Compute, 0, images, 6);
            if (dots) {
                dkCmdBufDispatchCompute(nx.cmdbuf, W / 8, H / 8, 1);
            } else {
                dkCmdBufDispatchCompute(nx.cmdbuf, W * (uint32_t)scale / 8, H * (uint32_t)scale / 8, 1);
            }
        }
        dkCmdBufBarrier(nx.cmdbuf, DkBarrier_Full, DkInvalidateFlags_Image);
        for (int e = 0; e < 2; ++e) {
            DkImageView view;
            if (!(dispatch & (1u << e)) || scale != 1) {
                continue; /* its copy is the reused image's already; at N only the pass reads it */
            }
            const DkImageRect rect = {0, 0, 0, W, H, 1};
            const DkCopyBuf dst = {dkMemBlockGetGpuAddr(nx.screens) + (DkGpuAddr)e * SCREEN_BYTES, 0, 0};
            dkImageViewDefaults(&view, &nx.out[e]);
            dkCmdBufCopyImageToBuffer(nx.cmdbuf, &view, &rect, &dst, 0);
        }
        dkCmdBufBarrier(nx.cmdbuf, DkBarrier_Full, DkInvalidateFlags_L2Cache);
        dkCmdBufReportCounter(nx.cmdbuf, DkCounter_Timestamp,
                              dkMemBlockGetGpuAddr(nx.screens) + 2 * SCREEN_BYTES + 16u);
    }
    dkQueueSubmitCommands(nx.queue, dkCmdBufFinishList(nx.cmdbuf));
    dkQueueSignalFence(nx.queue, &nx.fence, true);
    dkQueueFlush(nx.queue);
    return 1;
}

const DkImage *khdays_compose2d_nx_image(int e)
{
    return nx.state > 0 && (e == 0 || e == 1) ? &nx.out[e] : NULL;
}

DkFence *khdays_compose2d_nx_fence(void)
{
    return nx.state > 0 && nx.pending && nx.dispatched != 0 ? &nx.fence : NULL;
}

int khdays_compose2d_nx_wait(uint32_t *out_a, uint32_t *out_b)
{
    const uint8_t *screens;
    if (nx.state < 0 || !nx.pending) {
        return 0;
    }
    nx.pending = 0;
    if (nx.dispatched != 0 && dkFenceWait(&nx.fence, WAIT_NS) != DkResult_Success &&
        dkFenceWait(&nx.fence, 2000000000ll) != DkResult_Success) {
        /* the GPU busy (a slow 3D before it) ends in the grace; one that hung does not */
        give_up("the GPU did not finish the 2D in 2 seconds (hung)");
        return 0;
    }
    if (out_a != NULL && out_b != NULL && nx.scale != 1) {
        return 0; /* composed at N for the HD picture: no DS-sized copy */
    }
    screens = (const uint8_t *)dkMemBlockGetCpuAddr(nx.screens);
    armDCacheFlush((void *)screens, 2 * SCREEN_BYTES + 48u);
    if (out_a != NULL && out_b != NULL) {
        memcpy(out_a, screens, SCREEN_BYTES);
        memcpy(out_b, screens + SCREEN_BYTES, SCREEN_BYTES);
    }
    if (nx.dispatched != 0) {
        /* the GPU's own time for both engines (reports are {value, timestamp}, 614.4 MHz ticks) */
        /* apart at 1x and at N: the HD 2D's own cost (hd_2d) not hidden in the in-game 1x frames' */
        static uint64_t ticks[2], dots;
        static uint32_t composed, at_n, dotted;
        const uint64_t *stamp = (const uint64_t *)(screens + 2 * SCREEN_BYTES);
        ticks[nx.scale > 1] += stamp[3] - stamp[1];
        at_n += nx.scale > 1;
        if (nx.scale > 1 && stamp[5] > stamp[1] && stamp[5] < stamp[3]) {
            dots += stamp[5] - stamp[1]; /* hd_2d_once's first pass, its DS dots */
            ++dotted;
        }
        if (++composed == 300) {
            log_present("gpu2d: the GPU's own time %.2f ms each at 1x (%u), %.2f at Nx (%u, the last at %dx): its dots "
                        "pass %.2f, its pixels pass the rest (%u timed)",
                        composed > at_n ? (double)ticks[0] / 614400.0 / (double)(composed - at_n) : 0.0,
                        composed - at_n, at_n != 0 ? (double)ticks[1] / 614400.0 / (double)at_n : 0.0, at_n,
                        nx.scale, dotted != 0 ? (double)dots / 614400.0 / (double)dotted : 0.0, dotted);
            if (khdays_switch_settings()->hd_2d_probe == 2) {
                static const char *const kinds[4] = {"real", "no elements", "no HD tiles", "no sprites"};
                log_present("gpu2d: hd_2d_probe: those %s; elements per frame: engine A %.1f, B %.1f", kinds[probe_kind()],
                            (double)element_sum[0] / 300.0, (double)element_sum[1] / 300.0);
                ++probe_turn;
            }
            if (quad_sum[QUAD_SAFE] + quad_sum[QUAD_INDEXED] + quad_sum[QUAD_SPRITE_SLOT] != 0u) {
                uint64_t all = 0;
                for (int k = 0; k < QUAD_KINDS; ++k) {
                    all += quad_sum[k];
                }
                log_present("gpu2d: quads: elements per frame %.1f: quad-safe %.1f; not: sprite slot %.1f, indexed %.1f, "
                            "layer above %.1f, sprite above %.1f, blend %.1f, window %.1f, brightness %.1f",
                            (double)all / 300.0, (double)quad_sum[QUAD_SAFE] / 300.0,
                            (double)quad_sum[QUAD_SPRITE_SLOT] / 300.0, (double)quad_sum[QUAD_INDEXED] / 300.0,
                            (double)quad_sum[QUAD_LAYER_ABOVE] / 300.0, (double)quad_sum[QUAD_SPRITE_ABOVE] / 300.0,
                            (double)quad_sum[QUAD_BLEND] / 300.0, (double)quad_sum[QUAD_WINDOW] / 300.0,
                            (double)quad_sum[QUAD_BRIGHTNESS] / 300.0);
            }
            memset(quad_sum, 0, sizeof(quad_sum));
            element_sum[0] = element_sum[1] = 0;
            if (khdays_switch_settings()->hd_2d_ab) {
                log_present("gpu2d: hd_2d_ab: those with hd_2d_once %s, hd_2d_rows %s", once_on() ? "on" : "off",
                            rows_on() ? "on" : "off");
                ++ab_turn;
            }
            dots = 0;
            dotted = 0;
            ticks[0] = ticks[1] = 0;
            composed = 0;
            at_n = 0;
        }
    }
    return 1;
}

/* The composition waited last's own stamps: its GPU start and end (614.4 MHz ticks; 0: not composed), for
 * onescreen_switch.c's timeline of the frame's three passes. */
void khdays_compose2d_nx_stamp(uint64_t *start, uint64_t *end)
{
    const uint64_t *stamp =
        (const uint64_t *)((const uint8_t *)dkMemBlockGetCpuAddr(nx.screens) + 2 * SCREEN_BYTES);
    armDCacheFlush((void *)stamp, 48u);
    *start = stamp[1];
    *end = stamp[3];
}
