#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# Build khdays-port as a Nintendo Switch NRO (.nro) inside the devkitPro Docker image.
#
# The host needs only Docker: everything -- devkitA64 GCC, libnx, the portlibs, uam (the deko3d
# shader compiler), Python 3.11 for prepare.py -- is inside devkitpro/devkita64:latest.
#
# Output: build-switch/khdays.nro (packaged for sdmc:/switch/khdays/ by package-switch.sh).
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD_DIR="${BUILD_DIR:-${ROOT}/build-switch}"
IMAGE="${DEVKIT_IMAGE:-devkitpro/devkita64:latest}"
GENERATOR="${CMAKE_GENERATOR:-Ninja}"
JOBS="${JOBS:-$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)}"
GEN_DIR="${GEN_DIR:-${ROOT}/build/port/gen-nx}"
# What the NRO is called: its NACP's title and author (the homebrew's name under hbmenu's details,
# and what an NSP forwarder made of it keeps). The version is the repository's VERSION file.
KHDAYS_NRO_TITLE="${KHDAYS_NRO_TITLE:-Kingdom Hearts 358/2 Days}"
KHDAYS_NRO_AUTHOR="${KHDAYS_NRO_AUTHOR:-fildicio (Switch port) / Yokimitsuro (khdays-decomp)}"

# Inside the devkitA64 container DEVKITPRO is /opt/devkitpro and uam is on PATH.
if [[ -x "/opt/devkitpro/devkitA64/bin/aarch64-none-elf-gcc" ]]; then
  IN_CONTAINER=1
else
  IN_CONTAINER=0
fi

inner() {
  # The generated sources are the rewrite of the HAL and the game's C: regenerate when they are missing or
  # older than what they were made of (prepare.py itself stops at once when nothing it reads changed). A kept
  # GEN_DIR once left an old port/hal/sdk_mi.c linked after the file was edited.
  if [[ ! -f "${GEN_DIR}/sources.cmake" ]] ||
     [[ -n "$(find "${ROOT}/port/hal" "${ROOT}/port/tools" "${ROOT}/port/abi" "${ROOT}/port/compat" \
                 -type f \( -name '*.c' -o -name '*.h' -o -name '*.py' \) -newer "${GEN_DIR}/sources.cmake" -print -quit)" ]]; then
    GEN_DIR="${GEN_DIR}" bash "${ROOT}/scripts/gen-switch-sources.sh"
  fi
  cmake -S "${ROOT}/port/switch" -B "${BUILD_DIR}" -G "${GENERATOR}" \
    -DCMAKE_TOOLCHAIN_FILE="${ROOT}/cmake/toolchains/Switch.cmake" \
    -DDEVKITPRO="/opt/devkitpro" \
    -DKHDAYS_GEN="${GEN_DIR}" \
    -DKHDAYS_FRAME_GEN="${KHDAYS_FRAME_GEN:-OFF}" \
    -DCMAKE_BUILD_TYPE="${CMAKE_BUILD_TYPE:-Release}"
  cmake --build "${BUILD_DIR}" --target khdays_nro --parallel "${JOBS}"

  if [[ ! -f "${BUILD_DIR}/khdays.elf" ]]; then
    echo "error: the build did not produce ${BUILD_DIR}/khdays.elf" >&2
    exit 1
  fi

  # The thread-local codegen, read off the linked ELF before anything is packed of it
  # (scripts/check-switch-tls.py: why a -fPIC after the toolchain's -fPIE is a crash at boot, and
  # the one access the build keeps for the check to look at).
  python3 "${ROOT}/scripts/check-switch-tls.py" "${BUILD_DIR}/khdays.elf"
  python3 "${ROOT}/scripts/check-dksh-imad.py" "${BUILD_DIR}"

  # The shader modules' own headers, decoded (scripts/check-dksh.py: the 2 Dec gl2d campaign's
  # lesson -- a driver constbuf-1 on a queue that never proved one is a silent no-fragments
  # death, five builds deep. Fail the build on it, before any hardware run.)
  python3 "${ROOT}/scripts/check-dksh.py" "${BUILD_DIR}/dksh"

  # The gl2d bindings contract (scripts/check-gl2d-bindings.py): every shader's declared
  # layout(binding = N) against the emitter's actual bind calls, including the call sites'
  # firstId offsets -- the check that would have forced reading the call site before 3 Dec's
  # false "elements binding bug" claim. Two files, one contract, no assuming.
  python3 "${ROOT}/scripts/check-gl2d-bindings.py"

  # pic_quads' GPU draw state contract (scripts/check-quad-state.py): the 15 Dec blank-quads
  # lesson -- a default-cull rasterizer state (or a LESS depth test against no target) on the
  # quads draw drops every fragment silently, exactly as the 2 Dec gl2d campaign did. Fail the
  # build on it, before any hardware run.
  python3 "${ROOT}/scripts/check-quad-state.py"
  # Every draw in the Switch host code (scripts/check-draw-state.py, 15 Dec): no default back-face
  # cull, no default depth test without a depth target, no blend factors left disabled.
  python3 "${ROOT}/scripts/check-draw-state.py" "${ROOT}"

  # The five hd_3d levers' GPU wiring (scripts/check-native3d-levers.py): cull off, a cleared depth+stencil
  # target, the blend enabled on its targets, every shader variant's bindings against what the host binds,
  # the lever gates (early needs cache, slim needs the texture reads). Sabotages: tools/tests/native3d_levers_test.sh.
  python3 "${ROOT}/scripts/check-native3d-levers.py"

  # The game hooks diag.c holds on the PC, against the Switch's diag_stub.c
  # (scripts/check-switch-diag-hooks.py: 8 Dec, the missing scene skip).
  python3 "${ROOT}/scripts/check-switch-diag-hooks.py"

  # The NRO itself: the ELF, its icon and its title (the NACP, what an NSP forwarder keeps of the
  # homebrew). The icon is port/switch/resources/icon.jpg when it is there (a 256x256 JPEG; not
  # committed, see the plan's repo hygiene). elf2nro takes its options after the two paths.
  local assets=()
  local icon="${ROOT}/port/switch/resources/icon.jpg"
  if [[ -f "${icon}" ]]; then
    assets+=(--icon="${icon}")
  else
    echo "[switch] no icon at ${icon}: the NRO gets none" >&2
  fi
  if command -v nacptool >/dev/null 2>&1; then
    nacptool --create "${KHDAYS_NRO_TITLE}" "${KHDAYS_NRO_AUTHOR}" \
      "$(tr -d '[:space:]' < "${ROOT}/VERSION")" "${BUILD_DIR}/khdays.nacp"
    assets+=(--nacp="${BUILD_DIR}/khdays.nacp")
  else
    echo "[switch] no nacptool in this image: the NRO carries no title or author" >&2
  fi
  elf2nro "${BUILD_DIR}/khdays.elf" "${BUILD_DIR}/khdays.nro" ${assets[@]+"${assets[@]}"}
}

if [[ "${IN_CONTAINER}" == "1" ]]; then
  inner
else
  # The mount keeps the repository's own absolute path (KHDAYS_GEN's sources.cmake names its
  # files absolutely, and the path inside the container must match the path it was made at).
  # A shared shader cache (gen-dksh.py's, content-addressed): a new worktree's first build copies
  # the modules any earlier build compiled instead of running uam again (~1 h). KHDAYS_DKSH_CACHE=off
  # turns it off.
  DKSH_CACHE="${KHDAYS_DKSH_CACHE:-${HOME}/Desktop/khdaysmain/.dksh-cache}"
  dksh_cache_args=()
  if [[ "${DKSH_CACHE}" != "off" ]]; then
    mkdir -p "${DKSH_CACHE}"
    dksh_cache_args=(-v "${DKSH_CACHE}:${DKSH_CACHE}" -e KHDAYS_DKSH_CACHE="${DKSH_CACHE}")
  fi
  docker run --rm \
    -v "${ROOT}:${ROOT}" -w "${ROOT}" \
    ${dksh_cache_args[@]+"${dksh_cache_args[@]}"} \
    -e KHDAYS_FRAME_GEN="${KHDAYS_FRAME_GEN:-OFF}" \
    ${DEVKIT_CPUS:+--cpus="${DEVKIT_CPUS}"} \
    "${IMAGE}" \
    bash scripts/build-switch.sh
fi

if [[ ! -f "${BUILD_DIR}/khdays.nro" ]]; then
  echo "error: the build did not produce ${BUILD_DIR}/khdays.nro" >&2
  exit 1
fi

echo "Built ${BUILD_DIR}/khdays.nro"
