/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* RASTER2D's GPU side (raster2d_deko3d.h, raster2d_draw.h): a COMPUTE pass, no graphics pipeline. khdays_r2d_build makes
 * the instances (one per 8x8 tile of a layer or a sprite, back to front), khdays_r2d_bin the per-cell lists of them in
 * draw order, and raster2d.comp.glsl runs a thread a DS dot that walks its cell's list front to back and writes its
 * scale x scale pixels of the engine's picture (every pixel, 0 where nothing shows: no clear). The first version drew
 * the quads through a fragment shader and every draw with quads faulted the GPU on hardware (the fragment's reads of the
 * compose's own areas); the compose's compute shaders read the same buffers without trouble. Memory safety: the instance
 * room is KHR2D_MAX_INSTANCES an engine and the lists' room is KHR2D_BIN_WORDS (static asserts below tie the block to
 * both), khdays_r2d_build writes no more than the cap it is given and reads nothing past the memories' sizes it is given,
 * the shader's reads of the description and the HD buffer stay under the bounds in its page, and the uniform page is
 * 0x100-aligned. Both are built in CPU-cached staging first: the heap is uncached for the CPU, which reads it slowly. */
#include <string.h>

#include <deko3d.h>
#include <switch.h>

#include "raster2d_deko3d.h"
#include "include/switch_sys.h"
#include "hd_deko3d.h"

int khdays_overlay_loaded(int id);
unsigned khdays_link_scene(unsigned *argument); /* runtime/scripts/game_link.c */
#include "../../gfx/frame.h"

DkMemBlock khdays_nx_make_block(DkDevice device, uint32_t size, uint32_t flags); /* raster3d_deko3d.c's */
DkMemBlock khdays_nx_make_code_block(DkDevice device, uint32_t bytes, uint32_t shaders, uint32_t flags);
void khdays_nx_shader_publish(DkCmdBuf cmd, DkMemBlock code);
int khdays_nx_load_shader_stage(DkMemBlock code, const unsigned char *dksh, unsigned size, DkShader *shader,
                                uint32_t *code_at, int stage);
int khdays_nx_load_shader(DkMemBlock code, const unsigned char *dksh, unsigned size, DkShader *shader,
                          uint32_t *code_at);
void log_present(const char *format, ...);

#include "raster2d_comp_dksh.h"
#include "raster2d_gather_comp_dksh.h"

#define CODE_BYTES 0x20000u
#define UNIFORMS 0x100u /* the shader's page (KHR2D_PAGE_WORDS words) */
#define INST_BYTES (KHR2D_MAX_INSTANCES * (uint32_t)sizeof(KhR2dInstance))
#define ALIGN256(v) (((v) + 255u) & ~255u)
#define BIN_AT ALIGN256(INST_BYTES) /* the cell lists' byte offset in the records' buffer (the page's word d.y is BIN_AT / 4) */
#define BIN_BYTES (KHR2D_BIN_WORDS * 4u)
/* one engine's slice of the heap: its uniform page, then its records, then their cell lists (one storage buffer) */
#define SLICE_BYTES (UNIFORMS + BIN_AT + ALIGN256(BIN_BYTES))
#define SLICE_AT(e) ((uint32_t)(e) * SLICE_BYTES)
#define HEAP_BYTES SLICE_AT(2)
_Static_assert(KHR2D_AREA_AT + 2u * KHR2D_AREAS <= KHR2D_PAGE_WORDS && KHR2D_PAGE_WORDS % 4u == 0u, "the areas' words fit the page (whole uvec4s)");
_Static_assert(KHR2D_PAGE_WORDS * 4u <= UNIFORMS, "the page fits its room");
_Static_assert(sizeof(KhR2dInstance) == 16u, "one uvec4 a record (the shader reads four words each)");
_Static_assert(SLICE_BYTES % 256u == 0u, "the uniform pages are 0x100-aligned");
_Static_assert(INST_BYTES <= BIN_AT, "an engine's records stay inside their room");
_Static_assert(SLICE_AT(1) + UNIFORMS + BIN_AT + BIN_BYTES <= SLICE_AT(2), "an engine's cell lists stay inside its slice");

static struct {
    int state; /* <0 failed, 0 not made, 1 ready */
    int first_logged;
    DkMemBlock code, heap;
    DkShader comp, gather; /* raster2d.comp, and STEP 9's raster2d_gather.comp (same block, same bindings) */
    uint32_t gathered, blockers[KHR2D_FB_KINDS];
    uint64_t cells, quads; /* the gather's cells and every quad since the last line */
    uint64_t build_ticks;
    uint64_t sign_ticks, kept, left_gather; /* raster2d_keep since the line: the signing, the cells kept, the gather's drawn */
    uint32_t keep_frames, whole, worst_gather;
    uint32_t drawn_all; /* engine frames since that line */
    uint32_t drawn, fell[KHR2D_FB_KINDS], causes[KHR2D_EC_KINDS], el_causes[KHR2D_XC_KINDS];
} r2d;

/* CPU-cached staging, the engines one after the other */
static KhR2dInstance stage_inst[KHR2D_MAX_INSTANCES];
static uint32_t stage_bins[KHR2D_BIN_WORDS];

static int make(DkDevice device)
{
    uint32_t code_at = 0;
    /* 20 Dec, hardware: step 7's shader is 146 KB and the fixed 128 KB block refused it -- the raster never ran.
     * The block is sized from the shader itself now (plus the load's alignment room). */
    const uint32_t code_bytes = ((uint32_t)raster2d_comp_dksh_size + (uint32_t)raster2d_gather_comp_dksh_size + 0x2000u + 0xffffu) & ~0xffffu;
    if (code_bytes > CODE_BYTES) {
        log_present("raster2d: shaders are %u KB, code block %u KB", (unsigned)((raster2d_comp_dksh_size + raster2d_gather_comp_dksh_size) / 1024u),
                    (unsigned)(code_bytes / 1024u));
    }
    r2d.code = khdays_nx_make_code_block(device, code_bytes > CODE_BYTES ? code_bytes : CODE_BYTES, 2,
                                    DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code);
    r2d.heap = khdays_nx_make_block(device, HEAP_BYTES, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    if (r2d.code == NULL || r2d.heap == NULL) {
        return 0;
    }
    return khdays_nx_load_shader_stage(r2d.code, raster2d_comp_dksh, raster2d_comp_dksh_size, &r2d.comp, &code_at,
                                       DkStage_Compute) &&
           khdays_nx_load_shader_stage(r2d.code, raster2d_gather_comp_dksh, raster2d_gather_comp_dksh_size, &r2d.gather, &code_at,
                                       DkStage_Compute);
}

int khdays_raster2d_draw_engine(DkDevice device, DkCmdBuf cmdbuf, int engine, const uint32_t *desc, DkBufExtents block,
                                const KhR2dAreas *areas, DkBufExtents hd_ext, const uint8_t *bg, size_t bg_bytes, const uint8_t *obj, size_t obj_bytes,
                                const uint32_t *hd, const DkImage *image, uint32_t scale, KhR2dCells *cells,
                                DkGpuAddr step)
{
    uint32_t page[KHR2D_PAGE_WORDS];
    uint8_t *base;
    DkGpuAddr gpu;
    uint32_t bin_words, marked, left[2];
    int n, l3d_ok, l3d_flags;
    const uint64_t from = armGetSystemTick();

    if (r2d.state < 0 || (engine != 0 && engine != 1) || scale < 1u || scale > 4u) {
        return 0;
    }
    /* 21 Dec (hardware: the title's save-file list took no input with the raster on): the raster draws only the
     * field (scene 2) and the title with its save list (scene 1: the raster fixes an artifact there; the stuck list was the
     * mods lookup, not the raster); every other scene is the compose's */
    const int lists = khdays_r2d_lists(khdays_switch_settings()->raster2d_lists, khdays_link_scene(NULL), khdays_overlay_loaded);
    if (!lists && khdays_switch_settings()->raster2d_skip_screens && khdays_link_scene(NULL) != 2u && khdays_link_scene(NULL) != 1u) {
        ++r2d.fell[KHR2D_FB_SCREEN];
        return 0;
    }
    if (!lists && khdays_r2d_screen_refused(khdays_switch_settings()->raster2d_skip_screens,
                                             khdays_switch_settings()->raster2d_camp, khdays_overlay_loaded)) {
        ++r2d.fell[KHR2D_FB_SCREEN]; /* the compose draws this screen: the refuse path, as any other reason */
        return 0;
    }
    if (r2d.state == 0) {
        if (!make(device)) {
            r2d.state = -1;
            log_present("raster2d: FAILED to make the raster's shader or blocks (the compose keeps every frame)");
            return 0;
        }
        r2d.state = 1;
        log_present("raster2d: the single-target 2D raster is ready (%u KB of records' and lists' room)", HEAP_BYTES / 1024u);
    }
    base = (uint8_t *)dkMemBlockGetCpuAddr(r2d.heap);
    gpu = dkMemBlockGetGpuAddr(r2d.heap);
    memset(page, 0, sizeof(page));
    /* the 3D layer's words in the block (engine A's layer3d, the compose's source3d 1): then 2D behind the 3D is drawn too */
    l3d_ok = areas->bytes[KHR2D_AREA_L3D] == KHR2D_L3D_WORDS * 4u;
    /* STEP 8 (raster2d_blend3d): and a blend on that engine, the 3D under it or over it */
    l3d_flags = l3d_ok ? KHR2D_3D_WORDS | (khdays_switch_settings()->raster2d_blend3d ? KHR2D_3D_BLEND : 0) : 0;
    /* STEP 9 (raster2d_gather): replaced tiles, and direct images over the 3D / in two layers / under a blend. Its shader samples as the
     * compose does with hd_2d_bilinear off */
    if (khdays_switch_settings()->raster2d_gather && !khdays_switch_settings()->hd_2d_bilinear) {
        l3d_flags |= KHR2D_GATHER;
    }
    khdays_r2d_set_empty(khdays_hd_nx_empty_sums());
    n = khdays_r2d_build3d(desc, bg, bg_bytes, obj, obj_bytes, hd, hd != NULL ? hd_ext.size / 4u : 0u, l3d_flags, stage_inst,
                           KHR2D_MAX_INSTANCES, page);
    if (n < 0) {
        const uint32_t all = khdays_r2d_blockers(desc, l3d_flags, hd, hd != NULL ? hd_ext.size / 4u : 0u) | 1u << (-n - 1);
        for (int k = 0; k < KHR2D_FB_KINDS; ++k) {
            r2d.blockers[k] += (all >> k) & 1u;
        }
        ++r2d.fell[-n - 1];
        if (-n - 1 == KHR2D_FB_ENGINE) {
            const uint32_t c = khdays_r2d_engine_causes3d(desc, l3d_ok);
            for (int k = 0; k < KHR2D_EC_KINDS; ++k) {
                r2d.causes[k] += (c >> k) & 1u;
            }
        }
        if (-n - 1 == KHR2D_FB_ELEMENTS || -n - 1 == KHR2D_FB_EFFECT || -n - 1 == KHR2D_FB_HD) {
            const uint32_t c = khdays_r2d_element_causes(desc, hd, hd != NULL ? hd_ext.size / 4u : 0u);
            for (int k = 0; k < KHR2D_XC_KINDS; ++k) {
                r2d.el_causes[k] += (c >> k) & 1u;
            }
        }
        return 0;
    }
    if (!khdays_r2d_areas(areas, block.size, page)) { /* an area outside the block: never let the shader read it */
        ++r2d.fell[KHR2D_FB_BOUNDS];
        return 0;
    }
    if (page[21] > areas->bytes[KHR2D_AREA_DESC] / 4u) { /* the description bound shorter than the records the gate read */
        ++r2d.fell[KHR2D_FB_BOUNDS];
        return 0;
    }
    bin_words = khdays_r2d_bin(stage_inst, n, stage_bins);
    marked = khdays_r2d_mark_cells(stage_inst, n, desc, page, stage_bins);
    r2d.build_ticks += armGetSystemTick() - from;
    r2d.cells += marked;
    r2d.quads += (uint64_t)n;
    {
        uint32_t rec_b, bind_b, copy_b;
        if (!khdays_r2d_extents(n, bin_words, BIN_AT, &rec_b, &bind_b, &copy_b)) { /* a zero or out-of-range size: the compose draws it */
            ++r2d.fell[KHR2D_FB_BOUNDS];
            return 0;
        }
    }
    page[24] = scale;
    page[25] = BIN_AT / 4u;
    page[26] = BIN_AT / 4u + bin_words; /* list_word's bound: the records' and lists' words, never 0 */
    left[0] = KHR2D_CELLS - marked;
    left[1] = marked;
    if (cells != NULL) {
        const uint64_t signed_from = armGetSystemTick();
        cells->in.inst = stage_inst;
        cells->in.n = n;
        cells->in.bins = stage_bins;
        cells->in.params = page;
        cells->in.scale = scale;
        khdays_r2d_cell_sigs(&cells->in, cells->sig);
        if (cells->keep) {
            r2d.kept += khdays_r2d_keep_cells(stage_bins, cells->was, cells->sig, cells->refresh, left);
            ++r2d.keep_frames;
            r2d.whole += cells->was == NULL;
        }
        r2d.sign_ticks += armGetSystemTick() - signed_from;
    }
    r2d.left_gather += left[1];
    r2d.worst_gather = left[1] > r2d.worst_gather ? left[1] : r2d.worst_gather;
    memcpy(base + SLICE_AT(engine), page, sizeof(page));
    memcpy(base + SLICE_AT(engine) + UNIFORMS, stage_inst, (size_t)n * sizeof(KhR2dInstance));
    memcpy(base + SLICE_AT(engine) + UNIFORMS + BIN_AT, stage_bins, (size_t)bin_words * 4u);
    ++r2d.drawn;
    ++r2d.drawn_all;
    if (((page[20] >> 25) & 1u) != 0u && (desc[KD_FLAGS] & KDF_BG0_IS_3D) != 0u) { /* bit 25: a blend frame (khdays_r2d_build) */
        static unsigned blends;
        if (blends++ % 300u == 0u) {
            log_present("raster2d: blend over the 3D: %u engine frames drawn so far (this one %d quads, BLDCNT 0x%x)", blends, n,
                        desc[KD_BLEND]);
        }
    }
    if ((page[20] & KHR2D_PARAM_GATHER) != 0u) {
        static unsigned gathers;
        ++r2d.gathered;
        if (gathers++ % 300u == 0u) {
            log_present("raster2d: the gather: %u engine frames drawn so far (engine %d, %d quads, %u elements, BLDCNT 0x%x)", gathers,
                        engine, n, desc[KD_ELEMENTS], desc[KD_BLEND]);
        }
    }
    {
        /* the fault map: whether the raster drew quads or only cleared, when that changes for an engine */
        static int had_quads[2] = {-1, -1};
        static unsigned quad_lines;
        if ((n > 0) != had_quads[engine] && quad_lines < 200u) {
            ++quad_lines;
            log_present("raster2d: engine %d now draws %d quads (scale %u, target 0x%010llx)", engine, n, scale,
                        (unsigned long long)dkImageGetGpuAddr(image));
        }
        had_quads[engine] = n > 0;
    }
    if (!r2d.first_logged) { /* the hardware's first raster2d frame: what it drew, if the GPU faults right after */
        r2d.first_logged = 1;
        log_present("raster2d: first frame drawn: engine %d, %d quads, %u elements, hd %u words", engine, n,
                    desc[KD_ELEMENTS], (unsigned)(hd_ext.size / 4u));
    }

    {
        /* the compose's own image descriptors (its set is bound at this point of the list): engine e's picture is handle 1 + e,
         * rgba8, the image compose2d.comp writes at its binding 2 */
        const DkResHandle target = dkMakeImageHandle(1u + (uint32_t)engine);
        const DkBufExtents page_ext = {gpu + SLICE_AT(engine), UNIFORMS};
        DkBufExtents bufs[3];
        const DkShader *sh[1] = {&r2d.comp};
        if (hd_ext.size == 0u) {
            hd_ext = block; /* no HD memory (addr 0, size 0 -- an invalid binding): the block stands in, the shader reads 0 words of it */
        }
        bufs[0] = block; /* the whole `fixed' block: ONE base address, the areas are word offsets in the page */
        /* no HD memory (addr 0, size 0 -- an invalid binding): the block stands in, the shader's reads stay under the page's 0 words */
        bufs[1] = hd_ext;
        bufs[2].addr = gpu + SLICE_AT(engine) + UNIFORMS;
        bufs[2].size = BIN_AT + (uint32_t)bin_words * 4u;
        khdays_nx_shader_publish(cmdbuf, r2d.code); /* shader_harden: the shader cache invalidated before first use */
        dkCmdBufBindShaders(cmdbuf, DkStageFlag_Compute, sh, 1);
        dkCmdBufBindStorageBuffers(cmdbuf, DkStage_Compute, 0, bufs, 3);
        dkCmdBufBindUniformBuffers(cmdbuf, DkStage_Compute, 0, &page_ext, 1);
        dkCmdBufBindImages(cmdbuf, DkStage_Compute, 0, &target, 1);
        if (left[0] != 0u) {
            dkCmdBufDispatchCompute(cmdbuf, 256u / 8u, 192u / 8u, 1);
        }
        if (left[1] != 0u) { /* STEP 9: the marked cells, the other shader's (each leaves the other's cells: no barrier between) */
            sh[0] = &r2d.gather;
            dkCmdBufBindShaders(cmdbuf, DkStageFlag_Compute, sh, 1);
            dkCmdBufDispatchCompute(cmdbuf, 256u / 8u, 192u / 8u, 1);
        }
    }
    /* the picture's texels written and visible to what reads the image next (the quads' fix, the one-screen pass) */
    dkCmdBufBarrier(cmdbuf, DkBarrier_Full, DkInvalidateFlags_Image);
    /* the fault map: this engine's raster got to its end (compose2d_deko3d.c's queue_died reads it) */
    dkCmdBufReportCounter(cmdbuf, DkCounter_Timestamp, step);
    return 1;
}

void khdays_raster2d_counts(uint32_t *drawn, uint32_t fell[KHR2D_FB_KINDS])
{
    *drawn = r2d.drawn;
    memcpy(fell, r2d.fell, sizeof(r2d.fell));
    r2d.drawn = 0u;
    memset(r2d.fell, 0, sizeof(r2d.fell));
}

void khdays_raster2d_engine_causes(uint32_t causes[KHR2D_EC_KINDS])
{
    memcpy(causes, r2d.causes, sizeof(r2d.causes));
    memset(r2d.causes, 0, sizeof(r2d.causes));
}

void khdays_raster2d_element_causes(uint32_t causes[KHR2D_XC_KINDS])
{
    memcpy(causes, r2d.el_causes, sizeof(r2d.el_causes));
    memset(r2d.el_causes, 0, sizeof(r2d.el_causes));
}

void khdays_raster2d_gather_counts(uint32_t *gathered, uint32_t blockers[KHR2D_FB_KINDS])
{
    if (r2d.drawn_all != 0u) {
        log_present("raster2d: %.0f quads an engine frame, the gather's cells %.0f of 768 in its frames, the list made in %.2f ms of CPU",
                    (double)r2d.quads / r2d.drawn_all, r2d.gathered != 0u ? (double)r2d.cells / r2d.gathered : 0.0,
                    (double)r2d.build_ticks / 19200.0 / r2d.drawn_all);
    }
    if (r2d.drawn_all != 0u) {
        log_present("raster2d_keep: %u engine frames, %.0f of 768 cells kept each (%u frames knew nothing to keep); the gather drew %.0f cells a "
                    "frame, %u at the worst; %.2f ms of CPU to sign",
                    r2d.keep_frames, r2d.keep_frames != 0u ? (double)r2d.kept / r2d.keep_frames : 0.0, r2d.whole,
                    (double)r2d.left_gather / r2d.drawn_all, r2d.worst_gather,
                    (double)armTicksToNs(r2d.sign_ticks) / 1e6 / r2d.drawn_all);
    }
    r2d.sign_ticks = r2d.kept = r2d.left_gather = 0u;
    r2d.keep_frames = r2d.whole = r2d.worst_gather = 0u;
    r2d.quads = r2d.cells = r2d.build_ticks = 0u;
    r2d.drawn_all = 0u;
    *gathered = r2d.gathered;
    memcpy(blockers, r2d.blockers, sizeof(r2d.blockers));
    r2d.gathered = 0u;
    memset(r2d.blockers, 0, sizeof(r2d.blockers));
}
