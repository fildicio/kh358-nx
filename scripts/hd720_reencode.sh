#!/bin/sh
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# The HD cutscene videos as the Switch plays them: every file 1280x720 (the player's
# size), the sound untouched. The files that are not 720p -- the two 1080p ones and the
# monologue clips at 912x512 -- are scaled to it, H.264 High at the batch's own bitrate
# (crf 20 capped near 5 Mbps, as the 131 files already at 720p). Each original is kept in
# encodes-orig/ and replaced only once the new one checks out.
set -e
FOLDER="${1:-/Users/filippo/Desktop/khdays-port/data/cutscenes/cinematics}"
KEEP=/Users/filippo/Desktop/khdays-port-hd/encodes-orig
mkdir -p "$KEEP"
for name in hd000 hd003 hd802 hd843 hd007a hd007b hd007c hd007d hd007e; do
    src="$FOLDER/$name.mp4"
    [ -f "$src" ] || { echo "$name.mp4: missing; skipped"; continue; }
    size=$(ffprobe -v error -select_streams v:0 -show_entries stream=width,height -of csv=p=0 "$src" | head -1)
    [ "$size" = "1280,720" ] && { echo "$name.mp4: already 720p"; continue; }
    [ -f "$KEEP/$name.mp4" ] || cp -p "$src" "$KEEP/$name.mp4"
    echo "$name.mp4: $size -> 1280x720"
    ffmpeg -v error -y -i "$src" \
        -vf "scale=1280:720:flags=lanczos" -c:v libx264 -profile:v high -preset medium \
        -crf 20 -maxrate 5M -bufsize 10M -pix_fmt yuv420p -c:a copy -movflags +faststart \
        "$FOLDER/$name.720.mp4"
    got=$(ffprobe -v error -select_streams v:0 -show_entries stream=width,height -of csv=p=0 "$FOLDER/$name.720.mp4" | head -1)
    [ "$got" = "1280,720" ] || { echo "$name.mp4: the new file is $got, not 720p; the original kept"; rm -f "$FOLDER/$name.720.mp4"; exit 1; }
    mv "$FOLDER/$name.720.mp4" "$src"
    echo "$name.mp4: done ($(du -h "$src" | cut -f1))"
done
echo "all done"
