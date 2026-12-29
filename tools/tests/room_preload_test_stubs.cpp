/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 fildicio and contributors */
// The game's side room_preload_test.cpp links past (models.cpp, names.cpp and the motions call into the
// DS game, g3d, characters and the host): empty stand-ins, each returning "nothing" (0, false, null).
// Only khdays_g3d_mod_past_sides is real (g3d_geometry.c's own body): the chunk marks read it.
// The host settings the loader reads are the Switch's defaults (off).
#include <chrono>
#include <cstdint>
#include <string>

namespace khdays::kh2_enemies {
struct HeldMotion;
bool held_motion(unsigned, HeldMotion &)
{
    return false;
}
bool held_weapon_drawn(unsigned, const float *, unsigned long)
{
    return false;
}
} // namespace khdays::kh2_enemies

namespace khdays::hd_fonts {
int probe(const std::string &)
{
    return 0;
}
} // namespace khdays::hd_fonts

extern "C" {
uint32_t khdays_g3d_mod_past_sides(float x, float y, float w, float kx, float ky)
{
    return (x > kx * w ? 1u : 0u) | (x < -kx * w ? 2u : 0u) | (y > ky * w ? 4u : 0u) | (y < -ky * w ? 8u : 0u);
}
int khdays_switch_query_performance_counter(long long *out)
{
    *out = std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
               .count();
    return 1;
}
int khdays_switch_query_performance_frequency(long long *out)
{
    *out = 1000000000LL;
    return 1;
}
int khdays_host_cull_frustum(void) { return 0; }
int khdays_host_gpu_skin_chunks(void) { return 0; }
int khdays_host_gpu_skin_guard(void) { return 0; }
int Collision_RunRayCast(void) { return 0; }
int GetTrackEntryBase(void) { return 0; }
int Vec3ScaleAddQ27(void) { return 0; }
int khdays_character_drawn_object(void) { return 0; }
int khdays_characters_action(void) { return 0; }
int khdays_characters_clip_mark(void) { return 0; }
int khdays_characters_file(void) { return 0; }
int khdays_characters_model(void) { return 0; }
int khdays_characters_play_none(void) { return 0; }
int khdays_characters_played(void) { return 0; }
int khdays_controls_walk_share(void) { return 0; }
int khdays_dump_allowed(void) { return 0; }
int khdays_g3d_base(void) { return 0; }
int khdays_g3d_camera(void) { return 0; }
int khdays_g3d_clip_polygon(void) { return 0; }
int khdays_g3d_command(void) { return 0; }
int khdays_g3d_draw_begin(void) { return 0; }
int khdays_g3d_draw_end(void) { return 0; }
int khdays_g3d_light(void) { return 0; }
int khdays_g3d_material(void) { return 0; }
int khdays_g3d_matrices(void) { return 0; }
int khdays_g3d_mod_cull_sides(void) { return 0; }
int khdays_g3d_mod_polygon(void) { return 0; }
int khdays_g3d_mod_skinned_guarded(void) { return 0; }
int khdays_g3d_mod_skinned_inside(void) { return 0; }
int khdays_g3d_mod_skinned_keys(void) { return 0; }
int khdays_g3d_mod_skinned_partial(void) { return 0; }
int khdays_g3d_mod_skip(void) { return 0; }
int khdays_g3d_mod_translucent(void) { return 0; }
int khdays_g3d_param_count(void) { return 0; }
int khdays_g3d_set_clip_owner(void) { return 0; }
int khdays_g3d_set_tint(void) { return 0; }
int khdays_kh2_corridors_begin(void) { return 0; }
int khdays_hd_title_animations_begin(void) { return 0; }
int khdays_kh2_corridors_node(void) { return 0; }
int khdays_kh2_corridors_shape(void) { return 0; }
int khdays_kh2_enemies_draw_begin(void) { return 0; }
int khdays_kh2_enemies_light(void) { return 0; }
int khdays_kh2_enemies_map_hidden(void) { return 0; }
int khdays_link_frame(void) { return 0; }
int khdays_link_frame_seconds(void) { return 0; }
int khdays_log_marks(void) { return 0; }
int khdays_overlay_loaded(void) { return 0; }
int khdays_reference(void) { return 0; }
int khdays_rom_file_count(void) { return 0; }
int khdays_rom_file_info(void) { return 0; }
int khdays_shadow_capturing(void) { return 0; }
int khdays_shadow_has_sprite(void) { return 0; }
int khdays_shadow_lists_finished(void) { return 0; }
int khdays_shadow_outcome(void) { return 0; }
int khdays_shadow_sprite_active(void) { return 0; }
int khdays_switch_create_directory(void) { return 0; }
int khdays_walk_model_draw(void) { return 0; }
int khdays_walk_model_draw_end(void) { return 0; }
void *khdays_window = nullptr;
unsigned long long khdays_events_memory_free(void) { return 1ull << 32; }
void khdays_g3d_ledger_draw(int) {}
void khdays_g3d_ledger_shape(int, int) {}
void khdays_g3d_model_note(const char *, int, int, int) {}
int khdays_g3d_pre_count(void) { return 0; }
void khdays_stall_part_add(int, unsigned long long) {}
unsigned long long khdays_stall_part_now(void) { return 0; }
int khdays_display_dual_3d(void) { return 0; }
void khdays_g3d_set_capture_only(int) {}
int khdays_area_take(double *, unsigned *) { return 0; }
unsigned khdays_display_3d_serial(void) { return 0; }
int khdays_g3d_mod_skinned_run(int, int, unsigned, unsigned, int) { return 0; }
void khdays_g3d_set_layer(int) {}
int khdays_host_gpu_skin_runs(void) { return 0; }
int khdays_host_near_clip(void) { return 0; }
int khdays_hd_title_animations_active(void) { return 0; }
int khdays_hd_title_animations_texture(const char *) { return -1; }
int khdays_situation_event_now(void) { return 0; }
}
