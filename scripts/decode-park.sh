#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# Name the wait a parked game thread sleeps in, from a present.log beat2 line.
#
# beat2 prints each thread's park as two offsets from khdays_thread_park_anchor
# (threads.c, the address the rewritten hal's OS_LoadContext runs at): the SDK wait
# function it parks in, then the code that called that wait. Here they turn into names: OS_LoadContext's address
# in the built ELF plus the offset, looked up in the ELF's own symbols (the ELF is
# inside the Docker image's toolchain; docker is the only way to read it, as it is
# the only way to build it -- scripts/build-switch.sh).
#
# Usage: scripts/decode-park.sh "+123456,+234567" [more offsets...]
#   (paste the "park %+ld,%+ld" pair from a beat2 line, quoted)
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ELF="${ROOT}/build-switch/khdays.elf"
IMAGE="${DEVKIT_IMAGE:-devkitpro/devkita64:latest}"

if [[ $# -eq 0 ]]; then
  echo "usage: $0 \"<offset>,<offset>\" [more...]" >&2
  exit 1
fi
if [[ ! -f "${ELF}" ]]; then
  echo "error: ${ELF} is not built (scripts/build-switch.sh)" >&2
  exit 1
fi

# The anchor's address in the ELF, and the symbol table beside it. (The toolchain is not on the
# image's PATH: the build reaches it through its toolchain file, so its whole path is said here.)
SYMS="$(mktemp)"
trap 'rm -f "${SYMS}"' EXIT
docker run --rm -v "${ELF}:/khdays.elf:ro" "${IMAGE}" \
  /opt/devkitpro/devkitA64/bin/aarch64-none-elf-nm -n /khdays.elf > "${SYMS}"

ANCHOR="$(grep -w OS_LoadContext "${SYMS}" | awk "{print \$1}" | head -1)"
if [[ -z "${ANCHOR}" ]]; then
  echo "error: OS_LoadContext is not in ${ELF}'s symbols" >&2
  exit 1
fi

# The symbol that contains an address: the greatest symbol start below it.
name_at() {
  python3 - "$1" "${SYMS}" "${ANCHOR}" <<'PY'
import sys
target = int(sys.argv[1], 16)
with open(sys.argv[2]) as f:
    rows = [line.split() for line in f if len(line.split()) == 3]
below = [r for r in rows if int(r[0], 16) <= target]
if not below:
    print("?")
else:
    r = below[-1]
    print("%s+0x%x" % (r[2], target - int(r[0], 16)))
PY
}

for pair in "$@"; do
  IFS=',' read -ra OFFSETS <<< "${pair}"
  for offset in "${OFFSETS[@]}"; do
    [[ -z "${offset}" ]] && continue
    address=$(python3 -c "print(format(${ANCHOR} + (${offset}), 'x'))")
    echo "park ${offset} -> $(name_at "${address}")"
  done
done
