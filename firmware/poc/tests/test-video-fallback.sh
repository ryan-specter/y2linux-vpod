#!/bin/sh
# Host test for the film-path fallback (no podium-video helper -> guest VPU),
# the helper probe and the folder-drive media root (VDISK directory).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
runner=$(cd "$here/../../runner" && pwd)
out=$(mktemp)
trap 'rm -f "$out"' EXIT
cc -std=gnu99 -O2 -Wall -Wno-unused-function -Wno-format-truncation -D_FILE_OFFSET_BITS=64 \
    -I"$runner" "$here/test-video-fallback.c" -o "$out" -lm
"$out"
