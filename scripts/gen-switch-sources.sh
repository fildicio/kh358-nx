#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# Generate the decompilation's rewritten sources for the Switch build (KHDAYS_GEN). Runs inside
# the devkitPro image's Python 3.11 (macOS system Pythons are older than the 3.10 prepare.py
# needs), fetching pycparser beside the build once: the image has no pip.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
GEN_DIR="${GEN_DIR:-${ROOT}/build/port/gen-nx}"

if ! command -v python3 >/dev/null; then
  echo "error: no python3" >&2
  exit 1
fi
# prepare.py needs Python 3.10+ (Path.write_text's newline): pick the first new enough.
PYTHON=python3
for candidate in python3.15 python3.14 python3.13 python3.12 python3.11 python3.10 python3; do
  if command -v "${candidate}" >/dev/null 2>&1; then
    version="$("${candidate}" -c 'import sys; print("%d" % (sys.version_info[0] * 10 + sys.version_info[1]))')"
    if [[ "${version}" -ge 310 ]]; then
      PYTHON="${candidate}"
      break
    fi
  fi
done

# prepare.py's references need pycparser 3+ (an older fetched copy is replaced)
PYCPARSER_DIR="${ROOT}/build/deps/pycparser"
if [[ -f "${PYCPARSER_DIR}/pycparser/__init__.py" ]] && ! grep -qE '__version__ = .3' "${PYCPARSER_DIR}/pycparser/__init__.py"; then
  rm -rf "${PYCPARSER_DIR}"
fi
if ! "${PYTHON}" -c "import pycparser, sys; sys.exit(int(pycparser.__version__.split('.')[0]) < 3)" 2>/dev/null; then
  if [[ ! -f "${PYCPARSER_DIR}/pycparser/__init__.py" ]]; then
    echo "[switch] fetching pycparser (prepare.py's reference emitter)"
    ROOT="${ROOT}" "${PYTHON}" - <<'PYEOF'
import io, os, sys, tarfile, urllib.request
url = "https://github.com/eliben/pycparser/archive/refs/tags/release_v3.12.tar.gz"
out = os.path.join(os.environ["ROOT"], "build", "deps", "pycparser")
os.makedirs(os.path.dirname(out), exist_ok=True)
with urllib.request.urlopen(url) as r, tarfile.open(fileobj=io.BytesIO(r.read()), mode="r:gz") as t:
    members = [m for m in t.getmembers() if m.name.startswith("pycparser-release_v3.12/")]
    if sys.version_info >= (3, 12):
        t.extractall(os.path.dirname(out), members=members, filter="data")
    else:
        t.extractall(os.path.dirname(out), members=members)
os.rename(os.path.join(os.path.dirname(out), "pycparser-release_v3.12"), out)
PYEOF
  fi
  export PYTHONPATH="${ROOT}/build/deps/pycparser${PYTHONPATH:+:${PYTHONPATH}}"
fi

if [[ -f "${GEN_DIR}/sources.cmake" ]]; then
  # build-switch.sh asks only when prepare.py's inputs are newer. This used to say "already generated" and go on:
  # the build passed with the old game code in it (21 Dec: 1221q's room_line hooks were not in the ELF).
  echo "error: ${GEN_DIR} is older than port/hal, port/tools, port/abi or port/compat: the build would hold the OLD game code." >&2
  echo "  Generate beside it (GEN_DIR=<another folder>), compare, copy the changed files over, touch its sources.cmake." >&2
  exit 1
fi

echo "[switch] generating KHDAYS_GEN with port/tools/prepare.py (one pass, several minutes)"
cd "${ROOT}/port"
"${PYTHON}" tools/prepare.py --out "${GEN_DIR}"
# The rewrite emits two MSVC-only shapes; the GCC family needs them rewritten (see the script).
"${PYTHON}" "${ROOT}/scripts/normalize-gen-gcc.py" "${GEN_DIR}/rewritten"
echo "[switch] generated ${GEN_DIR}"
