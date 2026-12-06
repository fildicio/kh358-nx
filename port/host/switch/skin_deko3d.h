/* GPU skinning for the mod models (skin.comp, port/shaders/skin.comp.hlsl -- the kernel's data contract
 * is its header): each mesh's neutral vertices uploaded once at its model's load, each draw's skinning
 * a compute dispatch of the frame's palette and constants instead of skin_vertices
 * (port/runtime/mods/models.cpp). [graphics] gpu_skinning (profile_switch.c): 0 off, 1 on, 2 validate
 * (the CPU skins too and the kernel's output is compared with it).
 *
 * The game thread registers meshes and sends requests (window_switch.c khdays_host_gpu_skin_*); a
 * request is sealed to the list3d serial shown next (khdays_skin_nx_shown, display.c's show_list) and
 * dispatched in that frame's own command buffer (khdays_skin_nx_record, raster3d_deko3d.c submit),
 * read back and counted after the fence (khdays_skin_nx_collect). Nothing here runs when the setting
 * is off. */
#ifndef KHDAYS_SKIN_DEKO3D_H
#define KHDAYS_SKIN_DEKO3D_H

#include <stdint.h>
#include <deko3d.h>

/* A mesh's neutral vertices (and its index buffer) uploaded once, keyed by its Mesh*. 0 when the GPU
 * has no room; the mesh then skins on the CPU as always. */
int khdays_skin_nx_register(const void *mesh, const void *neutral, int32_t vertices, const void *indices,
                            int32_t triangles);

/* One mesh's skinning for the frame being drawn (models.cpp draw): its palette (16 floats a joint) and
 * the kernel's constants are copied; `reference` (KhdaysG3dClipVertex[vertices]) and `reference_past`
 * (a byte a vertex) are the CPU's own answers, copied when validating. 0 when not taken (the CPU path
 * runs as always). */
int khdays_skin_nx_request(const void *mesh, const void *palette, int32_t joints, const void *unskinned,
                           const void *proj, const void *material, const void *lights, float side_x, float side_y,
                           float offset_x, float offset_y, float tex_w, float tex_h, int lit, int cull, int sky,
                           int vertex_alpha_blended, const float unlit_rgb[3], const void *reference,
                           const void *reference_past, int32_t vertices);

/* The list being shown is closed (display.c show_list): the requests sent so far belong to
 * khdays_display_3d_serial() from now on. */
void khdays_skin_nx_shown(void);

/* The window thread records this frame's dispatches (raster3d_deko3d.c submit), before the native 3D's
 * draws: `serial` is the frame package's list3d_serial, `stamp` a 16-byte GPU timestamp slot for the
 * skin's own span. */
/* The scratch memory a warp of the kernel needs (its .dksh), 0 with gpu_skinning off: the 3D queue it runs on is
 * made with at least this much, or binding the kernel aborts. */
uint32_t khdays_skin_nx_scratch(void);
void khdays_skin_nx_record(DkCmdBuf cmd, uint32_t serial, DkGpuAddr stamp);

/* The window thread, after the fence: validate (gpu_skinning = validate) compares the kernel's output
 * with the CPU's, and every 300 frames the gpu_skinning: line goes to the log. `gpu_ms` is the skin
 * dispatches' own GPU span (the stamps above). */
void khdays_skin_nx_collect(double gpu_ms);

#endif /* KHDAYS_SKIN_DEKO3D_H */
