#!/bin/sh
# test-panel-shadow: host check that podium-emulator.c composes into its RAM
# shadow buffer and copies the complete frame to the mapped panel in
# panel_present(), with the old direct path when no shadow exists. Needs a
# compiler and Linux UAPI headers (run in Docker vpod-build on macOS).
set -eu

here=$(cd "$(dirname "$0")" && pwd)
poc=$(cd "$here/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cc -std=gnu99 -O2 -Wall -Wextra -Wno-unused-function -D_FILE_OFFSET_BITS=64 \
    -I"$poc" -I"$poc/../runner" \
    -o "$tmp/test-panel-shadow" "$here/test-panel-shadow.c" \
    "$poc/snapshot_guard.c" "$poc/keep_awake.c" -lm -lpthread
"$tmp/test-panel-shadow"
