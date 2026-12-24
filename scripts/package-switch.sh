#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# Package the Switch NRO for the SD card (jak-project-nx's layout):
#   sdmc:/switch/khdays/khdays.nro
# The player's own game data goes in the same folder as on the PC:
#   sdmc:/switch/khdays/data/extracted/...   (never bundled, never committed)
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
NRO="${1:-${ROOT}/build-switch/khdays.nro}"
OUT="${2:-${ROOT}/build-switch/package/sdmc/switch/khdays}"

if [[ ! -f "${NRO}" ]]; then
  echo "error: ${NRO} does not exist (run scripts/build-switch.sh)" >&2
  exit 1
fi

mkdir -p "${OUT}"
cp "${NRO}" "${OUT}/khdays.nro"
mkdir -p "${OUT}/data" "${OUT}/mods" "${OUT}/saves" "${OUT}/settings"
cat > "${OUT}/README.txt" <<'NOTE'
Kingdom Hearts 358/2 Days (native) -- Nintendo Switch port

Put the game's extracted data in this folder's data/ (as the PC port's data/), then launch
khdays.nro from hbmenu in full-memory mode (title takeover).

This folder holds the game's saves and the port's own files; they are created as needed.
NOTE

echo "Packaged: ${OUT}"
echo "Copy the whole 'sdmc' tree to the SD card's root."
