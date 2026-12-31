# The Switch build: the same game as port/CMakeLists.txt builds for Windows, on libnx, as an
# NRO. The portable sources are compiled unchanged (a small windows.h and SDL3 shim stands in
# for what they ask of those libraries -- port/host/switch/include), and every Windows-only file
# of the PC build has its own counterpart under port/host/switch. Driven by scripts/build-switch.sh
# inside the devkitPro Docker image; cmake/toolchains/Switch.cmake picks the compilers.
cmake_minimum_required(VERSION 3.25)
project(khdays_switch C CXX ASM)

if(NOT NINTENDO_SWITCH)
    message(FATAL_ERROR "Use cmake/toolchains/Switch.cmake (scripts/build-switch.sh)")
endif()

set(KHDAYS_GEN "" CACHE PATH "Output directory of port/tools/prepare.py")
if(NOT EXISTS "${KHDAYS_GEN}/sources.cmake")
    message(FATAL_ERROR "KHDAYS_GEN does not hold prepare.py's output: ${KHDAYS_GEN}")
endif()
include("${KHDAYS_GEN}/sources.cmake")

set(DECOMP "${CMAKE_CURRENT_SOURCE_DIR}/../../external/khdays-decomp")

# The GCC __declspec mapping is force-included everywhere (portable and rewritten sources alike).
add_compile_options(
    $<$<OR:$<COMPILE_LANGUAGE:C>,$<COMPILE_LANGUAGE:CXX>>:-include${CMAKE_CURRENT_SOURCE_DIR}/../host/switch/include/khdays_gcc.h>)
add_compile_options(
    $<$<COMPILE_LANGUAGE:CXX>:-include${CMAKE_CURRENT_SOURCE_DIR}/../host/switch/include/khdays_gcc_cxx.h>)


# The C library's portable functions, not MSVC's _s versions of them.
add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
# GCC 15 defaults to C23, where `extern f();` takes NO arguments; the decompilation's rewritten
# sources (and MSVC /std:c17, which they are generated against) take unspecified ones.
add_compile_options($<$<COMPILE_LANGUAGE:C>:-std=gnu17>)
# GCC 14+ promotes advisory warnings to errors; the port's portable sources were written against
# MSVC, where the same are warnings. Both stay warnings here, as on the PC.
add_compile_options(-Wno-error=incompatible-pointer-types -Wno-error=int-conversion
    -Wno-error=implicit-function-declaration -Wno-error=return-mismatch)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# No CMAKE_POSITION_INDEPENDENT_CODE here. It appends -fPIC after the toolchain's -fPIE, and the last
# one given wins: the whole port was being compiled as shared-library code. With -mtp=soft (libnx's
# thread pointer, read through __aarch64_read_tp) GCC 15.2 then miscompiles every _Thread_local access:
# the address comes out as 2*TP + offset where libnx's local-exec sequence is TP + offset (two adds,
# :tprel_hi12: and :tprel_lo12_nc:). The first of the port's TLS users to run was the one-screen
# composer's khdays_gfx_pixel_cpu, and its store to 2*TP was the data abort that took the port down at
# boot on 24 Nov (crash report 01795511772). -fPIE alone, as cmake/toolchains/Switch.cmake compiles
# every target, is what the NRO link and libnx expect. host/switch/tls_probe.c holds one TLS access
# for the build to look at, and scripts/check-switch-tls.py reads the linked ELF (all the thread
# pointer's call sites, the probe's shape among them) before the NRO is packed.

# --- Third-party sources, the same releases the PC build pins (THIRD_PARTY_NOTICES.md) ---
include(FetchContent)
FetchContent_Declare(
    stb
    GIT_REPOSITORY https://github.com/nothings/stb.git
    GIT_TAG 2c980bb59875b0d32144a71867fbdebb2f77cd20
)
FetchContent_MakeAvailable(stb)
FetchContent_Declare(
    cgltf
    GIT_REPOSITORY https://github.com/jkuhlmann/cgltf.git
    GIT_TAG 85cd62382dfea638278962690cf515023f33ed00
    SOURCE_SUBDIR none
)
FetchContent_MakeAvailable(cgltf)
FetchContent_Declare(
    dr_libs
    GIT_REPOSITORY https://github.com/mackron/dr_libs.git
    GIT_TAG dfe8377631000664666519fdb83da193fd8037f4
    SOURCE_SUBDIR none
)
FetchContent_MakeAvailable(dr_libs)
FetchContent_Declare(
    pl_mpeg
    GIT_REPOSITORY https://github.com/phoboslab/pl_mpeg.git
    GIT_TAG c871f2be022ece7ef4f64230b4fb8e1fb9eb6023
    SOURCE_SUBDIR none
)
FetchContent_MakeAvailable(pl_mpeg)
FetchContent_Declare(
    lua
    URL https://www.lua.org/ftp/lua-5.4.9.tar.gz
    URL_HASH SHA256=2335b6c582a52654f94612bf10d2f4672805d05329aa6568b1d8cd9e5c6fb8e6
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR none
)
FetchContent_MakeAvailable(lua)
file(GLOB khdays_lua_sources "${lua_SOURCE_DIR}/src/*.c")
list(FILTER khdays_lua_sources EXCLUDE REGEX "/(lua|luac|liolib|ldblib|loadlib|linit)\\.c$")
add_library(khdays-lua STATIC ${khdays_lua_sources})
target_include_directories(khdays-lua PUBLIC "${lua_SOURCE_DIR}/src")
# ufbx, as it is: third-party, not held to the port's warnings.
include("${CMAKE_CURRENT_SOURCE_DIR}/../../assets/fetch_ufbx.cmake")
add_library(khdays-ufbx STATIC "${ufbx_SOURCE_DIR}/ufbx.c")
# meshoptimizer, as it is: third-party, not held to the port's warnings (the mod models' LOD,
# ../runtime/mods/model_lod.cpp; third_party/meshoptimizer/VENDOR.md).
add_library(khdays-meshopt STATIC
    ../../third_party/meshoptimizer/src/simplifier.cpp
    ../../third_party/meshoptimizer/src/vfetchoptimizer.cpp)

# --- The menu's font and the pads' button icons, embedded exactly as the PC build does ---
# ImGui's archive for the menu font only (its own build is the settings menu's, not the Switch's).
FetchContent_Declare(
    imgui
    URL https://github.com/ocornut/imgui/archive/refs/tags/v1.92.9b.tar.gz
    URL_HASH SHA256=21d8a0a565e85dce943e375db00812c2f3f0ab21f3f0f7964e364a63422d7f99
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SOURCE_SUBDIR none
)
FetchContent_MakeAvailable(imgui)


set(KHDAYS_MENU_FONT_DIR "${CMAKE_CURRENT_BINARY_DIR}/menu_font")
file(READ "${imgui_SOURCE_DIR}/misc/fonts/Roboto-Medium.ttf" menu_font_hex HEX)
string(LENGTH "${menu_font_hex}" menu_font_digits)
math(EXPR menu_font_size "${menu_font_digits} / 2")
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," menu_font_bytes "${menu_font_hex}")
string(REPEAT "0x[0-9a-f][0-9a-f]," 24 menu_font_line)
string(REGEX REPLACE "(${menu_font_line})" "\\1\n" menu_font_bytes "${menu_font_bytes}")
string(CONCAT menu_font_text "/* Generated from ImGui's misc/fonts/Roboto-Medium.ttf (Apache License 2.0,
"
              " * THIRD_PARTY_NOTICES.md); the settings menu's font, which the HD text draws. */\n"
              "static const unsigned char khdays_menu_font[${menu_font_size}] = {\n${menu_font_bytes}\n};\n")
if(EXISTS "${KHDAYS_MENU_FONT_DIR}/menu_font.h")
    file(READ "${KHDAYS_MENU_FONT_DIR}/menu_font.h" menu_font_old)
else()
    set(menu_font_old "")
endif()
if(NOT menu_font_old STREQUAL menu_font_text)
    file(WRITE "${KHDAYS_MENU_FONT_DIR}/menu_font.h" "${menu_font_text}")
endif()
# The gamepads' button icons: Kenney's Input Prompts 1.5, CC0 (THIRD_PARTY_NOTICES.md), the
# 128-pixel PNGs the port's HD text names its buttons by, embedded as the font is.
set(KHDAYS_PAD_ICONS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../resources/input_prompts")
set(KHDAYS_PAD_ICONS
    "Xbox Series:xbox_button_color_a" "Xbox Series:xbox_button_color_b" "Xbox Series:xbox_button_color_x"
    "Xbox Series:xbox_button_color_y" "Xbox Series:xbox_lb" "Xbox Series:xbox_rb" "Xbox Series:xbox_lt"
    "Xbox Series:xbox_rt" "Xbox Series:xbox_stick_l" "Xbox Series:xbox_stick_r" "Xbox Series:xbox_stick_l_press"
    "Xbox Series:xbox_stick_r_press" "Xbox Series:xbox_dpad_none" "Xbox Series:xbox_dpad_up"
    "Xbox Series:xbox_dpad_down" "Xbox Series:xbox_dpad_left" "Xbox Series:xbox_dpad_right"
    "Xbox Series:xbox_dpad_horizontal" "Xbox Series:xbox_dpad_vertical"
    "Xbox Series:xbox_button_view" "Xbox Series:xbox_button_menu" "Xbox Series:xbox_guide"
    "Xbox Series:xbox_button_share"
    "Nintendo Switch:switch_button_a" "Nintendo Switch:switch_button_b" "Nintendo Switch:switch_button_x"
    "Nintendo Switch:switch_button_y" "Nintendo Switch:switch_button_l" "Nintendo Switch:switch_button_r"
    "Nintendo Switch:switch_button_zl" "Nintendo Switch:switch_button_zr" "Nintendo Switch:switch_stick_l"
    "Nintendo Switch:switch_stick_r" "Nintendo Switch:switch_stick_l_press" "Nintendo Switch:switch_stick_r_press"
    "Nintendo Switch:switch_dpad_none" "Nintendo Switch:switch_dpad_up" "Nintendo Switch:switch_dpad_down"
    "Nintendo Switch:switch_dpad_left" "Nintendo Switch:switch_dpad_right" "Nintendo Switch:switch_dpad_horizontal"
    "Nintendo Switch:switch_dpad_vertical" "Nintendo Switch:switch_button_plus"
    "Nintendo Switch:switch_button_minus" "Nintendo Switch:switch_button_home"
    "Nintendo Switch:controller_switch_pro")
# the Switch's sticks with a way marked, for the field's prompts in the HD fonts' text
# (ui/button_icons.c stick_icon); the NRO keeps the Switch family's own, the console's
foreach(way up down left right horizontal vertical)
    list(APPEND KHDAYS_PAD_ICONS "Nintendo Switch:switch_stick_l_${way}" "Nintendo Switch:switch_stick_r_${way}")
endforeach()
string(CONCAT pad_icons_text "/* Generated by port/switch/CMakeLists.txt from Kenney's Input Prompts 1.5 (CC0,\n"
              " * THIRD_PARTY_NOTICES.md). */\n")
set(pad_icons_table "")
set(pad_icon_n 0)
foreach(icon IN LISTS KHDAYS_PAD_ICONS)
    string(FIND "${icon}" ":" colon)
    string(SUBSTRING "${icon}" 0 ${colon} icon_folder)
    math(EXPR colon "${colon} + 1")
    string(SUBSTRING "${icon}" ${colon} -1 icon_name)
    set(icon_file "${KHDAYS_PAD_ICONS_DIR}/${icon_folder}/Double/${icon_name}.png")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${icon_file}")
    file(READ "${icon_file}" icon_hex HEX)
    string(LENGTH "${icon_hex}" icon_digits)
    math(EXPR icon_size "${icon_digits} / 2")
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," icon_bytes "${icon_hex}")
    string(REGEX REPLACE "(${menu_font_line})" "\\1\n" icon_bytes "${icon_bytes}")
    string(APPEND pad_icons_text "static const unsigned char pad_icon_${pad_icon_n}[${icon_size}] = {\n${icon_bytes}\n};\n")
    string(APPEND pad_icons_table "    {\"${icon_name}\", pad_icon_${pad_icon_n}, ${icon_size}},\n")
    math(EXPR pad_icon_n "${pad_icon_n} + 1")
endforeach()
string(APPEND pad_icons_text "static const struct { const char *name; const unsigned char *png; unsigned size; } "
              "khdays_pad_icons[${pad_icon_n}] = {\n${pad_icons_table}};\n")
if(EXISTS "${KHDAYS_MENU_FONT_DIR}/pad_icons.h")
    file(READ "${KHDAYS_MENU_FONT_DIR}/pad_icons.h" pad_icons_old)
else()
    set(pad_icons_old "")
endif()
if(NOT pad_icons_old STREQUAL pad_icons_text)
    file(WRITE "${KHDAYS_MENU_FONT_DIR}/pad_icons.h" "${pad_icons_text}")
endif()

# The port's own texts embedded as bytes (the PC build's khdays_embed_text, unchanged).
function(khdays_embed_text name file)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${file}")
    file(READ "${file}" hex HEX)
    string(LENGTH "${hex}" digits)
    math(EXPR size "${digits} / 2")
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
    file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${name}.c" CONTENT
"/* Generated by port/switch/CMakeLists.txt from ${file}. */
const unsigned char khdays_${name}[] = {${bytes} 0};
const unsigned int khdays_${name}_size = ${size}u;
")
endfunction()
set(PORT "${CMAKE_CURRENT_SOURCE_DIR}/..")
khdays_embed_text(compositions_port "${PORT}/ui/compositions/port_days.txt")
khdays_embed_text(scenes_port "${PORT}/movies/hd_scenes.txt")
khdays_embed_text(stop_magic_text "${PORT}/runtime/battle/stop_magic.txt")

# No mods' plugins built in by default (the PC build's KHDAYS_STATIC_PLUGINS, as it stands here).
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/static_plugins.c" CONTENT
"/* Generated by port/switch/CMakeLists.txt: the mods' native plugins built in. */
#include <kh/kh_mod.h>

typedef struct KhdaysStaticPlugin {
    const char *mod_id;
    KhPluginQuery query;
} KhdaysStaticPlugin;

const KhdaysStaticPlugin khdays_static_plugins[] = {
    {0, 0}};
const int khdays_static_plugin_count = 0;
" @ONLY)

# --- The present's shaders, compiled with uam (deko3d's) at build time ---
set(DKSH_DIR "${CMAKE_CURRENT_BINARY_DIR}/dksh")
file(MAKE_DIRECTORY "${DKSH_DIR}")
# One uam at a time (JOB_POOLS/JOB_POOL, honoured by the Ninja generator, ignored by the rest): a
# compose's compile peaks past 5 GB of RSS (measured on compose2d_split_hoists), so two at once run
# the devkitA64 container out of memory and die with no message -- every full build lost shaders to
# that. Serial: a full shader set takes its minutes, but it completes.
set_property(GLOBAL PROPERTY JOB_POOLS dksh=1)
add_custom_command(
    OUTPUT "${DKSH_DIR}/present.vert.dksh" "${DKSH_DIR}/present_vert_dksh.h"
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/../../scripts/gen-dksh.py"
            --input "${CMAKE_CURRENT_SOURCE_DIR}/shaders/present.vert.glsl"
            --stage vert --output "${DKSH_DIR}/present.vert.dksh"
            --header "${DKSH_DIR}/present_vert_dksh.h"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/present.vert.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/../../scripts/gen-dksh.py"
    JOB_POOL dksh
    COMMENT "dksh: present.vert")
add_custom_command(
    OUTPUT "${DKSH_DIR}/present.frag.dksh" "${DKSH_DIR}/present_frag_dksh.h"
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/../../scripts/gen-dksh.py"
            --input "${CMAKE_CURRENT_SOURCE_DIR}/shaders/present.frag.glsl"
            --stage frag --output "${DKSH_DIR}/present.frag.dksh"
            --header "${DKSH_DIR}/present_frag_dksh.h"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/present.frag.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/../../scripts/gen-dksh.py"
    JOB_POOL dksh
    COMMENT "dksh: present.frag")
add_custom_command(
    OUTPUT "${DKSH_DIR}/present_easu.frag.dksh" "${DKSH_DIR}/present_easu_frag_dksh.h"
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/../../scripts/gen-dksh.py"
            --input "${CMAKE_CURRENT_SOURCE_DIR}/shaders/present_easu.frag.glsl"
            --stage frag --output "${DKSH_DIR}/present_easu.frag.dksh"
            --header "${DKSH_DIR}/present_easu_frag_dksh.h"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/present_easu.frag.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/../../scripts/gen-dksh.py"
    JOB_POOL dksh
    COMMENT "dksh: present_easu.frag")
add_custom_command(
    OUTPUT "${DKSH_DIR}/present_fsr_mask.frag.dksh" "${DKSH_DIR}/present_fsr_mask_frag_dksh.h"
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/../../scripts/gen-dksh.py"
            --input "${CMAKE_CURRENT_SOURCE_DIR}/shaders/present_fsr_mask.frag.glsl"
            --stage frag --output "${DKSH_DIR}/present_fsr_mask.frag.dksh"
            --header "${DKSH_DIR}/present_fsr_mask_frag_dksh.h"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/present_fsr_mask.frag.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/../../scripts/gen-dksh.py"
    JOB_POOL dksh
    COMMENT "dksh: present_fsr_mask.frag")
add_custom_command(
    OUTPUT "${DKSH_DIR}/present_movie.frag.dksh" "${DKSH_DIR}/present_movie_frag_dksh.h"
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/../../scripts/gen-dksh.py"
            --input "${CMAKE_CURRENT_SOURCE_DIR}/shaders/present_movie.frag.glsl"
            --stage frag --output "${DKSH_DIR}/present_movie.frag.dksh"
            --header "${DKSH_DIR}/present_movie_frag_dksh.h"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/present_movie.frag.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/../../scripts/gen-dksh.py"
    JOB_POOL dksh
    COMMENT "dksh: present_movie.frag")
# The overlay screens' pair (screens_deko3d.cpp): a quad in clip space, its texture place and its
# modulated colour, the blend state bound per draw by the facade.
add_custom_command(
    OUTPUT "${DKSH_DIR}/overlay.vert.dksh" "${DKSH_DIR}/overlay_vert_dksh.h"
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/../../scripts/gen-dksh.py"
            --input "${CMAKE_CURRENT_SOURCE_DIR}/shaders/overlay.vert.glsl"
            --stage vert --output "${DKSH_DIR}/overlay.vert.dksh"
            --header "${DKSH_DIR}/overlay_vert_dksh.h"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/overlay.vert.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/../../scripts/gen-dksh.py"
    JOB_POOL dksh
    COMMENT "dksh: overlay.vert")
add_custom_command(
    OUTPUT "${DKSH_DIR}/overlay.frag.dksh" "${DKSH_DIR}/overlay_frag_dksh.h"
    COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/../../scripts/gen-dksh.py"
            --input "${CMAKE_CURRENT_SOURCE_DIR}/shaders/overlay.frag.glsl"
            --stage frag --output "${DKSH_DIR}/overlay.frag.dksh"
            --header "${DKSH_DIR}/overlay_frag_dksh.h"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/overlay.frag.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/../../scripts/gen-dksh.py"
    JOB_POOL dksh
    COMMENT "dksh: overlay.frag")
# The 3D and the 2D on the GPU (raster3d_deko3d.c, native3d_deko3d.c, compose2d_deko3d.c): the PC's HLSL made
# GLSL by scripts/gen-switch-compute.py (committed: the build needs only uam), finish3d.comp.glsl its own
set(KHDAYS_GPU_SHADERS raster3d.comp marks3d.comp finish3d.comp compose2d.comp compose2d_tex.comp compose2d_noel.comp compose2d_noel_tex.comp compose2d_plain.comp compose2d_split.comp compose2d_split_tex.comp compose2d_split_rows.comp compose2d_split_rows_tex.comp compose2d_split_hoists.comp compose2d_split_hoists_tex.comp compose2d_split_hoists_rows.comp compose2d_split_hoists_rows_tex.comp compose2d_split_empty.comp onescreen.comp onescreen_lean.comp onescreen_walk.comp onescreen_rest.comp onescreen_lean_na.comp onescreen_walk_na.comp onescreen_rest_na.comp onescreen_ovrec.comp onescreen_ovrep.comp onescreen_piece.comp kh2_sequence.comp native3d_pack.comp native3d_pack_lean.comp native3d_pack_dyn.comp native3d_pack_dyn_easu.comp native3d_pack_dyn_sharp.comp native3d.vert
    native3d.frag native3d_z.frag native3d_tex.frag native3d_tex_z.frag native3d_fast.frag native3d_fast_z.frag native3d_floor.frag native3d_floor_z.frag native3d_notex.frag native3d_notex_z.frag native3d_ds.frag native3d_ds_z.frag native3d_early_z.frag native3d_hd.vert native3d_hd.frag native3d_hd_early.frag native3d_hd_plain.frag native3d_hd_plain_early.frag native3d_ds_slim.frag native3d_ds_slim_early.frag native3d_ds_lean.frag native3d_ds_lean_early.frag native3d_ds_lean_rr.frag native3d_ds_lean_rr_early.frag native3d_ds_lean_cc.frag native3d_ds_lean_cc_early.frag native3d_ds_decode.comp native3d_rear.vert native3d_rear.frag native3d_hd_hw.vert native3d_hd_hw.frag native3d_hd_hw_early.frag native3d_hd_hw_whole_early.frag native3d_hd_hw_lean.frag native3d_hd_hw_lean_early.frag native3d_hd_hw_whole_lean_early.frag native3d_depth_only_early.frag
    quads2d.vert quads2d.frag quads2d_fix.comp quads2d_band_clear.comp
    raster2d_probe.vert raster2d_probe.frag
    raster2d.comp raster2d_gather.comp
    picquad.vert picquad.frag
    picquads.vert picquads.frag picquads_bright.comp
    gl2d_layer.vert gl2d_text.frag gl2d_affine.frag gl2d_elements.vert gl2d_elements.frag gl2d_3d.frag
    gl2d_sprites.vert gl2d_sprites.frag gl2d_store.comp gl2d_stack.comp gl2d_clear.vert gl2d_clear.frag
    skin.comp skin_lean.comp skin_fast.comp)
set(KHDAYS_GPU_DKSH)
# The shared-text includes (gen-dksh.py resolves #include textually): a shared file's edit must
# rebuild its includers' .dksh -- or the shared model (picquads_math/rect.glsl) and the shipped
# shader drift silently and the CPU test passes what the GPU no longer draws
set(KHDAYS_GPU_DKSH_DEPS_picquads_vert "${CMAKE_CURRENT_SOURCE_DIR}/shaders/picquads_rect.glsl")
set(KHDAYS_GPU_DKSH_DEPS_picquads_frag "${CMAKE_CURRENT_SOURCE_DIR}/shaders/picquads_math.glsl")
foreach(shader ${KHDAYS_GPU_SHADERS})
    string(REPLACE "." ";" parts "${shader}")
    list(GET parts 0 name)
    list(GET parts 1 stage)
    add_custom_command(
        OUTPUT "${DKSH_DIR}/${shader}.dksh" "${DKSH_DIR}/${name}_${stage}_dksh.h"
        COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/../../scripts/gen-dksh.py"
                --input "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${shader}.glsl"
                --stage ${stage} --output "${DKSH_DIR}/${shader}.dksh"
                --header "${DKSH_DIR}/${name}_${stage}_dksh.h"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${shader}.glsl"
                "${CMAKE_CURRENT_SOURCE_DIR}/../../scripts/gen-dksh.py"
                ${KHDAYS_GPU_DKSH_DEPS_${name}_${stage}}
        JOB_POOL dksh
        COMMENT "dksh: ${shader}")
    list(APPEND KHDAYS_GPU_DKSH "${DKSH_DIR}/${shader}.dksh")
endforeach()
add_custom_target(khdays-dksh DEPENDS
    "${DKSH_DIR}/present.vert.dksh" "${DKSH_DIR}/present.frag.dksh" "${DKSH_DIR}/present_easu.frag.dksh"
    "${DKSH_DIR}/present_fsr_mask.frag.dksh"
    "${DKSH_DIR}/present_movie.frag.dksh"
    "${DKSH_DIR}/overlay.vert.dksh" "${DKSH_DIR}/overlay.frag.dksh" ${KHDAYS_GPU_DKSH})

# --- The libraries, as the PC build shapes them (port/CMakeLists.txt), portable as they are ---
add_library(khdays-gpu STATIC ../gpu/gpu2d.c ../gpu/gpu3d.c ../gpu/texdecode.c ../gpu/vram_map.c)
add_library(khdays-sound STATIC
    ../sound/archive.c ../sound/bus.c ../sound/categories.c ../sound/channels.c
    ../sound/mix_ds.c ../sound/mix_pc.c ../sound/render.c ../sound/replace.c
    ../sound/snd7_alarm.c ../sound/snd7_bank.c ../sound/snd7_channel.c ../sound/snd7_command.c
    ../sound/snd7_driver.c ../sound/snd7_hw.c ../sound/snd7_os.c ../sound/snd7_seq.c
    ../sound/snd7_tables.c ../sound/stream_reader.c ../sound/third_party_decoders.c)
target_include_directories(khdays-sound PRIVATE "${stb_SOURCE_DIR}" "${dr_libs_SOURCE_DIR}")
add_library(khdays-hud-settings STATIC ../host/app/hud_settings.c)
target_include_directories(khdays-hud-settings SYSTEM PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/../host/switch/include")
add_library(khdays-gfx STATIC
    ../gfx/compose_cpu.c ../gfx/describe.c ../gfx/character_shadow.c
    ../gfx/g3d_geometry.c ../gfx/g3d_interp.c ../gfx/mips.c
    ../runtime/core/phases.c)
target_link_libraries(khdays-gfx PUBLIC khdays-hud-settings)
add_library(khdays-kh2-sequence STATIC
    ../../assets/src/kh2_bar.cpp ../assets/src/kh2_sequence.cpp ../assets/src/dds.cpp
    ../../assets/src/image.cpp ../gfx/kh2_sequence.cpp ../host/render/kh2_sequence_asset.cpp
    ../../assets/src/kh2_effect.cpp)
target_include_directories(khdays-kh2-sequence PUBLIC ../../assets/include)
target_include_directories(khdays-kh2-sequence PRIVATE "${stb_SOURCE_DIR}")
add_library(khdays-kh2-ai STATIC
    ../../assets/src/kh2_ai.cpp
    ../runtime/kh2_enemies/actor.cpp ../runtime/kh2_enemies/calls.cpp ../runtime/kh2_enemies/kinds.cpp
    ../runtime/kh2_enemies/lights.cpp ../runtime/kh2_enemies/patterns.cpp ../runtime/kh2_enemies/tools.cpp)
target_include_directories(khdays-kh2-ai PUBLIC ../../assets/include)
add_library(khdays-flat-json STATIC ../ui/flat_json.cpp)
add_library(khdays-kh2-gauge STATIC ../ui/kh2_hp_gauge.cpp ../ui/kh2_hp_config.cpp ../ui/kh2_enemy_gauge.cpp)
target_link_libraries(khdays-kh2-gauge PUBLIC khdays-kh2-sequence khdays-hud-settings khdays-flat-json)
add_library(khdays-kh2-portrait STATIC ../ui/kh2_portrait.cpp)
target_link_libraries(khdays-kh2-portrait PUBLIC khdays-kh2-sequence khdays-flat-json)

# The game itself: every source the DS build links and the HAL, rewritten with every pointer a
# reference, at the DS's own struct layout (mwcc's /Zp4: -fpack-struct=4) and warnings off.
add_library(khdays-game OBJECT ${KHDAYS_REWRITTEN})
target_include_directories(khdays-game PRIVATE "${PORT}/compat" "${KHDAYS_GEN}")
# -fpack-struct=4: mwcc's /Zp4 layout the rewritten data relies on. GCC 14+ promotes MSVC's
# advisory warnings to errors -- an implicit declaration (C4013, resolved by the linker) and a
# pointer/integer conversion (the rewrite's references ARE integers): both are the rewritten
# game's own rules, kept as MSVC kept them.
target_compile_options(khdays-game PRIVATE -fpack-struct=4 -w
    -Wno-error=implicit-function-declaration -Wno-error=int-conversion
    -Wno-error=incompatible-pointer-types -Wno-error=discarded-qualifiers
    -Wno-error=implicit-int -Wno-error=return-mismatch)

# The MobiClip frame decoder as the decomp reconstructed it in portable C++.
set(MOBICLIP_PORTABLE "${DECOMP}/libs/mobiclip/video/portable")
add_library(khdays-mobiclip OBJECT
    "${MOBICLIP_PORTABLE}/mobiclip_frame_core.cpp"
    "${MOBICLIP_PORTABLE}/mobiclip_reference.cpp")
target_include_directories(khdays-mobiclip PRIVATE "${MOBICLIP_PORTABLE}")

# --- lsfg-deko3d (third_party/lsfg-deko3d, GPL-3.0-or-later, VENDOR.md): the frame-generation flow's
# runtime, behind KHDAYS_FRAME_GEN (off by default: the default build neither compiles nor links any of
# it). Only the runtime subset builds here -- cache_load/bindings/layout/schedule and their std-only
# common files (spirv_module with them: shader_set reads its capability tables, std-only itself); the
# DLL->cache host tools (compile_uam, translate, prepare) need SPIRV-Cross/uam and stay out of the
# NRO. The compiled shader cache is the player's own, read from
# sdmc:/switch/khdays/lsfg/Cache/ at runtime like the ROM; nothing of it is committed. ---
option(KHDAYS_FRAME_GEN "frame generation with the vendored lsfg-deko3d (needs its SD cache)" OFF)
if(KHDAYS_FRAME_GEN)
    set(LSFG_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/lsfg-deko3d")
    add_library(khdays-lsfg STATIC
        "${LSFG_DIR}/src/binding.cpp"
        "${LSFG_DIR}/src/cache_format.cpp"
        "${LSFG_DIR}/src/cache_load.cpp"
        "${LSFG_DIR}/src/cache_store.cpp"
        "${LSFG_DIR}/src/dksh.cpp"
        "${LSFG_DIR}/src/error.cpp"
        "${LSFG_DIR}/src/image_graph.cpp"
        "${LSFG_DIR}/src/layout.cpp"
        "${LSFG_DIR}/src/pe_resources.cpp"
        "${LSFG_DIR}/src/schedule.cpp"
        "${LSFG_DIR}/src/sha256.cpp"
        "${LSFG_DIR}/src/shader_set.cpp"
        "${LSFG_DIR}/src/spirv_module.cpp")
    target_include_directories(khdays-lsfg PUBLIC "${LSFG_DIR}/include")
endif()

# --- The NRO's own sources: the PC build's khdays-native list, minus what Windows had and the
# Switch replaces (port/host/switch), plus the Switch's own host files. ---
add_executable(khdays_nro
    $<TARGET_OBJECTS:khdays-game>
    $<TARGET_OBJECTS:khdays-mobiclip>
    # runtime: the DS's hardware and firmware, the port's own game side
    ../runtime/core/arm7.c
    ../runtime/core/savequeue.c
    ../runtime/core/pxi.c
    ../runtime/core/boot.c
    ../runtime/core/card.c
    ../runtime/core/data_init.c
    ../runtime/core/clock.c
    ../runtime/input/controls_hooks.c
    ../runtime/input/walk.c
    ../runtime/input/input.c
    ../runtime/input/analog.c
    ../runtime/input/sequencers.c
    ../runtime/camera/kh2_camera.c
    ../runtime/camera/kh2_camera_hooks.c
    ../runtime/display/capture_copy.c
    ../runtime/display/character_shadows.c
    ../runtime/display/display.c
    ../runtime/display/field_wipe.c
    ../runtime/rooms/room_line.c
    ../runtime/display/frame_package.c
    ../runtime/display/gfx_check.c
    ../runtime/display/texture_banks.c
    ../runtime/core/events.c
    ../runtime/core/split.c
    ../runtime/core/thread_reap.c
    ../runtime/core/language.c
    ../runtime/menus/newgame.c
    ../runtime/menus/language_menu.c
    ../runtime/menus/logo_skip.c
    ../runtime/menus/saveslots.c
    ../runtime/core/sha1.c
    ../runtime/menus/autosave.c
    ../runtime/menus/savelist.c
    ../runtime/menus/saveworld.c
    ../runtime/menus/cinelist.c
    ../runtime/menus/daycard.c
    ../runtime/net/roomlist.c
    ../runtime/net/net_session.c
    ../runtime/net/mp_predict.c
    ../runtime/net/msg_overflow.c
    ../runtime/menus/charselect.c
    ../runtime/menus/select_pages.c
    ../runtime/menus/camp.c
    ../runtime/menus/shop.c
    ../runtime/menus/enemy_viewer.c
    ../runtime/menus/retry.c
    ../runtime/menus/mission_start.c
    ../runtime/scripts/scripts.c
    ../runtime/scripts/sandbox.c
    ../runtime/scripts/manifest.c
    ../runtime/scripts/order.c
    ../runtime/scripts/folders.cpp
    ../runtime/mods/list.c
    ../runtime/mods/days.c
    ../runtime/mods/zip_read.c
    ../runtime/scripts/mods_log.c
    ../runtime/scripts/api_events.c
    ../runtime/scripts/api_mod.c
    ../runtime/scripts/api_state.c
    ../runtime/scripts/api_menus.c
    ../runtime/scripts/api_actions.c
    ../runtime/scripts/api_v2.c
    ../runtime/scripts/api_enemies.c
    ../runtime/scripts/api_run.c
    ../runtime/scripts/api_screens.c
    ../runtime/scripts/api_deck.c
    ../runtime/scripts/api_time.c
    ../runtime/scripts/api_memory.c
    ../runtime/scripts/screens.c
    ../runtime/scripts/game_link.c
    ../runtime/scripts/deck_link.c
    ../runtime/scripts/time_link.c
    ../runtime/scripts/enemies_link.c
    ../runtime/scripts/enemy_names.c
    ../runtime/battle/stop_data.c
    ../runtime/battle/stop_hold.c
    ../runtime/battle/stop_magic.c
    ../runtime/missions/registry.c
    ../runtime/missions/field_store.c
    ../runtime/missions/save_part.c
    ../runtime/missions/tables.c
    ../runtime/missions/worlds.c
    ../runtime/missions/room.c
    ../runtime/battle/enemy_updates.c
    ../runtime/rooms/slots.c
    ../runtime/rooms/added.cpp
    ../runtime/missions/missions.c
    ../runtime/characters/registry.c
    ../runtime/characters/rules.c
    ../runtime/characters/stats.c
    ../runtime/characters/forms.c
    ../runtime/characters/characters.c
    ../runtime/characters/moveset.c
    ../runtime/characters/packed.cpp
    ../runtime/plugins/plugins.c
    ../runtime/plugins/interfaces.c
    ../runtime/plugins/engine.c
    ../runtime/plugins/actors.c
    ../runtime/plugins/characters.c
    ../runtime/plugins/combat.c
    ../runtime/plugins/input.c
    ../runtime/plugins/parameters.c
    ../runtime/missions/build.cpp
    ../../studio/core/missions/mission_build.cpp
    ../../studio/core/missions/missions.cpp
    ../../studio/core/missions/mission_db.cpp
    ../../studio/core/missions/command_names.cpp
    ../../studio/core/files/containers.cpp
    ../../studio/core/files/lz.cpp
    ../../studio/core/files/paths.cpp
    ../runtime/core/sha256.c
    ../runtime/core/io_regs.c
    ../runtime/core/threads.c
    ../runtime/core/window.c
    ../runtime/core/game_heap.c
    ../runtime/core/overlays.c
    ../runtime/core/rom.cpp
    ../runtime/core/file_cache.c
    ../runtime/core/memory_regions.c
    ../runtime/core/unpack_cache.c
    ../runtime/core/ram_preload.c
    ../runtime/core/load_freeze.c
    ../runtime/core/text_patches.cpp
    ../runtime/core/runtime.c
    ../runtime/core/origin.c
    ../runtime/core/files.c
    ../runtime/core/session_log.c
    ../runtime/core/vram.c
    ../runtime/core/tex_upload.c
    ../runtime/core/start.c
    ../runtime/sound/sound.c
    ../runtime/sound/sound_bridge.c
    ../runtime/sound/sound_dump.c
    ../runtime/sound/sound_mods.c
    ../runtime/sound/sound_shots.c
    ../runtime/sound/room_place.c
    ../runtime/movies/video.c
    ../runtime/movies/video_mod.c
    ../runtime/movies/movie_hd.c
    ../runtime/movies/scene_trace.c
    ../runtime/movies/scene_map.c
    ../runtime/movies/scenes.c
    ../runtime/mods/names.cpp
    ../runtime/mods/fonts.cpp
    ../runtime/mods/font_raster.cpp
    ../runtime/mods/font_runtime.cpp
    ../runtime/mods/textures.c
    ../runtime/mods/installed.c
    ../runtime/mods/models.cpp
    ../runtime/mods/room_preload.cpp
    ../runtime/mods/model_load.cpp
    ../runtime/mods/decode_ahead.cpp    # DECODE_AHEAD: the HD replacement PNGs decoded at a texture file's load
    ../runtime/mods/import_cache.cpp    # ... its file's import kept beside it (room_cache)
    ../runtime/mods/model_lod.cpp       # ... its skinned meshes simplified (mod_lod, khdays-meshopt)
    ../runtime/mods/model_bones.cpp
    ../runtime/mods/model_kh2_motions.cpp
    ../runtime/mods/model_own_skeleton.cpp
    ../runtime/mods/model_hands.cpp
    ../runtime/mods/room_animation.cpp
    ../runtime/mods/face.cpp
    ../runtime/mods/model_stance.cpp
    ../runtime/mods/kh2_corridors.cpp
    ../runtime/mods/kh2_fx_draw.cpp
    ../runtime/mods/hd_title_animations.cpp
    ../runtime/kh2_enemies/shell/tick.cpp
    ../runtime/kh2_enemies/shell/files.cpp
    ../runtime/kh2_enemies/shell/field.cpp
    ../runtime/kh2_enemies/shell/enemies.cpp
    ../runtime/kh2_enemies/shell/attacks.cpp
    ../runtime/kh2_enemies/shell/health.cpp
    ../runtime/kh2_enemies/shell/held.cpp
    ../runtime/kh2_enemies/shell/commands.cpp
    ../runtime/kh2_enemies/shell/events.cpp
    ../runtime/kh2_enemies/shell/party.cpp
    ../runtime/kh2_enemies/shell/laser_dome.cpp
    ../runtime/kh2_enemies/shell/capture.cpp
    ../runtime/kh2_enemies/shell/draw.cpp
    ../runtime/kh2_enemies/shell/texts.cpp
    ../runtime/kh2_enemies/shell/mission.cpp
    ../runtime/kh2_enemies/shell_days.c
    ../runtime/mods/secondary/config.cpp
    ../runtime/mods/secondary/rig.cpp
    ../runtime/mods/secondary/collision.cpp
    ../runtime/mods/secondary/solver.cpp
    ../runtime/mods/secondary/actor.cpp
    ../runtime/mods/secondary/days_environment.cpp
    ../runtime/mods/secondary/model_link.cpp
    ../runtime/mods/tiles2d.c
    ../runtime/mods/sheets_ahead.c
    ../runtime/mods/sheet_colours.c
    ../runtime/scripts/queue.c
    ../runtime/scripts/view.c
    ../runtime/plugins/shown.c
    ../host/render/two_screens.c
    ../host/render/onescreen.c
    ../host/render/onescreen_images.c
    ../host/render/png_io.c
    ../host/screens/ui_font.cpp
    ../host/screens/ui_text.c
    # host/screens' port's own screens, drawn natively on deko3d (screens_deko3d.cpp's SDL
    # facade records into the present's list): the PC's window.c "redraw" overlay block, the
    # same sources the PC builds (port/CMakeLists.txt). khdays_gfx_render_shop stays a stub
    # (host_stubs.c): the PC composes the shop's DS screens with HD tiles on its SDL GPU.
    ../host/switch/screens_deko3d.cpp
    ../host/screens/layout_screen.c
    ../host/screens/save_screen.c
    ../host/screens/cine_screen.c
    ../host/screens/day_screen.c
    ../host/screens/room_screen.c
    ../host/screens/mod_screen.c
    ../host/screens/select_screen.c
    ../host/screens/ds_select_pages.c
    ../host/screens/camp_screen.c
    ../host/screens/overhaul_camp_screen.c
    ../host/screens/camp_look.c
    ../host/screens/mod_faces.c
    ../host/screens/movie_pause.cpp
    ../host/screens/shop_screen.c
    ../host/screens/modern_pause.c
    ../host/screens/kh2_seq.cpp
    # the HD videos' subtitles (movies/movie_subtitles.c), drawn over the video by screens_deko3d.cpp
    ../host/movies/movie_subtitles.c
    # ... and the theater's music over the video's sound (movies/theater_music.c), driven from
    # movie_hd_switch.c as the PC's movie_hd_win.c drives it
    ../host/movies/theater_music.c
    ../host/movies/music_schedule.c
    ../host/net/net_stub.c
    # ui: the port's own presentation, described here and composed by the CPU compose
    ../ui/elements.c
    ../ui/layout.c
    ../ui/parts.c
    ../ui/bg.c
    ../ui/hud.c
    ../ui/kh2_hp_hud.cpp
    ../ui/kh2_enemy_hud.cpp
    ../ui/heart_points.cpp
    ../ui/hud_options.cpp
    ../tools/heart_model_export.cpp
    ../tools/kh2_object_export.cpp
    ../../assets/src/kh2_map.cpp
    ../../assets/src/kh2_room.cpp
    ../../assets/src/kh2_plain.cpp
    ../../assets/src/animation.cpp
    ../ui/kh2_reticles.cpp
    ../ui/prize_effects.cpp
    ../ui/prize_effects_model.cpp
    ../ui/kh2_information.cpp
    ../ui/kh2_obtained.cpp
    ../ui/kh2_mission_panel.cpp
    ../ui/minimap.cpp
    ../ui/minimap_config.cpp
    ../ui/kh2_party_hud.cpp
    ../ui/kh2_hud_labels.cpp
    ../ui/kh2_portrait_hud.cpp
    ../ui/reaction_command.cpp
    ../ui/kh2_font.cpp
    ../ui/kh2_pictures.cpp
    ../ui/kh2_mission_2d.cpp
    ../../assets/src/kh2_event.cpp
    ../ui/character_portraits.cpp
    ../ui/badges.c
    ../ui/crowns.c
    ../ui/mission_list.c
    ../ui/autosave_notice.cpp
    ../ui/save_numbers.cpp
    ../ui/rooms2d.c
    ../ui/room_icons.cpp
    ../ui/player_names.cpp
    ../ui/pause.cpp
    ../ui/text.c
    ../ui/hitch_text.c
    ../ui/kh2_preload.cpp
    ../ui/button_icons.c
    ../ui/sheet_buttons.c
    ../ui/situation.c
    ../ui/situation_take.c
    ../ui/situation_decide.c
    ../ui/composition.c
    ../../assets/src/mesh.cpp
    ../../assets/src/audio.cpp
    ../../assets/src/gltf_export.cpp
    ../../assets/src/gltf.cpp
    ../../assets/src/fbx.cpp
    ../../assets/src/kh2_mdlx.cpp
    ../../assets/src/kh2_motion.cpp
    ../../assets/src/graphics2d.cpp
    ../../assets/src/cell.cpp
    ../../assets/src/font.cpp
    ../../assets/src/message.cpp
    ../../assets/src/filesystem.cpp
    "${CMAKE_CURRENT_BINARY_DIR}/compositions_port.c"
    "${CMAKE_CURRENT_BINARY_DIR}/scenes_port.c"
    "${CMAKE_CURRENT_BINARY_DIR}/stop_magic_text.c"
    "${CMAKE_CURRENT_BINARY_DIR}/static_plugins.c"
    "${KHDAYS_GEN}/ds_functions.c"
    "${KHDAYS_GEN}/ds_names.c"
    # the Switch's host layer, in the PC build's own files' places
    ../host/switch/context_switch.c
    ../host/switch/context_aarch64.S
    ../host/switch/memory_switch.c
    ../host/switch/alloc_ledger.c
    ../host/switch/files_switch.c
    ../host/switch/window_switch.c
    ../host/switch/present_deko3d.cpp
    ../host/switch/frame_gen_switch.cpp
    ../host/switch/raster3d_deko3d.c
    ../host/switch/onescreen_deko3d.c
    ../host/switch/native3d_deko3d.c
    ../host/switch/native3d_sort.c
    ../host/switch/tt_test.c
    ../host/switch/wait_watch.c
    ../host/switch/turns.c
    ../host/switch/dynres.c
    ../host/switch/load_boost.c
    ../host/switch/gpu3d_probe.c
    ../host/switch/occl_probe.c
    ../host/switch/gpu3d_trim.c
    ../host/switch/skin_deko3d.c
    ../host/switch/compose2d_deko3d.c
    ../host/switch/raster2d.c
    ../host/switch/raster2d_probe.c
    ../host/switch/raster2d_draw.c
    ../host/switch/raster2d_deko3d.c
    ../host/switch/dirty2d.c
    ../host/switch/gpu2d_dirty.c
    ../host/switch/shown2d.c
    ../host/switch/gpu2d_slice.c
    ../host/switch/gl2d_switch.c
    ../host/switch/gl2d/gl2d_state.c
    ../host/switch/gl2d/render2d.c
    ../host/switch/hd_deko3d.c
    ../host/switch/overlap_switch.c     # gpu_overlap's rule: what the picture in flight reads
    ../host/switch/onescreen_switch.c
    ../host/switch/bench_switch.c
    ../host/switch/seq_memo.c         # the sequence programs' partial redraws' memory (UIFIXES): 2D and 3D alike
    ../host/switch/sequence_switch.c
    ../host/switch/sound_output_switch.c
    ../host/switch/menu_cue_mix.c
    ../host/switch/menu_cue_switch.cpp
    ../host/switch/music_stream.c     # the theater's music's SDL streams over the sound thread
    ../host/settings/menu_cue_load.cpp
    ../host/switch/profile_switch.c
    ../host/switch/instance_switch.c
    ../host/switch/devices_switch.c
    ../host/switch/movie_hd_switch.c
    ../host/switch/host_stubs.c
    ../host/switch/diag_stub.c
    ../host/switch/io_guard_stub.c
    ../host/switch/win32_shim.c
    ../host/switch/switch_sys.c
    ../host/switch/sdl3_shim.c
    ../host/switch/tls_probe.c)

# What the sources include: the shims first (they stand in for <windows.h> and <SDL3/SDL.h>),
# then the same include paths the PC build gives.
# KHDAYS_W of an address that is already the host's cuts it to 32 bits, a crash at its first use (30 Dec: a letter's
# hook had one, seen only as this warning)
target_compile_options(khdays_nro PRIVATE $<$<COMPILE_LANGUAGE:C>:-Werror=pointer-to-int-cast>)
target_include_directories(khdays_nro PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../host/switch/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../host/switch"
    # the gl2d backend's own includes: "gfx/frame.h" as on the host
    "${CMAKE_CURRENT_SOURCE_DIR}/.."
    "${KHDAYS_GEN}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../assets/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../sdk/include"
    "${stb_SOURCE_DIR}" "${cgltf_SOURCE_DIR}" "${pl_mpeg_SOURCE_DIR}" "${ufbx_SOURCE_DIR}"
    "${KHDAYS_MENU_FONT_DIR}"
    "${DKSH_DIR}"
    "${MOBICLIP_PORTABLE}")
# the studio's mission builder, by its own paths, as the PC build compiles it
set_source_files_properties(
    ../runtime/missions/build.cpp ../../studio/core/missions/mission_build.cpp
    ../../studio/core/missions/missions.cpp ../../studio/core/missions/mission_db.cpp
    ../../studio/core/missions/command_names.cpp ../../studio/core/files/containers.cpp
    ../../studio/core/files/lz.cpp ../../studio/core/files/paths.cpp
    PROPERTIES INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/../../studio;${CMAKE_CURRENT_SOURCE_DIR}/../runtime")
# the frame decoder's state (runtime/movies/video.c)
set_source_files_properties(../runtime/movies/video.c PROPERTIES
    INCLUDE_DIRECTORIES "${MOBICLIP_PORTABLE}")

# deko3d 0.5.0 built from source (third-party/deko3d: the devkitPro library's own sources with the fixes its
# PATCHES.md lists), linked in place of the image's libdeko3d.a: dkCmdBufClear no longer loses control memory
# (compose2d clears its command buffer every frame), a channel kickoff or gpfifo append that fails is drained
# and retried instead of aborting the process, and a queue's fault says on stderr what it was. The headers
# are the image's own files, so nothing else in the port changes.
add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../third-party/deko3d ${CMAKE_BINARY_DIR}/third-party/deko3d
    EXCLUDE_FROM_ALL)
# Third-party, not written against MSVC: this directory's forced include (khdays_gcc.h, the port's own
# sources' spelling of things) is taken off it.
get_property(KHDAYS_DEKO3D_OPTIONS TARGET deko3d_patched PROPERTY COMPILE_OPTIONS)
list(FILTER KHDAYS_DEKO3D_OPTIONS EXCLUDE REGEX "khdays_gcc")
set_property(TARGET deko3d_patched PROPERTY COMPILE_OPTIONS "${KHDAYS_DEKO3D_OPTIONS}")

add_dependencies(khdays_nro khdays-dksh)
if(KHDAYS_FRAME_GEN) # the frame-generation flow's runtime (nothing runs until the frame_gen flag)
    target_link_libraries(khdays_nro PRIVATE khdays-lsfg)
    target_compile_definitions(khdays_nro PRIVATE KHDAYS_FRAME_GEN=1)
else() # the default build: frame_gen_switch.cpp compiles its stubs, nothing of the flow with it
    target_compile_definitions(khdays_nro PRIVATE KHDAYS_FRAME_GEN=0)
endif()
# the HD videos' decoder (movie_hd_switch.c): FFmpeg's own static libraries, the portlibs' switch-ffmpeg
# (built --enable-gpl; THIRD_PARTY_NOTICES.md). Its whole static closure, in one linker group: the
# pieces it was built with depend on each other both ways (freetype and harfbuzz)
target_link_libraries(khdays_nro PRIVATE
    khdays-ufbx khdays-meshopt khdays-lua khdays-kh2-gauge khdays-kh2-portrait khdays-kh2-ai
    khdays-gfx khdays-gpu khdays-sound
    -Wl,--start-group avformat avcodec swresample avutil dav1d ass fribidi harfbuzz freetype png16 z bz2 -Wl,--end-group
    m
    deko3d_patched nx)
# Nothing calls the TLS probe, so --gc-sections would drop it (GCC here ignores `retain`): an
# undefined-symbol root is what keeps it for scripts/check-switch-tls.py.
target_link_options(khdays_nro PRIVATE "LINKER:--undefined=khdays_tls_probe")
# the heap's functions through alloc_ledger.c: the "ledger:" lines say whose the large blocks are
target_link_options(khdays_nro PRIVATE "LINKER:--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free,--wrap=memalign,--wrap=aligned_alloc,--wrap=_Znwm")
# The code of a frame close together at the front (tools/switch/code_order.py makes the list from a play log): only
# an order. OFF: build 1233a had it and its play log (31 Dec) showed no gain, a picture's CPU 0.8 ms longer at equal
# load (1231a's and 1232a's changes were new in that log too). A new name, so that a kept build folder's ON is not used.
option(KHDAYS_LINK_ORDER "Put the code that runs every frame first" OFF)
if(KHDAYS_LINK_ORDER)
  target_compile_definitions(khdays_nro PRIVATE KHDAYS_CODE_ORDER)
  target_link_options(khdays_nro PRIVATE "LINKER:--section-ordering-file,${CMAKE_CURRENT_SOURCE_DIR}/code_order.ld")
  set_property(TARGET khdays_nro APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/code_order.ld")
endif()
# The record sections need nothing here: GNU ld merges each name (khdi/khfr/khrt) into one
# contiguous run and bounds it with __start_/__stop_ symbols, which the walkers use.
set_target_properties(khdays_nro PROPERTIES OUTPUT_NAME "khdays" SUFFIX ".elf")
