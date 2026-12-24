#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# Builds and runs the lsfg cache maker (third_party/lsfg-deko3d/tools/make_lsfg_cache.cpp,
# GPL-3.0-or-later, kept in that tree): Lossless.dll -> the compiled shader cache frame_gen loads
# (Cache/manifest.bin + NN.dksh, frame_gen_switch.h). The compiler stack (uam, g++) is the
# devkitpro image's, the same the Switch build uses.
#
#   scripts/make-lsfg-cache.sh <Lossless.dll> [out-dir]    default out-dir: ~/lsfg-cache
#   scripts/make-lsfg-cache.sh --verify <cache-dir>        read a cache back + check-dksh.py
#
# The cache is the player's own (like the ROM): the output goes OUTSIDE the repository, and
# nothing of the DLL, the shaders or the cache is ever committed (scripts/check-no-game-data.sh).
# Build output lands in build-lsfg-cache/ (gitignored).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
IMAGE="${DEVKIT_IMAGE:-devkitpro/devkita64:latest}"
# SPIRV-Cross sources (translate.cpp's dependency -- the runtime subset in the NRO never needs
# them). Overridable; otherwise cloned into the gitignored build folder at need.
SPIRV_CROSS_ROOT="${SPIRV_CROSS_ROOT:-$ROOT/build-lsfg-cache/spirv-cross}"
LSFG="${ROOT}/third_party/lsfg-deko3d"

inner() {
  mkdir -p "${ROOT}/build-lsfg-cache/include/lsfg/common"
  # version.hpp: the revision strings the manifest records (upstream configures it from git)
  local sxrev uamrev
  sxrev="$(git -C "${SPIRV_CROSS_ROOT}" rev-parse HEAD 2>/dev/null || echo unknown)"
  uamrev="$(/opt/devkitpro/tools/bin/uam -v 2>/dev/null | head -1 | tr -d '\r' || echo unknown)"
  cat > "${ROOT}/build-lsfg-cache/include/lsfg/common/version.hpp" <<EOF
#pragma once
#include <string_view>
namespace lsfg::version {
inline constexpr std::string_view spirv_cross_revision = "${sxrev}";
inline constexpr std::string_view uam_revision = "${uamrev:-unknown}";
}
EOF
  echo "[lsfg-cache] building make-lsfg-cache (uam: /opt/devkitpro/tools/bin/uam)"
  g++ -std=c++20 -O2 -w -fexceptions \
    -I "${ROOT}/build-lsfg-cache/include" \
    -I "${LSFG}/include" -I "${LSFG}/tools" -I "${SPIRV_CROSS_ROOT}" \
    -o "${ROOT}/build-lsfg-cache/make-lsfg-cache" \
    "${LSFG}/tools/make_lsfg_cache.cpp" "${LSFG}/tools/uam_bridge.cpp" \
    "${LSFG}"/src/*.cpp \
    "${SPIRV_CROSS_ROOT}/spirv_cfg.cpp" "${SPIRV_CROSS_ROOT}/spirv_cross.cpp" \
    "${SPIRV_CROSS_ROOT}/spirv_cross_parsed_ir.cpp" "${SPIRV_CROSS_ROOT}/spirv_glsl.cpp" \
    "${SPIRV_CROSS_ROOT}/spirv_parser.cpp"

  if [[ "${1:-}" == "--verify" ]]; then
    "${ROOT}/build-lsfg-cache/make-lsfg-cache" --verify "$2"
  else
    "${ROOT}/build-lsfg-cache/make-lsfg-cache" "$1" "$2"
    "${ROOT}/build-lsfg-cache/make-lsfg-cache" --verify "$2/Cache"
    echo "[lsfg-cache] check-dksh.py on $2/Cache"
    python3 "${ROOT}/scripts/check-dksh.py" "$2/Cache"
  fi
}

if [[ "${IN_CONTAINER:-}" == "1" ]]; then
  inner "$@"
  exit 0
fi

if [[ ! -d "${SPIRV_CROSS_ROOT}" ]]; then
  echo "[lsfg-cache] fetching SPIRV-Cross sources into ${SPIRV_CROSS_ROOT}"
  mkdir -p "$(dirname "${SPIRV_CROSS_ROOT}")"
  git clone --quiet --depth 1 https://github.com/KhronosGroup/SPIRV-Cross "${SPIRV_CROSS_ROOT}"
fi

case "${1:-}" in
  --verify)
    CACHE_DIR="$(cd "$2" && pwd)"
    docker run --rm \
      -v "${ROOT}:${ROOT}" -w "${ROOT}" \
      -v "${SPIRV_CROSS_ROOT}:${SPIRV_CROSS_ROOT}:ro" \
      -v "${CACHE_DIR}:${CACHE_DIR}:ro" \
      -e IN_CONTAINER=1 -e SPIRV_CROSS_ROOT="${SPIRV_CROSS_ROOT}" \
      ${DEVKIT_CPUS:+--cpus="${DEVKIT_CPUS}"} \
      "${IMAGE}" bash scripts/make-lsfg-cache.sh --verify "${CACHE_DIR}"
    ;;
  "")
    echo "usage: [LSFG_PERFORMANCE=1] [LSFG_FLOW=1/4] scripts/make-lsfg-cache.sh <Lossless.dll> [out-dir]   (default out-dir: ~/lsfg-cache)" >&2
    echo "       scripts/make-lsfg-cache.sh --verify <cache-dir>" >&2
    exit 2
    ;;
  *)
    DLL="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
    OUT="${2:-$HOME/lsfg-cache}"
    mkdir -p "${OUT}"
    OUT="$(cd "${OUT}" && pwd)"
    docker run --rm \
      -v "${ROOT}:${ROOT}" -w "${ROOT}" \
      -v "${SPIRV_CROSS_ROOT}:${SPIRV_CROSS_ROOT}:ro" \
      -v "$(dirname "${DLL}")":$(dirname "${DLL}"):ro \
      -v "${OUT}:${OUT}" \
      -e IN_CONTAINER=1 -e SPIRV_CROSS_ROOT="${SPIRV_CROSS_ROOT}" \
      -e LSFG_PERFORMANCE="${LSFG_PERFORMANCE:-}" ${LSFG_FLOW:+-e LSFG_FLOW="${LSFG_FLOW}"} \
      ${LSFG_DUMP_GLSL:+-v "${LSFG_DUMP_GLSL}:${LSFG_DUMP_GLSL}" -e LSFG_DUMP_GLSL="${LSFG_DUMP_GLSL}"} \
      ${DEVKIT_CPUS:+--cpus="${DEVKIT_CPUS}"} \
      "${IMAGE}" bash scripts/make-lsfg-cache.sh "${DLL}" "${OUT}"
    ;;
esac
