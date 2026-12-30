// A mod's models drawn instead of the game's (models.h): matrices column-major for column vectors;
// each joint drawn with K_j = T(head now) * linear(D_G) * C_j * T(-head_j), D_G = M_G * inverse(W_G)
// for the node G it follows and C_j its rest pose correction; faces culled as the file says unless
// <model>.bones.txt says otherwise (docs/RENDERING.md, "Mods' graphics"). A replaced room plays its own
// animation (room_animation.cpp) by the game's frames, stopped while the game is paused.

#include "model_parts.h"
#include "../core/stall_parts.h"
#include "models_evict.h"
#include "../core/phases.h"
#include "../core/split.h"

#include <atomic>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#ifdef KHDAYS_SWITCH
#include <malloc.h> // mallinfo (khdays_models_log_maps)
#endif
#include "../../host/switch/slow_watch.h" // absent_note's gate (pure C)
#include "../../host/switch/skin_list.h" // the kept triangles' rows (pure C)

#include "kh2_corridors.h"
#include "hd_title_animations.h"

#include "../kh2_enemies/shell.h"
extern "C" {
int khdays_situation_event_now(void); /* ui/situation.h: a cutscene runs */
#include "../../host/app/host.h" // [video] culling (KHDAYS_HOST_NO_CULLING)
#include "../../gfx/character_shadow.h" // khdays_shadow_capturing (models.cpp's gpu_skin_translucent gate)
#include "../core/clock.h"
}
#ifdef KHDAYS_SWITCH
#include <strings.h> // strcasecmp
#include <unistd.h>
extern "C" int khdays_switch_room_wait(void); /* profile_switch.c: settings.ini room_wait */
extern "C" int khdays_switch_hd_ahead(void);     /* profile_switch.c: settings.ini hd_ahead */
extern "C" int khdays_switch_models_keep(void); /* ... models_keep */
extern "C" int khdays_switch_hd_model_wait(void); /* profile_switch.c: settings.ini hd_model_wait */
extern "C" int khdays_switch_player_ahead(void); /* profile_switch.c: settings.ini player_ahead */
extern "C" int khdays_mods_indexed(void);        /* core/rom.cpp: the mods' folders all listed */
extern "C" int khdays_switch_models_evict(void); /* profile_switch.c: settings.ini models_evict */
extern "C" int khdays_switch_room_keep(void);    /* profile_switch.c: settings.ini room_keep */
extern "C" int khdays_switch_room_floor_decals(void); /* profile_switch.c: settings.ini room_floor_decals */
extern "C" int khdays_switch_room_layers(void);       /* profile_switch.c: settings.ini room_layers */
extern "C" void khdays_switch_load_boost_enter(const char *reason); /* switch_sys.c: settings.ini load_boost */
extern "C" void khdays_switch_load_boost_poll(void);
extern "C" void khdays_switch_load_boost_leave(void);
extern "C" void khdays_switch_skin_list(const std::uint32_t *indices, const unsigned char *out, std::uint32_t kept);
extern "C" int khdays_switch_skin_listed(void); /* skin_deko3d.c: settings.ini skin_list */
#endif
extern "C" int khdays_display_dual_3d(void); // runtime/display/display.c: dual_ds_models
extern "C" int khdays_area_take(double *ms, unsigned *vblanks); /* core/overlays.c: area_timer */
#ifdef KHDAYS_SWITCH
#include "../../host/switch/tt_test.h"
extern "C" void khdays_native3d_nx_probe_cycle_arm(void); /* native3d_deko3d.c: probe_cycle's start */
#endif

namespace khdays::model_parts {

// The rooms' models that stand for the rest of a room (room_half.h), and whether this draw is the whole in one's place.
khdays::room::Halves room_halves;
bool drawn_by_half = false;
Mat half_rest_inverse = kIdentity; // the shown one's first node
// The draw is one of Days's ovals drawn as KH2's corridor (kh2_corridors.h): its shapes left out.
bool corridor_drawn = false;
// The draw is a Days enemy standing in for a KH2 enemy, whose model was drawn in its place (runtime/kh2_enemies): its
// shapes left out.
bool kh2_enemy_drawn = false;
// The draw is a world title's model, drawn as an effect from KH1 or KH2 instead (hd_title_animations.h): its
// shapes are left out.
bool title_drawn = false;
// The draw is the room's (a mission world's model, the game's or a mod's in its place) while a KH2 enemy's script hides
// the map (Final Xemnas's laser dome, 8:6 to 8:7): its shapes left out, the room black.
bool room_hidden = false;

// A KH2 model drawn in a pose of the port's (khdays_models_draw_posed): its bones' model-space matrices, KH2's
// centimetres; null for every other draw.
const std::vector<khdays::assets::kh2::Mat4> *posed_now = nullptr;
const float *posed_projection = nullptr; // its projection, when given (else the draw's now)
std::uint32_t posed_hidden = 0;         // its parts hidden (bit n part n; KH2's hidePart)

// Each joint of a KH2 model (the importer names them kh2_<bone>) on its bone's matrix in `posed_now`, in metres, on
// the draw's base
void pose_given(Model &m, const Mat &base)
{
    if (m.kh2_bone.size() != m.joints.size()) {
        m.kh2_bone.assign(m.joints.size(), -1);
        for (std::size_t j = 0; j < m.joints.size(); ++j)
            if (m.joints[j].name.rfind("kh2_", 0) == 0)
                m.kh2_bone[j] = std::atoi(m.joints[j].name.c_str() + 4);
    }
    for (std::size_t j = 0; j < m.joints.size(); ++j) {
        const int b = m.kh2_bone[j];
        if (b < 0 || static_cast<std::size_t>(b) >= posed_now->size())
            continue;
        Mat g;
        std::copy((*posed_now)[static_cast<std::size_t>(b)].begin(), (*posed_now)[static_cast<std::size_t>(b)].end(),
                  g.begin());
        skin[j] = mul(mul(base, in_metres(g)), m.joints[j].inverse_bind);
    }
}

void trace_floor(const Model &m, const std::string &state)
{
    if (!tracing())
        return;
    FloorTrace &t = floor_traces[m.name];
    if (t.said != state)
        khdays_log("models: %s: IKAdjust %s", m.name.c_str(), state.c_str());
    t.said = state;
}

Floor floor_of(const Model &m, const Mat &base)
{
    Floor f;
    float camera[16];
    const bool feet = (m.kh2_skeleton != nullptr && !m.kh2_skeleton->feet.empty()) ||
                      (m.kh2_own_skeleton != nullptr && !m.kh2_own_skeleton->feet.empty() && !m.kh2_own_slots.empty());
    if (!m.kh2_ik_adjust || !feet || drawn_object == nullptr || !khdays_g3d_camera(camera)) {
        trace_floor(m, "off: ik_adjust off, no feet in the model or no camera yet");
        return f;
    }
    const KhdaysRef object = KHDAYS_REF(drawn_object);
    const auto found = grounds.find(object - 0x24U);
    if (found == grounds.end() || khdays_events_vblank_count() - found->second.vblank > 4U) {
        if (tracing()) { // the actors settled lately near its render object, to find the link to its mover
            std::string near;
            for (const auto &[record, g] : grounds) {
                const long long off = static_cast<long long>(object) - static_cast<long long>(record);
                if (khdays_events_vblank_count() - g.vblank > 4U || off < -0x4000 || off > 0x4000)
                    continue;
                char one[64];
                std::snprintf(one, sizeof(one), " %08x (render object - record = %lld)", record, off);
                near += one;
            }
            trace_floor(m, found == grounds.end() ? "off: no mover's owner at render object - 0x24; near:" +
                                                        (near.empty() ? std::string(" none") : near)
                                                  : "off: its mover was not put on a floor lately");
        }
        return f;
    }
    const auto *mover = static_cast<const unsigned char *>(KHDAYS_W(found->second.mover));
    KhdaysRef record = 0;
    s32 speed = 0;
    u16 index = 0;
    std::memcpy(&record, mover, 4);
    std::memcpy(&speed, mover + 0x38, 4);
    std::memcpy(&index, mover + 0x46, 2);
    const bool on_floor = speed == static_cast<s32>(0x80000000U); // Mover_ResolveFloor: landed
    if (record != found->first || static_cast<std::int16_t>(index) < 0 || !on_floor) {
        trace_floor(m, !on_floor ? "off: its actor is not on the floor" : "off: its mover changed");
        return f;
    }
    // the locals the game's functions read are passed by reference: the game thread's stack must be
    // in the game's memory (it is, as the game's own casts pass theirs)
    int here = 0;
    if (static_cast<std::uintptr_t>(reinterpret_cast<const unsigned char *>(&here) - khdays_window) >= 0x100000000ULL) {
        trace_floor(m, "off: the game thread's stack is outside the game's memory");
        return f;
    }
    trace_floor(m, "on");
    Mat view_of_world;
    std::copy(camera, camera + 16, view_of_world.begin());
    Mat cm = kIdentity; // KH2's centimetres to the model's metres
    cm[0] = cm[5] = cm[10] = 0.01F;
    f.world = mul(inverse(view_of_world), mul(base, cm)); // Days' world is y up, as the solver's
    FloorTrace *t = tracing() ? &floor_traces[m.name] : nullptr;
    if (t != nullptr && ++t->draws % 60U == 0U) {
        s32 at[3] = {};
        std::memcpy(at, static_cast<const unsigned char *>(KHDAYS_W(record)) + 0xa8, sizeof(at));
        khdays_log("models: %s: IKAdjust %u rays, %u hits; actor at %.2f %.2f %.2f, model at %.2f %.2f %.2f; "
                   "last ray %.2f %.2f %.2f to %.2f %.2f %.2f, hit %.2f %.2f %.2f (Days' world)",
                   m.name.c_str(), t->rays, t->hits, static_cast<double>(at[0]) / 4096.0,
                   static_cast<double>(at[1]) / 4096.0, static_cast<double>(at[2]) / 4096.0,
                   static_cast<double>(f.world[12]), static_cast<double>(f.world[13]), static_cast<double>(f.world[14]),
                   static_cast<double>(t->from[0]), static_cast<double>(t->from[1]), static_cast<double>(t->from[2]),
                   static_cast<double>(t->to[0]), static_cast<double>(t->to[1]), static_cast<double>(t->to[2]),
                   static_cast<double>(t->hit[0]), static_cast<double>(t->hit[1]), static_cast<double>(t->hit[2]));
        t->rays = t->hits = 0;
    }
    f.ray = [record, index, t](const std::array<float, 3> &from, const std::array<float, 3> &to,
                               std::array<float, 3> &hit) {
        if (t != nullptr) {
            ++t->rays;
            t->from = from;
            t->to = to;
        }
        struct Vec {
            s32 x, y, z;
        };
        struct Params { // CollCastParams
            KhdaysRef origin, direction;
            s32 radius;
            u16 unit, flags;
            KhdaysRef exclude;
        };
        const auto fx = [](float v) { return static_cast<s32>(std::lround(v * 4096.0F)); };
        Vec origin{fx(from[0]), fx(from[1]), fx(from[2])};
        Vec direction{fx(to[0] - from[0]), fx(to[1] - from[1]), fx(to[2] - from[2])};
        Vec at{};
        Params params{KHDAYS_REF(&origin), KHDAYS_REF(&direction), 0, 0, 0, record};
        const KhdaysRef world = GetTrackEntryBase(index);
        if (world == 0)
            return false;
        const KhdaysRef h = Collision_RunRayCast(world, KHDAYS_REF(&params));
        if (h == 0)
            return false;
        s32 distance = 0;
        std::memcpy(&distance, static_cast<const unsigned char *>(KHDAYS_W(h)) + 12, 4);
        Vec3ScaleAddQ27(distance, KHDAYS_REF(&direction), KHDAYS_REF(&origin), KHDAYS_REF(&at));
        hit = {static_cast<float>(at.x) / 4096.0F, static_cast<float>(at.y) / 4096.0F,
               static_cast<float>(at.z) / 4096.0F};
        if (t != nullptr) {
            ++t->hits;
            t->hit = hit;
        }
        return true;
    };
    f.on = true;
    return f;
}

// The picture a mesh shows after `frames` game frames: its own, or the one its changing texture is on.
Mesh::Picture picture_now(const Mesh &mesh, std::uint64_t frames)
{
    Mesh::Picture now{mesh.replacement, mesh.tex_w, mesh.tex_h, mesh.translucent};
    if (!mesh.frames.empty()) {
        const Mesh::Picture &p =
            mesh.frame_pictures[khdays::room::frame_at(mesh.frames, mesh.frames_loop, mesh.frames_loop_from, frames)];
        if (p.replacement >= 0)
            now = {p.replacement, p.w, p.h, mesh.translucent || p.translucent};
    }
    return now;
}

// Triangle `t`'s polygon attributes, from the mesh's `attr` and its corners' vertex alpha; false when
// the triangle is not drawn (under a mask's cutoff, or blended down to nothing).
bool triangle_attr(const Mesh &mesh, std::size_t t, uint32_t attr, uint32_t &out)
{
    out = attr;
    if (mesh.vertex_alpha == VertexAlpha::ignored)
        return true;
    const float alpha = (static_cast<float>(mesh.vertices[mesh.indices[t]].color[3]) +
                         static_cast<float>(mesh.vertices[mesh.indices[t + 1]].color[3]) +
                         static_cast<float>(mesh.vertices[mesh.indices[t + 2]].color[3])) /
                        (3.0F * 255.0F);
    if (mesh.vertex_alpha == VertexAlpha::cut)
        return alpha >= mesh.cutoff;
    // blended: the vertex alphas are blended across the polygon; a fully clear one is skipped
    return alpha > 0.0F;
}

// Whether every vertex of a boxed mesh lands inside the box finish_mod_polygon would leave untouched
// (g3d_geometry.c khdays_g3d_mod_skinned_inside): |x| and |y| by half the cull sides' margin of w, z
// between -w and MOD_FAR * w. The kernel's finished rows are then exactly the CPU's (no clip pass runs,
// the depth clamp is its own) and no triangle can lie wholly past a view side. A boxed mesh's vertices
// all follow one joint's matrix (model_load.cpp box_meshes), so its box under that one image covers
// every vertex (convexity).
// guard (gpu_skin_guard, an opaque mesh): the guard band's predicate instead (khdays_g3d_mod_skinned_guarded):
// the hardware clips what reaches past the sides, a triangle wholly past one is recorded where the CPU would
// skip it (both take its one place in the ordinal stream) and the hardware draws nothing of it.
// The view sides a box (low..high under s, then proj) lies wholly past, a bit each (khdays_g3d_mod_past_sides);
// 0 when it reaches into the view. Every point of the box is a convex mix of its corners, so a side all eight
// corners lie past is a side every vertex inside lies past.
static unsigned box_past_sides(const Mat &s, const Mat &proj, const std::array<float, 3> &low,
                               const std::array<float, 3> &high, float side_x, float side_y)
{
    unsigned past = 0xfu;
    for (std::size_t c = 0; c < 8 && past != 0; ++c) {
        const auto p = point(s, {(c & 1) != 0 ? high[0] : low[0], (c & 2) != 0 ? high[1] : low[1],
                                 (c & 4) != 0 ? high[2] : low[2]});
        past &= khdays_g3d_mod_past_sides(proj[0] * p[0] + proj[4] * p[1] + proj[8] * p[2] + proj[12],
                                          proj[1] * p[0] + proj[5] * p[1] + proj[9] * p[2] + proj[13],
                                          proj[3] * p[0] + proj[7] * p[1] + proj[11] * p[2] + proj[15], side_x, side_y);
    }
    return past;
}

unsigned mark_chunks(const Mesh &mesh, const Mat &s, const Mat &proj, float side_x, float side_y,
                     std::vector<unsigned char> &need, std::vector<unsigned char> &past)
{
    unsigned left = 0;
    need.assign(mesh.vertices.size(), 0);
    past.assign(mesh.vertices.size(), 0);
    for (const Mesh::Chunk &chunk : mesh.chunks) {
        const unsigned sides = box_past_sides(s, proj, chunk.low, chunk.high, side_x, side_y);
        const std::uint32_t *at = mesh.indices.data() + static_cast<std::size_t>(chunk.first) * 3;
        const std::uint32_t *end = at + static_cast<std::size_t>(chunk.count) * 3;
        if (sides == 0) {
            for (; at < end; ++at)
                need[*at] = 1;
        } else {
            for (; at < end; ++at)
                past[*at] = static_cast<unsigned char>(past[*at] | sides);
            ++left;
        }
    }
    return left;
}

CullFrustum cull_frustum(float side_x, float side_y)
{
    // side_x = KHDAYS_G3D_CULL_MARGIN * widen, side_y = KHDAYS_G3D_CULL_MARGIN (khdays_g3d_mod_cull_sides)
    const float grow = 1.0F + kFrustumMargin;
    return {side_x / KHDAYS_G3D_CULL_MARGIN * grow, side_y / KHDAYS_G3D_CULL_MARGIN * grow, grow};
}

unsigned frustum_past(const CullFrustum &f, float x, float y, float z, float w)
{
    // each a linear half-space (homogeneous: no division by w), so a box or a triangle whose corners all lie
    // past one lies wholly past it; none meets the clip volume, whatever the sign of w (kx >= widen, ky and
    // kz >= 1: a point within the volume has w >= 0 and then lies inside each)
    return (x > f.kx * w ? 1u : 0u) | (x < -f.kx * w ? 2u : 0u) | (y > f.ky * w ? 4u : 0u) |
           (y < -f.ky * w ? 8u : 0u) | (z + f.kz * w < 0.0F ? 16u : 0u);
}

unsigned box_frustum_past(const Mat &s, const Mat &proj, const std::array<float, 3> &low,
                          const std::array<float, 3> &high, const CullFrustum &f)
{
    unsigned past = 0x1fu;
    for (std::size_t c = 0; c < 8 && past != 0; ++c) {
        const auto p = point(s, {(c & 1) != 0 ? high[0] : low[0], (c & 2) != 0 ? high[1] : low[1],
                                 (c & 4) != 0 ? high[2] : low[2]});
        past &= frustum_past(f, proj[0] * p[0] + proj[4] * p[1] + proj[8] * p[2] + proj[12],
                             proj[1] * p[0] + proj[5] * p[1] + proj[9] * p[2] + proj[13],
                             proj[2] * p[0] + proj[6] * p[1] + proj[10] * p[2] + proj[14],
                             proj[3] * p[0] + proj[7] * p[1] + proj[11] * p[2] + proj[15]);
    }
    return past;
}

unsigned mark_cells(const Mesh &mesh, const Mat &s, const Mat &proj, const CullFrustum &f,
                    std::vector<unsigned char> &need, std::vector<unsigned char> &past,
                    std::vector<unsigned char> *cell_left)
{
    unsigned left = 0;
    need.assign(mesh.vertices.size(), 0);
    past.assign(mesh.vertices.size(), 0);
    if (cell_left != nullptr)
        cell_left->assign(mesh.cells.size(), 0);
    for (std::size_t c = 0; c < mesh.cells.size(); ++c) {
        const Mesh::Chunk &cell = mesh.cells[c];
        const unsigned planes = box_frustum_past(s, proj, cell.low, cell.high, f);
        const std::uint32_t *t = mesh.cell_triangles.data() + cell.first;
        left += planes != 0 ? 1u : 0u;
        if (cell_left != nullptr)
            (*cell_left)[c] = planes != 0 ? 1 : 0;
        for (std::uint32_t i = 0; i < cell.count; ++i)
            for (std::uint32_t k = 0; k < 3; ++k) {
                const std::uint32_t v = mesh.indices[static_cast<std::size_t>(t[i]) * 3 + k];
                if (planes == 0)
                    need[v] = 1;
                else
                    past[v] = static_cast<unsigned char>(past[v] | planes);
            }
    }
    return left;
}

// cull_frustum: the planes a whole mesh lies past, under the joint boxes' skins as gpu_safe_box reads them (every
// skinned vertex is a convex mix of points within its joints' transformed boxes, and a half-space is convex)
static unsigned mesh_frustum_past(const Mesh &mesh, const std::vector<Mat> &skin, const Mat &unskinned,
                                  const Mat &proj, const CullFrustum &f)
{
    if (mesh.sky != 0)
        return 0; // a sky's vertices are turned, not moved (skin_blend): its boxes say nothing of where it is
    if (mesh.boxed)
        return box_frustum_past(mesh.box_joint < skin.size() ? skin[mesh.box_joint] : unskinned, proj, mesh.box_low,
                                mesh.box_high, f);
    if (!mesh.weights_ok || mesh.joint_boxes.empty())
        return 0;
    unsigned past = 0x1fu;
    for (const Mesh::JointBox &box : mesh.joint_boxes) {
        past &= box_frustum_past(box.joint < skin.size() ? skin[box.joint] : unskinned, proj, box.low, box.high, f);
        if (past == 0)
            break;
    }
    return past;
}

static bool gpu_safe_box(const Mesh &mesh, const std::vector<Mat> &skin, const Mat &unskinned, const Mat &proj,
                         float side_x, float side_y, bool guard)
{
    if (!(side_x > 0.0F) || !(side_y > 0.0F))
        return false;
    // one box's 8 corners under its joint's skin (its transform, the unskinned one's for a weight naming
    // no joint) all within the view's clipped sides
    const auto within = [&](std::uint32_t joint, const std::array<float, 3> &low, const std::array<float, 3> &high) {
        const Mat &s = joint < skin.size() ? skin[joint] : unskinned;
        for (std::size_t c = 0; c < 8; ++c) {
            const auto p = point(s, {(c & 1) != 0 ? high[0] : low[0], (c & 2) != 0 ? high[1] : low[1],
                                     (c & 4) != 0 ? high[2] : low[2]});
            const float x = proj[0] * p[0] + proj[4] * p[1] + proj[8] * p[2] + proj[12];
            const float y = proj[1] * p[0] + proj[5] * p[1] + proj[9] * p[2] + proj[13];
            const float z = proj[2] * p[0] + proj[6] * p[1] + proj[10] * p[2] + proj[14];
            const float w = proj[3] * p[0] + proj[7] * p[1] + proj[11] * p[2] + proj[15];
            // (a row behind the camera, w < 0: the inequalities cannot all hold there)
            if (!(guard ? khdays_g3d_mod_skinned_guarded(x, y, z, w, side_x, side_y)
                        : khdays_g3d_mod_skinned_inside(x, y, z, w, side_x, side_y)))
                return false;
        }
        return true;
    };
    // every skinned vertex is a convex mix of points within the transformed boxes (its joints' boxes, the
    // weights summing to 1: box_meshes weights_ok), and the sides' inequalities are convex -- so every box's
    // corners within them puts the whole mesh within, and the finish is identity for it (the kernel's rows
    // are then exactly the CPU's)
    if (mesh.boxed)
        return within(mesh.box_joint, mesh.box_low, mesh.box_high);
    for (const Mesh::JointBox &box : mesh.joint_boxes)
        if (!within(box.joint, box.low, box.high))
            return false;
    return !mesh.joint_boxes.empty();
}

extern "C" void log_present(const char *format, ...); /* present_deko3d.cpp's: the log the SD keeps */
extern "C" std::uint32_t khdays_display_3d_serial(void); /* runtime/display/display.c: greendiag */
void khdays_models_log_maps(const char *why); /* defined after placed_models: the maps' sizes at a model load */

// gpu_skinning's tally (gpu_skinning on or validate): why mesh draws stay on the CPU and what the
// request made of the rest, two lines in the logs every 300 model draws (gpu_gate_draw). A mesh draw is
// counted at its first failing gate, in gpu_wants's order. `held` is counted but is not a gate: a
// MODEL_ALIKE capture is made again every frame (khdays_g3d_replay_take keeps no draw whose records
// name kernel rows -- they would outlive their batch), so a captured draw skins here all the same.
static struct {
    unsigned model_draws, considered, held, unboxed, weights, no_sides, translucent, blended, sky, state, unsafe;
    unsigned sent, drew, triangles, refused, ref_args, ref_closed, ref_unreg, ref_batch, ref_arena, ref_memory;
    unsigned left; /* meshes left out whole, past a side of the view (their boxes) */
    unsigned partial, partial_rows, partial_polygons, partial_left; /* gpu_skin_partial's meshes and their
                                                                     * triangles' split (kernel rows, CPU
                                                                     * polygons, left out) */
    unsigned chunks, chunks_left; /* gpu_skin_chunks: the split meshes' runs looked at, and left out by their boxes */
} gpu_gates;

static void gpu_gate_report(void)
{
    const auto &t = gpu_gates;
    /* both logs: khdays_log is the session's, log_present the SD's present.log */
    for (int twice = 0; twice < 2; ++twice) {
        void (*say)(const char *, ...) = twice == 0 ? khdays_log : log_present;
        say("models: gpu_skinning over %u model draws, %u mesh draws: held %u, no box %u, weights %u, "
            "no view sides %u, translucent %u, blended %u, sky %u, draw state %u, safe box %u, left out %u",
            t.model_draws, t.considered, t.held, t.unboxed, t.weights, t.no_sides, t.translucent, t.blended, t.sky,
            t.state, t.unsafe, t.left);
        say("models: gpu_skinning sent %u (drew GPU rows: %u meshes, %u triangles), refused %u: args %u, closed %u, "
            "unregistered %u, no batch %u, arena %u, memory %u",
            t.sent, t.drew, t.triangles, t.refused, t.ref_args, t.ref_closed, t.ref_unreg, t.ref_batch, t.ref_arena,
            t.ref_memory);
        say("models: gpu_skin_partial took %u mesh draws: %u triangles kernel rows, %u CPU polygons, %u left out; "
            "chunks %u, %u left out by their boxes",
            t.partial, t.partial_rows, t.partial_polygons, t.partial_left, t.chunks, t.chunks_left);
    }
    gpu_gates = {};
}

/* absent_note: why the player's model is not on screen (the 15 Dec session: Roxas vanished near a mission's
 * end and the logs could not say which gate took him). The Roxas models (names with "rox") are watched per
 * model: a draw in which every mesh was skipped (a sprite's shadow, a part its script hides, a limit mesh) or
 * left out whole past a side of the view is absent; ABSENT_AFTER absent draws in a row log one line with the
 * reasons of the last one and the draw's game alpha (a DS fade is the game's own), and the draw that comes
 * back logs how long it was gone (slow_watch.h). At most ABSENT_LINES lines a session; the table holds
 * ABSENT_SLOTS models, a full table watches no new one. */
#define ABSENT_SLOTS 8
#define ABSENT_AFTER 30u
#define ABSENT_LINES 60u
static const void *absent_keys[ABSENT_SLOTS];
static KhdaysAbsentRun absent_runs[ABSENT_SLOTS];
static unsigned absent_lines;

static void absent_note(const char *name, const void *key, std::size_t meshes, unsigned sprite, unsigned hidden,
                        unsigned limit_skipped, std::size_t past_view, unsigned game_alpha)
{
    if (name == nullptr || std::strstr(name, "rox") == nullptr)
        return;
    int at = -1;
    for (int i = 0; i < ABSENT_SLOTS; ++i) {
        if (absent_keys[i] == key) {
            at = i;
            break;
        }
        if (at < 0 && absent_keys[i] == nullptr)
            at = i;
    }
    if (at < 0)
        return; /* the table is full of other models: no new one watched */
    absent_keys[at] = key;
    const std::size_t skipped = static_cast<std::size_t>(sprite) + hidden + limit_skipped + past_view;
    const unsigned before = absent_runs[at].run;
    const int say = khdays_absent_step(&absent_runs[at], meshes != 0 && skipped >= meshes, ABSENT_AFTER);
    if (say == KHDAYS_ABSENT_NONE || absent_lines >= ABSENT_LINES)
        return;
    ++absent_lines;
    if (say == KHDAYS_ABSENT_SAY)
        khdays_log("models: ABSENT %s: %u draws in a row drew no mesh (%zu meshes: sprite shadow %u, hidden by its "
                   "script %u, limit %u, past the view %zu; game alpha %u of 31)",
                   name, absent_runs[at].run, meshes, sprite, hidden, limit_skipped, past_view, game_alpha);
    else
        khdays_log("models: BACK %s: drawn again after %u absent draws (game alpha %u of 31)", name, before,
                   game_alpha);
}

static void gpu_gate_draw(void) /* once a model draw, when the setting is on: the tally's clock */
{
    if (++gpu_gates.model_draws >= 300U)
        gpu_gate_report();
}

/* The outcome of one mesh draw (models.cpp's draw loop): the gates' facts, whether the mesh was wanted,
 * the request's answer (host.h KHDAYS_HOST_SKIN_REFUSED_* when refused, 0 when no request was made) and
 * how many triangles the draw took from the kernel's rows. */
static void gpu_gate_tally(bool held, bool has_box, bool weights_ok, bool no_sides, bool translucent, bool blended,
                           bool sky, bool state, bool safe, bool wants, std::int32_t rows, unsigned triangles)
{
    auto &t = gpu_gates;
    ++t.considered;
    if (held)
        ++t.held;
    if (!wants) {
        if (!has_box) {
            if (weights_ok)
                ++t.unboxed;
            else
                ++t.weights; /* box_meshes: its weights are no convex mix (gpu_safe_box's exactness) */
        } else if (no_sides)
            ++t.no_sides;
        else if (translucent)
            ++t.translucent;
        else if (blended)
            ++t.blended;
        else if (sky)
            ++t.sky;
        else if (!state)
            ++t.state;
        else if (!safe)
            ++t.unsafe;
    } else if (rows > 0) {
        ++t.sent;
        if (triangles > 0) {
            ++t.drew;
            t.triangles += triangles;
        }
    } else if (rows < 0) {
        ++t.refused;
        switch (rows) {
        case KHDAYS_HOST_SKIN_REFUSED_ARGS:
            ++t.ref_args;
            break;
        case KHDAYS_HOST_SKIN_REFUSED_CLOSED:
            ++t.ref_closed;
            break;
        case KHDAYS_HOST_SKIN_REFUSED_UNREGISTERED:
            ++t.ref_unreg;
            break;
        case KHDAYS_HOST_SKIN_REFUSED_NO_BATCH:
            ++t.ref_batch;
            break;
        case KHDAYS_HOST_SKIN_REFUSED_ARENA:
            ++t.ref_arena;
            break;
        default:
            ++t.ref_memory;
            break;
        }
    }
    if (t.model_draws >= 300U)
        gpu_gate_report();
}

// The face's frame (face.h), once a game frame: each block's slot held by what comes first -- its character's text typing
// (`face talk`), the game's pattern animation (`face ds`) unless what it would cover is `face closed`, its speaker's last
// portrait (`face portrait`), the KH2 motion's ranges (id 23) --, the motion's triggers passed (4 a default, 5 the file's
// back), then the frames since the last played. A block whose sprite changes is patched into each copy of its texture (KH2
// sends the texture, then the sprites over it: kn::ModelSKL::setTexture)
void play_face(Model &m)
{
    if (m.face_blocks.empty())
        return;
    const u32 now = khdays_events_vblank_count();
    const u32 frames = m.face_clock ? now - m.face_vblank : 1U;
    if (m.face_clock && frames == 0)
        return; // drawn again this frame: another actor, or a part
    if (m.face_clock && frames > 300U)
        m.face_portrait = -1; // not drawn for 5 seconds: another scene
    m.face_clock = true;
    m.face_vblank = now;
    if (std::find(m.face.speakers.begin(), m.face.speakers.end(), dialogue_speaker) != m.face.speakers.end())
        m.face_portrait = dialogue_speaker;
    if (khdays_link_paused())
        return;
    const FacePortrait *portrait = nullptr;
    for (const FacePortrait &shown : m.face.portraits)
        if (shown.portrait == m.face_portrait)
            portrait = &shown;
    const int talk = portrait != nullptr && portrait->talk >= 0 ? portrait->talk : m.face.talk;
    const bool talking =
        talk >= 0 && dialogue_typing && now - dialogue_typed <= 6U &&
        std::find(m.face.speakers.begin(), m.face.speakers.end(), dialogue_speaker) != m.face.speakers.end();
    int ds_slot = -1;
    for (const auto &[pattern, slot] : m.face.ds)
        if (std::find(materials_playing.begin(), materials_playing.end(), pattern) != materials_playing.end())
            ds_slot = slot;
    const auto *attributes = m.face.ranges ? face_motion.attributes : nullptr;
    const float ticks = face_motion.ticks, before = face_motion.before;
    for (auto &block : m.face_blocks) {
        khdays::face::Player &player = *block->player;
        int held = -1;
        if (attributes != nullptr) {
            for (const auto &t : attributes->triggers) {
                const auto f = static_cast<float>(t.frame);
                const bool passed = before < 0.0F     ? f <= ticks
                                    : ticks >= before ? f > before && f <= ticks
                                                      : f > before || f <= ticks; // looped
                if (passed && t.id == 4 && !t.params.empty())
                    player.set_default(t.params[0]);
                else if (passed && t.id == 5)
                    player.reset_default();
            }
            for (const auto &r : attributes->ranges)
                if (r.id == 23 && !r.params.empty() && static_cast<float>(r.start) <= ticks &&
                    ticks <= static_cast<float>(r.end) && player.knows(r.params[0]))
                    held = r.params[0];
        }
        if (portrait != nullptr)
            for (const int slot : portrait->slots) {
                const int s = slot == -2 ? block->last_slot : slot;
                if (s >= 0 && player.knows(s))
                    held = s;
            }
        if (ds_slot >= 0 && player.knows(ds_slot) &&
            std::find(m.face.closed.begin(), m.face.closed.end(), held) == m.face.closed.end())
            held = ds_slot;
        if (talking && player.knows(talk))
            held = talk;
        if (held >= 0)
            player.set(held);
        player.play(static_cast<float>(std::min(frames, 30U))); // (a long gap: not drawn, or loading)
    }
    for (FaceTexture &t : m.face_textures) {
        bool changed = false;
        for (const auto &block : m.face_blocks)
            changed = changed || (block->animation.texture == t.key && block->player->sprite() != block->shown);
        if (!changed)
            continue;
        int rows_from = t.height, rows_to = 0; // the rows written: a blink's few, not the 1024 of its picture
        auto *texels = reinterpret_cast<std::uint8_t *>(khdays_textures_change_begin(t.replacement));
        for (const auto &block : m.face_blocks) {
            const auto &a = block->animation;
            if (a.texture != t.key)
                continue;
            const int sprite = block->player->sprite();
            rows_from = std::min(rows_from, std::max(0, static_cast<int>(a.y)));
            rows_to = std::max(rows_to, std::min(static_cast<int>(t.height), static_cast<int>(a.y + a.height)));
            for (int y = std::max(0, -a.y); y < a.height && a.y + y < t.height; ++y)
                for (int x = std::max(0, -a.x); x < a.width && a.x + x < t.width; ++x) {
                    const std::size_t at = 4 * (static_cast<std::size_t>(a.y + y) * static_cast<std::size_t>(t.width) +
                                                static_cast<std::size_t>(a.x + x));
                    if (sprite < 0) {
                        std::memcpy(texels + at, t.picture.data() + at, 4);
                        continue;
                    }
                    const std::uint8_t *px = a.sprites[static_cast<std::size_t>(sprite)].data() +
                                             4 * (static_cast<std::size_t>(y) * static_cast<std::size_t>(a.width) +
                                                  static_cast<std::size_t>(x));
                    std::memcpy(texels + at, px, 3);
                    texels[at + 3] = t.alpha == 1 ? 255 : t.alpha == 2 ? (px[3] >= t.least ? 255 : 0) : px[3];
                }
        }
        khdays_textures_change_end_rows(t.replacement, rows_from, rows_to);
    }
    for (auto &block : m.face_blocks)
        block->shown = block->player->sprite();
}

// `held <joint> rest`: a weapon made at rest where the bone holding it is at rest (B_EX390's baked keyblade bones and
// W_EX010's bone 2), so it moves as that bone has moved from rest. `root` is the game's weapon frame, the `weapon`
// line's turn on the bone; the joint, those above it and those under it not on a node of the game's are carried.
void hold_on_bone(Model &m, const Mat &root, const HoldingBone &holding_bone)
{
    const auto held =
        std::find_if(m.joints.begin(), m.joints.end(), [&](const Joint &j) { return j.name == m.held_name; });
    if (held == m.joints.end())
        return;
    if (!m.held_own_turn && !m.held_rest_checked) {
        m.held_rest_checked = true;
        const auto own = translation(inverse(held->inverse_bind)), bone = translation(holding_bone.rest);
        const float off = length({own[0] - bone[0], own[1] - bone[1], own[2] - bone[2]});
        if (off > 0.01F)
            khdays_log(
                "models: %s: `held %s rest`: its rest is %.1f cm from the holding bone's, so it sits that far off "
                "the hand; give it `held %s` with the body's `weapon_motions`, or a model made at that bone's rest",
                m.name.c_str(), m.held_name.c_str(), static_cast<double>(off * 100.0F), m.held_name.c_str());
    }
    Mat by = kIdentity;
    by[0] = by[5] = by[10] = m.scale;
    const Mat &from_game = m.held_own_turn ? m.held_from_game : holding_bone.from_game;
    const Mat on_bone = mul(root, mul(from_game, mul(by, held->inverse_bind)));
    std::vector<char> carried(m.joints.size(), 0);
    for (int up = static_cast<int>(held - m.joints.begin()); up >= 0;
         up = m.joints[static_cast<std::size_t>(up)].parent)
        carried[static_cast<std::size_t>(up)] = 1;
    for (std::size_t j = 0; j < m.joints.size(); ++j) {
        const int parent = m.joints[j].parent;
        if (carried[j] || (m.joints[j].node < 0 && parent >= 0 && carried[static_cast<std::size_t>(parent)])) {
            carried[j] = 1;
            skin[j] = on_bone;
        }
    }
}

// --- KHDAYS_MODEL_ALIKE: a draw whose inputs hold ----------------------------------------
// The game's thread draws its models again every frame, and while a draw's inputs are what they
// were last time -- the matrices it was sent, the camera and lights it is drawn with, the
// animations playing on it -- the polygons it sent and its result matrices are what they were too.
// They are kept per drawn object and sent again (g3d.h khdays_g3d_replay_*), instead of re-posing
// and re-skinning every mesh. A model with its own cloth or its own clock is never held: its pose
// moves with time (the cloth's simulation would freeze mid-swing). KHDAYS_MODEL_ALIKE=0 leaves
// every draw recomputed.
static int model_alike_on = -1;

static bool model_alike(void)
{
    if (model_alike_on < 0) {
        const char *v = std::getenv("KHDAYS_MODEL_ALIKE");
        model_alike_on = v != nullptr && std::strcmp(v, "0") == 0 ? 0 : 1;
    }
    return model_alike_on != 0;
}

struct DrawHeld {
    int valid = 0;
    const Model *model = nullptr;
    const void *object = nullptr;
    std::vector<std::uint8_t> key;
    KhdaysG3dReplay replay{};
    std::vector<std::pair<bool, Mat>> results;
    int has_results = 0;
    std::uint32_t used = 0;
};
static DrawHeld held_draws[8];
static std::uint32_t held_clock;

static void hold_bytes(std::vector<std::uint8_t> &key, const void *data, std::size_t n)
{
    const auto *bytes = static_cast<const std::uint8_t *>(data);
    key.insert(key.end(), bytes, bytes + n);
}

/* Everything one draw asks of the game and the 3D state, as one flat key. */
static void draw_alike_key(std::vector<std::uint8_t> &key, const Model &m, const float pos[16], const float vecm[16],
                           const float proj[16])
{
    const std::size_t nodes = m.node_rest_inverse.size();
    key.clear();
    hold_bytes(key, &nodes, sizeof(nodes));
    if (nodes > 0) {
        hold_bytes(key, node_sent.data(), nodes);
        hold_bytes(key, node_matrix.data(), nodes * sizeof(Mat));
    }
    hold_bytes(key, pos, 16 * sizeof(float));
    hold_bytes(key, vecm, 16 * sizeof(float));
    hold_bytes(key, proj, 16 * sizeof(float));
    const int given = posed_projection != nullptr;
    hold_bytes(key, &given, sizeof(given));
    if (given) {
        hold_bytes(key, posed_projection, 16 * sizeof(float));
    }
    hold_bytes(key, &posed_hidden, sizeof(posed_hidden));
    hold_bytes(key, &m.frames, sizeof(m.frames));
    hold_bytes(key, &m.face_portrait, sizeof(m.face_portrait));
    hold_bytes(key, &dialogue_speaker, sizeof(dialogue_speaker));
    hold_bytes(key, &dialogue_typing, sizeof(dialogue_typing));
    hold_bytes(key, &dialogue_typed, sizeof(dialogue_typed));
    /* the face it plays resolves with time (talking expires six VBlanks after the typing
     * stopped): hold what it resolves to now, not the clock that resolves it */
    const bool talking =
        dialogue_typing && khdays_events_vblank_count() - dialogue_typed <= 6U &&
        std::find(m.face.speakers.begin(), m.face.speakers.end(), dialogue_speaker) != m.face.speakers.end();
    hold_bytes(key, &talking, sizeof(talking));
    for (const Playing &p : playing) {
        hold_bytes(key, p.name.data(), p.name.size());
        hold_bytes(key, &p.frame, sizeof(p.frame));
        hold_bytes(key, &p.ratio, sizeof(p.ratio));
        hold_bytes(key, &p.frames, sizeof(p.frames));
    }
    const std::size_t plays = playing.size();
    hold_bytes(key, &plays, sizeof(plays));
    for (const std::string &s : materials_playing) {
        hold_bytes(key, s.data(), s.size());
    }
    const std::size_t textures = materials_playing.size();
    hold_bytes(key, &textures, sizeof(textures));
    hold_bytes(key, &material, sizeof(material));
    const std::uint64_t print = khdays_g3d_draw_fingerprint();
    hold_bytes(key, &print, sizeof(print));
    float side_x = 0.0F, side_y = 0.0F;
    const int cull = khdays_g3d_mod_cull_sides(&side_x, &side_y);
    hold_bytes(key, &cull, sizeof(cull));
    hold_bytes(key, &side_x, sizeof(side_x));
    hold_bytes(key, &side_y, sizeof(side_y));
    const unsigned no_culling = khdays_host_graphics_flags() & KHDAYS_HOST_NO_CULLING;
    hold_bytes(key, &no_culling, sizeof(no_culling));
    const int shadow_sprite = khdays_shadow_has_sprite();
    hold_bytes(key, &shadow_sprite, sizeof(shadow_sprite));
}

/* One neutral vertex's place after its joints: the weight blend of skin_vertices below, in one place. The
 * translucent GPU-skinning key pass (draw() below) runs this alone for a mesh the kernel skins, and its
 * rows must be bit for bit what the CPU's skin would write -- a triangle's backface rule (its det) and its
 * Y sort keys are read from them, and the CPU's polygon's are read from skin_vertices' own. */
static void skin_blend(const Mesh &mesh, const std::vector<Mat> &skin, const Mat &unskinned,
                       const khdays::assets::NeutralVertex &v, bool lit, std::array<float, 3> &p,
                       std::array<float, 3> &nrm)
{
    p = {0, 0, 0};
    nrm = {0, 0, 0};
    float total = 0.0F;
    for (int w = 0; w < 4; ++w) {
        const float weight = v.weights[static_cast<std::size_t>(w)];
        if (weight <= 0.0F)
            continue;
        const std::uint32_t jt = v.joints[static_cast<std::size_t>(w)];
        const Mat &s = jt < skin.size() ? skin[jt] : unskinned;
        // a sky stays around the camera: turned with the room, not moved
        const auto q = mesh.sky != 0 ? vec(s, v.position) : point(s, v.position);
        for (int c = 0; c < 3; ++c)
            p[static_cast<std::size_t>(c)] += weight * q[static_cast<std::size_t>(c)];
        if (lit) {
            const auto n = vec(s, v.normal);
            for (int c = 0; c < 3; ++c)
                nrm[static_cast<std::size_t>(c)] += weight * n[static_cast<std::size_t>(c)];
        }
        total += weight;
    }
    if (total <= 0.0F) {
        p = mesh.sky != 0 ? vec(unskinned, v.position) : point(unskinned, v.position);
        if (lit)
            nrm = vec(unskinned, v.normal);
    } else if (std::fabs(total - 1.0F) > 1e-4F) {
        for (int c = 0; c < 3; ++c)
            p[static_cast<std::size_t>(c)] /= total;
    }
}

/* Its clip rows: the projection's four rows (models.cpp:489-492, skin.comp's own). Shared with the key
 * pass for the same reason as skin_blend. */
static void skin_clip(const Mat &proj, const std::array<float, 3> &p, KhdaysG3dClipVertex &o)
{
    o.x = proj[0] * p[0] + proj[4] * p[1] + proj[8] * p[2] + proj[12];
    o.y = proj[1] * p[0] + proj[5] * p[1] + proj[9] * p[2] + proj[13];
    o.z = proj[2] * p[0] + proj[6] * p[1] + proj[10] * p[2] + proj[14];
    o.w = proj[3] * p[0] + proj[7] * p[1] + proj[11] * p[2] + proj[15];
}

/* The per-vertex skin, place and light of one mesh's vertices `from`..`to`: the contract the GPU skinning kernel
 * matches (docs/RENDERING.md, "GPU skinning") -- a neutral vertex and its skin matrices in, a clip-space vertex and
 * the view sides it lies past out. Split across the game's thread and its helper by khdays_split. Kept on the CPU as
 * the reference the kernel is checked against and the fallback for shadows, clip volumes and [graphics] gpu3d off. */
static void skin_vertices(const Mesh &mesh, const std::vector<Mat> &skin, const Mat &unskinned, const Mat &proj,
                          std::vector<KhdaysG3dClipVertex> &clip, std::vector<unsigned char> &clip_past, bool cull,
                          float side_x, float side_y, const CullFrustum *frustum, const KhdaysG3dMaterial &material,
                          bool lit,
                          const float unlit_rgb[3], const std::array<float, 2> &offset, float tex_w, float tex_h,
                          std::size_t from, std::size_t to)
{
    for (std::size_t i = from; i < to; ++i) {
        const auto &v = mesh.vertices[i];
        std::array<float, 3> p{0, 0, 0}, nrm{0, 0, 0};
        skin_blend(mesh, skin, unskinned, v, lit, p, nrm);
        KhdaysG3dClipVertex &o = clip[i];
        skin_clip(proj, p, o);
        clip_past[i] = !cull ? 0
                       : frustum != nullptr
                           ? static_cast<unsigned char>(frustum_past(*frustum, o.x, o.y, o.z, o.w))
                           : static_cast<unsigned char>(khdays_g3d_mod_past_sides(o.x, o.y, o.w, side_x, side_y));
        float rgb[3] = {unlit_rgb[0], unlit_rgb[1], unlit_rgb[2]};
        if (lit) {
            const float ln = length(nrm);
            if (ln > 1e-6F) {
                const float unit[3] = {nrm[0] / ln, nrm[1] / ln, nrm[2] / ln};
                khdays_g3d_light(&material, unit, rgb);
            } else {
                const float up[3] = {0.0F, 0.0F, 0.0F};
                khdays_g3d_light(&material, up, rgb);
            }
        }
        o.r = rgb[0] * static_cast<float>(v.color[0]) / 255.0F;
        o.g = rgb[1] * static_cast<float>(v.color[1]) / 255.0F;
        o.b = rgb[2] * static_cast<float>(v.color[2]) / 255.0F;
        o.s = (v.texcoord[0] + offset[0]) / tex_w * 1024.0F * 16.0F;
        o.t = (v.texcoord[1] + offset[1]) / tex_h * 1024.0F * 16.0F;
        o.a = mesh.vertex_alpha == VertexAlpha::blended ? static_cast<float>(v.color[3]) / 255.0F : 1.0F;
    }
}

// A mesh the GPU skins in part (khdays_g3d_mod_skinned_partial, gpu_skin_partial below): the full rows
// its crossing triangles need, skinned lazily -- only the vertices those triangles use, once each --
// by skin_vertices for one vertex, its own arithmetic, so the rows are bit for bit what the CPU's full
// pass would write (the slim pass above has already placed every vertex's x/y/z/w).
struct FullRows {
    const Mesh *mesh;
    const std::vector<Mat> *skin;
    const Mat *unskinned, *proj;
    bool lit;
    const float *unlit_rgb;
    const std::array<float, 2> *offset;
    float tex_w, tex_h;
    bool cull;
    float side_x, side_y;
    const CullFrustum *frustum; // cull_frustum's planes, nullptr off
};
static std::vector<std::uint8_t> full_row_done; // one byte a vertex: its full row is in `clip` already
static void full_row_one(void *ctx, std::int32_t vertex)
{
    const auto i = static_cast<std::size_t>(vertex);
    if (full_row_done[i])
        return;
    full_row_done[i] = 1;
    const FullRows &f = *static_cast<const FullRows *>(ctx);
    skin_vertices(*f.mesh, *f.skin, *f.unskinned, *f.proj, clip, clip_past, f.cull, f.side_x, f.side_y, f.frustum,
                  material, f.lit, f.unlit_rgb, *f.offset, f.tex_w, f.tex_h, i, i + 1);
}

void draw(Model &m)
{
    const unsigned long long pose_at = khdays_phase_start(); // KHDAYS_PROFILE (phases.h)
    const int polys_before = khdays_g3d_pre_count(); // blackdiag: what this draw recorded
    float pos[16], vecm[16], proj_f[16];
    khdays_g3d_matrices(pos, vecm, proj_f);
    DrawHeld *held_draw = nullptr;
    if (model_alike() && m.secondary == nullptr && !m.own_motion && offline_joints == nullptr &&
        posed_now == nullptr) {
        static std::vector<std::uint8_t> key;
        draw_alike_key(key, m, pos, vecm, proj_f);
        DrawHeld *slot = nullptr;
        for (DrawHeld &h : held_draws) {
            if (h.valid && h.object == drawn_object && h.model == &m) {
                slot = &h;
                break;
            }
        }
        if (slot == nullptr) {
            slot = &held_draws[0];
            for (DrawHeld &h : held_draws) {
                if (h.used < slot->used) {
                    slot = &h;
                }
            }
            khdays_g3d_replay_free(&slot->replay);
            slot->valid = 0;
            slot->object = nullptr;
            slot->model = nullptr;
        }
        slot->used = ++held_clock;
        if (slot->valid && slot->key == key) {
            // what it sent stands again, its result matrices with it
            ++m.draws;
            khdays_g3d_replay_put(&slot->replay);
            if (slot->has_results && drawn_object != nullptr) {
                node_results[drawn_object] = slot->results;
            }
            khdays_phase_end(KHDAYS_PHASE_MODEL_POSE, pose_at);
            return;
        }
        khdays_g3d_replay_mark(&slot->replay);
        slot->key = key;
        held_draw = slot;
    }
    if (posed_projection != nullptr)
        std::copy(posed_projection, posed_projection + 16, proj_f);
    Mat proj;
    std::copy(proj_f, proj_f + 16, proj.begin());
    const std::size_t nodes = m.node_rest_inverse.size();

    // D per node; one the draw did not send takes its parent's (the first sent for a root)
    node_move.assign(nodes, kIdentity);
    int first = -1;
    for (std::size_t g = 0; g < nodes; ++g) {
        if (node_sent[g] && first < 0)
            first = static_cast<int>(g);
    }
    // a draw that poses nothing leaves no joints of its own for what the game attaches (result_matrix): the game's own
    // result matrices answer, so a weapon reading the hand goes where the game puts it, not where it was last drawn
    const auto skipped = [&] {
        if (drawn_object != nullptr)
            node_results.erase(drawn_object);
    };
    if (first < 0) {
        // no node of it was placed by the game's draw: nothing can be sent (the chest's case's other half)
        if (tracing()) {
            static std::string said;
            if (said != m.name) {
                said = m.name;
                khdays_log("models: %s: the draw placed no node of it; nothing of it drawn", m.name.c_str());
            }
        }
        skipped();
        return;
    }
    // a model the game hides by scaling it to nothing (the boss Saix's claymore not shown, Ov259_SwapShells): nothing
    {
        const Mat &at = node_matrix[static_cast<std::size_t>(first)];
        if (length({at[0], at[1], at[2]}) + length({at[4], at[5], at[6]}) + length({at[8], at[9], at[10]}) < 1e-6F) {
            skipped();
            return;
        }
    }
    std::vector<char> done(nodes, 0);
    for (std::size_t pass = 0; pass <= nodes; ++pass) {
        for (std::size_t g = 0; g < nodes; ++g) {
            if (done[g])
                continue;
            const int p = m.node_parent[g];
            if (node_sent[g]) {
                node_move[g] = mul(node_matrix[g], m.node_rest_inverse[g]);
            } else if (p >= 0 && static_cast<std::size_t>(p) < nodes && p != static_cast<int>(g)) {
                if (!done[static_cast<std::size_t>(p)])
                    continue;
                node_move[g] = node_move[static_cast<std::size_t>(p)];
            } else {
                node_move[g] = mul(node_matrix[static_cast<std::size_t>(first)],
                                   m.node_rest_inverse[static_cast<std::size_t>(first)]);
            }
            done[g] = 1;
        }
    }
    // `game_scale` k: the game's skeleton k times larger about the actor's origin O (its first node's): each node's
    // D(p) = O + k (D(p / k) - O), its turn kept, its translation k t + (1 - k) O (node_rest_place scaled at load)
    if (m.game_scale != 1.0F) {
        const float s = m.game_scale;
        const Mat o = node_move[static_cast<std::size_t>(first)];
        for (Mat &dg : node_move)
            for (std::size_t c = 12; c < 15; ++c)
                dg[c] = s * dg[c] + (1.0F - s) * o[c];
    }
    if (m.upright)
        stand_upright(m, static_cast<std::size_t>(first));
    if (!m.plant_feet.empty())
        plant_feet(m, static_cast<std::size_t>(first));
    if (!m.hip_gain.empty())
        hip_motion(m, static_cast<std::size_t>(first));
    if (m.upright)
        feet_on_floor(m, static_cast<std::size_t>(first));
    const Mat &root = node_move[static_cast<std::size_t>(first)];
    // the session log's diagnosis: how many of its nodes a draw sends (the first draws, by
    // frame: several in one frame are draws of parts), and at two moments each node's
    // matrix the game sent, as the drawn picture's (the camera's) and its turn and scale
    // from rest (D)
    ++m.draws;
    if (trace != 0 && khdays_log_on() && (m.draws <= 6 || m.draws == 120 || m.draws == 600)) {
        int sent = 0;
        for (std::size_t g = 0; g < nodes; ++g)
            sent += node_sent[g] ? 1 : 0;
        khdays_log("models: %s draw %d: %d of %zu nodes sent, the first %d; the game's material: POLYGON_ATTR %08x",
                   m.name.c_str(), m.draws, sent, nodes, first, material.attr);
        for (std::size_t g = 0; (m.draws == 120 || m.draws == 600) && g < nodes; ++g) {
            const Mat &M = node_matrix[g];
            const Mat &D = node_move[g];
            khdays_log(
                "models:   node %zu %s%s: sent at %.2f %.2f %.2f scale %.3f %.3f %.3f; D scale %.3f %.3f %.3f at %.2f %.2f %.2f",
                g, m.node_names[g].c_str(), node_sent[g] ? "" : " (not sent)", static_cast<double>(M[12]),
                static_cast<double>(M[13]), static_cast<double>(M[14]), static_cast<double>(length({M[0], M[1], M[2]})),
                static_cast<double>(length({M[4], M[5], M[6]})), static_cast<double>(length({M[8], M[9], M[10]})),
                static_cast<double>(length({D[0], D[1], D[2]})), static_cast<double>(length({D[4], D[5], D[6]})),
                static_cast<double>(length({D[8], D[9], D[10]})), static_cast<double>(D[12]),
                static_cast<double>(D[13]), static_cast<double>(D[14]));
        }
    }
    if (trace == 2 && draws++ % 300 == 0) {
        // each node's turn from its rest, after the model's first node's (the camera's and placing's)
        Mat r = root;
        r[12] = r[13] = r[14] = 0.0F;
        const Mat ri = inverse(r);
        std::fprintf(stderr, "models: %s, draw %d:", m.name.c_str(), draws - 1);
        for (std::size_t g = 0; g < nodes; ++g) {
            Mat l = node_move[g];
            l[12] = l[13] = l[14] = 0.0F;
            const Mat q = mul(ri, l);
            const float tr = q[0] / length({q[0], q[1], q[2]}) + q[5] / length({q[4], q[5], q[6]}) +
                             q[10] / length({q[8], q[9], q[10]});
            std::fprintf(stderr, " %zu:%.0f", g,
                         std::acos(std::fmax(-1.0F, std::fmin(1.0F, (tr - 1.0F) / 2.0F))) * 57.2957795F);
        }
        std::fprintf(stderr, "\n");
    }

    // its own animation's clock: the game's frames since its first draw, standing while the game is paused
    std::vector<Mat> moved;
    if (m.own) {
        moved = m.own->world_now;
    } else if (m.own_motion) {
        const u32 now = khdays_events_vblank_count();
        if (m.clock_started && !khdays_link_paused())
            m.frames += now - m.last_vblank;
        m.clock_started = true;
        m.last_vblank = now;
        if (!m.animations.empty())
            moved = khdays::room::node_worlds(m.nodes, m.animations, static_cast<double>(m.frames) / 60.0);
    }
    Mat scale = kIdentity;
    scale[0] = scale[5] = scale[10] = m.scale;
    const Mat scaled_root = mul(root, scale);

    // each joint, parents first; `ds_pose` turns by the game's animation with the most weight that plays no
    // KH2 motion (its own lines, else the default's); in the limit look, its own set (`ds_pose ... limit`)
    std::vector<const Mat *> ds_turn(m.joints.size(), nullptr);
    const auto &ds_turns = !m.ds_turns_limit.empty() && limit_plays(m) ? m.ds_turns_limit : m.ds_turns;
    if (!ds_turns.empty()) {
        const Playing *game_anim = nullptr;
        for (const Playing &p : playing) {
            const auto s = m.kh2_sections.find(p.name);
            const bool kh2 =
                m.kh2_motions && s != m.kh2_sections.end() && !s->second.empty() && s->second.front().from <= p.frame;
            if (!kh2 && (game_anim == nullptr || p.ratio > game_anim->ratio))
                game_anim = &p;
        }
        auto turns = game_anim != nullptr ? ds_turns.find(game_anim->name) : ds_turns.end();
        if (turns == ds_turns.end())
            turns = ds_turns.find("");
        if (turns != ds_turns.end())
            for (const auto &[j, turn] : turns->second)
                ds_turn[j] = &turn;
    }
    joint_place.resize(m.joints.size());
    skin.resize(m.joints.size());
    // pose_parts: the posing's own parts timed (log only)
    unsigned long long part_at = khdays_phase_start();
    khdays_phase_end(KHDAYS_PHASE_PO_SETUP, pose_at);
    const auto pose = [&](std::size_t j) {
        const Joint &joint = m.joints[j];
        const Mat *parent = joint.parent >= 0 ? &joint_place[static_cast<std::size_t>(joint.parent)] : nullptr;
        if (joint.node >= 0 && joint.exact)
            return node_move[static_cast<std::size_t>(joint.node)];
        if (joint.node >= 0) {
            const Mat &dg = node_move[static_cast<std::size_t>(joint.node)];
            if (joint.placed) { // on the game's node itself (its offset turned as the node is)
                const auto &at = m.node_rest_place[static_cast<std::size_t>(joint.node)];
                auto where = point(
                    dg, {at[0] + joint.place_offset[0], at[1] + joint.place_offset[1], at[2] + joint.place_offset[2]});
                if (joint.rides >= 0) {
                    const auto r = static_cast<std::size_t>(joint.rides);
                    const auto by = static_cast<std::size_t>(m.joints[r].node);
                    const auto bone = point(joint_place[r], m.joints[r].head),
                               node = point(node_move[by], m.node_rest_place[by]);
                    for (std::size_t c = 0; c < 3; ++c)
                        where[c] += bone[c] - node[c];
                }
                return place(where, dg, joint.correction, joint.head);
            }
            if (joint.travels) { // a mod's character's: carried, then moved as its node travels, at its size
                const auto &at_rest = m.node_rest_place[static_cast<std::size_t>(joint.node)];
                const Mat &from =
                    joint.travel_from >= 0 ? node_move[static_cast<std::size_t>(joint.travel_from)] : root;
                const auto now = point(dg, at_rest), carried = point(from, at_rest);
                auto at = point(parent != nullptr ? *parent : root, joint.head);
                for (std::size_t c = 0; c < 3; ++c)
                    at[c] += joint.size * (now[c] - carried[c]);
                return place(at, dg, joint.correction, joint.head);
            }
            const Mat on_node =
                place(point(parent != nullptr ? *parent : dg, joint.head), dg, joint.correction, joint.head);
            return ds_turn[j] != nullptr ? mul(on_node, *ds_turn[j]) : on_node; // `ds_pose rotate` on top
        }
        const Mat &carried = parent != nullptr ? *parent : root;
        return ds_turn[j] != nullptr ? mul(carried, *ds_turn[j]) : carried;
    };
    for (std::size_t j = 0; j < m.joints.size(); ++j)
        joint_place[j] = pose(j);
    if (m.spine.end >= 0)
        bend_spine(m, pose);
    if (m.lower_hips > 0.0F)
        lower_hips(m, root);
    for (const auto &limb : m.limbs) {
        bool placed = false;
        for (const int j : limb.joints)
            placed = placed || m.joints[static_cast<std::size_t>(j)].placed;
        if (!placed) // a placed limb is where the game's is: nothing to reach
            reach(m, limb, pose);
    }
    // the bones above placed joints swung and stretched along themselves to reach them
    for (const Stretch &st : m.stretches) {
        const auto p = static_cast<std::size_t>(st.joint), c = static_cast<std::size_t>(st.child);
        const auto hp = point(joint_place[p], m.joints[p].head), rigid = point(joint_place[p], m.joints[c].head),
                   actual = point(joint_place[c], m.joints[c].head);
        const Mat x = turned_onto(hp, {rigid[0] - hp[0], rigid[1] - hp[1], rigid[2] - hp[2]},
                                  {actual[0] - hp[0], actual[1] - hp[1], actual[2] - hp[2]});
        for (const int r : st.riders)
            joint_place[static_cast<std::size_t>(r)] = mul(x, joint_place[static_cast<std::size_t>(r)]);
    }
    if (!m.hands.empty())
        pose_hands(m);
    for (std::size_t j = 0; j < m.joints.size(); ++j)
        if (m.joints[j].after_rides)
            joint_place[j] = pose(j);
    for (std::size_t j = 0; j < m.joints.size(); ++j) {
        const Joint &joint = m.joints[j];
        const Mat *w = moved_world(joint, moved);
        skin[j] = w != nullptr ? mul(scaled_root, mul(*w, joint.inverse_bind)) : mul(joint_place[j], joint.bind);
    }
    khdays_phase_end(KHDAYS_PHASE_PO_JOINTS, part_at);
    part_at = khdays_phase_start();
    // bones.txt's `held`: a weapon's bones from its root to the weapon itself where the body holding it puts them
    // (its `weapon_motions` pose, from the frame the game draws the weapon at), the bones under them carried
    // (a chain, for the cloth); a body unseen for a second leaves the model as the game's nodes place it
    const Holder *held_by = m.held_name.empty() ? nullptr : holder_for(m); // its body's hold
    const bool on_bone = !m.held_name.empty() && m.held_rest && (m.held_own_turn || held_by != nullptr);
    if (on_bone) {
        static const HoldingBone none;
        hold_on_bone(m, root, held_by != nullptr ? held_by->bone : none);
    } else if (held_by != nullptr && !m.held_rest && !held_by->weapon.pose.empty()) {
        const HeldWeapon &held_weapon = held_by->weapon;
        if (m.held_bone.size() != m.joints.size()) { // the held joint and those above it, by their KH2 bones
            m.held_bone.assign(m.joints.size(), -1);
            for (std::size_t j = 0; j < m.joints.size(); ++j)
                if (m.joints[j].name == m.held_name)
                    for (int up = static_cast<int>(j); up >= 0; up = m.joints[static_cast<std::size_t>(up)].parent) {
                        const std::string &name = m.joints[static_cast<std::size_t>(up)].name;
                        if (name.rfind("kh2_", 0) == 0)
                            m.held_bone[static_cast<std::size_t>(up)] = std::atoi(name.c_str() + 4);
                    }
        }
        Mat by = kIdentity;
        by[0] = by[5] = by[10] = m.scale;
        const Mat &on = m.held_body ? held_weapon.frame : root;
        std::vector<char> moved_joint(m.joints.size(), 0);
        for (std::size_t j = 0; j < m.joints.size(); ++j) {
            const int b = m.held_bone[j], parent = m.joints[j].parent;
            if (b >= 0 && static_cast<std::size_t>(b) < held_weapon.pose.size()) {
                skin[j] = mul(mul(on, mul(held_weapon.from_game, held_weapon.pose[static_cast<std::size_t>(b)])),
                              mul(m.held_onto, mul(by, m.joints[j].inverse_bind)));
                moved_joint[j] = 1;
            } else if (m.joints[j].node < 0 && parent >= 0 && moved_joint[static_cast<std::size_t>(parent)]) {
                skin[j] = skin[static_cast<std::size_t>(parent)];
                moved_joint[j] = 1;
            }
        }
    }
    // KH2 motions on the game's root node (its first: roxas_R, never animated), whatever bone 0 follows
    face_motion = {};
    kh2_game_share = 1.0F;
    kh2_own_share = kh2_retargeted_share = 0.0F;
    kh2_pose_cut = false;
    kh2_played.clear();
    kh2_weapon_pose.clear();
    kh2_weapon_share = 1.0F;
    if (m.kh2_motions && !m.kh2_sections.empty())
        play_kh2(m, scaled_root);
    if (posed_now != nullptr)
        pose_given(m, scaled_root);
    play_face(m);
    khdays_phase_end(KHDAYS_PHASE_PO_KH2, part_at);
    part_at = khdays_phase_start();
    // bones.txt's `twist`: those joints (and the ones under them) turned with the other joint's twist, before the
    // cloth reads the pose
    for (const Twist &t : m.twists) {
        namespace kh2 = khdays::assets::kh2;
        // the KH2 motions' share that already turns the joint (KH2 authors its cuff's twist), left out
        const std::size_t kb = t.joint < m.kh2_bone.size() && m.kh2_bone[t.joint] >= 0
                                   ? static_cast<std::size_t>(m.kh2_bone[t.joint])
                                   : m.kh2_retarget_keyed.size();
        const float keyed =
            kh2_own_share +
            (kb < m.kh2_retarget_keyed.size() && m.kh2_retarget_keyed[kb] != 0 ? kh2_retargeted_share : 0.0F);
        const float share = t.share * std::clamp(1.0F - keyed, 0.0F, 1.0F);
        if (!(share > 0.0F))
            continue;
        const auto rest = [&](std::size_t j) { return inverse(m.joints[j].inverse_bind); };
        const auto now = [&](std::size_t j) { return mul(skin[j], rest(j)); };
        if (t.swing) {
            const Mat frame_now = mul(axes_of(now(t.to)), inverse(axes_of(rest(t.to))));
            const auto kept = vec(frame_now, vec(axes_of(rest(t.by)), {1.0F, 0.0F, 0.0F}));
            auto gone = vec(axes_of(now(t.by)), {1.0F, 0.0F, 0.0F});
            if (t.except) {
                // from the joint's own frame: a `twist` has already turned it against `frame`
                const auto way = vec(mul(axes_of(now(t.joint)), inverse(axes_of(rest(t.joint)))), t.except_way);
                gone = khdays::models::cuff_swing_way(kept, gone,
                                                      khdays::models::hand_unit(khdays::models::hand_add(
                                                          way, kept, -khdays::models::hand_dot(way, kept))));
            }
            const auto toward = khdays::models::hand_unit(khdays::models::hand_add(
                khdays::models::hand_add({0.0F, 0.0F, 0.0F}, kept, 1.0F - share), gone, share));
            const Mat at = now(t.joint);
            const Mat turn = turned_onto({at[12], at[13], at[14]}, kept, toward);
            for (const std::size_t j : t.turned)
                skin[j] = mul(turn, skin[j]);
            continue;
        }
        const Mat parent_rest = rest(t.parent), parent_now = now(t.parent), to = now(t.to);
        const float angle = share * kh2::twist_about(parent_rest, rest(t.by), parent_now, now(t.by), t.axis);
        const Mat turn = kh2::twist_turn(parent_rest, parent_now, t.axis, angle, {to[12], to[13], to[14]});
        for (const std::size_t j : t.turned)
            skin[j] = mul(turn, skin[j]);
    }
    pose_cuffs(m);
    khdays_phase_end(KHDAYS_PHASE_PO_TWIST, part_at);
    if (offline_joints != nullptr) { // khdays_models_offline_pose: the pose up to the cloth, and no more
        Mat unscale = kIdentity;
        unscale[0] = unscale[5] = unscale[10] = m.scale > 0.0F ? 1.0F / m.scale : 1.0F;
        offline_joints->clear();
        offline_bones->clear();
        for (std::size_t j = 0; j < m.joints.size(); ++j) {
            offline_joints->push_back(mul(mul(skin[j], inverse(m.joints[j].inverse_bind)), unscale));
            offline_bones->push_back(j < m.kh2_bone.size() ? m.kh2_bone[j] : -1);
        }
        return;
    }
    khdays_phase_end(KHDAYS_PHASE_MODEL_POSE, pose_at);
    const unsigned long long cloth_at = m.secondary ? khdays_phase_start() : 0;
    // secondary motion over the finished pose (the game's or the KH2 motions', blended), before skinning
    if (m.secondary) {
        khdays::secondary::DrawInput in;
        in.actor = drawn_object;
        in.root = scaled_root;
        in.start = drawn_start;
        in.base = drawn_base;
        in.base_kind = drawn_base_kind;
        in.camera = drawn_camera;
        in.has_camera = drawn_has_camera;
        in.projection = proj_f;
        in.game_nodes = &node_move;
        in.pose_cut = kh2_pose_cut;
        for (const Playing &p : playing) {
            khdays::secondary::DrawAnimation a{p.name, -1, -1.0F, p.frame, p.frames, p.ratio};
            if (const auto played = kh2_played.find(p.name); played != kh2_played.end()) {
                a.slot = static_cast<int>(played->second.first);
                a.section = played->second.second;
            }
            in.animations.push_back(std::move(a));
        }
        khdays::secondary::apply_model_secondary(*m.secondary, in, skin);
    }
    khdays_phase_end(KHDAYS_PHASE_MODEL_CLOTH, cloth_at);
    const unsigned long long pose_more = khdays_phase_start();
    // a joint's frame as drawn, without bones.txt's `scale`: what the game attaches to it keeps the game's size
    Mat unscale = kIdentity;
    unscale[0] = unscale[5] = unscale[10] = m.scale > 0.0F ? 1.0F / m.scale : 1.0F;
    const auto joint_frame = [&](std::size_t j) {
        return mul(mul(skin[j], inverse(m.joints[j].inverse_bind)), unscale);
    };
    // the frame a weapon is drawn at on joint j for node g: the line's turn; with `weapon_motions` the weapon itself
    // turned in the hand as its motion turns it from its held pose (slot 0's first frame: the line's turn alone,
    // KH2's idle), and the turn from it to the weapon's root kept for a `held` weapon model
    const std::vector<Mat> &weapon_pose = kh2_weapon_pose.empty() ? m.weapon_rest : kh2_weapon_pose;
    const float weapon_share = m.weapon_motions && !kh2_weapon_pose.empty() ? kh2_weapon_share : kh2_game_share;
    const auto hold = [&](std::size_t j, std::size_t g) {
        const Mat turn = g < m.kh2_weapon_turn.size() ? m.kh2_weapon_turn[g] : kIdentity;
        Holder &holder = holder_of(m);
        HeldWeapon &held_weapon = holder.weapon;
        holder.bone = {inverse(turn), inverse(m.joints[j].inverse_bind), khdays_events_vblank_count()};
        if (!m.weapon_motions || static_cast<std::size_t>(m.weapon_blade) >= weapon_pose.size())
            return mul(joint_frame(j), turn);
        const auto b = static_cast<std::size_t>(m.weapon_blade);
        const Mat weapon = m.weapon_days ? mul(weapon_pose[b], m.weapon_days_turn)
                                         : mul(weapon_pose[b], mul(inverse(m.weapon_rest[b]), turn));
        held_weapon.pose = weapon_pose;
        held_weapon.from_game = inverse(weapon);
        held_weapon.frame = mul(joint_frame(j), weapon);
        held_weapon.blade = mul(joint_frame(j), weapon_pose[b]); // frame x from_game x pose, the turns cancelled
        held_weapon.vblank = khdays_events_vblank_count();
        return held_weapon.frame;
    };
    // a joint placed on its weapon's own node is already the weapon's frame in every mix, as KH2 hangs a weapon on the
    // holder's mixed bone: turning it toward the game's again by its share would mix the game's pose in twice
    const auto own_place = [&](std::size_t j, std::size_t g) {
        return !m.weapon_motions && m.joints[j].placed && m.joints[j].node == static_cast<int>(g);
    };
    // `weapon_model`: where the bone is now for the game's weapon object, which may be drawn before or after the body
    // this body's holds, one a line in its order, updated in place (their names copied into the same strings); any of
    // a body unseen for a second dropped, another's kept
    const auto mine = [&](const WeaponModelHold &h) { return h.owner == &m; };
    if (!m.weapon_models.empty()) {
        const u32 now = khdays_events_vblank_count();
        std::erase_if(weapon_model_holds,
                      [&](const WeaponModelHold &h) { return h.owner != &m && now - h.vblank >= 60U; });
        if (static_cast<std::size_t>(std::count_if(weapon_model_holds.begin(), weapon_model_holds.end(), mine)) !=
            m.weapon_models.size()) {
            std::erase_if(weapon_model_holds, mine);
            weapon_model_holds.resize(weapon_model_holds.size() + m.weapon_models.size());
            for (auto h = weapon_model_holds.end() - static_cast<std::ptrdiff_t>(m.weapon_models.size());
                 h != weapon_model_holds.end(); ++h)
                h->owner = &m;
        }
    }
    auto next_hold = weapon_model_holds.begin();
    for (const WeaponModelLine &w : m.weapon_models) {
        next_hold = std::find_if(next_hold, weapon_model_holds.end(), mine);
        WeaponModelHold &held = *next_hold++;
        held.file = w.file;
        held.node = w.node;
        held.vblank = khdays_events_vblank_count();
        held.on_weapon = w.on_weapon;
        held.carry = false;
        held.grip_valid = false;
        if (w.on_weapon) {
            held.grip = w.turn;
            continue;
        }
        held.hand = joint_frame(static_cast<std::size_t>(w.hand));
        held.grip = mul(w.rel, w.turn);
        held.grip_valid = w.joint >= 0 && w.rel_valid;
        held.kh2_share = std::clamp(1.0F - kh2_game_share, 0.0F, 1.0F);
        const auto j = static_cast<std::size_t>(w.hand);
        const int node = m.joints[j].node;
        held.carry = w.hand_up >= 0 && node >= 0 && static_cast<std::size_t>(node) < node_matrix.size() &&
                     static_cast<std::size_t>(node) < node_sent.size() &&
                     node_sent[static_cast<std::size_t>(node)] != 0;
        if (held.carry) {
            held.game_hand = node_matrix[static_cast<std::size_t>(node)];
            held.hand_node = mul(joint_frame(j), m.joints[j].to_node);
            held.reach = distance(held.hand, joint_frame(static_cast<std::size_t>(w.hand_up)));
        }
    }
    // `weapon <node> hand <bone>`: the game's frame for what it attaches there, carried by the KH2 hand as the game's
    // hand node carries it, so it stays in the fist in KH2 motions; one the game sends away from its hand (a throw)
    // is only moved by how far the KH2 hand stands from the game's, from 0.6 to 1.5 forearms away, so a knife metres
    // off does not swing round as the hand turns
    const auto carried = [&](std::size_t g, const Mat &game) {
        const auto j = static_cast<std::size_t>(m.kh2_weapon_hand[g]);
        const auto up = static_cast<std::size_t>(m.kh2_weapon_hand_up[g]);
        const Mat &game_hand = node_matrix[static_cast<std::size_t>(m.joints[j].node)];
        const Mat hand = mul(joint_frame(j), m.joints[j].to_node); // the game's hand node where the KH2 hand is
        const Mat forearm = joint_frame(up), kh2_hand = joint_frame(j);
        return khdays::models::let_go(mul(hand, mul(inverse(game_hand), game)), game, game_hand, apart(hand, game_hand),
                                      distance(kh2_hand, forearm));
    };
    // `weapon ... thrown`: held at the line's frame while the game keeps the weapon in its grip; the further the game
    // sends it from there (from 0.6 to 1.5 forearms, as `hand`), the more it goes where the game puts it, moved by how
    // far the KH2 hand stands from the game's (`place ... ride`'s), turned as the game turns it
    const auto thrown = [&](std::size_t g, const Mat &at, const Mat &game) {
        if (g >= m.kh2_weapon_thrown_hand.size() || m.kh2_weapon_thrown_hand[g] < 0)
            return at;
        const auto j = static_cast<std::size_t>(m.kh2_weapon_thrown_hand[g]);
        const auto up = static_cast<std::size_t>(m.kh2_weapon_thrown_up[g]);
        const auto hand_node = static_cast<std::size_t>(m.joints[j].node);
        if (hand_node >= node_matrix.size())
            return at;
        const Mat &game_hand = node_matrix[hand_node];
        const Mat hand = mul(joint_frame(j), m.joints[j].to_node), forearm = joint_frame(up);
        return khdays::models::let_go(at, game, mul(game_hand, m.kh2_weapon_thrown_grip[g]), apart(hand, game_hand),
                                      distance(hand, forearm));
    };
    const auto is_carried = [&](std::size_t g) {
        return g < m.kh2_weapon_hand.size() && m.kh2_weapon_hand[g] >= 0 &&
               static_cast<std::size_t>(m.joints[static_cast<std::size_t>(m.kh2_weapon_hand[g])].node) <
                   node_matrix.size();
    };
    // node g's frame where the model's joint carries it: its frame under that joint's node at rest; a mod's character's
    // as the game moves it under that node now (a weapon node turning in the hand), its place at the joint's size
    const auto on_joint = [&](std::size_t g) {
        const auto j = static_cast<std::size_t>(m.node_joint[g]);
        Mat local = m.node_local[g];
        if (m.attached_on_joints) {
            const auto a = static_cast<std::size_t>(m.joints[j].node);
            local = mul(inverse(mul(node_move[a], inverse(m.node_rest_inverse[a]))),
                        mul(node_move[g], inverse(m.node_rest_inverse[g])));
            for (std::size_t c = 12; c < 15; ++c)
                local[c] *= m.joints[j].size;
        }
        return mul(mul(joint_frame(j), m.joints[j].to_node), local);
    };
    // a mod's character's hands' weapons at its weapon_scale
    const auto weapon_sized = [&](std::size_t g, Mat at) {
        if (g < m.weapon_node.size() && m.weapon_node[g] && m.weapon_scale != 1.0F)
            for (std::size_t c = 0; c < 11; ++c)
                at[c] *= m.weapon_scale;
        return at;
    };
    // what the game attaches to a node (its weapons) on the joint a `weapon` line names, as it is drawn, or (a mod's
    // character's paired skeleton) where the model's joint carries the node: its saved matrix (MtxFx43, the same space
    // as the nodes') written over
    for (const auto &[saved, node] : saved_joints) {
        const bool hand_held = is_carried(node);
        const bool line = !hand_held && node < m.kh2_weapon.size() && m.kh2_weapon[node] >= 0;
        if (!hand_held && !line && !(m.attached_on_joints && node < m.node_joint.size() && m.node_joint[node] >= 0))
            continue;
        s32 fx[12];
        std::memcpy(fx, saved, sizeof(fx)); // the game's own frame for it, as it saved it
        Mat game = kIdentity;
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 3; ++r)
                game[static_cast<std::size_t>(c * 4 + r)] = static_cast<float>(fx[c * 3 + r]) / 4096.0F;
        const auto j = line ? static_cast<std::size_t>(m.kh2_weapon[node]) : 0U;
        const Mat at = weapon_sized(
            node, hand_held ? carried(node, game)
                  : !line   ? on_joint(node)
                  : own_place(j, node)
                      ? hold(j, node)
                      : thrown(node, khdays::models::attached_frame(hold(j, node), game, weapon_share), game));
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 3; ++r)
                fx[c * 3 + r] = static_cast<s32>(std::lround(at[static_cast<std::size_t>(c * 4 + r)] * 4096.0F));
        std::memcpy(saved, fx, sizeof(fx));
    }
    // the session log's diagnosis, whole: each node's matrix sent and each joint's K, to
    // pose the mod's model again offline (columns 0-3 of the 3x4)
    if (trace != 0 && khdays_log_on() && (m.draws == 120 || m.draws == 600)) {
        auto line = [](const Mat &a) {
            char text[400];
            std::snprintf(text, sizeof(text), "%.4f %.4f %.4f %.4f %.4f %.4f %.4f %.4f %.4f %.4f %.4f %.4f",
                          static_cast<double>(a[0]), static_cast<double>(a[1]), static_cast<double>(a[2]),
                          static_cast<double>(a[4]), static_cast<double>(a[5]), static_cast<double>(a[6]),
                          static_cast<double>(a[8]), static_cast<double>(a[9]), static_cast<double>(a[10]),
                          static_cast<double>(a[12]), static_cast<double>(a[13]), static_cast<double>(a[14]));
            return std::string(text);
        };
        for (std::size_t g = 0; g < nodes; ++g) {
            khdays_log("models:   M %zu %s", g, line(node_matrix[g]).c_str());
        }
        for (std::size_t j = 0; j < m.joints.size(); ++j) {
            khdays_log("models:   K %zu %s %s", j, m.joints[j].name.c_str(), line(joint_place[j]).c_str());
        }
        // a room's own moving parts: where each moved joint is in the file's space at this frame
        for (const Joint &joint : m.joints) {
            if (const Mat *w = moved_world(joint, moved)) {
                khdays_log("models:   moved %s at %.1f %.1f %.1f, frame %llu", joint.name.c_str(),
                           static_cast<double>((*w)[12]), static_cast<double>((*w)[13]), static_cast<double>((*w)[14]),
                           static_cast<unsigned long long>(m.frames));
            }
        }
    }
    // what the game attaches to its nodes (NNS_G3dGetResultMtx after the draw): each node's frame where the model's
    // joint is (a `weapon` line's turn for its node), for result_matrix
    if (drawn_object != nullptr) {                  // (a model at a place of the port's has no render object)
        auto &results = node_results[drawn_object]; // (forgotten with its object: forget_gone)
        results.assign(nodes, {false, kIdentity});
        for (std::size_t g = 0; g < nodes && g < m.node_joint.size(); ++g) {
            if (is_carried(g) && g < node_matrix.size()) {
                results[g] = {true, carried(g, node_matrix[g])};
            } else if (g < m.kh2_weapon.size() && m.kh2_weapon[g] >= 0) {
                const auto j = static_cast<std::size_t>(m.kh2_weapon[g]);
                results[g] = {true,
                              own_place(j, g)
                                  ? hold(j, g)
                                  : thrown(g, khdays::models::attached_frame(hold(j, g), node_matrix[g], weapon_share),
                                           node_matrix[g])};
            } else if (m.node_joint[g] >= 0) {
                results[g] = {true, on_joint(g)};
            }
        }
    }
    // bones.txt's mesh scales, last: the cloth and the weapons were placed on the unscaled bones
    for (const auto &[j, by] : m.mesh_scales)
        if (j < skin.size())
            skin[j] = mul(skin[j], by);
    Mat unskinned = scaled_root; // a mesh with no skin: placed with the model's first node
    const bool event_shot = m.room && khdays_situation_event_now() != 0; // hide_shot.h: a cutscene's own pieces
    // the camera in the space a piece's own corners are in
    const auto shot_eye = [&](const Mesh &mesh) {
        return khdays::room::camera_in_model(mesh.box_joint < skin.size() ? skin[mesh.box_joint] : unskinned, proj.data());
    };
    float room_risen = 0.0F;
    if (event_shot) {
        const std::optional<float> placed = drawn_base_kind != 0 ? std::optional<float>(drawn_base[13]) : std::nullopt;
        float &by = room_risen;
        for (const Mesh &mesh : m.meshes)
            if (mesh.room_rise)
                by += khdays::room::risen(*mesh.room_rise, placed, shot_eye(mesh));
        if (by != 0.0F) {
            Mat up = kIdentity;
            up[13] = by;
            const Mat raised = mul(mul(scaled_root, up), inverse(scaled_root));
            for (Mat &s : skin)
                s = mul(raised, s);
            unskinned = mul(raised, unskinned);
        }
    }

    // `clip_world`: the coat's closed volume, not drawn; the room inside it is left out, this model's own
    // polygons drawn there (docs/RENDERING.md)
    clip_triangles.clear();
    if (m.secondary)
        khdays::secondary::clip_volumes(*m.secondary, skin, clip_triangles);
    for (const auto &t : clip_triangles) {
        KhdaysG3dClipVertex tri[3] = {};
        for (int c = 0; c < 3; ++c) {
            const auto &p = t[static_cast<std::size_t>(c)];
            KhdaysG3dClipVertex &o = tri[c];
            o.x = proj[0] * p.x + proj[4] * p.y + proj[8] * p.z + proj[12];
            o.y = proj[1] * p.x + proj[5] * p.y + proj[9] * p.z + proj[13];
            o.z = proj[2] * p.x + proj[6] * p.y + proj[10] * p.z + proj[14];
            o.w = proj[3] * p.x + proj[7] * p.y + proj[11] * p.z + proj[15];
            o.a = 1.0F;
        }
        khdays_g3d_clip_polygon(tri);
    }
    khdays_g3d_set_clip_owner(!clip_triangles.empty());

    // the polygons' attributes: the game's material's, the faces the mesh's. A mesh drawn whole (OPAQUE or
    // MASK) is drawn opaque when the game's material is all but opaque: the rooms are drawn at alpha 30 of
    // 31, and a translucent pixel takes no other translucent polygon of the same ID (the DS's rule), so a
    // mod's room, one ID, would show only what it drew first. A material fading
    // further keeps its alpha.
    khdays_phase_more(KHDAYS_PHASE_MODEL_POSE, pose_more);
    const unsigned long long skin_at = khdays_phase_start();
    const uint32_t tex = (7u << 26) | (7u << 23) | (7u << 20) | (1u << 17) | (1u << 16); // 1024x1024, repeated
    // room_solid: a room of a world its own mod replaces (a KH2 map) is drawn whole whatever alpha the game gives the
    // room's model -- Days fades its room in at a door and fades the parts between the camera and the player, but a
    // KH2 map is one model: the whole map went see-through (the uphill street; the room fading in over its sky).
    // KH2 fades none of its maps; the door's fade to black is the screen's own and stays
    const uint32_t game_alpha_raw = (material.attr >> 16) & 31u; // greendiag: the alpha the game asked for
    const uint32_t game_alpha = m.room ? 31u : game_alpha_raw;
    // what lies wholly past a side of the view is left out (unless [video] culling is off): whole meshes by their
    // boxes, then triangles. The sides' margins are read even with culling off: the GPU skinning's safe box
    // (gpu_safe_box) is their half.
    float side_x = 0.0F, side_y = 0.0F;
    const int sides = khdays_g3d_mod_cull_sides(&side_x, &side_y);
    const bool cull = (khdays_host_graphics_flags() & KHDAYS_HOST_NO_CULLING) == 0 && sides != 0;
    // cull_frustum: the view's true sides (plus kFrustumMargin) and its near plane instead of twice the sides
    const CullFrustum planes = cull_frustum(side_x, side_y);
    const CullFrustum *planes_on = cull && khdays_host_cull_frustum() != 0 ? &planes : nullptr;
    std::size_t left_out = 0;
    unsigned green_sent = 0, green_refused = 0, green_sky = 0; // greendiag: this draw's GPU requests and sky meshes
    KhdaysG3dLights draw_lights;   // the GPU requests' lights and viewport: the same for every mesh of the draw,
    float draw_viewport[4] = {};   // read at its first request
    bool draw_lights_read = false;
    unsigned skipped_sprite = 0, skipped_hidden = 0, skipped_limit = 0; // absent_note's reasons (the mesh loop's skips)
    const bool limit = m.limit_meshes && limit_plays(m);
    if (khdays_host_gpu_skinning() != 0)
        gpu_gate_draw(); // the tally's clock: its two lines every 300 model draws
    for (const Mesh &mesh : m.meshes) {
        const unsigned long long head_at = khdays_phase_start();
        if (mesh.shadow_sprite && khdays_shadow_has_sprite()) {
            ++skipped_sprite;
            continue;
        }
#ifdef KHDAYS_SWITCH
        if (m.room && mesh.flat_decal && khdays_switch_room_floor_decals() == 0) {
            ++skipped_hidden; // room_floor_decals off: the flat blended layers on the room's floors left out
            continue;
        }
        // room_layers: this mesh's polygons drawn as a layer over the floor it lies on (off again after the loop)
        khdays_g3d_set_layer(m.room && mesh.lies_on && khdays_switch_room_layers() != 0);
#endif
        if (mesh.room_rise || (mesh.cutscene_only && !event_shot)) {
            ++skipped_hidden;
            continue;
        }
        if (event_shot && mesh.hide_shot) {
            auto eye = shot_eye(mesh);
            if (eye)
                (*eye)[1] += room_risen; // (the box is the room's as it stands, not as it is raised)
            if (eye && khdays::room::in_shot(*mesh.hide_shot, *eye)) {
                ++skipped_hidden;
                continue;
            }
        }
        if (posed_now != nullptr && mesh.kh2_part >= 0 && (posed_hidden >> mesh.kh2_part & 1u) != 0) {
            ++skipped_hidden;
            continue; // a part its script hides (1:109)
        }
        if ((mesh.limit > 0 && !limit) || (mesh.limit < 0 && limit)) {
            ++skipped_limit;
            continue;
        }
        // its picture now, and how far its texture has scrolled
        const Mesh::Picture picture = picture_now(mesh, m.frames);
        const float tex_w = picture.w, tex_h = picture.h;
        const auto offset = khdays::room::scroll_offset(mesh.scroll, m.frames, tex_w, tex_h);
        uint32_t attr = (material.attr & ~0xc0u) | (mesh.double_sided ? 0xc0u : 0x80u);
        if (m.room)
            attr = (attr & ~(31u << 16)) | (31u << 16); // room_solid: the game's fade alpha not taken
        if (!picture.translucent && game_alpha >= 30u)
            attr = (attr & ~(31u << 16)) | (31u << 16);
        // a piece wholly past a side of the view: left out before any of its vertices is placed (a big room's
        // pieces behind and beside the camera)
        khdays_phase_end(KHDAYS_PHASE_SK_HEAD, head_at);
        if (cull && (mesh.boxed || planes_on != nullptr)) {
            const unsigned long long cull_at = khdays_phase_start();
            const Mat &s = mesh.box_joint < skin.size() ? skin[mesh.box_joint] : unskinned;
            const bool past = planes_on != nullptr ? mesh_frustum_past(mesh, skin, unskinned, proj, planes) != 0
                                                   : box_past_sides(s, proj, mesh.box_low, mesh.box_high, side_x,
                                                                    side_y) != 0;
            khdays_phase_end(KHDAYS_PHASE_SK_CULL, cull_at);
            if (past) {
                khdays_g3d_mod_skip(attr, mesh.drawn_triangles);
                ++left_out;
                ++gpu_gates.left;
                continue;
            }
        }
        const unsigned long long prep_at = khdays_phase_start();
        // grown only: a resize down then up again zero-filled the new part for every piece (a room's hundreds a
        // frame); every slot read is one this piece's own pass writes first (indices < its vertex count)
        if (clip.size() < mesh.vertices.size())
            clip.resize(mesh.vertices.size());
        if (clip_past.size() < mesh.vertices.size())
            clip_past.resize(mesh.vertices.size());
        // no light on (the material's light bits clear: Days' own): every vertex the material's colour, so
        // its normal is not skinned (khdays_g3d_light reads it only for a light)
        const bool lit = (material.attr & 0xfu) != 0;
        float unlit_rgb[3] = {0.0F, 0.0F, 0.0F};
        if (!lit) {
            const float up[3] = {0.0F, 0.0F, 0.0F};
            khdays_g3d_light(&material, up, unlit_rgb);
            // a KH2 room's light is all in its vertex colours. The game's own room gives its material a grey (25 of
            // 31 in most of Twilight Town) that the DS never shows: every shape sets its colours before its first
            // vertex. Multiplied in, it took a fifth of the room's light
            if (m.room)
                unlit_rgb[0] = unlit_rgb[1] = unlit_rgb[2] = 63.0F;
        }
        // each vertex alone (its skin, place and light): the pieces split with the game's helper thread
        const auto place = [&](std::size_t from, std::size_t to) {
            skin_vertices(mesh, skin, unskinned, proj, clip, clip_past, cull, side_x, side_y, planes_on, material, lit,
                          unlit_rgb, offset, tex_w, tex_h, from, to);
        };
        // GPU skinning (host.h): a mesh whose state needs no CPU row (g3d.h khdays_g3d_mod_skinned_ok) and
        // whose every vertex's place is inside the safe box (gpu_safe_box: the kernel's finished rows are
        // then exactly the CPU's) is skinned by the kernel and drawn from its rows (KHDAYS_G3D_SKINNED).
        // The request goes first: its answer decides who skins -- the request failing falls back to the
        // CPU with nothing lost. Validate (2) skins on the CPU always (the draws' source) and sends the
        // rows as the kernel's reference.
        const int gpu_mode = khdays_host_gpu_skinning();
        const bool validate = gpu_mode == 2;
        // held_draw is not a gate: a MODEL_ALIKE capture is made again every frame (khdays_g3d_replay_take
        // keeps no draw whose records name kernel rows -- they would outlive their batch), so the draw
        // reaches here all the same
        const bool translucent = picture.translucent || mesh.vertex_alpha == VertexAlpha::blended;
        // a translucent mesh skins here too while [graphics] gpu_skin_translucent is on: its Y sort keys
        // come from the slim CPU pass below (khdays_g3d_mod_skinned_keys), everything else from the
        // kernel. Not while the character shadows capture (character_shadow.c): a CPU polygon of theirs
        // can be drawn on by a shadow and a skinned record cannot (it has no positions), so those meshes
        // keep the CPU's records and their shadows whatever the flag says
        const int translucent_ok = khdays_host_gpu_skin_translucent() && !khdays_shadow_capturing();
        const bool state = khdays_g3d_mod_skinned_ok(attr, translucent, mesh.sky, translucent_ok);
        // the keys a translucent record sorts by must exist at record time (the sort runs at
        // SwapBuffers, before the kernel has run): the slim pass computes them from the blend's position
        // and the projection alone, exactly skin_vertices' arithmetic (skin_blend and skin_clip are its
        // own steps)
        const bool keys_needed = khdays_g3d_mod_translucent(attr, translucent ? 1 : 0);
        // gpu_safe_box is only asked when the mesh has a box (its one-joint box or its joint boxes) and
        // view sides (their meaning depends on both); gpu_wants folds the gates in gpu_gate_tally's order
        const bool has_box = mesh.boxed || !mesh.joint_boxes.empty();
        // gpu_skin_guard: an opaque mesh in front of the camera within the guard band goes whole
        const bool guard = gpu_mode == 1 && khdays_host_gpu_skin_guard() != 0 && !keys_needed;
        khdays_phase_end(KHDAYS_PHASE_SK_PREP, prep_at);
        const unsigned long long safe_at = khdays_phase_start(); // sk safe: this test, the cells and the request
        // near_clip: an opaque room piece goes to the kernel whole wherever it lies -- the hardware clips its
        // triangles at the near plane and the sides (native3d*.vert keep the depth of a corner past the plane,
        // skin*.comp its z behind the camera), so the big floors under the camera no longer take
        // gpu_skin_partial's per-triangle CPU path. Opaque only (never sorted: its records' order is free)
        const bool near_whole = m.room && guard && !keys_needed && khdays_host_near_clip() != 0;
        const bool safe = has_box && sides != 0 && state &&
                          (near_whole || gpu_safe_box(mesh, skin, unskinned, proj, side_x, side_y, guard));
        const bool gpu_wants = gpu_mode != 0 && safe;
        // gpu_skin_partial (settings.ini): a mesh that fails only the safe box still goes to the kernel
        // (host.h khdays_host_gpu_skin_partial). Per triangle (khdays_g3d_mod_skinned_partial): one
        // whose corners all lie inside the safe box records the kernel's rows as the whole mesh's path
        // does, one crossing a side, the near plane or MOD_FAR takes the CPU's full path alone (its
        // vertices' full rows skinned lazily, finish_mod_polygon clips it exactly as before) and one
        // wholly past a side of the view is left out as before -- the same polygons, order, keys and
        // ordinal places as the CPU path. Off, and with validate (2), the mesh skins on the CPU as
        // always
        const bool partial_wants =
            gpu_mode == 1 && khdays_host_gpu_skin_partial() != 0 && !safe && has_box && sides != 0 && state;
        const bool wants = gpu_wants || partial_wants;
        // the kernel's draw_attr: the material's cull bits plus the trust bit (0x100) while the CPU
        // applies the backface rule itself (keys_needed, or a mesh split per triangle: its record set
        // must be the CPU's det's alone): the kernel then never degenerates rows (skin.comp's
        // backface_culled)
        const uint32_t draw_attr = attr | ((keys_needed || partial_wants) ? 0x100u : 0u);
        const auto send = [&](const void *reference) -> std::int32_t {
            // the lights and the viewport are the draw's (read once before the loop: a room asks for hundreds)
            if (!draw_lights_read) {
                khdays_g3d_lights(&draw_lights);
                khdays_g3d_mod_viewport(draw_viewport);
                draw_lights_read = true;
            }
            return khdays_host_gpu_skin(&mesh, skin.data(), static_cast<int32_t>(skin.size()), &unskinned, &proj,
                                        &material, &draw_lights, side_x, side_y, offset[0], offset[1], tex_w, tex_h,
                                        lit ? 1 : 0, cull ? 1 : 0, mesh.sky != 0 ? 1 : 0,
                                        mesh.vertex_alpha == VertexAlpha::blended ? 1 : 0, unlit_rgb, reference,
                                        static_cast<int32_t>(mesh.vertices.size()),
                                        static_cast<int32_t>(mesh.indices.size() / 3), draw_viewport, draw_attr);
        };
        // cull_frustum: the mesh's place-grouped cells tested before the kernel is asked: every cell past a plane
        // leaves the whole mesh out (no rows skinned, no triangle drawn), and a cell past one is not drawn from
        // the kernel's rows (the whole mesh's records below) nor are its corners placed (the partial path's)
        static std::vector<unsigned char> chunk_need, chunk_past, cell_left;
        const bool celled = planes_on != nullptr && wants && !validate && !mesh.cells.empty();
        if (celled) {
            const Mat &s = mesh.box_joint < skin.size() ? skin[mesh.box_joint] : unskinned;
            const unsigned cells_left = mark_cells(mesh, s, proj, planes, chunk_need, chunk_past, &cell_left);
            gpu_gates.chunks_left += cells_left;
            gpu_gates.chunks += static_cast<unsigned>(mesh.cells.size());
            if (cells_left == mesh.cells.size()) {
                khdays_phase_end(KHDAYS_PHASE_SK_SAFE, safe_at);
                khdays_g3d_mod_skip(attr, mesh.drawn_triangles);
                ++left_out;
                ++gpu_gates.left;
                continue;
            }
        }
        // cull_frustum: a triangle of a cell past a plane (its corners all past it, so the CPU's path would
        // leave it out too) takes its place in the ordinal stream and no record
        static std::vector<unsigned char> cell_out;
        if (celled && gpu_wants) {
            std::uint32_t out = 0;
            cell_out.assign(mesh.indices.size() / 3, 0);
            for (std::size_t c = 0; c < mesh.cells.size(); ++c) {
                if (cell_left[c] == 0)
                    continue;
                const std::uint32_t *tri = mesh.cell_triangles.data() + mesh.cells[c].first;
                for (std::uint32_t i = 0; i < mesh.cells[c].count; ++i)
                    cell_out[tri[i]] = 1;
                out += mesh.cells[c].count;
            }
#ifdef KHDAYS_SWITCH
            if (out != 0) // skin_list: the request below skins the others alone
                khdays_switch_skin_list(mesh.indices.data(), cell_out.data(),
                                        static_cast<std::uint32_t>(cell_out.size()) - out);
#else
            (void)out;
#endif
        }
        std::int32_t gpu_rows = 0, sent_rows = 0;
        if (wants && !validate) {
            sent_rows = gpu_rows = send(nullptr);
            if (gpu_rows > 0)
                ++green_sent;
            else
                ++green_refused;
        }
        green_sky += mesh.sky != 0 ? 1u : 0u;
        khdays_phase_end(KHDAYS_PHASE_SK_SAFE, safe_at);
        if (gpu_rows > 0 && partial_wants) {
            /* the mesh split per triangle (khdays_g3d_mod_skinned_partial). The slim pass first: every
             * vertex's blend position and projection (the key pass's own skin_blend and skin_clip, bit
             * for bit skin_vertices') and the view sides it lies past -- the classification reads these.
             * The full rows come after, lazily: only the vertices the crossing triangles use
             * (full_row_one), so a room piece crossing the screen edge pays for its edge alone */
            const unsigned long long sk_at = khdays_phase_start();
            // gpu_skin_chunks: a run of triangles whose box lies wholly past a side is left out before its
            // corners are placed. A corner only such runs use takes the sides their boxes lie past (each is
            // a side it truly lies past: it is inside those boxes), so its triangles are still classified
            // wholly past a side, with the same skips and ordinal places, and its slim row is never read
            const bool chunked =
                celled || (cull && mesh.boxed && !mesh.chunks.empty() && khdays_host_gpu_skin_chunks() != 0);
            if (chunked && !celled) {
                const Mat &s = mesh.box_joint < skin.size() ? skin[mesh.box_joint] : unskinned;
                gpu_gates.chunks_left += mark_chunks(mesh, s, proj, side_x, side_y, chunk_need, chunk_past);
                gpu_gates.chunks += static_cast<unsigned>(mesh.chunks.size());
            }
            // each vertex alone: split with the game's helper thread, as the CPU path's place
            const auto slim_past = [&](std::size_t from, std::size_t to) {
                for (std::size_t i = from; i < to; ++i) {
                    if (chunked && chunk_need[i] == 0) {
                        clip_past[i] = chunk_past[i];
                        continue;
                    }
                    std::array<float, 3> p{}, nrm{};
                    skin_blend(mesh, skin, unskinned, mesh.vertices[i], false, p, nrm);
                    skin_clip(proj, p, clip[i]);
                    clip_past[i] = !cull ? 0
                                   : planes_on != nullptr
                                       ? static_cast<unsigned char>(
                                             frustum_past(planes, clip[i].x, clip[i].y, clip[i].z, clip[i].w))
                                       : static_cast<unsigned char>(khdays_g3d_mod_past_sides(
                                             clip[i].x, clip[i].y, clip[i].w, side_x, side_y));
                }
            };
            khdays_split(
                [](void *ctx, int from, int to) {
                    (*static_cast<decltype(slim_past) *>(ctx))(static_cast<std::size_t>(from),
                                                               static_cast<std::size_t>(to));
                },
                const_cast<void *>(static_cast<const void *>(&slim_past)), static_cast<int>(mesh.vertices.size()),
                256);
            static std::vector<std::uint32_t> tri_attrs; // triangle_attr's per triangle, 0 left out
            tri_attrs.resize(mesh.indices.size() / 3);
            for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
                std::uint32_t tri_attr;
                tri_attrs[t / 3] = triangle_attr(mesh, t, attr, tri_attr) ? tri_attr : 0u;
            }
            full_row_done.assign(mesh.vertices.size(), 0);
            const FullRows full{&mesh,   &skin,    &unskinned, &proj,      lit,
                                unlit_rgb, &offset, tex_w,     tex_h,      cull,
                                side_x,   side_y,  planes_on};
            KhdaysG3dModPartial made{};
            khdays_g3d_mod_skinned_partial(clip.data(), clip_past.data(), mesh.indices.data(), tri_attrs.data(),
                                           static_cast<std::int32_t>(mesh.indices.size() / 3), gpu_rows, side_x,
                                           side_y, attr, tex, picture.replacement, translucent ? 1 : 0, mesh.sky,
                                           guard ? 1 : 0, full_row_one, const_cast<FullRows *>(&full), &made);
            khdays_phase_end(KHDAYS_PHASE_SK_PARTIAL, sk_at);
            ++gpu_gates.partial;
            gpu_gates.partial_rows += static_cast<unsigned>(made.rows);
            gpu_gates.partial_polygons += static_cast<unsigned>(made.polygons);
            gpu_gates.partial_left += static_cast<unsigned>(made.left);
            gpu_gate_tally(held_draw != nullptr, has_box, mesh.weights_ok, sides == 0, picture.translucent,
                           mesh.vertex_alpha == VertexAlpha::blended, mesh.sky != 0, state, safe, wants, sent_rows,
                           static_cast<unsigned>(made.rows));
            continue;
        }
        if (gpu_rows > 0) {
            // every 300th draw the CPU's skin+clip runs once more beside the kernel's, timed and thrown
            // away: its measured cost is what the gpu_skinning: line reports as saved (khdays_split runs
            // it on two threads: what the draw waited for is what was saved)
            // only while tracing: a big room's every piece skinned again on the CPU at once was a hitch every 10 s
            if (trace != 0 && m.draws % 300 == 0) {
                const auto sampled = std::chrono::steady_clock::now();
                place(0, mesh.vertices.size());
                khdays_host_gpu_skin_saved(
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - sampled).count(),
                    static_cast<std::int32_t>(mesh.vertices.size()));
            }
            // each drawn triangle its three rows at the request's base (3 a triangle), one record each --
            // the ordinals the CPU's khdays_g3d_mod_polygon would take, and none for the ones
            // triangle_attr leaves out (a wanted mesh's vertices all lie inside the safe box, so none is
            // past a view side: no khdays_g3d_mod_skip breaks the ordinals but the backface rule's below)
            unsigned drawn = 0;
            const unsigned long long sk_at = khdays_phase_start();
            if (keys_needed) {
                /* the slim pass: the blend's position and the projection only -- skin_vertices does
                 * these and the normals, light, colours and texcoords besides. Bit for bit its rows'
                 * x/y/z/w (the same skin_blend and skin_clip), so a triangle's det and Y keys come out
                 * exactly as its CPU polygon's would (khdays_g3d_mod_skinned_keys shares the arithmetic) */
                const auto slim = [&](std::size_t from, std::size_t to) {
                    for (std::size_t i = from; i < to; ++i) {
                        std::array<float, 3> p{}, nrm{};
                        skin_blend(mesh, skin, unskinned, mesh.vertices[i], false, p, nrm);
                        skin_clip(proj, p, clip[i]);
                    }
                };
                khdays_split(
                    [](void *ctx, int from, int to) {
                        (*static_cast<decltype(slim) *>(ctx))(static_cast<std::size_t>(from),
                                                              static_cast<std::size_t>(to));
                    },
                    const_cast<void *>(static_cast<const void *>(&slim)), static_cast<int>(mesh.vertices.size()),
                    256);
            }
            // gpu_skin_runs: an opaque mesh's triangles (never sorted, their keys the screen's span) one record a
            // run of one attr whose rows follow one another -- the same triangles, rows, order and ordinal places
            const bool runs = !keys_needed && khdays_host_gpu_skin_runs() != 0;
            std::int32_t run_from = -1, run_tris = 0;
            uint32_t run_attr = 0;
            bool run_full = false;
            const auto run_flush = [&]() {
                if (run_tris > 0 && !run_full) {
                    const int rec = khdays_g3d_mod_skinned_run(gpu_rows + run_from, run_tris, run_attr, tex,
                                                               picture.replacement);
                    if (rec < 0)
                        run_full = true; // no room for a record: the mesh's rest left out, as below
                    drawn += rec > 0 ? static_cast<unsigned>(run_tris) : 0u;
                }
                run_tris = 0;
            };
#ifdef KHDAYS_SWITCH
            const int listed = khdays_switch_skin_listed(); // skin_list: the rows are the kept triangles' alone
#else
            const int listed = 0;
#endif
            std::int32_t next = 0;
            for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
                uint32_t tri_attr;
                const bool left = celled && cell_out[t / 3] != 0;
                const std::int32_t row = khdays_skin_list_row(listed, left, static_cast<std::int32_t>(t / 3), &next);
                if (!triangle_attr(mesh, t, attr, tri_attr)) {
                    if (runs)
                        run_flush(); // no record and no ordinal place: the run's rows stop following here
                    continue;
                }
                if (left) {
                    if (runs)
                        run_flush();
                    khdays_g3d_mod_skip(tri_attr, 1);
                    continue;
                }
                if (runs) {
                    if (run_full)
                        break;
                    if (run_tris > 0 && tri_attr != run_attr)
                        run_flush();
                    if (run_tris == 0) {
                        run_from = row;
                        run_attr = tri_attr;
                    }
                    ++run_tris;
                    continue;
                }
                float ymin = 0.0f, ymax = 192.0f;
                if (keys_needed) {
                    const KhdaysG3dClipVertex corner[3] = {clip[mesh.indices[t]], clip[mesh.indices[t + 1]],
                                                           clip[mesh.indices[t + 2]]};
                    if (!khdays_g3d_mod_skinned_keys(corner, tri_attr, &ymin, &ymax)) {
                        // the CPU's finish would leave it out (its backface rule): no record, but its
                        // place in the ordinal stream kept, exactly as the CPU path would leave it
                        khdays_g3d_mod_skip(tri_attr, 1);
                        continue;
                    }
                }
                // which of a translucent triangle's two draws can show a pixel (g3d.h): its corners' alpha as the
                // kernel writes it (a blended mesh's colours; any other's 1)
                const int kind =
                    !translucent ? 0
                    : mesh.vertex_alpha == VertexAlpha::blended
                        ? khdays_g3d_translucent_kind(mesh.vertices[mesh.indices[t]].color[3],
                                                      mesh.vertices[mesh.indices[t + 1]].color[3],
                                                      mesh.vertices[mesh.indices[t + 2]].color[3])
                        : KHDAYS_G3D_TRANSLUCENT_WHOLE;
                const int rec = khdays_g3d_mod_skinned(gpu_rows + row, tri_attr, tex,
                                                       picture.replacement, kind, ymin, ymax);
                if (rec < 0)
                    break; // no room for a record: the mesh's rest is left out (the CPU's own degradation)
                drawn += rec > 0 ? 1u : 0u;
            }
            if (runs)
                run_flush();
            khdays_phase_end(KHDAYS_PHASE_SK_RECORDS, sk_at);
            gpu_gate_tally(held_draw != nullptr, has_box, mesh.weights_ok, sides == 0, picture.translucent,
                           mesh.vertex_alpha == VertexAlpha::blended, mesh.sky != 0, state, safe, gpu_wants,
                           sent_rows, drawn);
            continue;
        }
        /* gpu_rows <= 0 here (the GPU path continued above): the CPU skins -- as always, or as the
         * reference validate sends to the kernel beside it */
        const unsigned long long sk_cpu_at = khdays_phase_start();
        khdays_split(
            [](void *ctx, int from, int to) {
                (*static_cast<decltype(place) *>(ctx))(static_cast<std::size_t>(from), static_cast<std::size_t>(to));
            },
            const_cast<void *>(static_cast<const void *>(&place)), static_cast<int>(mesh.vertices.size()), 256);
        if (gpu_wants && validate) {
            sent_rows = send(clip.data()); // the kernel runs beside the CPU's own, its rows compared after the fence
        }
        // the session log's diagnosis: where the mesh falls on the screen (x/w and y/w: -1..1
        // the view), and how near (w)
        if (trace != 0 && khdays_log_on() && (m.draws == 120 || m.draws == 600) && !clip.empty()) {
            float x0 = 1e30F, x1 = -1e30F, y0 = 1e30F, y1 = -1e30F, w0 = 1e30F, w1 = -1e30F;
            int behind = 0;
            for (std::size_t ci = 0; ci < mesh.vertices.size(); ++ci) {
                const auto &o = clip[ci];
                if (o.w <= 0.0F) {
                    ++behind;
                    continue;
                }
                x0 = std::fmin(x0, o.x / o.w), x1 = std::fmax(x1, o.x / o.w);
                y0 = std::fmin(y0, o.y / o.w), y1 = std::fmax(y1, o.y / o.w);
                w0 = std::fmin(w0, o.w), w1 = std::fmax(w1, o.w);
            }
            khdays_log(
                "models:   mesh of %zu vertices: x/w %.2f..%.2f, y/w %.2f..%.2f, w %.3f..%.3f, %d behind; proj %s",
                mesh.vertices.size(), static_cast<double>(x0), static_cast<double>(x1), static_cast<double>(y0),
                static_cast<double>(y1), static_cast<double>(w0), static_cast<double>(w1), behind,
                [&] {
                    std::string t;
                    char one[24];
                    for (int i = 0; i < 16; ++i) {
                        std::snprintf(one, sizeof(one), "%s%.4f", i ? " " : "",
                                      static_cast<double>(proj[static_cast<std::size_t>(i)]));
                        t += one;
                    }
                    return t;
                }()
                    .c_str());
        }
        // each triangle, but one wholly past a side of the view (its corners all past the same one): counted, not made
        std::uint32_t past_view = 0;
        for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
            uint32_t tri_attr;
            if (!triangle_attr(mesh, t, attr, tri_attr))
                continue;
            if ((clip_past[mesh.indices[t]] & clip_past[mesh.indices[t + 1]] & clip_past[mesh.indices[t + 2]]) != 0) {
                ++past_view;
                continue;
            }
            if (past_view != 0) {
                khdays_g3d_mod_skip(tri_attr, past_view);
                past_view = 0;
            }
            const KhdaysG3dClipVertex tri[3] = {clip[mesh.indices[t]], clip[mesh.indices[t + 1]],
                                                clip[mesh.indices[t + 2]]};
            khdays_g3d_mod_polygon(tri, 3, tri_attr, tex, picture.replacement,
                                   picture.translucent || mesh.vertex_alpha == VertexAlpha::blended, mesh.sky);
        }
        if (past_view != 0)
            khdays_g3d_mod_skip(attr, past_view);
        khdays_phase_end(KHDAYS_PHASE_SK_CPU, sk_cpu_at);
        if (gpu_mode != 0)
            gpu_gate_tally(held_draw != nullptr, has_box, mesh.weights_ok, sides == 0, picture.translucent,
                           mesh.vertex_alpha == VertexAlpha::blended, mesh.sky != 0, state, safe, wants, sent_rows,
                           0);
    }
    khdays_g3d_set_layer(0); // room_layers: never past this model's meshes
    const unsigned long long rest_at = khdays_phase_start();
    if (trace != 0 && khdays_log_on() && (m.draws == 120 || m.draws == 600))
        khdays_log("models: %s draw %d: %zu of its %zu meshes past the view, left out", m.name.c_str(), m.draws,
                   left_out, m.meshes.size());
    khdays_g3d_model_note(m.name.c_str(), static_cast<int>(m.meshes.size()), static_cast<int>(left_out),
                          khdays_g3d_pre_count() - polys_before);
    // greendiag: a room's first draws, and any draw that left out most of it (the green field before a
    // cutscene: only the sky seen), with what went to the GPU, what it refused and the game's alpha
    if (m.room && khdays_log_on()) {
        static unsigned green_lines;
        const std::size_t skipped = left_out + skipped_sprite + skipped_hidden + skipped_limit;
        if (green_lines < 400u && (m.draws < 4 || skipped * 10u >= m.meshes.size() * 9u)) {
            ++green_lines;
            khdays_log("greendiag: %s draw %d: %zu meshes, %zu left out past the view, %u hidden, %u limit, %u sky "
                       "reached, GPU sent %u refused %u, %d records, game alpha %u, list serial %u",
                       m.name.c_str(), m.draws, m.meshes.size(), left_out, skipped_hidden, skipped_limit, green_sky,
                       green_sent, green_refused, khdays_g3d_pre_count() - polys_before, game_alpha_raw,
                       khdays_display_3d_serial());
        }
    }
    absent_note(m.name.c_str(), static_cast<const void *>(&m), m.meshes.size(), skipped_sprite, skipped_hidden,
                skipped_limit, left_out, game_alpha);
    khdays_g3d_set_clip_owner(0);
    khdays_phase_end(KHDAYS_PHASE_SK_REST, rest_at);
    khdays_phase_end(KHDAYS_PHASE_MODEL_SKIN, skin_at);
    if (held_draw != nullptr) {
        // what this draw asked and what it sent, kept for the frames its inputs hold
        held_draw->model = &m;
        held_draw->object = drawn_object;
        if (drawn_object != nullptr) {
            const auto found = node_results.find(drawn_object);
            held_draw->has_results = found != node_results.end();
            if (held_draw->has_results) {
                held_draw->results = found->second;
            }
        } else {
            held_draw->has_results = 0;
        }
        held_draw->valid = khdays_g3d_replay_take(&held_draw->replay);
    }
}

// The joint animations `render_obj` plays: NNSG3dRenderObj anmJnt (+0x10), each NNSG3dAnmObj's
// frame (+0, fx32), ratio (+4, fx32), resAnm (+8: its J0AC) and next (+0x10).
void read_playing(const void *render_obj)
{
    playing.clear();
    materials_playing.clear();
    if (render_obj == nullptr)
        return;
    u32 mat = 0; // anmMat (+0x08): the material animations, the eyes' pattern among them
    std::memcpy(&mat, static_cast<const unsigned char *>(render_obj) + 0x08, 4);
    each_linked(mat, 0x10U, 0x14U, [&](KhdaysRef at) {
        u32 anm = 0;
        std::memcpy(&anm, KHDAYS_W(at + 8U), 4);
        materials_playing.push_back(animation_name(anm));
        return true;
    });
    u32 obj = 0;
    std::memcpy(&obj, static_cast<const unsigned char *>(render_obj) + 0x10, 4);
    each_linked(obj, 0x10U, 0x14U, [&](KhdaysRef at) {
        const auto *a = static_cast<const unsigned char *>(KHDAYS_W(at));
        s32 frame = 0, ratio = 0;
        u32 anm = 0;
        std::memcpy(&frame, a, 4);
        std::memcpy(&ratio, a + 4, 4);
        std::memcpy(&anm, a + 8, 4);
        const std::string &name = animation_name(anm);
        u16 frames = 0;
        if (anm != 0)
            std::memcpy(&frames, static_cast<const unsigned char *>(KHDAYS_W(anm)) + 4, 2);
        playing.push_back({name, static_cast<float>(frame) / 4096.0F, static_cast<float>(ratio) / 4096.0F,
                           static_cast<float>(frames)});
        return true;
    });
}

// What is kept by the game's objects (each render object's last draw, its node's mover and state, its nodes' frames
// and its KH2 actor) is forgotten once the object is gone: undrawn for a minute (its memory freed or another's now),
// or for a KH2 actor undrawn for kActorGap (it starts afresh then anyway). Looked over every ten seconds.
void forget_gone(u32 now)
{
    constexpr u32 kGone = 3600, kEvery = 600; // vblanks
    static u32 looked = 0;
    if (now - looked < kEvery)
        return;
    looked = now;
    std::erase_if(drawn_lately, [&](const auto &e) { return now - e.second > kGone; });
    std::erase_if(grounds, [&](const auto &e) { return now - e.second.vblank > kGone; });
    // a node's render object is 0x24 after it (the mover's link, khdays_models_actor_state)
    std::erase_if(actor_states, [&](const auto &e) { return drawn_lately.count(e.first + 0x24U) == 0; });
    std::erase_if(node_results, [&](const auto &e) { return drawn_lately.count(KHDAYS_REF(e.first)) == 0; });
    const unsigned frame = khdays_link_frame();
    std::erase_if(kh2_actors, [&](const auto &e) { return frame - e.second.drawn_frame > kActorGap; });
}

// models_evict (models_evict.h): the models not drawn for a long time freed, so the map stops growing for the session
// (20 Dec: 178 models, 2.4 GB). Run by draw_begin at depth 0, on the game's thread between draws: no `active`, no draw
// in progress, and every frame it drew is long sealed (the GPU skinning's requests copy their data and the registry is
// only keyed by the mesh's address, forgotten below; the arena's bytes are never reused). What points at a model --
// the KH2 actors and the weapon holders -- is dropped with it. A model needed again is not in the map: draw_begin
// loads it exactly as on its first use. Looked over every ten seconds.
// What the game's thread's model tables hold, for the 5-minute "mem: consumers:" line (the present thread reads it;
// the tables are only walked here, every ten seconds, on the game's thread -- never per frame, never from the reader).
struct ModelStats {
    std::atomic<unsigned long long> mesh_bytes{0}, entries{0}, real{0}, actors{0}, holders{0}, lately{0},
        grounds{0}, states{0}, node_results{0};
};
ModelStats model_stats;

void publish_model_stats(u32 now)
{
    constexpr u32 kEvery = 600; // vblanks
    static u32 looked = 0;
    if (now - looked < kEvery)
        return;
    looked = now;
    unsigned long long bytes = 0, real = 0;
    const auto count = [&](const Model &m) {
        for (const Mesh &mesh : m.meshes)
            bytes += mesh.vertices.size() * sizeof(mesh.vertices[0]) + mesh.indices.size() * sizeof(mesh.indices[0]);
        bytes += m.joints.size() * sizeof(Joint);
        ++real;
    };
    for (const auto &entry : models)
        if (entry.second != nullptr)
            count(*entry.second);
    model_stats.mesh_bytes = bytes;
    model_stats.real = real;
    model_stats.entries = models.size();
    model_stats.actors = kh2_actors.size();
    model_stats.holders = holders.size();
    model_stats.lately = drawn_lately.size();
    model_stats.grounds = grounds.size();
    model_stats.states = actor_states.size();
    model_stats.node_results = node_results.size();
}

void evict_unused(u32 now)
{
    constexpr u32 kEvery = 600; // vblanks
    static u32 looked = 0;
    publish_model_stats(now);
    if (now - looked < kEvery)
        return;
#ifdef KHDAYS_SWITCH
    if (khdays_switch_models_evict() == 0)
        return;
#endif
    if (active != nullptr || depth != 0)
        return; /* 20 Dec: tried again at the next draw, not 600 vblanks later (the turn is not used up) */
    looked = now;
    const unsigned long long memory_free = khdays_events_memory_free();
    khdays_textures_memory_free(memory_free);
    unsigned never = 0;
    /* 20 Dec (hardware: 153 models, 0 freed, out of memory at 35 min): a model loaded but never drawn (a room
     * built ahead, an import never shown) kept drawn_vblank 0 = "never evicted" for the whole session. The first
     * pass that sees it stamps it now: it is then freed like any other once not drawn for the usual time. */
    for (auto &entry : models)
        if (entry.second != nullptr && entry.second->drawn_vblank == 0) {
            entry.second->drawn_vblank = std::max<u32>(1U, now);
            ++never;
        }
    /* room_keep (22 Dec hardware, the 520 s session): Twilight Town's rooms, built ahead at the world's entry (65-76 s,
     * room_preload -- once a world), were stamped by the first pass and freed four a pass from 198 s, 2 min later
     * (0.1-5 MB of meshes each); every later door then read its room again with the game held (room_wait 188-955 ms,
     * tt_02 955, tt_37 524) and its time held with it, the music silent: the sound ring starved after each wait. A
     * room is kept while the rooms' meshes stay under kRoomKeepBytes (the whole world ~25 MB; its textures are the
     * replacement buffer's, freed on their own); past it they go as before, oldest first. */
    bool keep_rooms = false;
#ifdef KHDAYS_SWITCH
    if (khdays_switch_room_keep() != 0) {
        constexpr double kRoomKeepBytes = 256.0 * 1048576.0;
        double room_bytes = 0;
        for (const auto &entry : models)
            if (entry.second != nullptr && entry.second->room)
                for (const Mesh &mesh : entry.second->meshes)
                    room_bytes += static_cast<double>(mesh.vertices.size() * sizeof(mesh.vertices[0]) +
                                                      mesh.indices.size() * sizeof(mesh.indices[0]));
        keep_rooms = room_bytes < kRoomKeepBytes;
    }
#endif
    bool keep_small = false;
#ifdef KHDAYS_SWITCH
    if (khdays_switch_models_keep() != 0) {
        unsigned long long small_bytes = 0;
        for (const auto &entry : models)
            if (entry.second != nullptr && !entry.second->room)
                for (const Mesh &mesh : entry.second->meshes)
                    small_bytes += mesh.vertices.size() * sizeof(mesh.vertices[0]) +
                                   mesh.indices.size() * sizeof(mesh.indices[0]);
        keep_small = khdays_models_keep_small(small_bytes, memory_free) != 0;
    }
#endif
    std::vector<std::unordered_map<std::string, std::unique_ptr<Model>>::iterator> held;
    std::vector<unsigned> drawn;
    std::vector<unsigned char> rooms;
    for (auto it = models.begin(); it != models.end(); ++it)
        if (it->second != nullptr && !it->second->kept && !(it->second->room ? keep_rooms : keep_small) &&
            !(it->second->warm_from != 0 && now - it->second->warm_from < 36000U)) { /* player_ahead's: kept */
            held.push_back(it);
            drawn.push_back(it->second->drawn_vblank);
            rooms.push_back(it->second->room ? 1 : 0);
        }
    /* Heavy worlds (21 Dec): 32 of their models could fill the console before the first was let go. With little memory
     * left the same rule, the oldest past their 30 s or 2 min first, goes on down to the last few. */
    unsigned floor_n = KHDAYS_MODELS_EVICT_FLOOR;
    if (held.size() > KHDAYS_MODELS_EVICT_FLOOR_LOW)
        floor_n = khdays_models_evict_floor(memory_free);
    std::vector<unsigned> victims(KHDAYS_MODELS_EVICT_BATCH);
    const unsigned n = khdays_models_evict_pick(drawn.data(), rooms.data(), static_cast<unsigned>(held.size()), now,
                                                floor_n, victims.data(), KHDAYS_MODELS_EVICT_BATCH);
    double bytes = 0;
    for (unsigned v = 0; v < n; ++v) {
        const auto it = held[victims[v]];
        const Model *gone = it->second.get();
        for (const Mesh &mesh : gone->meshes) {
            khdays_host_gpu_skin_forget(&mesh); // a mesh later placed at this address can't answer an old one's
            bytes += static_cast<double>(mesh.vertices.size() * sizeof(mesh.vertices[0]) +
                                         mesh.indices.size() * sizeof(mesh.indices[0]));
        }
        std::erase_if(kh2_actors, [&](const auto &e) { return e.second.model == gone; });
        std::erase_if(holders, [&](const Holder &h) { return h.body == gone; });
        models.erase(it);
    }
    {
        static unsigned passes;
        if (n != 0 || (++passes % 10u) == 1u)
            khdays_log("models: freed %u unused models (%.1f MB), map now %zu (pass: %zu held, %u first seen undrawn)", n,
                       bytes / 1048576.0, models.size(), held.size(), never);
    }
}

} // namespace khdays::model_parts

using namespace khdays::model_parts;

// The 5-minute memory line's (memory_switch.c): the numbers the game's thread last published.
extern "C" void khdays_models_kept(unsigned long long *mesh_bytes, unsigned long long *entries, unsigned long long *real,
                                   unsigned long long *tables)
{
    *mesh_bytes = model_stats.mesh_bytes;
    *entries = model_stats.entries;
    *real = model_stats.real;
    // the maps keyed by the game's objects (kh2 actors, holders, last draws, grounds, actor states, node results)
    *tables = model_stats.actors + model_stats.holders + model_stats.lately + model_stats.grounds +
              model_stats.states + model_stats.node_results;
}

extern "C" void khdays_walk_model_draw(unsigned model_resource); /* runtime/input/walk.h */
extern "C" void khdays_walk_model_draw_end(void);

// KH2's lights a boss's script has on (runtime/kh2_enemies/shell.h khdays_kh2_enemies_light), for the draw begun: a
// mission world's room takes the room's colour, the other models the objects', KH2's corridors none (their colours an
// effect's)
namespace {
bool lit = false;
float light_room[3], light_objects[3];

void light_tint(const float rgb[3])
{
    khdays_g3d_set_tint(rgb[0], rgb[1], rgb[2]);
}
} // namespace

// hd_ahead: what a file holds that a mod replaces, begun when the game loads the file, not at its first draw. 21 Dec:
// tt's scene loads Roxas's cutscene file (mi/ch/0C.z) more than two seconds before Roxas steps out of the dark
// passage; the build (675 ms) began at that step, the game's own model drawn meanwhile. A file a call and a vblank,
// one build at a time and none beside the game's own; the rooms of a world have room_preload. Game's thread alone.
namespace {
struct AheadModel {
    std::string key, name, path, file;
    u32 offset;
    bool warm = false; // player_ahead's: built before the game asks for its file
};
std::vector<AheadModel> ahead_models; // the first is the next, or the one building

// hd_model_wait: the files of Roxas's bodies, the field's and the cutscenes' (mi/ch), each with and without his hood.
// Built one after another from the title on and never freed: 25 Dec, a scene showed the DS's Roxas while the HD one was
// read again (0.5-2 s), its model freed 30 s after its last scene. The field's own first (the first world's body).
constexpr const char *kPlayerFiles[] = {"ba/ch/ro/def_hb.p.z", "mi/ch/0C.z",          "ba/ch/ro/def.p.z",
                                        "mi/ch/47.z",          "ba/ch/ro/def_hho.p.z", "ba/ch/r2/def.p.z",
                                        "ba/ch/r2/def_h.p.z"};

// models_keep: then the bodies the game shows without warning, read on the title: the Organization in the castle's hub
// (29 Dec: 2 s held at its first visit) and the Heartless and Nobody (held as each kind first came out). Only those a
// mod replaces are read, ~20 of under 1 MB. Last the bodies of a mission's partner (30 Dec: Axel's and Xaldin's held a
// mission's start 110 and 151 ms): which of them comes is known only as the game loads it, so all are read.
constexpr const char *kTitleFiles[] = {
    "mi/ch/4F.z", "mi/ch/4A.z", "mi/ch/4B.z", "mi/ch/51.z", "mi/ch/50.z", "mi/ch/52.z", "mi/ch/4C.z", "mi/ch/4D.z",
    "mi/ch/4E.z", "mi/ch/53.z", "mi/ch/54.z", "Ms/00.p",    "Ms/20.p",    "Ms/4B.p",    "Ms/56.p",    "Ms/2B.p",
    "Ms/67.p",    "Ms/04.p",    "Ms/22.p",    "Ms/66.p",    "Ms/6F.p",    "Ms/0C.p",    "Ms/28.p",    "Ms/42.p",
    "ba/ch/ax/def_h.p.z", "ba/ch/xa/def_h.p.z", "ba/ch/la/def_h.p.z", "ba/ch/ma/def_h.p.z", "ba/ch/xi/def_h.p.z",
    "ba/ch/de/def_h.p.z", "ba/ch/lu/def_h.p.z", "ba/ch/ve/def_h.p.z", "ba/ch/le/def_h.p.z", "ba/ch/ze/def_h.p.z",
    "ba/ch/sa/def_h.p.z", "ba/ch/xe/def_h.p.z", "ba/ch/ri/def_h.p.z"};

std::vector<std::string> title_members; // the Heartless's bodies among them, by origin.c's name; the game's thread's

bool player_file(const char *file)
{
    return std::any_of(std::begin(kPlayerFiles), std::end(kPlayerFiles),
                       [&](const char *own) { return strcasecmp(own, file) == 0; });
}

// whether a model just built is one to keep for the session
void mark_kept(Model *model, const char *file)
{
#ifdef KHDAYS_SWITCH
    if (model != nullptr && khdays_switch_hd_model_wait() != 0)
        model->kept = player_file(file);
#else
    (void)model;
    (void)file;
#endif
}

// a file's models a mod replaces queued to build ahead (the characters' and rooms' own paths left out)
void queue_file_models(const char *file, bool warm)
{
    struct Ask {
        const char *file;
        bool warm;
    } ask{file, warm};
    khdays_names_file_models(
        file,
        [](void *from, const char *name, u32 offset) {
            const Ask *a = static_cast<const Ask *>(from);
            char key[160], relative[200], path[260];
            std::snprintf(key, sizeof(key), "%s@%x", a->file, offset);
            const auto queued = [&](const AheadModel &m) { return m.key == key; };
            if (models.count(key) != 0 || building(key) ||
                std::any_of(ahead_models.begin(), ahead_models.end(), queued) ||
                khdays_characters_model(name, path, sizeof(path)) || khdays_rooms_model(name, path, sizeof(path)))
                return;
            for (const char *extension : {".gltf", ".glb", ".fbx", ".mdlx"}) { // draw_begin's order
                std::snprintf(relative, sizeof(relative), "graphics/%s%s", name, extension);
                if (khdays_mods_find(relative, path, sizeof(path))) {
                    AheadModel m{key, name, path, a->file, offset};
                    m.warm = a->warm;
                    ahead_models.push_back(std::move(m));
                    return;
                }
            }
        },
        &ask);
}

// load_ahead for one of them; true when it is over (kept in `models`, null when it cannot be read)
bool ahead_step(const AheadModel &m)
{
    std::unique_ptr<Model> loaded;
    if (!load_ahead(m.key, m.name, m.path, m.file.c_str(), m.offset, loaded))
        return false;
    if (loaded) {
        khdays_log("models: hd_ahead: %s ready before its first draw%s", m.name.c_str(),
                   m.warm ? " (player_ahead: kept till then)" : "");
        if (m.warm)
            loaded->warm_from = std::max<u32>(1U, khdays_events_vblank_count());
        mark_kept(loaded.get(), m.file.c_str());
    }
    models.emplace(m.key, std::move(loaded));
    return true;
}

// the builds of theirs that are done taken, and the ones a draw took first forgotten; `asked`: a draw waits for that one
// and takes it itself (taken here, the draw would build it again)
void collect_ahead(const char *asked = nullptr)
{
    std::erase_if(ahead_models, [asked](const AheadModel &m) {
        if (asked != nullptr && m.key == asked)
            return false;
        return models.count(m.key) != 0 || (building(m.key.c_str()) && ahead_step(m));
    });
}

// the next one's build started: one a file the game has loaded asks for, before the title's (`warm`: those too)
void begin_ahead(bool warm)
{
    for (const bool title : {false, true}) {
        if (title && !warm)
            return;
        const auto next = std::find_if(ahead_models.begin(), ahead_models.end(), [&](const AheadModel &m) {
            return m.warm == title && !building(m.key.c_str());
        });
        if (next == ahead_models.end())
            continue;
        if (ahead_step(*next))
            ahead_models.erase(next);
        return;
    }
}

void hd_ahead_poll()
{
#ifdef KHDAYS_SWITCH
    if (khdays_switch_hd_ahead() == 0)
        return;
#else
    return;
#endif
    static u32 last = 0;
    const u32 now = khdays_events_vblank_count();
    if (now == last || khdays_textures_hd() == 0)
        return;
    last = now;
    char file[128];
    if (khdays_origin_next_loaded(file, sizeof(file))) {
        /* its textures were begun as it loaded (origin.c's note_loaded) */
        if (std::strstr(file, "mi/wd/wd_") == nullptr)
            queue_file_models(file, false);
    }
#ifdef KHDAYS_SWITCH
    /* player_ahead: Roxas's own file (his body in every mission) queued once, when the mods' index is done -- the
     * title and the save list, the SD otherwise idle. 22 Dec: his HD model was built at the world's first entry
     * (1.5-2 s reading the SD, the game's DS Roxas drawn meanwhile; the first load slower than the next) */
    static std::size_t player_queued = 0; // how many of kPlayerFiles were
    const std::size_t player_files = khdays_switch_hd_model_wait() != 0 ? std::size(kPlayerFiles) : 1U;
    if (player_queued < player_files && ahead_models.empty() && !building(nullptr) &&
        khdays_switch_player_ahead() != 0 && khdays_mods_indexed() != 0) {
        const char *own = kPlayerFiles[player_queued++];
        const std::size_t before = ahead_models.size();
        queue_file_models(own, true);
        khdays_log("models: player_ahead: %s: %zu of Roxas's models queued", own, ahead_models.size() - before);
    }
    static std::size_t title_queued = 0;
    if (player_queued >= player_files && title_queued < std::size(kTitleFiles) && ahead_models.empty() &&
        !building(nullptr) && khdays_switch_models_keep() != 0 && khdays_switch_player_ahead() != 0 &&
        khdays_mods_indexed() != 0) {
        const char *own = kTitleFiles[title_queued++];
        char member[128] = "";
        if (std::strncmp(own, "Ms/", 3) != 0)
            queue_file_models(own, true);
        else if (khdays_names_member_file(own, 0, member, sizeof(member)) != 0) // a Heartless's body: its first member
            queue_file_models(member, true);
        if (std::strncmp(own, "Ms/", 3) == 0 && !ahead_models.empty())
            title_members.emplace_back(member); // one a mod replaces
        if (title_queued == std::size(kTitleFiles))
            log_present("models: models_keep: the title's bodies read by vblank %u, %zu models held", now, models.size());
    }
#endif
    collect_ahead();
    if (!ahead_models.empty() && !building(nullptr)) // the game's own build first
        begin_ahead(true);
}
} // namespace

extern "C" int khdays_models_title_member(const char *file)
{
    return std::find(title_members.begin(), title_members.end(), file) != title_members.end();
}

#ifdef KHDAYS_SWITCH
namespace {
// hd_model_wait: a mod's model asked for before it is built is waited for, the game's time held (room_wait's way), so
// the game's own is not drawn in its place. 4 s at most: past that the game's is drawn until it is ready, as before.
bool wait_for_model(const char *key, const char *name, const char *path, const char *file, u32 offset,
                    std::unique_ptr<Model> &loaded)
{
    constexpr double kMostMs = 4000.0;
    const auto began = std::chrono::steady_clock::now();
    const auto ms = [&] {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
    };
    bool ready = false;
    khdays_clock_hold(KHDAYS_HOLD_MODEL, 1);
    khdays_switch_load_boost_enter("hd_model_wait");
    /* the other models of the files just loaded beside it, on cores 2 and 3 (the castle's hub: five bodies, each waited
     * for in turn) */
    char other[128];
    if (khdays_switch_hd_ahead() != 0)
        while (khdays_origin_next_loaded(other, sizeof(other)))
            if (std::strstr(other, "mi/wd/wd_") == nullptr)
                queue_file_models(other, false);
    while (!(ready = load_ahead(key, name, path, file, offset, loaded)) && ms() < kMostMs) {
        collect_ahead(key);
        if (builds_running() < 3)
            begin_ahead(false);
        usleep(2000);
        khdays_switch_load_boost_poll();
    }
    khdays_switch_load_boost_leave();
    khdays_clock_hold(KHDAYS_HOLD_MODEL, 0);
    log_present("models: hd_model_wait: %s %s after %.0f ms", name, ready ? "ready" : "NOT ready, the game's own drawn",
                ms());
    return ready;
}
} // namespace
#endif

extern "C" void khdays_models_draw_begin(const void *resource, const void *render_obj)
{
    if (render_obj != nullptr)
        drawn_lately[KHDAYS_REF(render_obj)] = khdays_events_vblank_count();
    if (depth == 0) {
        forget_gone(khdays_events_vblank_count());
        evict_unused(khdays_events_vblank_count());
        room_preload_poll(); /* a world's rooms built ahead (room_preload.cpp): the one finished kept, the
                                 next queued one started while the worker is otherwise idle */
        hd_ahead_poll();
        begun_object = render_obj;
        khdays_g3d_draw_begin(resource); /* the polygons' key */
        lit = khdays_kh2_enemies_light(light_room, light_objects) != 0;
        if (lit)
            light_tint(light_objects);
        if (resource != nullptr) {
            khdays_walk_model_draw(KHDAYS_REF(resource)); /* the Walk mod: the player's weapon to the hand */
        }
    }
    if (depth > 0) {
        if (outer.size() <= static_cast<std::size_t>(depth))
            outer.resize(static_cast<std::size_t>(depth) + 1);
        outer[static_cast<std::size_t>(depth)] = active;
        ++depth;
        active = nullptr;
        return;
    }
    ++depth;
    drawn_animation = next_animation;
    next_animation = 0;
    const bool hd = khdays_textures_hd() != 0;
    if (resource == nullptr) {
        return;
    }
    corridor_drawn = khdays_kh2_corridors_begin(resource, render_obj) != 0;
    if (corridor_drawn) {
        if (lit)
            khdays_g3d_set_tint(1.0F, 1.0F, 1.0F);
        return; /* KH2's corridor drawn in its place, with or without HD graphics */
    }
    title_drawn = khdays_hd_title_animations_begin(resource) != 0;
    if (title_drawn) {
        if (lit)
            khdays_g3d_set_tint(1.0F, 1.0F, 1.0F);
        return; /* a world's title: the effect is drawn instead */
    }
    kh2_enemy_drawn = khdays_kh2_enemies_draw_begin(resource, render_obj) != 0;
    if (kh2_enemy_drawn) {
        return; /* a KH2 enemy drawn in its place */
    }
    const char *file = nullptr;
    u32 offset = 0, run = 0;
    if (!khdays_origin_of_ram(KHDAYS_REF(resource), &file, &offset, &run)) { // its DS address
        return;
    }
    // a `weapon_model` line's weapon, its body drawn lately: its node of the line's name, placed in khdays_models_node_placed
    weapon_model_nodes.clear();
    for (std::size_t h = 0; h < weapon_model_holds.size(); ++h) {
        const WeaponModelHold &hold = weapon_model_holds[h];
        if (khdays_events_vblank_count() - hold.vblank >= 60U || std::strstr(file, hold.file.c_str()) == nullptr)
            continue;
        // its node of the line's name, from the model's node dictionary: NNSG3dResMdl's nodeInfo at +0x40, an
        // NNSG3dResDict (numEntry at +1, ofsEntry at +6), its entries' header's ofsName at +2, names 16 bytes each
        // (the SDK's layout, include/nnsys/g3d.h; checked on Zexion's books). The file's other models (pages,
        // effects, swing traces) have no such node and are left alone
        int index = -1;
        const u32 mdl = KHDAYS_REF(resource), dict = mdl + 0x40U;
        if (khdays_game_ram(mdl) && khdays_game_ram(dict + 8U)) {
            const u32 count = *static_cast<const std::uint8_t *>(KHDAYS_W(dict + 1U));
            const u32 header = dict + *static_cast<const std::uint16_t *>(KHDAYS_W(dict + 6U));
            const u32 names =
                khdays_game_ram(header + 4U) ? header + *static_cast<const std::uint16_t *>(KHDAYS_W(header + 2U)) : 0U;
            // the line's node, or any of its names separated by commas (Demyx's sitars name theirs two ways)
            const std::string wanted = "," + hold.node + ",";
            for (u32 i = 0; names != 0U && i < count && khdays_game_ram(names + 16U * i + 15U); ++i) {
                const char *text = static_cast<const char *>(KHDAYS_W(names + 16U * i));
                if (wanted.find("," + std::string(text, strnlen(text, 16)) + ",") != std::string::npos) {
                    index = static_cast<int>(i);
                    break;
                }
            }
        }
        if (index >= 0)
            weapon_model_nodes.emplace_back(index, h);
        static std::set<std::string> told; // once a model and line: whether the model carries the line's node
        if (told.size() < 512 && told.insert(std::string(file) + "@" + std::to_string(offset) + " " + hold.node).second)
            khdays_log("models: weapon_model %s@%x: %s", file, offset,
                       index >= 0
                           ? ("node " + hold.node + " is " + std::to_string(index) + ": placed by the body").c_str()
                           : ("no node " + hold.node + ": left as the game draws it").c_str());
    }
    if (std::strstr(file, "mi/wd/wd_") != nullptr && khdays_kh2_enemies_map_hidden() != 0) {
        room_hidden = true;
        return; /* the map hidden by a KH2 enemy's script: its matrices sent, nothing drawn */
    }
    if (lit && std::strstr(file, "mi/wd/wd_") != nullptr)
        light_tint(light_room);
    // HD off: only a mission world's rooms and the mods' characters (their own folders, ba/ch/c<number>/)
    if (!hd && std::strstr(file, "mi/wd/wd_") == nullptr && std::strncmp(file, "ba/ch/c", 7) != 0) {
        return;
    }
    char key[160];
    std::snprintf(key, sizeof(key), "%s@%x", file, offset);
    auto it = models.find(key);
    if (it != models.end() && it->second != nullptr) {
        room_preload_found(key, *it->second); /* a room built ahead, hit (room_preload.cpp) */
    }
    if (it == models.end()) {
        char name[160], relative[200], path[260];
        const unsigned long long began_at = khdays_stall_part_now(); /* STALLPARTS */
        std::unique_ptr<Model> loaded;
        bool importing = false; // its file still read on a worker: the game's drawn till it is (no hitch)
        const bool named = khdays_names_model(file, offset, name, sizeof(name)) != 0;
        if (named && khdays_characters_model(name, path, sizeof(path))) {
            loaded = load(name, path, file, offset);
            if (loaded) {
                loaded->character = true;
                khdays_log("models: %s drawn from %s, a mod's character", name, path);
            }
        } else if (named && khdays_rooms_model(name, path, sizeof(path))) {
            loaded = load(name, path, file, offset); /* a room a mod adds: its own model */
            if (loaded) {
                loaded->room = true;
                khdays_log("models: %s drawn from %s, a room a mod adds", name, path);
            }
        } else if (named) {
            /* glTF first, then binary glTF, FBX and KH2's */
            for (const char *extension : {".gltf", ".glb", ".fbx", ".mdlx"}) {
                std::snprintf(relative, sizeof(relative), "graphics/%s%s", name, extension);
                if (khdays_mods_find(relative, path, sizeof(path))) {
                    const bool replaced_world_room = room_of_replaced_world(name, path);
                    /* room_early: the world's enumeration (a few file checks a room) after the game's own
                     * build has started, not ahead of it */
                    const bool begin_after = room_early_on();
                    if (replaced_world_room) {
                        /* this room's world replaced by the same mod: the game's own ask -- its other
                         * rooms are built ahead from here (room_preload.cpp), once a world */
                        room_preload_wanted(key);
                        if (!begin_after)
                            room_preload_begin(name, path, key);
                    }
                    const bool ready = load_ahead(key, name, path, file, offset, loaded);
                    if (replaced_world_room && begin_after)
                        room_preload_begin(name, path, key);
                    if (!ready) {
#ifdef KHDAYS_SWITCH
                        if (khdays_switch_room_wait() && replaced_world_room) {
                            // the replaced archive's own room is a stand-in (grey slabs, 8 Dec: TT's scenes
                            // opened on them for the 1.8-3.6 s a room takes): the game's time held meanwhile
                            const auto began = std::chrono::steady_clock::now();
                            khdays_clock_hold(KHDAYS_HOLD_MODEL, 1);
                            khdays_switch_load_boost_enter("room_wait"); /* the frame waits on this build */
                            while (!load_ahead(key, name, path, file, offset, loaded)) {
                                usleep(2000);
                                khdays_switch_load_boost_poll();
                            }
                            khdays_switch_load_boost_leave();
                            khdays_clock_hold(KHDAYS_HOLD_MODEL, 0);
                            khdays_log("models: %s waited for (room_wait), %.0f ms", name,
                                       std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() -
                                                                                 began)
                                           .count());
                        } else if (khdays_switch_hd_model_wait() != 0 &&
                                   wait_for_model(key, name, path, file, offset, loaded)) {
                            // built: drawn from its first picture, the DS's model never shown
                        } else
#endif
                        {
                            importing = true;
                            break;
                        }
                    }
                    if (loaded && replaced_world_room) {
                        loaded->room = true;
                        khdays_log(
                            "models: %s drawn from %s, its world replaced by the same mod (with HD graphics on or off)",
                            name, path);
                    }
                    break;
                }
            }
            if (tracing() && !importing) {
                std::fprintf(stderr, "models: %s drawn%s\n", name, loaded ? ", replaced" : "");
            }
        }
        if (!importing) {
            mark_kept(loaded.get(), file);
            it = models.emplace(key, std::move(loaded)).first;
            khdays_models_log_maps("model");
        }
        khdays_stall_part_add(KHDAYS_STALL_MODEL, began_at);
    }
    active = it != models.end() ? it->second.get() : nullptr;
    drawn_by_half = false;
    if (active != nullptr && active->room && !khdays_display_dual_3d()) {
        const std::string world(file, std::strcspn(file, "@"));
        if (!active->meshes.empty()) {
            room_halves.whole(world, key, khdays_link_frame());
        } else if (active->kept_lists.empty()) {
            const std::string *whole =
                room_halves.half(world, key, khdays_link_frame(), khdays_situation_event_now() != 0);
            const auto found = whole != nullptr ? models.find(*whole) : models.end();
            if (found != models.end() && found->second != nullptr && !found->second->node_rest_inverse.empty()) {
                static std::set<std::string> told;
                if (told.size() < 64 && told.insert(key).second)
                    khdays_log("models: %s shown alone by the scene: %s drawn in its place", active->name.c_str(),
                               found->second->name.c_str());
                active->drawn_vblank = std::max<u32>(1U, khdays_events_vblank_count());
                half_rest_inverse = active->node_rest_inverse.empty() ? kIdentity : active->node_rest_inverse[0];
                active = found->second.get();
                drawn_by_half = true;
            }
        }
    }
    if (active != nullptr) { /* braces: 1222k crashed on the title (the lines below ran for a model with no mod) */
        active->drawn_vblank = std::max<u32>(1U, khdays_events_vblank_count()); // 0 is "never drawn": not evicted
        active->warm_from = 0; // player_ahead's model drawn: evicted as any other from now on
        if (active->room) {
#ifdef KHDAYS_SWITCH
            if (active->name.find("wd_tt") != std::string::npos) {
                khdays_native3d_nx_probe_cycle_arm(); // probe_cycle: a Twilight Town room on screen
                khdays_tt_seen(std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count());
            }
#endif
            double area_ms = 0;
            unsigned area_vblanks = 0;
            const bool area_new = khdays_area_take(&area_ms, &area_vblanks) != 0;
#ifdef KHDAYS_SWITCH
            if (area_new)
                khdays_tt_room(active->name.c_str());
#endif
            if (area_new && area_ms < 120000.0)
                khdays_log("area: %s on screen %.0f ms after the last area ended (%u vblanks, %.1f game fps)",
                           active->name.c_str(), area_ms, area_vblanks,
                           area_ms > 0 ? 1000.0 * area_vblanks / area_ms : 0.0);
        }
    }
    if (lit && active != nullptr && active->room)
        light_tint(light_room);
    if (active != nullptr && !hd && !active->room && !active->character) {
        active = nullptr;
    }
    if (active != nullptr && active->setting >= 0 && !khdays_hud_setting(active->setting)) {
        active = nullptr; /* its switch off: the game's own */
    }
    model_start = static_cast<const unsigned char *>(resource);
    if (active != nullptr && active->own) {
        active->own->world_now = own_pose(*active); /* its pose before its nodes: its weapon's */
    }
    if (active != nullptr) {
        shapes = 0;
        limit_shape_drawn = false;
        node_matrix.assign(active->node_rest_inverse.size(), kIdentity);
        node_sent.assign(active->node_rest_inverse.size(), 0);
        saved_joints.clear();
        read_playing(render_obj);
        drawn_object = render_obj;
        {
            float start[16], vecm[16], proj[16];
            khdays_g3d_matrices(start, vecm, proj);
            std::copy(start, start + 16, drawn_start.begin());
            float base[16], camera[16];
            drawn_base_kind = khdays_g3d_base(base);
            std::copy(base, base + 16, drawn_base.begin());
            drawn_has_camera = khdays_g3d_camera(camera) != 0;
            if (drawn_has_camera)
                std::copy(camera, camera + 16, drawn_camera.begin());
        }
        if (tracing()) { // what to name in <model>.motions.txt, when it changes
            static std::string said;
            std::string now = active->name + ":";
            for (const Playing &p : playing)
                now += " " + (p.name.empty() ? std::string("(unnamed)") : p.name);
            if (now != said)
                khdays_log("models: %s", now.c_str());
            said = now;
        }
    }
}

extern "C" void khdays_models_draw_animation(unsigned animation)
{
    next_animation = animation;
}

extern "C" void khdays_models_node(unsigned node, int sent)
{
    if (corridor_drawn && depth == 1 && sent)
        khdays_kh2_corridors_node(node);
    if (active == nullptr || !sent || node >= node_matrix.size()) {
        return;
    }
    float pos[16], vecm[16], proj[16];
    khdays_g3d_matrices(pos, vecm, proj);
    std::copy(pos, pos + 16, node_matrix[node].begin());
    node_sent[node] = 1;
}

// MTX_MODE 2 (the position and vector matrices), MTX_LOAD_4x4: the DS's rows are these columns
void load_position(const Mat &m)
{
    const uint32_t mode = 2;
    khdays_g3d_command(0x10, &mode);
    uint32_t words[16];
    for (std::size_t i = 0; i < 16; ++i)
        words[i] = static_cast<uint32_t>(static_cast<int32_t>(std::lround(m[i] * 4096.0F)));
    khdays_g3d_command(0x16, words);
}

// A `weapon_model` weapon's node as the game has just placed it (NNSi_G3dFuncSbc_NODEDESC, before its matrix is stored
// for what hangs from it): the game's grip (that matrix) and KH2's (the bone on the hand in the KH2 motions), both on the
// body's hand as drawn, mixed by KH2's share so a fade turns it once from one to the other; its own scale kept. A paired
// hand first carries the game's place as the game's hand node carries it, as `weapon ... hand`.
void place_weapon_model(const WeaponModelHold &hold)
{
    if (hold.on_weapon) { // the KH2 weapon's bone as the body last drew it, the line's turn on it
        const Holder *body = holder_of_body(hold.owner);
        if (body == nullptr)
            return;
        float pos[16], vecm[16], proj[16];
        khdays_g3d_matrices(pos, vecm, proj);
        Mat out = mul(body->weapon.blade, hold.grip);
        for (std::size_t c = 0; c < 3; ++c) { // the node's own scale kept, the frame's taken out
            const float own = length({pos[c * 4], pos[c * 4 + 1], pos[c * 4 + 2]});
            const float has = length({out[c * 4], out[c * 4 + 1], out[c * 4 + 2]});
            for (std::size_t e = 0; e < 3; ++e)
                out[c * 4 + e] *= has > 1e-9F ? own / has : 1.0F;
        }
        load_position(out);
        return;
    }
    const float share = hold.kh2_share;
    const bool kh2 = share > 0.001F && hold.grip_valid;
    if (!kh2 && !hold.carry)
        return;
    float pos[16], vecm[16], proj[16];
    khdays_g3d_matrices(pos, vecm, proj);
    Mat game;
    std::copy(pos, pos + 16, game.begin());
    if (hold.carry) { // carried by the drawn hand as `weapon ... hand` (let_go)
        const Mat &game_hand = hold.game_hand, &hand_node = hold.hand_node;
        float loose = 0.0F;
        const Mat carried = khdays::models::let_go(mul(hand_node, mul(inverse(game_hand), game)), game, game_hand,
                                                   apart(hand_node, game_hand), hold.reach, &loose);
        // KHDAYS_TRACE_MODELS: now and then, how far the game holds it from its hand, how much the carry lets it go,
        // and how many vblanks old the body's hand is (drawn after the weapon in a frame: one)
        if (tracing()) {
            static u32 told = 0;
            const u32 now = khdays_events_vblank_count();
            if (now - told >= 10U) {
                told = now;
                khdays_log("models: weapon_model %s: %.1f cm from the game's hand (reach %.1f), let go %.2f, hand %u "
                           "vblanks old, KH2 share %.2f",
                           hold.node.c_str(), static_cast<double>(distance(game, game_hand) * 100.0F),
                           static_cast<double>(hold.reach * 100.0F), static_cast<double>(loose), now - hold.vblank,
                           static_cast<double>(hold.kh2_share));
            }
        }
        game = carried;
        if (!kh2) {
            load_position(game);
            return;
        }
    }
    // each frame's axes made unit, their lengths kept: the hand's (the body's scale) and the weapon's own
    const auto unit = [](Mat m, std::array<float, 3> &lengths) {
        for (std::size_t c = 0; c < 3; ++c) {
            lengths[c] = length({m[c * 4], m[c * 4 + 1], m[c * 4 + 2]});
            for (std::size_t e = 0; e < 3; ++e)
                m[c * 4 + e] /= lengths[c] > 1e-9F ? lengths[c] : 1.0F;
        }
        return m;
    };
    std::array<float, 3> body{}, own{};
    const Mat hand = unit(hold.hand, body), weapon = unit(game, own);
    const Mat game_grip = mul(inverse(hand), weapon);
    Mat kh2_grip = hold.grip; // the hand's own units (the model's metres): the body's scale on its place
    for (std::size_t e = 0; e < 3; ++e)
        kh2_grip[12 + e] *= body[0];
    Mat grip = khdays::models::attached_frame(game_grip, kh2_grip, share);
    for (std::size_t e = 0; e < 3; ++e)
        grip[12 + e] = game_grip[12 + e] + (kh2_grip[12 + e] - game_grip[12 + e]) * share;
    Mat out = mul(hand, grip);
    for (std::size_t c = 0; c < 3; ++c)
        for (std::size_t e = 0; e < 3; ++e)
            out[c * 4 + e] *= own[c];
    load_position(out);
}

extern "C" void khdays_models_node_placed(unsigned node, int sent)
{
    for (const auto &[index, hold] : weapon_model_nodes)
        if (depth == 1 && sent && static_cast<int>(node) == index && hold < weapon_model_holds.size()) {
            place_weapon_model(weapon_model_holds[hold]);
            return;
        }
    if (active == nullptr || !active->own || !sent)
        return;
    const OwnSkeleton &o = *active->own;
    const OwnSkeleton::Held *held = nullptr;
    for (const OwnSkeleton::Held &h : o.held) {
        if (h.game_node == static_cast<int>(node))
            held = &h;
    }
    if (held == nullptr || held->bone < 0 || static_cast<std::size_t>(held->bone) >= o.world_now.size())
        return;
    // the model's place: its first node drawn so far, as the joints' (draw)
    int first = -1;
    for (std::size_t g = 0; g < node_sent.size() && first < 0; ++g) {
        if (node_sent[g])
            first = static_cast<int>(g);
    }
    if (first < 0)
        return;
    Mat s = kIdentity;
    s[0] = s[5] = s[10] = active->scale;
    const Mat root =
        mul(node_matrix[static_cast<std::size_t>(first)], active->node_rest_inverse[static_cast<std::size_t>(first)]);
    Mat hand = mul(mul(root, s), mul(o.world_now[static_cast<std::size_t>(held->bone)], held->fix));
    for (std::size_t c = 0; c < 11 && active->weapon_scale != 1.0F; ++c)
        hand[c] *= active->weapon_scale; // [model] weapon_scale: its weapons at that size
    // MTX_MODE 2 (the position and vector matrices), MTX_LOAD_4x4: the DS's rows are these columns
    const uint32_t mode = 2;
    khdays_g3d_command(0x10, &mode);
    uint32_t words[16];
    for (int i = 0; i < 16; ++i)
        words[i] =
            static_cast<uint32_t>(static_cast<int32_t>(std::lround(hand[static_cast<std::size_t>(i)] * 4096.0F)));
    khdays_g3d_command(0x16, words);
}

// Ov022_EnterActorState (through controls_hooks.c's khdays_controls_actor_entered_state): an actor's state as it entered it,
// by its scene node (actor +0x20, whose render object is at +0x24 as the ground's link has it), when it entered it,
// and when it last left state 5 (damage in the air, a launch included: Ov022_ResolveGuardBreakState)
extern "C" void khdays_models_actor_state(int actor, int state)
{
    const auto a = static_cast<KhdaysRef>(actor);
    if (a == 0 || !khdays_game_ram(a + 0x20) || !khdays_game_ram(a + 0x23))
        return;
    KhdaysRef node = 0;
    std::memcpy(&node, KHDAYS_W(a + 0x20), 4);
    if (node == 0)
        return;
    ActorState &s = actor_states[node]; // (forgotten with its object: forget_gone)
    const u32 now = khdays_events_vblank_count();
    if (s.state == kAirDamageState && state != kAirDamageState)
        s.left_air = now;
    s.state = state;
    s.entered = now;
}

extern "C" void khdays_models_actor_ground(void *mover)
{
    KhdaysRef owner = 0;
    std::memcpy(&owner, mover, 4);
    if (owner == 0)
        return;
    grounds[owner] = {KHDAYS_REF(mover), khdays_events_vblank_count()}; // (forgotten unseen: forget_gone)
}

// NNS_G3dGetResultMtx (prepare.py HOOKS): a replaced model's node as the model's joint carries it, in the matrices the
// game reads back after the draw (MtxFx43 position, MtxFx33 direction; either may be null); 0 when not replaced
extern "C" int khdays_models_result_matrix(const void *render_obj, unsigned node, s32 *position, s32 *direction)
{
    const auto it = node_results.find(render_obj);
    if (it == node_results.end() || node >= it->second.size() || !it->second[node].first)
        return 0;
    const Mat &mtx = it->second[node].second;
    if (position != nullptr)
        for (int c = 0; c < 4; ++c)
            for (int r = 0; r < 3; ++r)
                position[c * 3 + r] = static_cast<s32>(std::lround(mtx[static_cast<std::size_t>(c * 4 + r)] * 4096.0F));
    if (direction != nullptr)
        for (int c = 0; c < 3; ++c) {
            const float l = length({mtx[static_cast<std::size_t>(c * 4)], mtx[static_cast<std::size_t>(c * 4 + 1)],
                                    mtx[static_cast<std::size_t>(c * 4 + 2)]});
            for (int r = 0; r < 3; ++r)
                direction[c * 3 + r] = static_cast<s32>(
                    std::lround(l > 0.0F ? mtx[static_cast<std::size_t>(c * 4 + r)] / l * 4096.0F : 0.0F));
        }
    return 1;
}

extern "C" void khdays_models_joint_saved(void *matrix, unsigned node)
{
    // a `weapon` line's node, on a KH2 bone or carried by a hand (`weapon ... hand`), or a mod's character's node on
    // its joint
    if (active != nullptr && depth == 1 &&
        ((node < active->kh2_weapon.size() && active->kh2_weapon[node] >= 0) ||
         (node < active->kh2_weapon_hand.size() && active->kh2_weapon_hand[node] >= 0) ||
         (active->attached_on_joints && node < active->node_joint.size() && active->node_joint[node] >= 0)))
        saved_joints.emplace_back(matrix, node);
}

// The same, the matrix given by its address in the game's memory (the camp menus' model: Ov025/Ov008
// RefreshMatchingMatrices keep it in their object, reached through plain addresses)
extern "C" void khdays_models_joint_saved_at(unsigned matrix, unsigned node)
{
    if (khdays_game_ram(matrix) && khdays_game_ram(matrix + 0x2fU))
        khdays_models_joint_saved(KHDAYS_W(matrix), node);
}

namespace {
// A shape's list with its matrix commands run and its drawing left out: packed words of up to four command
// numbers, each command's parameters after them in order. 1: left out.
int matrices_only(const void *list, unsigned int size)
{
    const auto *words = static_cast<const uint32_t *>(list);
    const unsigned int count = list != nullptr ? size / 4U : 0U;
    for (unsigned int i = 0; i < count;) {
        const uint32_t packed = words[i++];
        for (int b = 0; b < 4; ++b) {
            const unsigned command = (packed >> (8 * b)) & 0xffU;
            const int n = khdays_g3d_param_count(command);
            if (n < 0)
                continue; // no command (0: a free slot of the word)
            if (i + static_cast<unsigned int>(n) > count)
                return 1;
            if (command >= 0x10U && command <= 0x1cU)
                khdays_g3d_command(command, &words[i]);
            i += static_cast<unsigned int>(n);
        }
    }
    return 1;
}
} // namespace

static int shape_impl(const void *list, unsigned int size)
{
    khdays_g3d_set_capture_only(0);
    if (active == nullptr) {
        if ((kh2_enemy_drawn || room_hidden || title_drawn) && depth == 1)
            return matrices_only(list, size);
        if (!corridor_drawn || depth != 1)
            return 0; /* the game's own (or a draw inside the oval's) */
        khdays_kh2_corridors_shape();
        return matrices_only(list, size);
    }
    if (shapes++ == 0) {
        khdays_g3d_material(&material);
    }
    if (!active->limit_lists.empty() && model_start != nullptr && list != nullptr &&
        active->limit_lists.count(static_cast<std::uint32_t>(static_cast<const unsigned char *>(list) - model_start)) !=
            0)
        limit_shape_drawn = true;
    // a shape of a node the mod's model keeps: the game's own, sent
    if (!active->kept_lists.empty() && model_start != nullptr && list != nullptr &&
        active->kept_lists.count(static_cast<std::uint32_t>(static_cast<const unsigned char *>(list) - model_start)) !=
            0) {
        return 0;
    }
    if (khdays_shadow_sprite_active())
        return 0; // retain the original flat shadow until its animated replacement is ready
    // dual_ds_models: the 3D on both screens (the memories): the game's own shape sent too, for the lower screen's
    // capture alone (the software 3D cannot draw the mod's model); the frame package leaves it out of the HD frame
    if (khdays_display_dual_3d()) {
        khdays_g3d_set_capture_only(1);
        return 0;
    }
    return matrices_only(list, size);
}

// g3d_ledger.h: whether the shape list was swallowed (1: matrices only) or left to the game, and the draw nesting
extern "C" int khdays_models_shape(const void *list, unsigned int size)
{
    const int eaten = shape_impl(list, size);
    khdays_g3d_ledger_shape(eaten, depth);
    return eaten;
}

extern "C" void khdays_models_dialogue_speaker(int portrait)
{
    dialogue_speaker = portrait;
    dialogue_typing = false;
}

extern "C" void khdays_models_dialogue_typed(void)
{
    dialogue_typed = khdays_events_vblank_count();
    dialogue_typing = true;
}

extern "C" void khdays_models_draw_end(void)
{
    khdays_g3d_set_capture_only(0); // dual_ds_models: what follows is drawn as usual
    if (depth <= 0) {
        return;
    }
    if (--depth != 0) {
        active = outer[static_cast<std::size_t>(depth)];
        return;
    }
    khdays_g3d_ledger_draw(active != nullptr || kh2_enemy_drawn || corridor_drawn); // g3d_ledger.h
    khdays_walk_model_draw_end();
    weapon_model_nodes.clear();
    // its polygons inside the game model's draw: keyed by the draw for the
    // pictures between lists (g3d_interp.c), not among the loose ones, whose
    // number moves with every effect's
    if (active != nullptr && shapes > 0) {
        if (drawn_by_half) { // the other model's nodes are not the whole's: all of them where its first one stands
            const Mat root = mul(node_matrix[0], half_rest_inverse);
            for (std::size_t g = 0; g < node_matrix.size(); ++g) {
                node_matrix[g] = mul(root, inverse(active->node_rest_inverse[g]));
                node_sent[g] = 1;
            }
        }
        draw(*active);
    } else if (active != nullptr) {
        // a draw it claimed that sent no shape lists: the game's own is hidden, so nothing of it shows (the
        // chest's case: a one-line trace names the models it happens to; the draw's path, not the model, is it)
        if (tracing()) {
            static std::string said;
            if (said != active->name) {
                said = active->name;
                khdays_log("models: %s: claimed a draw that sent no shapes; nothing drawn", active->name.c_str());
            }
        }
    } else {
        node_results.erase(begun_object); /* drawn as the game's: what is attached to it reads the game's nodes */
    }
    khdays_g3d_draw_end();
    if (lit) {
        khdays_g3d_set_tint(1.0F, 1.0F, 1.0F);
        lit = false;
    }
    active = nullptr;
    drawn_by_half = false;
    corridor_drawn = false;
    title_drawn = false;
    kh2_enemy_drawn = false;
    room_hidden = false;
}

// khdays-secondary-replay's `--days`: one draw of the mod's model for the game model at `file`@`offset`, its nodes at
// `nodes` (the game's world matrices) and the game playing `animations` (name, frame, share, length in frames), posed by
// draw() up to the cloth: each joint's frame (model space, unscaled), its KH2 bone (-1 none), and per animation the KH2
// slot and section it plays (-1 none). False: no mod model for it, or not that many nodes.
bool khdays_models_offline_pose(const char *file, unsigned offset, const std::vector<std::array<float, 16>> &nodes,
                                const std::vector<std::tuple<std::string, float, float, float>> &animations,
                                std::vector<std::array<float, 16>> &joints, std::vector<int> &kh2_bones,
                                std::vector<std::pair<int, float>> &played)
{
    char key[160];
    std::snprintf(key, sizeof(key), "%s@%x", file, offset);
    auto it = models.find(key);
    if (it == models.end()) {
        char name[160], relative[200], path[260];
        std::unique_ptr<Model> loaded;
        if (khdays_names_model(file, offset, name, sizeof(name)) != 0)
            for (const char *extension : {".gltf", ".glb", ".fbx", ".mdlx"}) {
                std::snprintf(relative, sizeof(relative), "graphics/%s%s", name, extension);
                if (khdays_mods_find(relative, path, sizeof(path))) {
                    loaded = load(name, path, file, offset);
                    break;
                }
            }
        it = models.emplace(key, std::move(loaded)).first;
        khdays_models_log_maps("offline-pose");
    }
    Model *m = it->second.get();
    if (m == nullptr || nodes.size() != m->node_rest_inverse.size())
        return false;
    active = m;
    shapes = 1;
    node_matrix.assign(nodes.begin(), nodes.end());
    node_sent.assign(nodes.size(), 1);
    saved_joints.clear();
    playing.clear();
    for (const auto &[name, frame, ratio, frames] : animations)
        playing.push_back({name, frame, ratio, frames});
    drawn_object = nullptr;
    drawn_start = kIdentity;
    drawn_base_kind = 0;
    drawn_has_camera = false;
    offline_joints = &joints;
    offline_bones = &kh2_bones;
    draw(*m);
    offline_joints = nullptr;
    offline_bones = nullptr;
    active = nullptr;
    played.clear();
    for (const auto &a : animations) {
        const auto it_played = kh2_played.find(std::get<0>(a));
        played.emplace_back(it_played == kh2_played.end() ? -1 : static_cast<int>(it_played->second.first),
                            it_played == kh2_played.end() ? -1.0F : it_played->second.second);
    }
    return !joints.empty();
}

namespace {
// the models drawn at places of the port's, by their file; null: one that cannot be read
std::unordered_map<std::string, std::unique_ptr<Model>> placed_models;

Model *placed(const char *path)
{
    auto it = placed_models.find(path);
    if (it == placed_models.end()) {
        auto model = load(path, path, nullptr, 0);
        if (!model) {
            khdays_log("models: %s cannot be drawn at its place; the message above says why it cannot be read", path);
        } else if (tracing()) {
            std::fprintf(stderr, "models: %s drawn at its place (%zu meshes)\n", path, model->meshes.size());
        }
        it = placed_models.emplace(path, std::move(model)).first;
        khdays_models_log_maps("placed");
    }
    return it->second.get();
}
} // namespace

// Growth proof (20 Dec: free memory fell 1085 -> 641 MB in 26 min): at each model load (a scene or room change)
// the entries in `models` and `placed_models` and malloc's bytes in use. At most one line a 5 s, so a room's
// burst of loads says it once.
void khdays::model_parts::khdays_models_log_maps(const char *why)
{
    static std::chrono::steady_clock::time_point last;
    static bool said = false;
    const auto now = std::chrono::steady_clock::now();
    if (said && now - last < std::chrono::seconds(5))
        return;
    said = true;
    last = now;
#ifdef KHDAYS_SWITCH
    const struct mallinfo info = mallinfo();
    khdays_log("models: maps after a %s load: %zu models, %zu placed_models, malloc in use %.1f MB", why,
               models.size(), placed_models.size(), static_cast<double>(info.uordblks) / 1048576.0);
#else
    khdays_log("models: maps after a %s load: %zu models, %zu placed_models, malloc in use n/a (host)", why,
               models.size(), placed_models.size());
#endif
}

extern "C" int khdays_models_placed_bounds(const char *path, float low[3], float high[3])
{
    const Model *m = placed(path);
    if (m == nullptr || m->meshes.empty())
        return 0;
    for (std::size_t c = 0; c < 3; ++c) {
        low[c] = m->low[c];
        high[c] = m->high[c];
    }
    return 1;
}

extern "C" int khdays_models_draw_posed(const char *path, const float place[16], const float *projection,
                                        unsigned int attr, const float *bones, size_t count, unsigned int hidden_parts)
{
    std::vector<khdays::assets::kh2::Mat4> pose(count);
    for (std::size_t b = 0; b < count; ++b)
        std::copy(bones + 16 * b, bones + 16 * (b + 1), pose[b].begin());
    posed_now = &pose;
    posed_projection = projection;
    posed_hidden = hidden_parts;
    const int drawn = khdays_models_draw_placed(path, place, attr);
    posed_now = nullptr;
    posed_projection = nullptr;
    posed_hidden = 0;
    return drawn;
}

extern "C" int khdays_models_draw_placed(const char *path, const float place[16], unsigned int attr)
{
    Model *m = placed(path);
    if (m == nullptr || active != nullptr)
        return 0;
    // draw()'s state: its one node at the place, a material that lights nothing (its own colours), no render object and
    // nothing of the last game model's draw
    drawn_object = nullptr;
    playing.clear();
    materials_playing.clear();
    saved_joints.clear();
    node_matrix.assign(1, kIdentity);
    std::copy(place, place + 16, node_matrix[0].begin());
    node_sent.assign(1, 1);
    material = {};
    material.attr = attr & ~0xfu;
    material.color[0] = material.color[1] = material.color[2] = 31;
    draw(*m);
    return 1;
}
