/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
/* GPU skinning for the mod models (skin.comp, port/shaders/skin.comp.hlsl -- the kernel's data contract
 * is its header): each mesh's neutral vertices (and its triangles) uploaded once at its model's load,
 * each draw's skinning a compute dispatch of the frame's palettes and constants instead of
 * skin_vertices (port/runtime/mods/models.cpp). The kernel writes the finished rows (the viewport
 * placed, the backface rule applied: KhdaysG3dVertex, gfx/g3d.h) that the native 3D draws from the
 * skin output (KHDAYS_G3D_SKINNED records, gfx/g3d.h; the arena below).
 * [graphics] gpu_skinning (profile_switch.c): 0 off, 1 on, 2 validate (the CPU skins too and the
 * kernel's output is compared with it).
 *
 * The game thread registers meshes and sends requests (window_switch.c khdays_host_gpu_skin_*); a
 * request is sealed to the list3d serial shown next (khdays_skin_nx_shown, display.c's show_list) and
 * dispatched in that frame's own command buffer (khdays_skin_nx_record, raster3d_deko3d.c submit),
 * counted after the fence (khdays_skin_nx_collect). Nothing here runs when the setting is off. */
#ifndef KHDAYS_SKIN_DEKO3D_H
#define KHDAYS_SKIN_DEKO3D_H

#include <stdint.h>
#include <deko3d.h>

/* A mesh's neutral vertices (and its index buffer) uploaded once, keyed by its Mesh*. 0 when the GPU
 * has no room; the mesh then skins on the CPU as always. */
int khdays_skin_nx_register(const void *mesh, const void *neutral, int32_t vertices, const void *indices,
                            int32_t triangles);

/* A registered mesh's model gone (a room preloaded and dropped over its cap, room_preload.cpp): its
 * registry entry too, so a mesh later placed at the same address can never answer an old one's (the
 * entry was only a key and the arena's bytes stay; a re-registered mesh takes a fresh place). The
 * game thread, as register. */
void khdays_skin_nx_forget(const void *mesh);
/* The vertex arena's bytes not yet given out (khdays_host_gpu_skin_room). */
uint32_t khdays_skin_nx_room(void);

/* One mesh's skinning for the frame being drawn (models.cpp draw): its palette (16 floats a joint) and
 * the kernel's constants are copied; `reference` (KhdaysG3dClipVertex[vertices]) is the CPU's own
 * answer, copied when validating. `viewport` is finish_mod_polygon's placement (x1, y1, width, height:
 * khdays_g3d_mod_viewport), `draw_attr` the polygon attributes' cull bits (0x80 draws the front, 0x40
 * the back), `triangles` the mesh's index count / 3. Returns the row base the mesh's finished rows
 * take in the skin output (KhdaysG3dPolygon's `first` there: + 3 a triangle, KHDAYS_G3D_SKINNED), or 0
 * / a KHDAYS_HOST_SKIN_REFUSED_* negative (../../app/host.h, the cause for the tally models.cpp logs)
 * when not taken (the CPU path runs as always). */
int32_t khdays_skin_nx_request(const void *mesh, const void *palette, int32_t joints, const void *unskinned,
                               const void *proj, const void *material, const void *lights, float side_x, float side_y,
                               float offset_x, float offset_y, float tex_w, float tex_h, int lit, int cull, int sky,
                               int vertex_alpha_blended, const float unlit_rgb[3], const void *reference,
                               int32_t vertices, int32_t triangles, const float viewport[4], uint32_t draw_attr);

/* skin_list (skin_list.h): the next request may skin only the triangles whose byte of `out` is 0, `kept` of the mesh's; the
 * arrays are read during that request and no later. khdays_switch_skin_listed: whether the last request took it (its rows are
 * then the kept triangles', one after another, not the mesh's). The game thread, as the request. */
void khdays_switch_skin_list(const uint32_t *indices, const unsigned char *out, uint32_t kept);
int khdays_switch_skin_listed(void);

/* The list being shown is closed (display.c show_list): the requests sent so far belong to
 * khdays_display_3d_serial() from now on. */
void khdays_skin_nx_shown(void);
/* The window thread took the picture of list `serial`: its rows are kept until it takes another. */
void khdays_skin_nx_hold(uint32_t serial);

/* The scratch memory a warp of the kernel needs (its .dksh), 0 with gpu_skinning off: the 3D queue it runs on is
 * made with at least this much, or binding the kernel aborts. */
uint32_t khdays_skin_nx_scratch(void);

/* The window thread records this frame's dispatch (raster3d_deko3d.c submit), before the native 3D's
 * draws: `serial` is the frame package's list3d_serial, `stamp` a 16-byte GPU timestamp slot for the
 * skin's own span. */
void khdays_skin_nx_record(DkCmdBuf cmd, uint32_t serial, DkGpuAddr stamp);
/* CUT3D (gpu3d_trim's guard): the bytes the record above would dispatch for `serial` (its requests'
 * fields and data, the placement last) copied into out (room bytes), the bytes they need returned
 * (the size call when out is NULL); 0: no batch */
uint32_t khdays_skin_nx_batch_bytes(uint32_t serial, void *out, uint32_t room);

/* The skin output arena, the whole run of rows the kernel writes (KHDAYS_G3D_SKINNED's `first` indexes
 * it; the native 3D binds it as its vertices for skinned draws, native3d_deko3d.c). 0 before the GPU
 * skinning has opened. */
int khdays_skin_nx_arena(DkGpuAddr *addr, uint32_t *size);

/* The one-screen picture's placement of the whole 3D (onescreen_switch.c's place_all, a "group all" shape:
 * x' = k x + dx, y' = k y + dy in the DS's dots), which the CPU's rows get by moving their vertices: the
 * kernel's get it through their viewport at the next record. Identity is (1, 0, 0). The window thread. */
void khdays_skin_nx_place(float k, float dx, float dy);

/* The window thread, after the fence: validate (gpu_skinning = validate) compares the kernel's output
 * with the CPU's, and every 300 frames the gpu_skinning: line goes to the log. `gpu_ms` is the skin
 * dispatch's own GPU span (the stamps above). */
void khdays_skin_nx_collect(double gpu_ms);

/* The CPU skin+clip a sampled frame ran for the meshes the GPU skinned instead (models.cpp, every
 * 300th frame, the result thrown away): the measured cost per vertex, times the vertices skipped,
 * is the log's honest "CPU saved". */
void khdays_skin_nx_cpu_sample(double cpu_ms, int32_t vertices);

#endif /* KHDAYS_SKIN_DEKO3D_H */
