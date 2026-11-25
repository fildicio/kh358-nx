#!/usr/bin/env bash
# Refuses commits that would publish copyrighted material: the game's data, ROMs, saves, builds,
# mods (HD music, voices, models, videos) or official art. Only files this fork adds are checked;
# what upstream (Yokimitsuro/khdays-port) already tracks is upstream's to answer for.
#   scripts/check-no-game-data.sh [<range>]   default: the commits not yet on origin/main
# Installed as the pre-push hook by scripts/install-git-hooks.sh.
set -euo pipefail
cd "$(git rev-parse --show-toplevel)"

range="${1:-origin/main..HEAD}"
base="$(git rev-parse --verify -q upstream/development || true)"
risky='(^|/)(data|mods|roms|saves|resources/switch|port/switch/resources)/|\.(nds|srl|sav|dsv|nro|nso|nacp|elf|sdat|narc|mods|vx|ogg|wav|flac|mp3|mp4|webm|png|jpe?g|dds|bmp|gltf|glb|fbx|mdlx|bar|pax|7z|zip|rar|ttf|otf)$'

bad=0
while IFS= read -r file; do
    [[ -z "${file}" ]] && continue
    if [[ -n "${base}" ]] && git cat-file -e "${base}:${file}" 2>/dev/null; then
        continue
    fi
    size=$(git cat-file -s "${range##*..}:${file}" 2>/dev/null || echo 0)
    if [[ "${file}" =~ ${risky} ]] || (( size > 5 * 1024 * 1024 )); then
        echo "blocked: ${file} (${size} bytes) looks like game data, media or a build" >&2
        bad=1
    fi
done < <(git diff --name-only --diff-filter=AMR "${range}")

if (( bad )); then
    echo "Nothing copyrighted goes to GitHub: remove these from the commits (git rm --cached) and push again." >&2
    exit 1
fi
echo "check-no-game-data: OK"
