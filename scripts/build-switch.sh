#!/usr/bin/env bash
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

# Inside the devkitA64 container DEVKITPRO is /opt/devkitpro and uam is on PATH.
if [[ -x "/opt/devkitpro/devkitA64/bin/aarch64-none-elf-gcc" ]]; then
  IN_CONTAINER=1
else
  IN_CONTAINER=0
fi

inner() {
  if [[ ! -f "${GEN_DIR}/sources.cmake" ]]; then
    GEN_DIR="${GEN_DIR}" bash "${ROOT}/scripts/gen-switch-sources.sh"
  fi
  cmake -S "${ROOT}/port/switch" -B "${BUILD_DIR}" -G "${GENERATOR}" \
    -DCMAKE_TOOLCHAIN_FILE="${ROOT}/cmake/toolchains/Switch.cmake" \
    -DDEVKITPRO="/opt/devkitpro" \
    -DKHDAYS_GEN="${GEN_DIR}" \
    -DCMAKE_BUILD_TYPE="${CMAKE_BUILD_TYPE:-Release}"
  cmake --build "${BUILD_DIR}" --target khdays_nro --parallel "${JOBS}"

  if [[ ! -f "${BUILD_DIR}/khdays.elf" ]]; then
    echo "error: the build did not produce ${BUILD_DIR}/khdays.elf" >&2
    exit 1
  fi

  # The NRO itself: the ELF, and the icon when port/switch/resources/icon.jpg is there (a 256x256
  # JPEG; not committed, see the plan's repo hygiene). elf2nro takes its options after the two paths.
  ICON="${ROOT}/port/switch/resources/icon.jpg"
  if [[ ! -f "${ICON}" ]]; then
    echo "[switch] no icon at ${ICON}: the NRO gets none" >&2
    elf2nro "${BUILD_DIR}/khdays.elf" "${BUILD_DIR}/khdays.nro"
  else
    elf2nro "${BUILD_DIR}/khdays.elf" "${BUILD_DIR}/khdays.nro" --icon="${ICON}"
  fi
}

if [[ "${IN_CONTAINER}" == "1" ]]; then
  inner
else
  # The mount keeps the repository's own absolute path (KHDAYS_GEN's sources.cmake names its
  # files absolutely, and the path inside the container must match the path it was made at).
  docker run --rm \
    -v "${ROOT}:${ROOT}" -w "${ROOT}" \
    ${DEVKIT_CPUS:+--cpus="${DEVKIT_CPUS}"} \
    "${IMAGE}" \
    bash scripts/build-switch.sh
fi

if [[ ! -f "${BUILD_DIR}/khdays.nro" ]]; then
  echo "error: the build did not produce ${BUILD_DIR}/khdays.nro" >&2
  exit 1
fi

echo "Built ${BUILD_DIR}/khdays.nro"
