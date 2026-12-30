// A mod's model loaded: its file's meshes, joints and textures, fitted to the game's skeleton.

#include "model_parts.h"
#include "model_lod.h"
#ifdef KHDAYS_SWITCH
extern "C" int khdays_switch_empty_fallback(void); /* profile_switch.c: settings.ini empty_fallback */
extern "C" int khdays_switch_room_prefetch(void);  /* profile_switch.c: settings.ini room_prefetch */
extern "C" int khdays_switch_room_cache(void);     /* profile_switch.c: settings.ini room_cache */
extern "C" int khdays_switch_room_layers(void);    /* profile_switch.c: settings.ini room_layers */
#endif
#include "import_cache.h"
#include "khdays/assets/image.h"
#include "../core/phases.h"
#include "../core/thread_reap.h"
#include "../../gfx/mips.h"
extern "C" {
#include "../../host/app/host.h" // GPU skinning (khdays_host_gpu_skin_mesh)
}

#include <algorithm>
#include <atomic>
#include <cmath>
#include <unordered_map>
#include <chrono>
#include <exception>
#include <iterator>
#include <map>
#include <memory>
#include <new>
#include <thread>

#ifdef KHDAYS_SWITCH
#include <pthread.h>
extern "C" void log_present(const char *format, ...); /* present_deko3d.cpp's: the log the SD keeps */
extern "C" int khdays_switch_sys_pin(int core, const char *who);
extern "C" int khdays_switch_sys_pin_shared(int fallback, const char *who); /* switch_sys.c: core 3 when granted, or 2 */
extern "C" void khdays_switch_sys_raise(int steps, const char *who);
#endif

namespace khdays::model_parts {

// `align`'s turn, at rest, of a part's points (each about its joint's head) onto the game's: a foot about the
// vertical by the way to its front fifth (both rests stand); a hand by the way to its far fifth (the fingers)
// and its flat (the least spread), the flat's sign nearest the model's
Mat align_part(bool foot, const std::vector<std::array<float, 3>> &own, const std::vector<std::array<float, 3>> &its,
               float &degrees)
{
    using V = std::array<float, 3>;
    degrees = 0.0F;
    if (own.size() < 8 || its.size() < 8)
        return kIdentity;
    const auto unit = [](V v) {
        const float l = length(v);
        return l > 0.0F ? V{v[0] / l, v[1] / l, v[2] / l} : v;
    };
    // the mean of the fifth of the points that rank highest by `key`
    const auto top = [](const std::vector<V> &p, const auto &key) {
        std::vector<float> keys;
        for (const V &v : p)
            keys.push_back(key(v));
        std::vector<float> sorted = keys;
        std::sort(sorted.begin(), sorted.end());
        const float cut = sorted[sorted.size() * 4 / 5];
        V sum{};
        int n = 0;
        for (std::size_t i = 0; i < p.size(); ++i)
            if (keys[i] >= cut) {
                for (std::size_t a = 0; a < 3; ++a)
                    sum[a] += p[i][a];
                ++n;
            }
        return V{sum[0] / static_cast<float>(n), sum[1] / static_cast<float>(n), sum[2] / static_cast<float>(n)};
    };
    Mat r = kIdentity;
    if (foot) {
        const auto front = [](const V &v) { return v[2]; };
        const V a = top(own, front), b = top(its, front);
        const float turn = std::atan2(b[0], b[2]) - std::atan2(a[0], a[2]);
        r[0] = r[10] = std::cos(turn);
        r[8] = std::sin(turn);
        r[2] = -std::sin(turn);
        degrees = std::fabs(turn) * 57.2957795F;
        return r;
    }
    const auto far = [](const V &v) { return v[0] * v[0] + v[1] * v[1] + v[2] * v[2]; };
    // the least-spread axis of the points about their mean (Jacobi on the covariance)
    const auto flat = [](const std::vector<V> &p) {
        V mean{};
        for (const V &v : p)
            for (std::size_t a = 0; a < 3; ++a)
                mean[a] += v[a] / static_cast<float>(p.size());
        double cov[3][3] = {};
        for (const V &v : p)
            for (std::size_t a = 0; a < 3; ++a)
                for (std::size_t b = 0; b < 3; ++b)
                    cov[a][b] += static_cast<double>(v[a] - mean[a]) * static_cast<double>(v[b] - mean[b]);
        double e[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        for (int sweep = 0; sweep < 30; ++sweep)
            for (int pq = 0; pq < 3; ++pq) {
                const int P = pq == 2 ? 1 : 0, Q = pq == 0 ? 1 : 2;
                if (std::fabs(cov[P][Q]) < 1e-18)
                    continue;
                const double th = 0.5 * std::atan2(2.0 * cov[P][Q], cov[Q][Q] - cov[P][P]);
                const double c = std::cos(th), s = std::sin(th);
                for (int x = 0; x < 3; ++x) {
                    const double xp = cov[x][P], xq = cov[x][Q];
                    cov[x][P] = c * xp - s * xq;
                    cov[x][Q] = s * xp + c * xq;
                }
                for (int x = 0; x < 3; ++x) {
                    const double px = cov[P][x], qx = cov[Q][x];
                    cov[P][x] = c * px - s * qx;
                    cov[Q][x] = s * px + c * qx;
                }
                for (int x = 0; x < 3; ++x) {
                    const double xp = e[x][P], xq = e[x][Q];
                    e[x][P] = c * xp - s * xq;
                    e[x][Q] = s * xp + c * xq;
                }
            }
        int least = 0;
        for (int a = 1; a < 3; ++a)
            if (cov[a][a] < cov[least][least])
                least = a;
        return V{static_cast<float>(e[0][least]), static_cast<float>(e[1][least]), static_cast<float>(e[2][least])};
    };
    const auto frame = [&](V f, V n) { // columns: the way, the flat made square to it, their cross
        f = unit(f);
        const float along = n[0] * f[0] + n[1] * f[1] + n[2] * f[2];
        n = unit(V{n[0] - f[0] * along, n[1] - f[1] * along, n[2] - f[2] * along});
        const V c{f[1] * n[2] - f[2] * n[1], f[2] * n[0] - f[0] * n[2], f[0] * n[1] - f[1] * n[0]};
        Mat m = kIdentity;
        for (std::size_t a = 0; a < 3; ++a) {
            m[a] = f[a];
            m[4 + a] = n[a];
            m[8 + a] = c[a];
        }
        return m;
    };
    const V fa = top(own, far), fb = top(its, far);
    V na = flat(own), nb = flat(its);
    if (na[0] * nb[0] + na[1] * nb[1] + na[2] * nb[2] < 0.0F)
        nb = V{-nb[0], -nb[1], -nb[2]};
    r = mul(frame(fb, nb), inverse(frame(fa, na)));
    degrees = std::acos(std::fmax(-1.0F, std::fmin(1.0F, (r[0] + r[5] + r[10] - 1.0F) * 0.5F))) * 57.2957795F;
    return r;
}

namespace {

// What load's steps share: the game's model and the mod's as read, the mod's bones.txt, its scale, and where
// each of the file's joints went among Model::joints.
struct Loading {
    const std::string &name, &path;
    khdays::assets::NeutralModel game;
    std::vector<Mat> rest; // the game's nodes at rest, in the model's world
    khdays::assets::ImportedModel mod;
    const KhdaysCharacter *character = nullptr;
    bool own_skeleton = false; // a mod's character's own: none of its joints follows a node of the game's
    BonesFile bones;
    float k = 1.0F;                                // the model's scale
    std::vector<int> placed;                       // each file joint's index in Model::joints
    std::map<std::uint32_t, int> joint_of_palette; // a vertex's joint (its palette index) to Model::joints
    std::vector<std::uint8_t> mdlx;                // a KH2 model's file, read once (its motions read it too)
    khdays::secondary::ModelSecondaryPtr cooked;   // its secondary motion cooked ahead with the file, if it was
    khdays::import_cache::Blocks blocks;           // room_cache: its pictures' .kbc files' bytes, by the PNG's path
    /* room_cache's timing of add_meshes (the build line's "meshes" split): the .kbc blocks taken, the PNGs decoded */
    double kbc_ms = 0.0, png_ms = 0.0, mips_ms = 0.0;
    int pngs_decoded = 0;
    /* the model's materials as add_meshes took their textures (log_loaded's line): BC1/BC3 the .kbc's
     * blocks (hd_bc), PNG the texels kept, none with no texture of its own */
    int materials_bc1 = 0, materials_bc3 = 0, materials_png = 0, materials_none = 0;
};

// Whether joint `j` is `from` or under it.
bool descends(const Model &model, int j, int from)
{
    for (int up = j; up >= 0; up = model.joints[static_cast<std::size_t>(up)].parent) {
        if (up == from)
            return true;
    }
    return false;
}

// The nearest joint above `j` that follows a game node, -1 none.
int paired_above(const Model &model, int j)
{
    int a = model.joints[static_cast<std::size_t>(j)].parent;
    while (a >= 0 && model.joints[static_cast<std::size_t>(a)].node < 0)
        a = model.joints[static_cast<std::size_t>(a)].parent;
    return a;
}

// Reads the game's model: its nodes' names, parents and rest matrices (`file` null: a model drawn at a place of the
// port's, one node). False when it cannot be read.
bool read_game_model(Model *model, Loading &loading, const char *file, u32 offset)
{
    namespace assets = khdays::assets;
    const std::string &name = loading.name;
    std::vector<unsigned char> bmd0;
    std::size_t index = 0;
    assets::NeutralModel &game = loading.game;
    if (file == nullptr) {
        game.object_names = {"place"};
        game.object_matrices = {kIdentity};
        game.object_parents = {-1};
    } else {
        try {
            if (!khdays_names_model_bmd0(file, offset, bmd0, index))
                throw std::runtime_error("not in its file");
            game = assets::decode_model_geometry(bmd0.data(), bmd0.size(), index);
        } catch (const std::exception &e) {
            std::fprintf(
                stderr,
                "models: %s: the game's model cannot be read (%s): the game's is drawn; check the mod's folder name against --dump-graphics\n",
                name.c_str(), e.what());
            return false;
        }
    }
    loading.rest = game.skinning != nullptr ? assets::compute_bone_world_matrices(*game.skinning, game.object_matrices)
                                            : game.object_matrices;
    for (const auto &w : loading.rest)
        model->node_rest_inverse.push_back(inverse(w));
    model->node_parent = game.object_parents;
    model->node_parent.resize(loading.rest.size(), -1);
    model->node_names = game.object_names;
    model->node_names.resize(loading.rest.size());
    return true;
}

// room_cache (settings.ini, default off): whether a glTF's import is kept beside it (import_cache.h).
bool room_cache_on()
{
#ifdef KHDAYS_SWITCH
    return khdays_switch_room_cache() != 0;
#else
    return false;
#endif
}

// room_cache: the glTF's import read back from its .kmc when that is the file's as it is now; else imported as
// before, and the .kmc written (with its pictures' .kbc bytes while hd_bc is on) for the next time. On a worker.
void import_cached(const std::string &path, bool defer, khdays::assets::ImportedModel &mod,
                   khdays::import_cache::Blocks &blocks)
{
    namespace cache = khdays::import_cache;
    const bool bc = (khdays_host_graphics_flags() & KHDAYS_HOST_HD_BC) != 0;
    const std::uint32_t options = (defer ? cache::kDeferred : 0U) | (bc ? cache::kBlocks : 0U);
    const std::string kmc = cache::cache_path(path);
    const auto began = std::chrono::steady_clock::now();
    const auto ms = [](std::chrono::steady_clock::time_point from) {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count();
    };
    std::string why;
    if (cache::read(kmc, path, options, mod, blocks, &why)) {
        int texels = 0;
        for (const auto &[key, texture] : mod.textures)
            texels += texture.deferred ? 0 : 1;
        khdays_log("models: %s read from its .kmc in %.0f ms (room_cache; %zu pictures' blocks, %d pictures' "
                   "texels%s%s)",
                   path.c_str(), ms(began), blocks.size(), texels, why.empty() ? "" : "; ", why.c_str());
        return;
    }
    mod = khdays::assets::import_gltf(u8(path), defer);
    const double imported = ms(began);
    const auto writing = std::chrono::steady_clock::now();
    std::string failed;
    bool written = false;
    try { // the import stands whatever becomes of its cache
        if (bc)
            blocks = cache::read_blocks(mod);
        cache::prepare(mod, blocks, path); // the texels add_meshes would decode, carried too
        written = cache::write(kmc, path, options, mod, blocks, &failed);
    } catch (const std::exception &e) {
        failed = e.what();
    }
    if (written)
        khdays_log("models: %s imported in %.0f ms (its .kmc: %s), the .kmc written in %.0f ms (room_cache)",
                   path.c_str(), imported, why.c_str(), ms(writing));
    else
        khdays_log("models: %s imported in %.0f ms (its .kmc: %s), the .kmc not written: %s (room_cache)",
                   path.c_str(), imported, why.c_str(), failed.c_str());
}

// The mod's model file read: glTF (.gltf, .glb), FBX or KH2's (.mdlx), the same neutral form; a KH2 model's file
// itself into `mdlx`; room_cache's .kbc bytes into `blocks`. Touches nothing else, so a worker can run it. Throws
// when it cannot be read.
void import_once(const std::string &path, khdays::assets::ImportedModel &mod, std::vector<std::uint8_t> &mdlx,
                 khdays::import_cache::Blocks &blocks)
{
    namespace assets = khdays::assets;
    const auto extension = u8(path).extension();
    if (extension == ".fbx" || extension == ".FBX")
        mod = assets::import_fbx(u8(path));
    else if (extension == ".mdlx" || extension == ".MDLX") {
        const auto file = u8(path);
        std::ifstream in(file, std::ios::binary);
        if (!in)
            throw std::runtime_error("cannot open the file");
        in.seekg(0, std::ios::end); // in one go: an istreambuf_iterator reads a byte at a time
        mdlx.resize(static_cast<std::size_t>(std::max<std::streamoff>(0, in.tellg())));
        in.seekg(0, std::ios::beg);
        in.read(reinterpret_cast<char *>(mdlx.data()), static_cast<std::streamsize>(mdlx.size()));
        mdlx.resize(static_cast<std::size_t>(in.gcount()));
        mod = assets::kh2::import_mdlx(mdlx.data(), mdlx.size(), file.stem().string(),
                                       file.parent_path() / file.stem());
    } else {
        // room_prefetch: a PNG beside its .kbc is left unread here (its header's size kept) -- add_meshes
        // reads it only where the .kbc is not taken (the room's pictures' biggest build cost)
        bool defer = false;
#ifdef KHDAYS_SWITCH
        defer = khdays_switch_room_prefetch() != 0;
#endif
        if (room_cache_on()) {
            import_cached(path, defer, mod, blocks);
            return;
        }
        mod = assets::import_gltf(u8(path), defer);
    }
}

// import_once, and again (twice at most) when memory ran out in it, some of the replacements' texels the GPU holds freed
// first: a model built with a picture missing is drawn white there until it is freed (30 Dec: the Organization's heads).
void import_file(const std::string &path, khdays::assets::ImportedModel &mod, std::vector<std::uint8_t> &mdlx,
                 khdays::import_cache::Blocks &blocks)
{
    constexpr unsigned long long kRoom = 32ULL * 1048576ULL;
    constexpr int kAgain = 2;
    for (int again = 0;; ++again) {
        std::exception_ptr failed;
        try {
            import_once(path, mod, mdlx, blocks);
            if (!mod.short_of_memory)
                return;
        } catch (const std::bad_alloc &) {
            failed = std::current_exception();
        }
        unsigned long long freed = 0;
        if (again < kAgain) {
            freed = khdays_textures_make_room(kRoom);
#ifdef KHDAYS_SWITCH
            log_present("models: no memory for %s: %.1f MB of textures freed, %s", path.c_str(),
                        static_cast<double>(freed) / 1048576.0, freed != 0 ? "read again" : "no more to free");
#endif
        }
        if (freed == 0) {
            if (failed)
                std::rethrow_exception(failed);
            return;
        }
        mod = {};
        mdlx.clear();
        blocks.clear();
    }
}

// A file read on a worker (imported()): the game's thread takes it once `done`.
struct Import {
    std::string path, name;
    khdays::secondary::ModelSecondaryPtr cooked; // its secondary motion's slow part, done on the worker too
    khdays::assets::ImportedModel mod;
    std::vector<std::uint8_t> mdlx;
    khdays::import_cache::Blocks blocks;
    std::string error; // empty: read
    std::atomic<bool> done{false};
};
std::map<std::string, std::shared_ptr<Import>> imports; // the game's thread's alone

void run_import(Import &job)
{
    try {
        import_file(job.path, job.mod, job.mdlx, job.blocks);
        job.cooked = khdays::secondary::cook_model_secondary(job.path, job.name, job.mod);
    } catch (const std::exception &e) {
        job.error = e.what();
    }
    job.done.store(true, std::memory_order_release);
}

#ifdef KHDAYS_SWITCH
void *import_main(void *arg)
{
    std::unique_ptr<std::shared_ptr<Import>> job(static_cast<std::shared_ptr<Import> *>(arg));
    // the third core's spare time: its compose helper and sound come first
    khdays_switch_sys_pin_shared(2, "a model's import");
    khdays_switch_sys_raise(-8, "a model's import");
    run_import(**job);
    return nullptr;
}
#endif

// Reads the mod's model: its file (read ahead by imported() when it was asked), the same neutral form. False when it
// cannot be read.
bool read_mod_model(Loading &loading)
{
    const std::string &path = loading.path;
    khdays::assets::ImportedModel &mod = loading.mod;
    const auto ahead = imports.find(path);
    try {
        if (ahead != imports.end() && ahead->second->done.load(std::memory_order_acquire)) {
            const std::shared_ptr<Import> job = ahead->second;
            imports.erase(ahead);
            if (!job->error.empty())
                throw std::runtime_error(job->error);
            mod = std::move(job->mod);
            loading.mdlx = std::move(job->mdlx);
            loading.blocks = std::move(job->blocks);
            loading.cooked = std::move(job->cooked);
        } else
            import_file(path, mod, loading.mdlx, loading.blocks);
    } catch (const std::exception &e) {
        std::fprintf(stderr, "models: %s cannot be read (%s): export it again; the game's is drawn\n", path.c_str(),
                     e.what());
        khdays_log("models: %s cannot be read (%s): export it again; the game's is drawn", path.c_str(), e.what());
        return false;
    }
    for (const auto &[texture, why] : mod.missing_textures) {
        std::fprintf(stderr,
                     "models: %s: texture %s not found or not readable (%s); put it beside the model; drawn white\n",
                     path.c_str(), texture.c_str(), why.c_str());
        khdays_log("models: %s: texture %s not found or not readable (%s); put it beside the model; drawn white",
                   path.c_str(), texture.c_str(), why.c_str());
    }
    for (const std::string &note : mod.notes) {
        std::fprintf(stderr, "models: %s: %s\n", path.c_str(), note.c_str());
        khdays_log("models: %s: %s", path.c_str(), note.c_str());
    }
    return true;
}

// Reads what sizes and settles the model: a mod's character's own skeleton and scale, and its bones.txt.
void read_settings(Model *model, Loading &loading)
{
    const std::string &name = loading.name, &path = loading.path;
    loading.character = khdays_characters_of_model(name.c_str());
    loading.own_skeleton = loading.character != nullptr && loading.character->own_skeleton;
    if (!loading.own_skeleton && (u8(path).extension() == ".fbx" || u8(path).extension() == ".FBX")) {
        loading.mod.animations.clear(); /* an FBX model's takes are not its own animation */
    }
    loading.bones = read_bones(path);
    const BonesFile &bones = loading.bones;
    model->scale = bones.scale;
    model->game_scale = bones.game_scale;
    model->lower_hips = bones.lower_hips;
    model->upright = bones.upright;
    model->ik_side_from_hip = bones.ik_side_from_hip;
    model->cull = bones.cull;
    model->pose_degrees = bones.pose_degrees;
    model->held_name = bones.held;
    model->held_rest = bones.held_rest;
    model->held_own_turn = bones.held_own_turn;
    model->held_body = bones.held_body;
    if (bones.held_own_turn)
        model->held_from_game = inverse(turn_of(bones.held_turn));
    if (bones.held_onto)
        model->held_onto = turn_of(bones.held_turn);
    model->cuff_settings = bones.cuff_settings;
    model->cuff_motion_flaps = bones.cuff_motion_flaps;
    model->setting = setting_named(name, bones.setting);
    model->limit_lists = named_lists(name, loading.game, bones.limit_shapes);
    model->kept_lists = kept_lists(name, loading.game, bones.keep);
    // a mod's character's [model] scale over its bones file's, whatever its skeleton (as the studio shows it)
    if (loading.character != nullptr && loading.character->model_scale > 0.0F) {
        model->scale = loading.character->model_scale;
    }
    loading.k = model->scale;
}

// Adds the joints, parents first, each to the node it follows.
void add_joints(Model *model, Loading &loading)
{
    const std::string &name = loading.name;
    const khdays::assets::NeutralModel &game = loading.game;
    auto &mod = loading.mod;
    const bool own_skeleton = loading.own_skeleton;
    const BonesFile &bones = loading.bones;
    const float k = loading.k;
    const std::size_t n = mod.joints.size();
    std::vector<int> order, placed(n, -1);
    for (std::size_t pass = 0; order.size() < n && pass <= n; ++pass) {
        for (std::size_t j = 0; j < n; ++j) {
            const int p = mod.joints[j].parent;
            if (placed[j] < 0 && (p < 0 || placed[static_cast<std::size_t>(p)] >= 0)) {
                placed[j] = static_cast<int>(order.size());
                order.push_back(static_cast<int>(j));
            }
        }
    }
    std::map<std::uint32_t, int> joint_of_palette;
    for (const int j : order) {
        const auto &in = mod.joints[static_cast<std::size_t>(j)];
        Joint out;
        out.name = in.name;
        out.parent = in.parent >= 0 ? placed[static_cast<std::size_t>(in.parent)] : -1;
        const auto pair = bones.pairs.find(in.name);
        const std::string &wanted = pair != bones.pairs.end() ? pair->second : in.name;
        for (std::size_t g = 0; g < game.object_names.size() && !own_skeleton; ++g) {
            if (game.object_names[g] == wanted)
                out.node = static_cast<int>(g);
        }
        if (pair != bones.pairs.end() && out.node < 0) {
            std::fprintf(stderr, "models: %s: no node %s for joint %s; check the pair in bones.txt\n", name.c_str(),
                         wanted.c_str(), in.name.c_str());
        }
        Mat world, ibm;
        std::copy(in.world.begin(), in.world.end(), world.begin());
        std::copy(in.inverse_bind.begin(), in.inverse_bind.end(), ibm.begin());
        Mat s = kIdentity;
        s[0] = s[5] = s[10] = k;
        out.bind = mul(s, mul(world, ibm));
        out.room_node = in.node;
        out.inverse_bind = ibm;
        const auto h = translation(world);
        out.head = {h[0] * k, h[1] * k, h[2] * k};
        out.length = in.length * k;
        out.mix_parent = out.parent;
        for (int up = in.no_envelope ? -1 : in.parent;
             up >= 0 && mod.joints[static_cast<std::size_t>(up)].no_envelope;) {
            up = mod.joints[static_cast<std::size_t>(up)].parent;
            out.mix_parent = up >= 0 ? placed[static_cast<std::size_t>(up)] : -1;
        }
        joint_of_palette[in.palette_index] = static_cast<int>(model->joints.size());
        model->joints.push_back(std::move(out));
    }
    loading.placed = std::move(placed);
    loading.joint_of_palette = std::move(joint_of_palette);
}

// Corrects each joint's rest pose to its node's, from the roots down; `align` turns an end whole.
void correct_rest_pose(Model *model, const Loading &loading)
{
    const std::string &name = loading.name;
    const khdays::assets::NeutralModel &game = loading.game;
    const std::vector<Mat> &rest = loading.rest;
    auto &mod = loading.mod;
    const BonesFile &bones = loading.bones;
    const float k = loading.k;
    const std::map<std::uint32_t, int> &joint_of_palette = loading.joint_of_palette;
    for (std::size_t j = 0; j < model->joints.size(); ++j) {
        Joint &joint = model->joints[j];
        joint.correction =
            joint.parent >= 0 ? model->joints[static_cast<std::size_t>(joint.parent)].correction : kIdentity;
        if (joint.node < 0)
            continue;
        const auto hg = translation(rest[static_cast<std::size_t>(joint.node)]);
        int child = -1, children = 0;
        for (std::size_t c = 0; c < model->joints.size(); ++c) {
            const int cn = model->joints[c].node;
            if (cn >= 0 && model->node_parent[static_cast<std::size_t>(cn)] == joint.node && c != j &&
                descends(*model, static_cast<int>(c), static_cast<int>(j))) {
                child = static_cast<int>(c);
                ++children;
            }
        }
        if (children == 1) {
            const Joint &to = model->joints[static_cast<std::size_t>(child)];
            const auto hc = translation(rest[static_cast<std::size_t>(to.node)]);
            const auto ds = vec(joint.correction,
                                {to.head[0] - joint.head[0], to.head[1] - joint.head[1], to.head[2] - joint.head[2]});
            const std::array<float, 3> dg{hc[0] - hg[0], hc[1] - hg[1], hc[2] - hg[2]};
            if (length(ds) > 1e-5F && length(dg) > 1e-5F) {
                float degrees = 0.0F;
                const Mat r = arc(ds, dg, degrees);
                joint.degrees = degrees;
                if (degrees > model->pose_degrees) {
                    joint.correction = mul(r, joint.correction);
                }
                if (tracing()) {
                    std::fprintf(stderr, "models: %s: %s follows %s, %.1f degrees from its pose%s\n", name.c_str(),
                                 joint.name.c_str(), game.object_names[static_cast<std::size_t>(joint.node)].c_str(),
                                 degrees, degrees > model->pose_degrees ? ", turned" : "");
                }
            }
        } else if (tracing()) {
            std::fprintf(stderr, "models: %s: %s follows %s\n", name.c_str(), joint.name.c_str(),
                         game.object_names[static_cast<std::size_t>(joint.node)].c_str());
        }
        // `align`: an end (a hand, a foot) turned whole onto the game's at rest by its shape (the way above only
        // turns a bone toward its one paired child, never about itself; ends have none)
        // `align ... rest`: no correction at all, the joint at its own rest turn when the game's node is at its own, so
        // its parents' turns at rest (a shin turned onto the game's) do not tilt it (a foot's sole stays as built)
        if (const auto al = bones.aligns.find(joint.name); al != bones.aligns.end() && al->second == "rest") {
            joint.correction = kIdentity;
            khdays_log("models: %s: %s keeps its own rest turn on %s (align rest)", name.c_str(), joint.name.c_str(),
                       game.object_names[static_cast<std::size_t>(joint.node)].c_str());
        } else if (al != bones.aligns.end()) {
            std::vector<std::array<float, 3>> own, its;
            const Mat &wg = rest[static_cast<std::size_t>(joint.node)];
            for (const auto &mesh : mod.model.meshes)
                for (const auto &v : mesh.vertices) {
                    const auto it = joint_of_palette.find(v.joints[heaviest_weight(v)]);
                    if (it == joint_of_palette.end())
                        continue;
                    const int c = it->second;
                    if (c != static_cast<int>(j) && !(model->joints[static_cast<std::size_t>(c)].node < 0 &&
                                                      descends(*model, c, static_cast<int>(j))))
                        continue;
                    own.push_back(
                        vec(joint.correction, {v.position[0] * k - joint.head[0], v.position[1] * k - joint.head[1],
                                               v.position[2] * k - joint.head[2]}));
                }
            for (const auto &mesh : game.meshes)
                for (const auto &v : mesh.vertices) {
                    const std::uint32_t pal = v.joints[0];
                    if (pal >= game.palette.size() || pal >= game.palette_bones.size() ||
                        game.palette_bones[pal].empty())
                        continue;
                    auto bone = game.palette_bones[pal].front();
                    for (const auto &bw : game.palette_bones[pal])
                        if (bw.second > bone.second)
                            bone = bw;
                    if (static_cast<int>(bone.first) != joint.node)
                        continue;
                    Mat pm;
                    std::copy(game.palette[pal].begin(), game.palette[pal].end(), pm.begin());
                    const auto at = point(pm, v.position);
                    its.push_back({at[0] - wg[12], at[1] - wg[13], at[2] - wg[14]});
                }
            float degrees = 0.0F;
            const Mat r = align_part(al->second == "foot", own, its, degrees);
            joint.correction = mul(r, joint.correction);
            khdays_log("models: %s: %s turned %.1f degrees onto %s at rest (align %s; %zu and %zu vertices)",
                       name.c_str(), joint.name.c_str(), static_cast<double>(degrees),
                       game.object_names[static_cast<std::size_t>(joint.node)].c_str(), al->second.c_str(), own.size(),
                       its.size());
        }
        bool identity = true;
        for (int i = 0; i < 16; ++i)
            identity = identity && std::fabs(joint.correction[i] - kIdentity[i]) < 1e-6F;
        joint.exact = identity && std::fabs(joint.head[0] - hg[0]) < 1e-4F &&
                      std::fabs(joint.head[1] - hg[1]) < 1e-4F && std::fabs(joint.head[2] - hg[2]) < 1e-4F;
    }
}

// A mod's character's: its hands' weapons (their size, the base's hand nodes) and, with a paired skeleton, each paired
// joint's travel and size (Joint::travels): a model bigger or smaller than its base, or shaped otherwise, rises and
// falls with the game's hips at its own size, its feet kept on the ground, and holds its weapons in its own hands.
void set_character_joints(Model *model, const Loading &loading)
{
    const KhdaysCharacter *character = loading.character;
    if (character == nullptr)
        return;
    model->weapon_scale = character->weapon_scale > 0.0F ? character->weapon_scale : 1.0F;
    model->weapon_node.assign(model->node_names.size(), 0);
    for (int hand = 0; hand < 2; ++hand) {
        const char *name = hand == 0 && character->base_weapon_node != nullptr
                               ? character->base_weapon_node
                               : khdays_character_base_hand(character->base, hand);
        for (std::size_t g = 0; name != nullptr && g < model->node_names.size(); ++g)
            if (model->node_names[g] == name)
                model->weapon_node[g] = 1;
    }
    if (loading.own_skeleton)
        return;
    model->attached_on_joints = true;
    const std::vector<Mat> &rest = loading.rest;
    for (Joint &joint : model->joints) {
        if (joint.node < 0)
            continue;
        int above = joint.parent;
        while (above >= 0 && model->joints[static_cast<std::size_t>(above)].node < 0)
            above = model->joints[static_cast<std::size_t>(above)].parent;
        // from that joint (else the model's origin) and its node (else the game model's top node, its origin)
        std::array<float, 3> own_from{0.0F, 0.0F, 0.0F}, game_from;
        int top = joint.node;
        while (model->node_parent[static_cast<std::size_t>(top)] >= 0 &&
               model->node_parent[static_cast<std::size_t>(top)] != top)
            top = model->node_parent[static_cast<std::size_t>(top)];
        if (above >= 0) {
            const Joint &from = model->joints[static_cast<std::size_t>(above)];
            own_from = from.head;
            game_from = translation(rest[static_cast<std::size_t>(from.node)]);
        } else {
            game_from = translation(rest[static_cast<std::size_t>(top)]);
        }
        const auto game_at = translation(rest[static_cast<std::size_t>(joint.node)]);
        const float game_length =
            length({game_at[0] - game_from[0], game_at[1] - game_from[1], game_at[2] - game_from[2]});
        const float own_length =
            length({joint.head[0] - own_from[0], joint.head[1] - own_from[1], joint.head[2] - own_from[2]});
        joint.size = game_length > 1e-3F && own_length > 1e-3F ? own_length / game_length : 0.0F;
        joint.travels = !joint.exact;
        joint.travel_from = above >= 0 ? model->joints[static_cast<std::size_t>(above)].node : -1;
    }
    // a joint with no length to measure (a node at its parent's place, as a weapon's target at the model's origin):
    // the model's size, the middle of its joints'
    std::vector<float> sizes;
    for (const Joint &joint : model->joints)
        if (joint.node >= 0 && joint.size > 0.0F)
            sizes.push_back(joint.size);
    std::sort(sizes.begin(), sizes.end());
    const float middle = sizes.empty() ? 1.0F : sizes[sizes.size() / 2];
    for (Joint &joint : model->joints)
        if (joint.size <= 0.0F)
            joint.size = middle;
}

// Adds the two-bone limbs (`ik`): three paired joints, each below the one before.
void add_limbs(Model *model, const Loading &loading)
{
    const std::string &name = loading.name;
    const BonesFile &bones = loading.bones;
    const float k = loading.k;
    for (const auto &line : bones.limbs) {
        const auto &names = line.joints;
        std::array<int, 3> limb{-1, -1, -1};
        for (std::size_t i = 0; i < 3; ++i)
            limb[i] = joint_named(*model, names[i]);
        bool ok = limb[0] >= 0 && limb[1] >= 0 && limb[2] >= 0 && descends(*model, limb[1], limb[0]) &&
                  descends(*model, limb[2], limb[1]) && limb[1] != limb[0] && limb[2] != limb[1];
        for (std::size_t i = 0; ok && i < 3; ++i)
            ok = model->joints[static_cast<std::size_t>(limb[i])].node >= 0;
        if (!ok) {
            std::fprintf(stderr,
                         "models: %s: ik %s %s %s: each must be a paired joint below the one before; the line is "
                         "ignored\n",
                         name.c_str(), names[0].c_str(), names[1].c_str(), names[2].c_str());
            khdays_log("models: %s: ik %s %s %s: each must be a paired joint below the one before; the line is ignored",
                       name.c_str(), names[0].c_str(), names[1].c_str(), names[2].c_str());
            continue;
        }
        const float cm = 0.01F * k; // the offset's centimetres in the model's (scaled) units
        model->limbs.push_back({limb, line.exact, {line.offset[0] * cm, line.offset[1] * cm, line.offset[2] * cm}});
    }
}

// Sets what the game attaches to its nodes to be carried by the model's joints: each node's frame on the
// joint of its own node, else of its nearest ancestor's with one, as it sits under that node at rest.
void carry_attachments(Model *model, const Loading &loading)
{
    const std::vector<Mat> &rest = loading.rest;
    for (Joint &joint : model->joints) {
        if (joint.node < 0)
            continue;
        // the joint's frame at rest as the game's pose turns it (its correction), against its node's
        const Mat frame = axes_of(mul(joint.correction, mul(joint.bind, inverse(joint.inverse_bind))));
        joint.to_node = mul(inverse(frame), axes_of(rest[static_cast<std::size_t>(joint.node)]));
    }
    model->node_joint.assign(rest.size(), -1);
    model->node_local.assign(rest.size(), kIdentity);
    for (std::size_t g = 0; g < rest.size(); ++g)
        for (int a = static_cast<int>(g); a >= 0 && model->node_joint[g] < 0;
             a = a == model->node_parent[static_cast<std::size_t>(a)] ? -1
                                                                      : model->node_parent[static_cast<std::size_t>(a)])
            for (std::size_t j = 0; j < model->joints.size(); ++j)
                if (model->joints[j].node == a) {
                    model->node_joint[g] = static_cast<int>(j);
                    model->node_local[g] = mul(inverse(rest[static_cast<std::size_t>(a)]), rest[g]);
                    break;
                }
    for (const Mat &w : rest) { // `game_scale`: the game's skeleton at rest that much larger about the origin
        auto at = translation(w);
        for (float &c : at)
            c *= model->game_scale;
        model->node_rest_place.push_back(at);
    }
}

// `place`: joints on their game nodes' own places; the bone above each (when that joint's only paired
// child) stretched to reach it, with the joints that ride it.
void place_joints(Model *model, const Loading &loading)
{
    const std::string &name = loading.name;
    const BonesFile &bones = loading.bones;
    for (const auto &[joint_name, by] : bones.places) {
        const int found = joint_named(*model, joint_name);
        if (found < 0 || model->joints[static_cast<std::size_t>(found)].node < 0) {
            khdays_log("models: %s: place %s: no paired joint of that name; pair it in bones.txt; the line is ignored",
                       name.c_str(), joint_name.c_str());
            continue;
        }
        const auto j = static_cast<std::size_t>(found);
        model->joints[j].placed = true;
        if (const auto ride = bones.places_riding.find(joint_name); ride != bones.places_riding.end()) {
            const int on = ride->second.empty() ? paired_above(*model, found) : joint_named(*model, ride->second);
            if (on < 0 || model->joints[static_cast<std::size_t>(on)].node < 0)
                khdays_log("models: %s: place %s ride %s: no paired joint to ride; pair it in bones.txt or name "
                           "another; the joint stays on its node",
                           name.c_str(), joint_name.c_str(), ride->second.c_str());
            else
                model->joints[j].rides = on;
        }
        model->joints[j].place_offset = {by[0] * 0.01F, by[1] * 0.01F, by[2] * 0.01F};
    }
    for (std::size_t c = 0; c < model->joints.size(); ++c) {
        if (!model->joints[c].placed || model->joints[c].rides >= 0)
            continue;
        const int p = paired_above(*model, static_cast<int>(c));
        int children = 0;
        for (std::size_t o = 0; o < model->joints.size(); ++o)
            if (model->joints[o].node >= 0 && paired_above(*model, static_cast<int>(o)) == p &&
                model->joints[o].rides < 0)
                ++children;
        if (p < 0 || children != 1)
            continue; // a bone with several paired children (the pelvis) is left; its mesh takes up the difference
        Stretch st;
        st.joint = p;
        st.child = static_cast<int>(c);
        for (std::size_t o = 0; o < model->joints.size(); ++o)
            if (static_cast<int>(o) == p ||
                (model->joints[o].node < 0 && paired_above(*model, static_cast<int>(o)) == p &&
                 descends(*model, static_cast<int>(o), p)))
                st.riders.push_back(static_cast<int>(o));
        model->stretches.push_back(std::move(st));
    }
    for (Joint &joint : model->joints) // parents first
        joint.after_rides = joint.rides >= 0 ||
                            (joint.parent >= 0 && model->joints[static_cast<std::size_t>(joint.parent)].after_rides);
    std::sort(model->stretches.begin(), model->stretches.end(),
              [](const Stretch &x, const Stretch &y) { return x.joint < y.joint; });
    // a weapon that rides a hand mixes from that hand: B_EX390's keyblades (95, 106) hang from the root, so a cross-fade
    // between KH2's pose and the game's moved them in a line while the arm swung, off his hands mid-fade
    for (std::size_t j = 0; j < model->joints.size(); ++j) {
        Joint &joint = model->joints[j];
        for (int up = static_cast<int>(j); up >= 0 && up != joint.mix_parent;
             up = model->joints[static_cast<std::size_t>(up)].parent)
            if (const int hand = model->joints[static_cast<std::size_t>(up)].rides;
                hand >= 0 && !descends(*model, joint.mix_parent, hand)) {
                joint.mix_parent = hand;
                break;
            }
    }
    {
        std::vector<char> ordered(model->joints.size(), 0);
        for (bool more = true; more;) {
            more = false;
            for (std::size_t j = 0; j < model->joints.size(); ++j) {
                const int up = model->joints[j].mix_parent;
                if (ordered[j] == 0 && (up < 0 || ordered[static_cast<std::size_t>(up)] != 0)) {
                    ordered[j] = 1;
                    model->mix_order.push_back(static_cast<int>(j));
                    more = true;
                }
            }
        }
        for (std::size_t j = 0; j < model->joints.size(); ++j)
            if (ordered[j] == 0)
                model->mix_order.push_back(static_cast<int>(j)); // (a loop: mixed on its own)
    }
}

// `spine`: its chain, the node carrying its base, the pelvis it swings.
void add_spine(Model *model, const Loading &loading)
{
    const std::string &name = loading.name;
    const auto &spine_line = loading.bones.spine;
    if (!spine_line[0].empty()) {
        Spine sp;
        const int base = joint_named(*model, spine_line[0]);
        sp.end = joint_named(*model, spine_line[1]);
        bool ok = base >= 0 && sp.end >= 0 && model->joints[static_cast<std::size_t>(sp.end)].node >= 0;
        for (int a = ok ? model->joints[static_cast<std::size_t>(sp.end)].parent : -1; a >= 0;
             a = model->joints[static_cast<std::size_t>(a)].parent) {
            sp.chain.insert(sp.chain.begin(), a);
            if (a == base)
                break;
        }
        ok = ok && !sp.chain.empty() && sp.chain.front() == base;
        for (std::size_t c = 1; ok && c <= sp.chain.size() && sp.base_node < 0; ++c)
            sp.base_node = model->joints[static_cast<std::size_t>(c < sp.chain.size() ? sp.chain[c] : sp.end)].node;
        ok = ok && sp.base_node >= 0;
        for (sp.root = base; ok && model->joints[static_cast<std::size_t>(sp.root)].parent >= 0;)
            sp.root = model->joints[static_cast<std::size_t>(sp.root)].parent;
        if (ok && !spine_line[2].empty()) {
            sp.hips = joint_named(*model, spine_line[2]);
            sp.pelvis = sp.hips >= 0 ? (model->joints[static_cast<std::size_t>(sp.hips)].node >= 0
                                            ? sp.hips
                                            : paired_above(*model, sp.hips))
                                     : -1;
            ok = sp.pelvis >= 0 && sp.pelvis != sp.root &&
                 std::find(sp.chain.begin(), sp.chain.end(), sp.pelvis) == sp.chain.end();
        }
        sp.onto = spine_line[3] == "onto";
        if (ok) {
            model->spine = std::move(sp);
        } else {
            std::fprintf(stderr,
                         "models: %s: spine %s %s: the end must be a paired joint below the base, and `hips` a "
                         "joint whose paired joint above is off the chain; the line is ignored\n",
                         name.c_str(), spine_line[0].c_str(), spine_line[1].c_str());
            khdays_log("models: %s: spine %s %s: not a chain to a paired joint; check its joints; the line is ignored",
                       name.c_str(), spine_line[0].c_str(), spine_line[1].c_str());
        }
    }
}

// Gives the cloth its `game_shape`: the game model at rest, the node each bone follows, the scale.
void set_cloth_game_shape(Model *model, const Loading &loading)
{
    const khdays::assets::NeutralModel &game = loading.game;
    auto &mod = loading.mod;
    const float k = loading.k;
    const std::vector<int> &placed = loading.placed;
    if (model->secondary) {
        khdays::secondary::GameMesh gm;
        gm.scale = k;
        gm.node_parent = model->node_parent;
        for (const auto &at : model->node_rest_place)
            gm.node_place.push_back({at[0], at[1], at[2]});
        gm.node_of_bone.assign(mod.joints.size(), -1);
        for (std::size_t b = 0; b < mod.joints.size(); ++b)
            if (placed[b] >= 0)
                gm.node_of_bone[b] = model->joints[static_cast<std::size_t>(placed[b])].node;
        for (const auto &mesh : game.meshes) {
            const auto base = static_cast<std::uint32_t>(gm.positions.size());
            for (const auto i : mesh.indices)
                gm.triangles.push_back(base + i);
            for (const auto &v : mesh.vertices) {
                const std::uint32_t pal = v.joints[0];
                if (pal >= game.palette.size() || pal >= game.palette_bones.size()) { // kept: the triangles count it
                    gm.positions.push_back({});
                    gm.weights.push_back({{{-1, 0.0F}, {-1, 0.0F}, {-1, 0.0F}, {-1, 0.0F}}});
                    continue;
                }
                Mat pm;
                std::copy(game.palette[pal].begin(), game.palette[pal].end(), pm.begin());
                const auto at = point(pm, v.position);
                std::array<std::pair<int, float>, 4> w{};
                for (auto &x : w)
                    x = {-1, 0.0F};
                const auto &weights = game.palette_bones[pal]; // its first four, heaviest first below
                for (std::size_t j = 0; j < weights.size() && j < w.size(); ++j)
                    w[j] = {static_cast<int>(weights[j].first), weights[j].second};
                std::sort(w.begin(), w.end(), [](const auto &x, const auto &y) { return x.second > y.second; });
                gm.positions.push_back({at[0], at[1], at[2]});
                gm.weights.push_back(w);
            }
        }
        khdays::secondary::set_game_mesh(*model->secondary, gm);
    }
}

// `mesh_scale`: the joint's vertices scaled about its rest place in its own axes (B S B^-1 at rest, B
// its rest frame); the bones (its children, the cloth's colliders) keep their sizes.
void add_mesh_scales(Model *model, const Loading &loading)
{
    const std::string &name = loading.name;
    const BonesFile &bones = loading.bones;
    for (const MeshScale &s : bones.mesh_scales) {
        const int found = joint_named(*model, s.joint);
        if (found < 0) {
            std::fprintf(stderr, "models: %s: mesh_scale %s: no such joint; check its name; the line is ignored\n",
                         name.c_str(), s.joint.c_str());
            khdays_log("models: %s: mesh_scale %s: no such joint; check its name; the line is ignored", name.c_str(),
                       s.joint.c_str());
            continue;
        }
        const auto j = static_cast<std::size_t>(found);
        Mat by = kIdentity; // 0 as a thousandth: its normals stay finite
        by[0] = std::fmax(s.by[0], 1e-3F);
        by[5] = std::fmax(s.by[1], 1e-3F);
        by[10] = std::fmax(s.by[2], 1e-3F);
        const Mat &ib = model->joints[j].inverse_bind;
        model->mesh_scales.emplace_back(j, mul(inverse(ib), mul(by, ib)));
    }
}

// `twist`: the joints named, the turned joint's parent, its descendants (parents come first).
void add_twists(Model *model, const Loading &loading)
{
    const std::string &name = loading.name;
    const BonesFile &bones = loading.bones;
    for (const TwistLine &line : bones.twists) {
        std::array<std::size_t, 4> at{};
        bool found = true;
        for (std::size_t i = 0; i < 4 && found; ++i) {
            const int named = joint_named(*model, line.joints[i]);
            found = named >= 0;
            at[i] = found ? static_cast<std::size_t>(named) : 0U;
            if (!found) {
                std::fprintf(stderr, "models: %s: twist: no joint %s; check its name; the line is ignored\n",
                             name.c_str(), line.joints[i].c_str());
                khdays_log("models: %s: twist: no joint %s; check its name; the line is ignored", name.c_str(),
                           line.joints[i].c_str());
            }
        }
        if (!found || model->joints[at[0]].parent < 0)
            continue;
        Twist t;
        t.joint = at[0];
        t.by = at[1];
        t.parent = static_cast<std::size_t>(model->joints[at[0]].parent);
        t.to = at[3];
        t.share = line.share;
        t.swing = line.swing;
        if (!line.except.empty()) {
            const int named = joint_named(*model, line.except);
            if (named < 0) {
                khdays_log("models: %s: swing: no joint %s; check its name in bones.txt; it swings every way",
                           name.c_str(), line.except.c_str());
            } else {
                const auto &a = model->joints[at[0]].head, &b = model->joints[static_cast<std::size_t>(named)].head;
                t.except = true;
                t.except_way = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
            }
        }
        const Mat from = inverse(model->joints[at[2]].inverse_bind), to = inverse(model->joints[at[3]].inverse_bind);
        const std::array<float, 3> d{to[12] - from[12], to[13] - from[13], to[14] - from[14]};
        const float l = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (!line.swing && l < 1e-6F) {
            std::fprintf(
                stderr,
                "models: %s: twist: %s and %s are in one place (no axis); name two joints apart; the line is ignored\n",
                name.c_str(), line.joints[2].c_str(), line.joints[3].c_str());
            continue;
        }
        if (!line.swing)
            t.axis = {d[0] / l, d[1] / l, d[2] / l};
        std::vector<char> under(model->joints.size(), 0);
        for (std::size_t j = 0; j < model->joints.size(); ++j) {
            const int up = model->joints[j].parent;
            under[j] = j == t.joint || (up >= 0 && under[static_cast<std::size_t>(up)]) ? 1 : 0;
            if (under[j])
                t.turned.push_back(j);
        }
        model->twists.push_back(std::move(t));
    }
}

// Adds the meshes and their textures, each texture as its material takes its alpha (glTF alphaMode):
// kept; all opaque for an opaque material; for a mask each texel drawn or not by the cutoff, opaque;
// where the file does not say (FBX), translucent when any texel or vertex colour is part way. The face's
// blocks (a KH2 model's eyes and mouth) make the textures under them changing. Returns the vertices and
// triangles added.
std::pair<std::size_t, std::size_t> add_meshes(Model *model, Loading &loading)
{
    namespace assets = khdays::assets;
    const std::string &name = loading.name;
    const BonesFile &bones = loading.bones;
    auto &mod = loading.mod;
    const std::map<std::uint32_t, int> &joint_of_palette = loading.joint_of_palette;
    using AlphaMode = assets::NeutralMesh::AlphaMode;
    std::map<std::string, assets::DecodedTexture *> texture_of;
    for (auto &[key, texture] : mod.textures)
        texture_of[key] = &texture;
    struct Made {
        int replacement = -1, w = 0, h = 0;
        bool translucent = false;
    };
    std::map<std::string, Made> made;
    std::set<std::string> none; /* the materials' keys with no texture of their own (the log's count) */
    std::set<std::string> face_keys;
    for (auto &a : mod.texture_animations) {
        if (a.sprites.empty() || a.scripts.empty())
            continue;
        face_keys.insert(a.texture);
        auto block = std::make_unique<FaceBlock>();
        block->animation = std::move(a);
        const auto &slots = block->animation.slot_script;
        for (std::size_t i = 0; i < slots.size(); ++i)
            if (slots[i] == static_cast<int>(block->animation.scripts.size()) - 1)
                block->last_slot = block->animation.first_slot + static_cast<int>(i);
        block->player = std::make_unique<khdays::face::Player>(
            block->animation, static_cast<std::uint32_t>(0x9E3779B9U * (model->face_blocks.size() + 1)));
        model->face_blocks.push_back(std::move(block));
    }
    // still textures whose smaller copies are made below, on several threads, before anything draws them
    struct MipsJob {
        std::uint8_t *pixels;
        int w, h;
    };
    std::vector<MipsJob> mips_jobs;
    // A picture that cannot be made now: the one an earlier build of this model registered under the same name (they are
    // never taken back), else none and the mesh is white. Said either way: a white head must name its cause in the log
    std::set<std::string> lost;
    const auto earlier = [&](const std::string &key, const std::string &tag, AlphaMode mode,
                             const char *why) -> const Made * {
        if (!lost.insert(key + tag).second)
            return nullptr; // said, and white
        int id = khdays_textures_known((name + "/" + key + tag + "@face").c_str());
        if (id < 0)
            id = khdays_textures_known((name + "/" + key + tag).c_str());
        for (const auto &[texture, reason] : mod.missing_textures)
            if (texture == key)
                why = reason.c_str();
        khdays_log("models: %s: no picture %s%s (%s): %s", name.c_str(), key.c_str(), tag.c_str(), why,
                   id >= 0 ? "the one of its last build drawn" : "drawn WHITE");
#ifdef KHDAYS_SWITCH
        log_present("models: %s: no picture %s%s (%s): %s", name.c_str(), key.c_str(), tag.c_str(), why,
                    id >= 0 ? "the one of its last build drawn" : "drawn WHITE");
#endif
        const KhdaysTextureReplacement *was = khdays_textures_replacement(id);
        if (was == nullptr)
            return nullptr;
        Made m;
        m.replacement = id;
        m.w = was->width;
        m.h = was->height;
        m.translucent = mode == AlphaMode::blend;
        return &(made[key + tag] = m);
    };
    auto texture_for = [&](const std::string &key, AlphaMode mode, float cutoff) -> const Made * {
        const std::string tag = mode == AlphaMode::opaque ? "@opaque"
                                : mode == AlphaMode::mask ? "@mask" + std::to_string(cutoff)
                                                          : "";
        if (const auto m = made.find(key + tag); m != made.end())
            return &m->second;
        const auto t = texture_of.find(key);
        if (t == texture_of.end()) {
            none.insert(key);
            return key.empty() ? nullptr : earlier(key, tag, mode, "not in the file"); // (no name: made without one)
        }
        auto &texture = *t->second;
        // room_preload: import_gltf left this PNG unread beside its .kbc, its size unknown too (gltf.cpp: the
        // .kbc's own stands where it is taken): read it only where its texels are needed -- the .kbc not
        // taken, or the material's alpha treatment asking what only the PNG's alphas say (a blend or unknown
        // material's `partial`)
        const auto load_deferred = [&] {
            if (!texture.deferred)
                return;
            const auto decoding = std::chrono::steady_clock::now();
            const std::string source = !texture.source.empty()
                                           ? texture.source
                                           : (std::filesystem::path(loading.path).parent_path() / key).string();
            assets::DecodedTexture loaded = assets::read_image(source);
            texture.rgba = std::move(loaded.rgba);
            texture.width = loaded.width;
            texture.height = loaded.height;
            texture.deferred = false;
            loading.png_ms +=
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - decoding).count();
            ++loading.pngs_decoded;
        };
        const auto least = static_cast<std::uint8_t>(std::fmin(255.0F, std::fmax(0.0F, std::ceil(cutoff * 255.0F))));
        const int alpha = mode == AlphaMode::opaque ? 1 : mode == AlphaMode::mask ? 2 : 0;
        /* hd_bc_more: a KH2 model's HD pictures (-<n>.dds/.png, kh2_mdlx.cpp's `source`) have their .kbc taken
         * too, and every texture left RGBA8 below is logged once with why */
        const bool more = (khdays_host_graphics_flags() & KHDAYS_HOST_HD_BC_MORE) != 0;
        const char *why = "hd_bc off";
        Made m;
        if (!face_keys.count(key)) {
            /* hd_bc: the .kbc beside the PNG (its `source`), taken when its blocks draw what this material's
             * alpha treatment would (textures.h khdays_textures_add_kbc): then no texels are copied and no
             * smaller copies made here, the blocks carry their own */
            const std::string source = !texture.source.empty() && (more || loading.mdlx.empty())
                                          ? texture.source
                                          : (std::filesystem::path(loading.path).parent_path() / key).string();
            // room_cache: the .kbc's bytes came with the .kmc (one read for the whole room), not opened here
            const auto taking = std::chrono::steady_clock::now();
            const auto kept = loading.blocks.find(source);
            const int bc = kept != loading.blocks.end()
                               ? khdays_textures_add_kbc_bytes_why((name + "/" + key + tag).c_str(), source.c_str(),
                                                                   kept->second.data(), kept->second.size(),
                                                                   texture.width, texture.height, alpha,
                                                                   static_cast<int>(least), &why)
                               : khdays_textures_add_kbc_why((name + "/" + key + tag).c_str(), source.c_str(),
                                                             texture.width, texture.height, alpha,
                                                             static_cast<int>(least), &why);
            loading.kbc_ms +=
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - taking).count();
            if (bc >= 0) {
                // only an unknown material reads `partial`: a blend one is translucent anyway (room_cache: its
                // PNG not decoded for it; before, it was, and the result was thrown away), an opaque or masked
                // one does not pay the whole picture's alpha walk
                bool partial = false;
                if (mode == AlphaMode::unknown || (mode == AlphaMode::blend && !room_cache_on())) {
                    load_deferred();
                    for (std::size_t i = 3; i < texture.rgba.size(); i += 4)
                        partial = partial || (texture.rgba[i] != 0 && texture.rgba[i] != 255);
                }
                m.replacement = bc;
                // the size the drawn texture is: the .kbc's own (the PNG's was never opened, room_preload's
                // defer; where it was -- room_prefetch alone -- the two were checked equal at add_kbc)
                const KhdaysTextureReplacement *taken = khdays_textures_replacement(bc);
                m.w = taken != nullptr ? taken->width : texture.width;
                m.h = taken != nullptr ? taken->height : texture.height;
                m.translucent = mode == AlphaMode::blend || (mode == AlphaMode::unknown && partial);
                if ((khdays_textures_replacement(bc)->info & KHDAYS_REPLACEMENT_BC1) != 0)
                    ++loading.materials_bc1;
                else
                    ++loading.materials_bc3;
                return &(made[key + tag] = m);
            }
        }
        // kept for as long as the port runs: the renderer reads it from any thread
        // room for the smaller copies after the texels (KHDAYS_REPLACEMENT_SMALLER): not made by the renderer
        load_deferred();
        const std::size_t bytes = texture.rgba.size();
        const std::size_t smaller = face_keys.count(key)
                                        ? 0
                                        : std::size_t{khdays_mips_words(static_cast<std::uint32_t>(texture.width),
                                                                        static_cast<std::uint32_t>(texture.height))} *
                                              4U;
        auto *pixels = static_cast<std::uint8_t *>(std::malloc(bytes + smaller));
        if (pixels == nullptr)
            return earlier(key, tag, mode, "no memory");
        std::memcpy(pixels, texture.rgba.data(), bytes);
        bool partial = false;
        for (std::size_t i = 3; i < bytes; i += 4) {
            if (mode == AlphaMode::opaque)
                pixels[i] = 255;
            if (mode == AlphaMode::mask)
                pixels[i] = pixels[i] >= least ? 255 : 0;
            partial = partial || (pixels[i] != 0 && pixels[i] != 255);
        }
        if (face_keys.count(key)) { // changing: the face's sprites patched in as they play
            FaceTexture f;
            f.key = key;
            f.width = texture.width;
            f.height = texture.height;
            f.picture.assign(pixels, pixels + bytes);
            f.alpha = mode == AlphaMode::opaque ? 1 : mode == AlphaMode::mask ? 2 : 0;
            f.least = least;
            std::free(pixels);
            f.replacement = khdays_textures_add_changing((name + "/" + key + tag + "@face").c_str(), texture.width,
                                                         texture.height, 0);
            if (f.replacement < 0)
                return earlier(key, tag, mode, "no memory");
            std::memcpy(khdays_textures_change_begin(f.replacement), f.picture.data(), bytes);
            khdays_textures_change_end(f.replacement);
            m.replacement = f.replacement;
            model->face_textures.push_back(std::move(f));
            ++loading.materials_png;
        } else {
            m.replacement = khdays_textures_add_info((name + "/" + key + tag).c_str(), texture.width, texture.height,
                                                     reinterpret_cast<const std::uint32_t *>(pixels),
                                                     KHDAYS_REPLACEMENT_ON_DEMAND | KHDAYS_REPLACEMENT_SMALLER);
            const KhdaysTextureReplacement *kept = khdays_textures_replacement(m.replacement);
            if (kept != nullptr && reinterpret_cast<const std::uint8_t *>(kept->rgba) == pixels)
                mips_jobs.push_back({pixels, texture.width, texture.height});
            else
                std::free(pixels); // registered by an earlier build of this model, whose texels are the ones drawn
            if (m.replacement < 0)
                return earlier(key, tag, mode, "the texture table refused it");
            ++loading.materials_png;
        }
        m.w = texture.width;
        m.h = texture.height;
        m.translucent = mode == AlphaMode::blend || (mode == AlphaMode::unknown && partial);
        if (more) {
            /* hd_bc_more: once per texture and alpha treatment (made's key): what the 3D reads uncompressed */
            const double mb = static_cast<double>(bytes + smaller) / 1048576.0;
            const char *mode_name = mode == AlphaMode::opaque ? "opaque"
                                    : mode == AlphaMode::mask ? "cut-out"
                                    : mode == AlphaMode::blend ? "blend"
                                                               : "unknown";
            const char *reason = face_keys.count(key) ? "an animated face (its sprites patched in as they play)"
                                 : texture.source.empty() && !loading.mdlx.empty()
                                     ? "a KH2 model's own (DS) picture, no HD file"
                                     : why;
            khdays_log("textures: RGBA8 %s/%s%s %dx%d %.2f MB (%s): %s", name.c_str(), key.c_str(), tag.c_str(),
                       texture.width, texture.height, mb, mode_name, reason);
        }
        return &(made[key + tag] = m);
    };
    std::size_t vertices = 0, triangles = 0;
    for (auto &in : mod.model.meshes) {
        Mesh out;
        out.shadow_sprite = in.material_name == "ef_htd" || in.material_name == "kage00";
        out.indices = std::move(in.indices);
        out.vertices = std::move(in.vertices);
        for (auto &v : out.vertices) {
            for (auto &jt : v.joints) {
                const auto it = joint_of_palette.find(jt);
                jt = it != joint_of_palette.end() ? static_cast<std::uint32_t>(it->second) : 0xffffffffU;
            }
        }
        out.double_sided = model->cull == 1 ? false : model->cull == 2 ? true : in.double_sided;
        out.kh2_part = in.kh2_part;
        if (const Made *t = texture_for(in.texture_name, in.alpha_mode, in.alpha_cutoff)) {
            out.replacement = t->replacement;
            out.tex_w = static_cast<float>(t->w);
            out.tex_h = static_cast<float>(t->h);
            out.translucent = t->translucent;
        }
        bool partial_vertex = false;
        for (const auto &v : out.vertices)
            partial_vertex = partial_vertex || (v.color[3] >= 8 && v.color[3] < 248);
        if (in.alpha_mode == AlphaMode::blend || in.alpha_mode == AlphaMode::unknown)
            out.translucent = out.translucent || in.alpha_mode == AlphaMode::blend || partial_vertex;
        // (a file that does not say, with its vertex alphas all 0 or all 255: painted without alpha, not cut)
        out.vertex_alpha = in.alpha_mode == AlphaMode::opaque                       ? VertexAlpha::ignored
                           : in.alpha_mode == AlphaMode::unknown && !partial_vertex ? VertexAlpha::ignored
                           : out.translucent                                        ? VertexAlpha::blended
                                                                                    : VertexAlpha::cut;
        out.cutoff = in.alpha_mode == AlphaMode::mask ? in.alpha_cutoff : 0.5F;
        out.scroll = in.scroll;
        out.sky = in.sky ? 1 : 0;
        out.hide_shot = khdays::room::hide_shot_of(in.material_name);
        out.cutscene_only = khdays::room::cutscene_only(in.material_name);
        out.room_rise = khdays::room::room_rise_of(in.material_name);
        if (out.translucent && out.sky == 0 && !out.vertices.empty()) {
            float low[3] = {out.vertices[0].position[0], out.vertices[0].position[1], out.vertices[0].position[2]};
            float high[3] = {low[0], low[1], low[2]};
            for (const auto &v : out.vertices)
                for (int c = 0; c < 3; ++c) {
                    low[c] = std::min(low[c], v.position[c]);
                    high[c] = std::max(high[c], v.position[c]);
                }
            const float width = std::max(high[0] - low[0], high[2] - low[2]);
            out.flat_decal = width > 0.0F && high[1] - low[1] <= width * 0.005F;
        }
        for (const auto &[picture, length] : in.texture_frames) {
            Mesh::Picture shown;
            if (const Made *t = texture_for(picture, in.alpha_mode, in.alpha_cutoff)) {
                shown = {t->replacement, static_cast<float>(t->w), static_cast<float>(t->h), t->translucent};
            }
            out.frames.emplace_back(picture, length);
            out.frame_pictures.push_back(shown);
        }
        out.frames_loop = in.texture_frames_loop;
        out.frames_loop_from = in.texture_frames_loop_from;
        model->own_motion = model->own_motion || in.scroll[0] != 0.0F || in.scroll[1] != 0.0F || !out.frames.empty();
        vertices += out.vertices.size();
        triangles += out.indices.size() / 3;
        model->meshes.push_back(std::move(out));
    }
    // `hide_mesh`: the file's meshes by number (still its own order here), their triangles dropped and their vertices
    // kept, as `hide` leaves them
    for (const int at : bones.hide_meshes) {
        if (at < 0 || static_cast<std::size_t>(at) >= model->meshes.size()) {
            khdays_log("models: %s: hide_mesh %d: the file has %zu meshes (0 to %zu); it is left out", name.c_str(), at,
                       model->meshes.size(), model->meshes.empty() ? 0U : model->meshes.size() - 1U);
            continue;
        }
        khdays_log("models: %s: hide_mesh %d: %zu triangles not drawn", name.c_str(), at,
                   model->meshes[static_cast<std::size_t>(at)].indices.size() / 3U);
        model->meshes[static_cast<std::size_t>(at)].indices.clear();
    }
    for (const auto &[list, mode, what] : {std::tuple{&bones.limit_show_meshes, 1, "limit_show_mesh"},
                                           std::tuple{&bones.limit_hide_meshes, -1, "limit_hide_mesh"}}) {
        for (const int at : *list) {
            if (at < 0 || static_cast<std::size_t>(at) >= model->meshes.size()) {
                khdays_log("models: %s: %s %d: the file has %zu meshes (0 to %zu); it is left out", name.c_str(), what,
                           at, model->meshes.size(), model->meshes.empty() ? 0U : model->meshes.size() - 1U);
                continue;
            }
            model->meshes[static_cast<std::size_t>(at)].limit = static_cast<signed char>(mode);
            model->limit_meshes = true;
            khdays_log("models: %s: %s %d: %zu triangles %s", name.c_str(), what, at,
                       model->meshes[static_cast<std::size_t>(at)].indices.size() / 3U,
                       mode > 0 ? "drawn only in its limit animations" : "not drawn in its limit animations");
        }
    }
    model->limit_animations = bones.limit_animations;
    if (model->limit_meshes && model->limit_animations.empty() && bones.limit_shapes.empty())
        khdays_log(
            "models: %s: limit_show_mesh / limit_hide_mesh without `limit_animations <name|prefix*>...` or "
            "`limit_shapes <name|prefix*>...`: write which of the game's animations or shapes are its limit; the "
            "meshes stay as out of it",
            name.c_str());
    // the still textures' smaller copies, several at once (the renderer made them as it uploaded each, on the
    // picture's thread, as the model first showed)
    if (!mips_jobs.empty()) {
        const auto making = std::chrono::steady_clock::now();
        std::atomic<std::size_t> next{0};
        const auto work = [&] {
            for (std::size_t j = next++; j < mips_jobs.size(); j = next++) {
                const MipsJob &job = mips_jobs[j];
                const std::size_t bytes = static_cast<std::size_t>(job.w) * static_cast<std::size_t>(job.h) * 4U;
                khdays_mips_make(job.pixels, static_cast<std::uint32_t>(job.w), static_cast<std::uint32_t>(job.h),
                                 job.pixels + bytes);
            }
        };
        const unsigned threads =
            std::max(1U, std::min({std::thread::hardware_concurrency(), 8U, static_cast<unsigned>(mips_jobs.size())}));
        std::vector<std::thread> pool;
        for (unsigned i = 1; i < threads; ++i)
            pool.emplace_back(work);
        work();
        for (std::thread &t : pool)
            t.join();
        loading.mips_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - making).count();
    }
    loading.materials_none += (int)none.size();
    return {vertices, triangles};
}

// `hide`: the vertices these joints carry most, between those heights at rest, not drawn, and faded back in
// below over `fade` (a gradient into the coat's dark inside). A triangle all hidden is dropped; one in
// the fade goes to a blended mesh of its own (the same picture), the rest kept as they were: the whole
// body blended would be drawn translucent, its parts covering each other wrongly.
void hide_vertices(Model *model, const Loading &loading)
{
    const std::string &name = loading.name;
    const BonesFile &bones = loading.bones;
    for (const HideLine &h : bones.hides) {
        std::vector<std::uint8_t> joint_hidden(model->joints.size(), 0);
        for (const auto &want : h.joints) {
            const int j = joint_named(*model, want);
            if (j < 0) {
                khdays_log("models: %s: hide %s: no such joint; check its name; it is left out", name.c_str(),
                           want.c_str());
                continue;
            }
            joint_hidden[static_cast<std::size_t>(j)] = 1;
        }
        const float top = h.top * 0.01F, bottom = h.bottom * 0.01F, fade = h.fade * 0.01F;
        std::vector<Mesh> faded_meshes;
        std::size_t dropped = 0, faded = 0;
        for (Mesh &mesh : model->meshes) {
            // each vertex's alpha: 0 hidden, 1 shown, between in the fade below the bottom
            std::vector<float> alpha(mesh.vertices.size(), 1.0F);
            for (std::size_t v = 0; v < mesh.vertices.size(); ++v) {
                const auto &vx = mesh.vertices[v];
                const std::uint32_t j = vx.joints[heaviest_weight(vx)];
                if (j >= joint_hidden.size() || !joint_hidden[j] || vx.position[1] > top)
                    continue;
                if (vx.position[1] >= bottom)
                    alpha[v] = 0.0F;
                else if (fade > 0.0F && vx.position[1] > bottom - fade)
                    alpha[v] = (bottom - vx.position[1]) / fade;
            }
            std::vector<std::uint32_t> kept, fading;
            for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
                const float a0 = alpha[mesh.indices[t]], a1 = alpha[mesh.indices[t + 1]],
                            a2 = alpha[mesh.indices[t + 2]];
                auto &to = a0 >= 1.0F && a1 >= 1.0F && a2 >= 1.0F ? kept : fading;
                // a corner hidden: none of it, but at the bottom edge, where it fades from clear
                const float highest = std::fmax(mesh.vertices[mesh.indices[t]].position[1],
                                                std::fmax(mesh.vertices[mesh.indices[t + 1]].position[1],
                                                          mesh.vertices[mesh.indices[t + 2]].position[1]));
                if ((a0 <= 0.0F && a1 <= 0.0F && a2 <= 0.0F) ||
                    ((a0 <= 0.0F || a1 <= 0.0F || a2 <= 0.0F) && highest > bottom + fade)) {
                    ++dropped;
                    continue;
                }
                to.insert(to.end(), mesh.indices.begin() + static_cast<std::ptrdiff_t>(t),
                          mesh.indices.begin() + static_cast<std::ptrdiff_t>(t + 3));
            }
            if (!fading.empty()) {
                Mesh f = mesh; // its picture and settings; its own vertices, their alpha the fade's
                f.indices = std::move(fading);
                for (std::size_t v = 0; v < f.vertices.size(); ++v)
                    f.vertices[v].color[3] = static_cast<std::uint8_t>(
                        std::lround(std::fmin(1.0F, alpha[v]) * static_cast<float>(f.vertices[v].color[3])));
                f.vertex_alpha = VertexAlpha::blended;
                f.translucent = true;
                faded += f.indices.size() / 3;
                faded_meshes.push_back(std::move(f));
            }
            mesh.indices = std::move(kept);
        }
        for (Mesh &f : faded_meshes)
            model->meshes.push_back(std::move(f));
        khdays_log("models: %s: hide: %zu triangles not drawn, %zu fading", name.c_str(), dropped, faded);
    }
}

// Each mesh's box, for leaving it out of a draw where the view does not reach it: a mesh whose vertices all
// follow one joint (or none: the model's first node), as a room's pieces do, gets the box round its vertices
// there and the count of its triangles drawn; one that bends between joints, or a sky, is always drawn.
#ifdef KHDAYS_SWITCH
/* room_layers: a room's layers -- a triangle lying inside an earlier mesh's triangle in the same plane (the same
 * facing, within 0.05 of its plane: KH2 paints its cobbles, posters and trims as layers 0.000-0.045 off what they
 * cover). Both reach the same depth, and which one shows changes by the pixel as the camera moves: the floor
 * flashes. The game draws Twilight Town with the DS's W depth, where a depth bias does nothing, so the layer's
 * corners are lifted off what they cover along its facing by kLift (KH2 units: ~1.5 cm, nothing to the eye) */
static void mark_layers(Model &model, const std::string &name)
{
    if (name.rfind("mi/wd/wd_", 0) != 0 || khdays_switch_room_layers() == 0)
        return; // a world's room only (a character's layered cloth is drawn as authored)
    struct Tri { float a[3], b[3], c[3], n[3], d; std::uint32_t mesh, first; };
    constexpr float cell = 32.0F, same = 0.05F, kLift = 1.5F;
    std::vector<Tri> tris;
    for (std::uint32_t mi = 0; mi < model.meshes.size(); ++mi) {
        const Mesh &mesh = model.meshes[mi];
        if (mesh.sky != 0)
            continue;
        for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
            const std::size_t count = mesh.vertices.size();
            if (mesh.indices[t] >= count || mesh.indices[t + 1] >= count || mesh.indices[t + 2] >= count)
                continue;
            Tri r{};
            for (int k = 0; k < 3; ++k) {
                r.a[k] = mesh.vertices[mesh.indices[t]].position[k];
                r.b[k] = mesh.vertices[mesh.indices[t + 1]].position[k];
                r.c[k] = mesh.vertices[mesh.indices[t + 2]].position[k];
            }
            const float u[3] = {r.b[0] - r.a[0], r.b[1] - r.a[1], r.b[2] - r.a[2]};
            const float v[3] = {r.c[0] - r.a[0], r.c[1] - r.a[1], r.c[2] - r.a[2]};
            float n[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
            const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (!(len > 1e-6F))
                continue; // no area: no plane
            for (int k = 0; k < 3; ++k)
                r.n[k] = n[k] / len;
            r.d = r.n[0] * r.a[0] + r.n[1] * r.a[1] + r.n[2] * r.a[2];
            r.mesh = mi;
            r.first = static_cast<std::uint32_t>(t);
            tris.push_back(r);
        }
    }
    const auto key = [](int x, int y, int z) {
        return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(x) & 0x1fffffu) << 42) |
               (static_cast<std::uint64_t>(static_cast<std::uint32_t>(y) & 0x1fffffu) << 21) |
               (static_cast<std::uint64_t>(static_cast<std::uint32_t>(z) & 0x1fffffu));
    };
    const auto at = [&](float f) { return static_cast<int>(std::floor(f / cell)); };
    std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> grid;
    std::vector<std::uint32_t> big; // a triangle over many cells (a whole wall in two): tried against every one
    for (std::uint32_t k = 0; k < tris.size(); ++k) {
        const Tri &t = tris[k];
        int lo[3], hi[3];
        long cells = 1;
        for (int c = 0; c < 3; ++c) {
            lo[c] = at(std::min({t.a[c], t.b[c], t.c[c]}));
            hi[c] = at(std::max({t.a[c], t.b[c], t.c[c]}));
            cells *= hi[c] - lo[c] + 1;
        }
        if (cells > 4096) {
            big.push_back(k);
            continue;
        }
        for (int x = lo[0]; x <= hi[0]; ++x)
            for (int y = lo[1]; y <= hi[1]; ++y)
                for (int z = lo[2]; z <= hi[2]; ++z)
                    grid[key(x, y, z)].push_back(k);
    }
    // whether point p (on u's plane) lies inside u: its three edges' sides along u's facing
    const auto inside = [](const float *p, const Tri &u) {
        const auto side = [&](const float *e0, const float *e1) {
            const float e[3] = {e1[0] - e0[0], e1[1] - e0[1], e1[2] - e0[2]};
            const float w[3] = {p[0] - e0[0], p[1] - e0[1], p[2] - e0[2]};
            const float x[3] = {e[1] * w[2] - e[2] * w[1], e[2] * w[0] - e[0] * w[2], e[0] * w[1] - e[1] * w[0]};
            return x[0] * u.n[0] + x[1] * u.n[1] + x[2] * u.n[2];
        };
        const float d1 = side(u.a, u.b), d2 = side(u.b, u.c), d3 = side(u.c, u.a);
        return (d1 >= 0 && d2 >= 0 && d3 >= 0) || (d1 <= 0 && d2 <= 0 && d3 <= 0);
    };
    const auto covers = [&](const Tri &t, const float *p, std::uint32_t k) {
        const Tri &u = tris[k];
        return u.mesh < t.mesh && t.n[0] * u.n[0] + t.n[1] * u.n[1] + t.n[2] * u.n[2] > 0.999F &&
               std::fabs(u.n[0] * p[0] + u.n[1] * p[1] + u.n[2] * p[2] - u.d) <= same && inside(p, u);
    };
    // each lifted vertex once (a corner shared by two layer triangles): mesh -> its vertices' lift
    std::vector<std::vector<std::uint8_t>> lifted(model.meshes.size());
    unsigned triangles = 0, meshes = 0;
    for (const Tri &t : tris) {
        const float p[3] = {(t.a[0] + t.b[0] + t.c[0]) / 3.0F, (t.a[1] + t.b[1] + t.c[1]) / 3.0F,
                            (t.a[2] + t.b[2] + t.c[2]) / 3.0F};
        bool on = false;
        const auto found = grid.find(key(at(p[0]), at(p[1]), at(p[2])));
        if (found != grid.end())
            for (const std::uint32_t k : found->second)
                if ((on = covers(t, p, k)))
                    break;
        if (!on)
            for (const std::uint32_t k : big)
                if ((on = covers(t, p, k)))
                    break;
        if (!on)
            continue;
        Mesh &mesh = model.meshes[t.mesh];
        auto &done = lifted[t.mesh];
        if (done.empty())
            done.assign(mesh.vertices.size(), 0);
        if (!mesh.lies_on)
            ++meshes;
        mesh.lies_on = true;
        ++triangles;
        for (int k = 0; k < 3; ++k) {
            const std::uint32_t vi = mesh.indices[t.first + k];
            if (done[vi])
                continue;
            done[vi] = 1;
            for (int c = 0; c < 3; ++c)
                mesh.vertices[vi].position[c] += t.n[c] * kLift;
        }
    }
    if (triangles > 0)
        khdays_log("models: room_layers: %s: %u triangles of %u meshes lie on an earlier mesh's: lifted %.1f off it",
                   name.c_str(), triangles, meshes, kLift);
}
#endif

void box_meshes(Model &model)
{
    for (Mesh &mesh : model.meshes) {
        mesh.boxed = mesh.sky == 0 && !mesh.vertices.empty();
        bool first = true;
        for (const auto &v : mesh.vertices) {
            // the joint draw() places it with: the one its weights name, else none
            std::uint32_t joint = Mesh::kNoJoint;
            bool one = true, weighed = false;
            for (std::size_t w = 0; w < 4; ++w) {
                if (v.weights[w] <= 0.0F)
                    continue;
                const std::uint32_t j = v.joints[w] < model.joints.size() ? v.joints[w] : Mesh::kNoJoint;
                one = one && (!weighed || j == joint);
                joint = j;
                weighed = true;
            }
            if (!one || (!first && joint != mesh.box_joint)) {
                mesh.boxed = false;
                break;
            }
            for (std::size_t c = 0; c < 3; ++c) {
                mesh.box_low[c] = first ? v.position[c] : std::fmin(mesh.box_low[c], v.position[c]);
                mesh.box_high[c] = first ? v.position[c] : std::fmax(mesh.box_high[c], v.position[c]);
            }
            mesh.box_joint = joint;
            first = false;
        }
        // several joints (boxed above left false): a box per joint, round the rest-pose positions of the
        // vertices with weight > 0 on it (the GPU skinning's safe box, models.cpp gpu_safe_box). The
        // convexity it relies on needs the weights taking part as a mix: all >= 0 and summing to 1
        // (+-1e-3). A mesh whose weights are not so gets no boxes and skins on the CPU (tally's "weights")
        if (!mesh.boxed && mesh.sky == 0 && !mesh.vertices.empty()) {
            mesh.weights_ok = true;
            for (const auto &v : mesh.vertices) {
                float total = 0.0F;
                for (std::size_t w = 0; w < 4; ++w) {
                    if (v.weights[w] < 0.0F) {
                        mesh.weights_ok = false;
                        break;
                    }
                    total += v.weights[w];
                }
                if (!mesh.weights_ok || !(std::fabs(total - 1.0F) <= 1e-3F)) {
                    mesh.weights_ok = false;
                    break;
                }
            }
            if (mesh.weights_ok) {
                for (const auto &v : mesh.vertices) {
                    for (std::size_t w = 0; w < 4; ++w) {
                        if (v.weights[w] <= 0.0F)
                            continue;
                        const std::uint32_t joint = v.joints[w] < model.joints.size() ? v.joints[w] : Mesh::kNoJoint;
                        Mesh::JointBox *box = nullptr;
                        for (auto &b : mesh.joint_boxes) {
                            if (b.joint == joint) {
                                box = &b;
                                break;
                            }
                        }
                        if (box == nullptr) {
                            mesh.joint_boxes.push_back({});
                            box = &mesh.joint_boxes.back();
                            box->joint = joint;
                            box->low = box->high = v.position;
                        } else {
                            for (std::size_t c = 0; c < 3; ++c) {
                                box->low[c] = std::fmin(box->low[c], v.position[c]);
                                box->high[c] = std::fmax(box->high[c], v.position[c]);
                            }
                        }
                    }
                }
            }
        }
        mesh.chunks.clear();
        if (mesh.boxed && mesh.indices.size() / 3 >= 4 * Mesh::kChunkTriangles) {
            const std::uint32_t triangles = static_cast<std::uint32_t>(mesh.indices.size() / 3);
            for (std::uint32_t first = 0; first < triangles; first += Mesh::kChunkTriangles) {
                Mesh::Chunk chunk;
                chunk.first = first;
                chunk.count = std::min(Mesh::kChunkTriangles, triangles - first);
                chunk.low = chunk.high = mesh.vertices[mesh.indices[first * 3]].position;
                for (std::uint32_t i = first * 3; i < (first + chunk.count) * 3; ++i) {
                    const auto &p = mesh.vertices[mesh.indices[i]].position;
                    for (std::size_t c = 0; c < 3; ++c) {
                        chunk.low[c] = std::fmin(chunk.low[c], p[c]);
                        chunk.high[c] = std::fmax(chunk.high[c], p[c]);
                    }
                }
                mesh.chunks.push_back(chunk);
            }
        }
        if (khdays_host_cull_frustum() != 0)
            build_cells(mesh);
        mesh.drawn_triangles = 0;
        for (std::size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
            uint32_t attr = 0;
            mesh.drawn_triangles += triangle_attr(mesh, t, 0, attr) ? 1U : 0U;
        }
    }
}

// Numbers the sky layers in KH2's painting order: opaque and cut-out meshes first, then blended ones.
void order_sky_layers(Model &model)
{
    int sky_layer = 0;
    for (const bool blended : {false, true})
        for (Mesh &mesh : model.meshes)
            if (mesh.sky != 0 && mesh.translucent == blended)
                mesh.sky = ++sky_layer;
}

// Takes the model's own animation: the nodes its skinned meshes' joints are (with their parents) move; one
// that moves another node would move a mesh made still on loading, which is not played. An own
// skeleton keeps its nodes and plays its description's clips, its weapon on its own bone.
void take_own_animation(Model *model, Loading &loading)
{
    const std::string &name = loading.name;
    const std::vector<Mat> &rest = loading.rest;
    auto &mod = loading.mod;
    const KhdaysCharacter *character = loading.character;
    const bool own_skeleton = loading.own_skeleton;
    const float k = loading.k;
    if (!own_skeleton && !mod.animations.empty()) {
        std::vector<char> moving(mod.nodes.size(), 0);
        for (const Joint &joint : model->joints) {
            for (int up = joint.node < 0 ? joint.room_node : -1;
                 up >= 0 && static_cast<std::size_t>(up) < mod.nodes.size() && !moving[static_cast<std::size_t>(up)];
                 up = mod.nodes[static_cast<std::size_t>(up)].parent)
                moving[static_cast<std::size_t>(up)] = 1;
        }
        for (const auto &a : mod.animations) {
            for (const auto &track : a.tracks) {
                if (track.node < 0 || static_cast<std::size_t>(track.node) >= moving.size() ||
                    !moving[static_cast<std::size_t>(track.node)]) {
                    khdays_log(
                        "models: %s: animation %s moves a node no skinned mesh follows: not played; take it out of the file",
                        name.c_str(), a.name.c_str());
                    break;
                }
            }
        }
        model->nodes = std::move(mod.nodes);
        model->animations = std::move(mod.animations);
        model->own_motion = true;
    }
    if (own_skeleton) {
        model->own = std::make_unique<OwnSkeleton>();
        OwnSkeleton &o = *model->own;
        o.character = character;
        for (const auto &node : mod.nodes)
            o.rest.push_back({node.translation, node.rotation, node.scale});
        for (const Joint &joint : model->joints) {
            if (joint.parent < 0 && joint.room_node >= 0) {
                o.root = joint.room_node;
                break;
            }
        }
        model->nodes = std::move(mod.nodes);
        // its weapons: the game's on its base's hand nodes (the camp's names: sa_h_R, ax_h_L ...; the right's named
        // by base_weapon_node when given), each moved onto its own bone of the same name (a skeleton made like the
        // game's; the right's named by weapon_bone when given). A hand the base model lacks has no weapon there.
        std::vector<Mat> at_rest;
        Mat s = kIdentity;
        s[0] = s[5] = s[10] = k;
        for (int hand = 0; hand < 2; ++hand) {
            const bool right = hand == 0;
            const char *game_name = right && character->base_weapon_node != nullptr
                                        ? character->base_weapon_node
                                        : khdays_character_base_hand(character->base, hand);
            if (game_name == nullptr)
                continue;
            OwnSkeleton::Held held;
            for (std::size_t g = 0; g < model->node_names.size() && held.game_node < 0; ++g) {
                if (model->node_names[g] == game_name)
                    held.game_node = static_cast<int>(g);
            }
            if (held.game_node < 0) {
                if (right && character->base_weapon_node != nullptr)
                    khdays_log("characters: %s: the base's node %s not found; check base_weapon_node in its "
                               "description: the weapon stays where the base's hand is",
                               character->identity, game_name);
                continue;
            }
            const char *bone = right && character->weapon_bone != nullptr ? character->weapon_bone : game_name;
            for (std::size_t i = 0; i < model->nodes.size() && held.bone < 0; ++i) {
                if (model->nodes[i].name == bone)
                    held.bone = static_cast<int>(i);
            }
            if (held.bone < 0) {
                khdays_log("characters: %s: its skeleton has no bone %s: the weapon at the base's %s stays where the "
                           "base's hand is%s",
                           character->identity, bone, game_name,
                           right ? " (weapon_bone in its description names the bone)" : "");
                continue;
            }
            if (at_rest.empty())
                at_rest = own_places(model->nodes, o.rest);
            if (right && character->has_weapon_turn) {
                // the bone's own axes, unscaled, turned (x, then y, then z)
                const auto *by = character->weapon_turn;
                held.fix = mul(inverse(s), turn_of({by[0], by[1], by[2]}));
            } else {
                // held as the base holds it: turned from the bone's axes at rest to the base node's at rest (the
                // weapon at the bone itself: the two rests' arms are not where each other's are)
                const Mat turn = axes_of(mul(inverse(at_rest[static_cast<std::size_t>(held.bone)]),
                                             rest[static_cast<std::size_t>(held.game_node)]));
                held.fix = mul(inverse(s), turn);
            }
            o.held.push_back(held);
        }
        std::string weapons;
        for (const OwnSkeleton::Held &h : o.held)
            weapons += (weapons.empty() ? ", its weapons on its bones " : ", ") +
                       model->nodes[static_cast<std::size_t>(h.bone)].name + " (the base's " +
                       model->node_names[static_cast<std::size_t>(h.game_node)] + ")";
        khdays_log("models: %s: %s's own skeleton (%zu nodes), its %d clips by the base's animations%s", name.c_str(),
                   character->identity, model->nodes.size(), character->action_count, weapons.c_str());
    }
}

// Says what was loaded, and with KHDAYS_TRACE_MODELS and the session log on, each joint, the node it
// follows, its turn from that node's pose, and each node's place at rest (a model that comes out wrong).
void log_loaded(const Model *model, const Loading &loading, std::size_t vertices, std::size_t triangles)
{
    const std::string &name = loading.name;
    const std::string &path = loading.path;
    const std::vector<Mat> &rest = loading.rest;
    const float k = loading.k;
    if (model->own_motion) {
        std::size_t scrolling = 0, framed = 0, sky = 0;
        for (const Mesh &mesh : model->meshes) {
            scrolling += mesh.scroll[0] != 0.0F || mesh.scroll[1] != 0.0F ? 1 : 0;
            framed += mesh.frames.empty() ? 0 : 1;
            sky += mesh.sky != 0 ? 1 : 0;
        }
        khdays_log("models: %s: its own animation: %zu moving parts' animations, %zu scrolling and %zu changing "
                   "textures, %zu sky meshes",
                   name.c_str(), model->animations.size(), scrolling, framed, sky);
    }
    std::size_t translucent = 0;
    for (const Mesh &mesh : model->meshes)
        translucent += mesh.translucent ? 1 : 0;
    std::fprintf(
        stderr,
        "models: %s drawn instead from %s (%zu meshes, %zu of them translucent, %zu vertices, %zu triangles, %zu joints%s)\n",
        name.c_str(), path.c_str(), model->meshes.size(), translucent, vertices, triangles, model->joints.size(),
        model->cull == 1   ? ", back faces culled"
        : model->cull == 2 ? ", both sides drawn"
                           : "");
    /* the world's materials in their formats (the report's line): BC1/BC3 the .kbc's blocks (hd_bc), PNG
     * the texels kept when there is no .kbc to take or its alpha would draw differently */
    std::fprintf(stderr, "models: %s: %d materials: %d BC1, %d BC3, %d PNG, %d with no texture\n", name.c_str(),
                 loading.materials_bc1 + loading.materials_bc3 + loading.materials_png + loading.materials_none,
                 loading.materials_bc1, loading.materials_bc3, loading.materials_png, loading.materials_none);
    khdays_log("models: %s: %d materials: %d BC1, %d BC3, %d PNG, %d with no texture", name.c_str(),
               loading.materials_bc1 + loading.materials_bc3 + loading.materials_png + loading.materials_none,
               loading.materials_bc1, loading.materials_bc3, loading.materials_png, loading.materials_none);
    if (tracing() && khdays_log_on()) {
        khdays_log("models: %s drawn instead from %s (%zu joints, %zu game nodes, scale %.3f)", name.c_str(),
                   path.c_str(), model->joints.size(), rest.size(), static_cast<double>(k));
        for (const Joint &joint : model->joints) {
            khdays_log(
                "models:   joint %s -> %s%s, %.0f degrees, head %.2f %.2f %.2f", joint.name.c_str(),
                joint.node >= 0 ? model->node_names[static_cast<std::size_t>(joint.node)].c_str() : "(its parent)",
                joint.exact ? " exactly" : "", static_cast<double>(joint.degrees), static_cast<double>(joint.head[0]),
                static_cast<double>(joint.head[1]), static_cast<double>(joint.head[2]));
        }
        for (std::size_t g = 0; g < rest.size(); ++g) {
            const Mat &w = rest[g];
            khdays_log("models:   node %zu %s (parent %d) at rest %.2f %.2f %.2f, scale %.3f %.3f %.3f", g,
                       model->node_names[g].c_str(), model->node_parent[g], static_cast<double>(w[12]),
                       static_cast<double>(w[13]), static_cast<double>(w[14]),
                       static_cast<double>(length({w[0], w[1], w[2]})), static_cast<double>(length({w[4], w[5], w[6]})),
                       static_cast<double>(length({w[8], w[9], w[10]})));
        }
    }
}
} // namespace

void build_cells(Mesh &mesh)
{
    mesh.cells.clear();
    mesh.cell_triangles.clear();
    const std::uint32_t triangles = static_cast<std::uint32_t>(mesh.indices.size() / 3);
    if (!mesh.boxed || triangles < 4 * Mesh::kChunkTriangles)
        return;
    // each triangle's centre, then the triangles split at the median of the longest side of their centres'
    // box, again and again, until a run holds at most kChunkTriangles: cells of neighbouring triangles
    std::vector<std::array<float, 3>> centre(triangles);
    for (std::uint32_t t = 0; t < triangles; ++t)
        for (std::size_t c = 0; c < 3; ++c)
            centre[t][c] = (mesh.vertices[mesh.indices[t * 3]].position[c] +
                            mesh.vertices[mesh.indices[t * 3 + 1]].position[c] +
                            mesh.vertices[mesh.indices[t * 3 + 2]].position[c]) /
                           3.0F;
    mesh.cell_triangles.resize(triangles);
    for (std::uint32_t t = 0; t < triangles; ++t)
        mesh.cell_triangles[t] = t;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> todo{{0, triangles}};
    while (!todo.empty()) {
        const auto [first, count] = todo.back();
        todo.pop_back();
        auto *at = mesh.cell_triangles.data() + first;
        if (count > Mesh::kChunkTriangles) {
            std::array<float, 3> lo{1e30F, 1e30F, 1e30F}, hi{-1e30F, -1e30F, -1e30F};
            for (std::uint32_t i = 0; i < count; ++i)
                for (std::size_t c = 0; c < 3; ++c) {
                    lo[c] = std::fmin(lo[c], centre[at[i]][c]);
                    hi[c] = std::fmax(hi[c], centre[at[i]][c]);
                }
            std::size_t axis = 0;
            for (std::size_t c = 1; c < 3; ++c)
                if (hi[c] - lo[c] > hi[axis] - lo[axis])
                    axis = c;
            const std::uint32_t half = count / 2;
            std::nth_element(at, at + half, at + count, [&](std::uint32_t a, std::uint32_t b) {
                return centre[a][axis] < centre[b][axis] || (centre[a][axis] == centre[b][axis] && a < b);
            });
            todo.push_back({first, half});
            todo.push_back({first + half, count - half});
            continue;
        }
        Mesh::Chunk cell;
        cell.first = first;
        cell.count = count;
        cell.low = cell.high = mesh.vertices[mesh.indices[at[0] * 3]].position;
        for (std::uint32_t i = 0; i < count; ++i)
            for (std::uint32_t k = 0; k < 3; ++k) {
                const auto &p = mesh.vertices[mesh.indices[at[i] * 3 + k]].position;
                for (std::size_t c = 0; c < 3; ++c) {
                    cell.low[c] = std::fmin(cell.low[c], p[c]);
                    cell.high[c] = std::fmax(cell.high[c], p[c]);
                }
            }
        mesh.cells.push_back(cell);
    }
}

bool imported(const std::string &path, const std::string &name)
{
    auto it = imports.find(path);
    if (it == imports.end()) {
        auto job = std::make_shared<Import>();
        job->path = path;
        job->name = name;
        it = imports.emplace(path, job).first;
#ifdef KHDAYS_SWITCH
        pthread_attr_t attr;
        auto *arg = new std::shared_ptr<Import>(job);
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 1024 * 1024); // the importers' parsers recurse
        const bool started = khdays_thread_run(&attr, import_main, arg) == 0;
        pthread_attr_destroy(&attr);
        if (!started) {
            delete arg;
            imports.erase(it);
            return true; /* no worker: load reads it at once */
        }
#else
        std::thread([job] { run_import(*job); }).detach();
#endif
    }
    return it->second->done.load(std::memory_order_acquire);
}

namespace {
using Clock = std::chrono::steady_clock;

// load's steps timed, told with its name when slow: what to make faster
struct Laps {
    Clock::time_point began = Clock::now(), step = began;
    std::string steps;
    void lap(const char *what)
    {
        const Clock::time_point now = Clock::now();
        char text[64];
        std::snprintf(text, sizeof(text), " %s %.1f", what, std::chrono::duration<double, std::milli>(now - step).count());
        steps += text;
        step = now;
    }
};

// Everything after the game's model and the mod's file are read: touches only the model, the log and the texture
// registry (which takes one adder at a time), so a worker can run it.
std::unique_ptr<Model> finish_load(std::unique_ptr<Model> model, Loading &loading, Laps &laps)
{
    const std::string &name = loading.name, &path = loading.path;
    read_settings(model.get(), loading);
    /* A file that draws nothing of its own: no meshes, no animation and bones.txt's `keep` naming no game
     * shape (a --dump-graphics export of a model the dump held no geometry in). Replacing the game's model
     * with nothing leaves the world's pieces out, so the game's own is drawn instead, as when the file
     * cannot be read: export the model again to replace it. */
#ifdef KHDAYS_SWITCH
    if (khdays_switch_empty_fallback() && loading.mod.model.meshes.empty() && loading.mod.animations.empty() &&
        loading.mod.texture_animations.empty() && loading.bones.keep.empty()) {
        std::fprintf(stderr, "models: %s has no meshes in it: export it again; the game's is drawn\n", path.c_str());
        khdays_log("models: %s has no meshes in it: export it again; the game's is drawn", path.c_str());
        return nullptr;
    }
#endif
    add_joints(model.get(), loading);
    // its secondary motion, cooked against the file's skeleton and skinned mesh before the meshes are taken
    {
        std::vector<Mat> inverse_binds;
        for (const Joint &joint : model->joints)
            inverse_binds.push_back(joint.inverse_bind);
        model->secondary =
            khdays::secondary::load_model_secondary(path, name, loading.mod, loading.placed, inverse_binds,
                                                    std::move(loading.cooked));
    }
    laps.lap("secondary");
    correct_rest_pose(model.get(), loading);
    set_character_joints(model.get(), loading);
    add_limbs(model.get(), loading);
    carry_attachments(model.get(), loading);
    place_joints(model.get(), loading);
    add_spine(model.get(), loading);
    set_cloth_game_shape(model.get(), loading);
    add_mesh_scales(model.get(), loading);
    add_twists(model.get(), loading);
    laps.lap("joints");
    const auto [vertices, triangles] = add_meshes(model.get(), loading);
    laps.lap("meshes");
    khdays::import_cache::Blocks().swap(loading.blocks); // registered: the bytes are copied, these not needed
    if (room_cache_on()) {
        char split[128];
        std::snprintf(split, sizeof(split), " (kbc %.1f, %d png %.1f, mips %.1f)", loading.kbc_ms,
                      loading.pngs_decoded, loading.png_ms, loading.mips_ms);
        laps.steps += split;
    }
    hide_vertices(model.get(), loading);
    order_sky_layers(*model);
    take_own_animation(model.get(), loading);
    log_loaded(model.get(), loading, vertices, triangles);
    set_rest_size(*model);
    resolve_cuffs(*model, loading.bones.cuffs, loading.bones.cuff_pose, name);
    laps.lap("pose");
    load_kh2_motions(*model, path, loading.mdlx.empty() ? nullptr : &loading.mdlx);
    laps.lap("motions");
    if (!model->held_name.empty() && std::none_of(model->joints.begin(), model->joints.end(),
                                                  [&](const Joint &j) { return j.name == model->held_name; }))
        khdays_log("models: %s: bones.txt's `held %s` names no joint of the model, so the weapon stays where the game "
                   "draws it; name the joint the weapon's mesh follows",
                   name.c_str(), model->held_name.c_str());
    /* mod_lod (settings.ini, default off): the skinned meshes simplified and the vertices no
     * triangle keeps compacted out (model_lod.cpp) -- here, after every step that reads the meshes
     * as authored (hide, cuffs, align, hands; they store positions, never a vertex number) and
     * before box_meshes, whose boxes must cover what is drawn. On the worker with the rest. */
    /* mod_weld (settings.ini, default off): byte-equal vertices merged first (lossless: every corner
     * keeps its bytes), so the LOD below and every per-vertex pass after see the welded mesh */
    if (mod_weld_on() != 0) {
        apply_mod_weld(*model, name);
        laps.lap("weld");
    }
    if (const int lod = mod_lod_percent(); lod > 0)
        apply_mod_lod(*model, name, lod);
#ifdef KHDAYS_SWITCH
    mark_layers(*model, name); // room_layers: after the weld and the LOD (the triangles as drawn)
#endif
    box_meshes(*model); // last: the meshes as they are drawn
    laps.lap("boxes");
    return model;
}

/* GPU skinning (host.h): each mesh's neutral vertices uploaded once, when its model is ready -- load()'s and
 * load_ahead's (a worker's build) alike. The layout is skin.comp's byte contract (port/shaders/skin.comp.hlsl)
 * -- kept true by these asserts. */
static void gpu_skin_register(const Model &model)
{
    static_assert(sizeof(khdays::assets::NeutralVertex) == 68, "skin.comp: NeutralVertex is 68 bytes");
    static_assert(offsetof(khdays::assets::NeutralVertex, position) == 0, "skin.comp: position at 0");
    static_assert(offsetof(khdays::assets::NeutralVertex, texcoord) == 12, "skin.comp: texcoord at 12");
    static_assert(offsetof(khdays::assets::NeutralVertex, color) == 20, "skin.comp: color at 20");
    static_assert(offsetof(khdays::assets::NeutralVertex, normal) == 24, "skin.comp: normal at 24");
    static_assert(offsetof(khdays::assets::NeutralVertex, joints) == 36, "skin.comp: joints at 36");
    static_assert(offsetof(khdays::assets::NeutralVertex, weights) == 52, "skin.comp: weights at 52");
    if (khdays_host_gpu_skinning() != 0) {
        for (const auto &mesh : model.meshes) {
            if (!khdays_host_gpu_skin_mesh(&mesh, mesh.vertices.data(), static_cast<int32_t>(mesh.vertices.size()),
                                           mesh.indices.data(), static_cast<int32_t>(mesh.indices.size() / 3U)))
                break; /* out of GPU room: this and the rest skin on the CPU as before */
        }
    }
}

// A model built on a worker (load_ahead), the game's own included.
struct Build {
    std::string name, path;
    std::unique_ptr<Model> model;
    std::unique_ptr<Loading> loading;
    std::string file; // the game's model's: read here too (names.cpp's reader is any thread's)
    bool has_file = false;
    u32 offset = 0;
    std::atomic<bool> done{false};
};
std::map<std::string, std::shared_ptr<Build>> builds; // the game's thread's alone

void run_build(Build &b)
{
    Laps laps;
    try {
        if (!read_game_model(b.model.get(), *b.loading, b.has_file ? b.file.c_str() : nullptr, b.offset)) {
            b.model.reset(); /* said there: the game's is drawn */
            b.loading.reset();
            b.done.store(true, std::memory_order_release);
            return;
        }
        laps.lap("the game's");
        import_file(b.path, b.loading->mod, b.loading->mdlx, b.loading->blocks);
        b.loading->cooked = khdays::secondary::cook_model_secondary(b.path, b.name, b.loading->mod);
        laps.lap("file");
        b.model = finish_load(std::move(b.model), *b.loading, laps);
    } catch (const std::exception &e) {
        khdays_log("models: %s cannot be read (%s): export it again; the game's is drawn", b.path.c_str(), e.what());
        b.model.reset();
    }
    b.loading.reset();
    if (b.model)
        khdays_log("models: %s built on a worker in %.0f ms (no hitch):%s", b.name.c_str(),
                   std::chrono::duration<double, std::milli>(Clock::now() - laps.began).count(), laps.steps.c_str());
    b.done.store(true, std::memory_order_release);
}

#ifdef KHDAYS_SWITCH
void *build_main(void *arg)
{
    std::unique_ptr<std::shared_ptr<Build>> job(static_cast<std::shared_ptr<Build> *>(arg));
    khdays_switch_sys_pin_shared(2, "a model's import");
    khdays_switch_sys_raise(-8, "a model's import");
    run_build(**job);
    return nullptr;
}
#endif
} // namespace

bool load_ahead(const std::string &key, const std::string &name, const std::string &path, const char *file, u32 offset,
                std::unique_ptr<Model> &out)
{
    auto it = builds.find(key);
    if (it == builds.end()) {
        auto job = std::make_shared<Build>();
        job->name = name;
        job->path = path;
        job->model = std::make_unique<Model>();
        job->model->name = name;
        job->model->path = path;
        job->loading.reset(new Loading{job->name, job->path});
        job->has_file = file != nullptr;
        job->file = file != nullptr ? file : "";
        job->offset = offset;
#ifdef KHDAYS_SWITCH
        pthread_attr_t attr;
        auto *arg = new std::shared_ptr<Build>(job);
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 2 * 1024 * 1024); // the importers' parsers recurse
        const bool started = khdays_thread_run(&attr, build_main, arg) == 0;
        pthread_attr_destroy(&attr);
        if (!started) {
            delete arg;
            out = load(name, path, file, offset); /* no worker: built at once */
            return true;
        }
#else
        std::thread([job] { run_build(*job); }).detach();
#endif
        builds.emplace(key, job);
        return false;
    }
    if (!it->second->done.load(std::memory_order_acquire))
        return false;
    out = std::move(it->second->model);
    builds.erase(it);
    if (out)
        gpu_skin_register(*out); /* the game's thread, as load()'s */
    return true;
}

bool building(const char *key)
{
    /* room_preload.cpp's question (the game's thread, as load_ahead's): whether a worker build is
     * running -- its own, or any at all when it must not add one to the game's own */
    if (key == nullptr)
        return !builds.empty();
    return builds.find(key) != builds.end();
}

std::size_t builds_running()
{
    return builds.size();
}

std::unique_ptr<Model> load(const std::string &name, const std::string &path, const char *file, u32 offset)
{
    const KhdaysPhaseScope timed(KHDAYS_PHASE_MODEL_LOAD); // KHDAYS_PROFILE (phases.h)
    Laps laps;
    auto model = std::make_unique<Model>();
    model->name = name;
    model->path = path;
    Loading loading{name, path};
    if (!read_game_model(model.get(), loading, file, offset))
        return nullptr;
    laps.lap("game");
    if (!read_mod_model(loading))
        return nullptr;
    laps.lap("file");
    model = finish_load(std::move(model), loading, laps);
    if (model)
        gpu_skin_register(*model);
    const double total = std::chrono::duration<double, std::milli>(Clock::now() - laps.began).count();
    if (total >= 100.0)
        khdays_log("models: %s loaded in %.0f ms:%s", name.c_str(), total, laps.steps.c_str());
    return model;
}

} // namespace khdays::model_parts
