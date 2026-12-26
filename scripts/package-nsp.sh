#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# Package build-switch/khdays.elf as an installable NSP whose main.npdm grants all 4 CPU cores.
#
#   scripts/package-nsp.sh [path/to/khdays.elf] [out.nsp]
#
# Environment:
#   KEYS=~/.switch/prod.keys   console keys for hacbrewpack. Only the PATH is passed on; the file is never
#                              read, printed or copied here, and nothing is written into the repo.
#   HACBREWPACK=<path>         the hacbrewpack binary. Not in the repo: build it from the source of
#                              The-4n/hacBrewPack (the original repository is gone; rlaphoenix/hacBrewPack mirrors
#                              it with its history, last commit 745b16e) with `cp config.mk.template config.mk && make`.
#
# What it makes (all in a temp dir outside the repo): exefs/main (NSO, elf2nso), exefs/main.npdm (npdmtool, from
# port/switch/nsp/khdays.npdm.json), control/control.nacp (nacptool) + icon, then hacbrewpack -> .nsp.
# Needs Docker (devkitpro/devkita64: elf2nso, npdmtool, nacptool); it waits up to a minute for other containers of
# that image to end, then runs one with --memory 1g. No romfs: the NRO has none either (build-switch.sh passes no --romfsdir).
#
# Title id 0x0500004b48440000: the 0x05... range is the homebrew/unofficial one (Nintendo's own start at 0x01..),
# "KHD" in ASCII (4b 48 44) in the middle, low 16 bits zero (an application id ends in 000; the add-on ids sit above it).
# Data paths: the port opens sdmc:/switch/khdays/... by that literal path (no argv[0], no romfs), and libnx mounts sdmc:
# for any title, so settings.ini, the ROM, mods and logs are found the same as from the NRO.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ELF="${1:-${ROOT}/build-switch/khdays.elf}"
OUT="${2:-${ROOT}/build-switch/khdays.nsp}"
KEYS="${KEYS:-${HOME}/.switch/prod.keys}"
HACBREWPACK="${HACBREWPACK:-$(command -v hacbrewpack || true)}"
IMAGE="${DEVKIT_IMAGE:-devkitpro/devkita64:latest}"
TITLE_ID="0x0500004b48440000"
TITLE="${KHDAYS_NRO_TITLE:-Kingdom Hearts 358/2 Days}"
AUTHOR="${KHDAYS_NRO_AUTHOR:-fildicio (Switch port) / Yokimitsuro (khdays-decomp)}"

[[ -f "${ELF}" ]] || { echo "error: no ELF at ${ELF}" >&2; exit 1; }
[[ -f "${KEYS}" ]] || { echo "error: no keys file at ${KEYS} (set KEYS=)" >&2; exit 1; }
[[ -x "${HACBREWPACK}" ]] || { echo "error: hacbrewpack not found (set HACBREWPACK=)" >&2; exit 1; }

WORK="$(mktemp -d "${TMPDIR:-/tmp}/khdays-nsp.XXXXXX")"
trap 'rm -rf "${WORK}"' EXIT
mkdir -p "${WORK}/exefs" "${WORK}/control" "${WORK}/nsp"
cp "${ELF}" "${WORK}/khdays.elf"
cp "${ROOT}/port/switch/nsp/khdays.npdm.json" "${WORK}/khdays.npdm.json"
VERSION="$(tr -d '[:space:]' < "${ROOT}/VERSION")"
ICON="${ROOT}/port/switch/resources/icon.jpg"
[[ -f "${ICON}" ]] && cp "${ICON}" "${WORK}/icon.jpg"

for _ in 1 2; do # a minute at most: another project's builds can go on for hours, and this step is small
  [[ -n "$(docker ps --filter "ancestor=${IMAGE}" -q)" ]] || break
  echo "[nsp] another ${IMAGE} container is running; waiting"; sleep 30
done
docker run --rm --memory 1g -v "${WORK}:/w" -e "T=${TITLE}" -e "A=${AUTHOR}" -e "V=${VERSION}" "${IMAGE}" bash -euc '
  cd /w
  elf2nso khdays.elf exefs/main
  npdmtool khdays.npdm.json exefs/main.npdm
  # META flags (offset 0xc): bit 0 64-bit, bits 1-3 the address space, 3 = 39-bit. The 36-bit one (1) leaves no sure 1 GB
  # gap for lean_memory: 22 of 27 NSP runs fell back to the flat 1 GB window (21 Dec); the NRO never did.
  f=$(od -An -tu1 -j12 -N1 exefs/main.npdm | tr -d " ")
  [ $(( f & 15 )) = 7 ] || { echo "error: the npdm is not 64-bit with a 39-bit address space (flags $f)" >&2; exit 1; }
  nacptool --create "$T" "$A" "$V" control/control.nacp
  [ -f icon.jpg ] || cp /opt/devkitpro/libnx/default_icon.jpg icon.jpg
  cp icon.jpg control/icon_AmericanEnglish.dat
  chmod -R a+rwX /w'

(cd "${WORK}" && "${HACBREWPACK}" --keyset "${KEYS}" --nspdir nsp --ncadir nca --tempdir temp --backupdir backup \
  --exefsdir exefs --controldir control --noromfs --nologo --titleid "${TITLE_ID}" >hbp.log 2>&1) \
  || { grep -iv "key" "${WORK}/hbp.log" | tail -20 >&2; echo "error: hacbrewpack failed" >&2; exit 1; }

NSP="$(ls "${WORK}"/nsp/*.nsp | head -1)"
mkdir -p "$(dirname "${OUT}")"
cp "${NSP}" "${OUT}"
echo "Built ${OUT} (title id ${TITLE_ID}, cores 0-3)"
