#!/bin/sh
# test-emulator-ui: builds and runs the emulator UI presentation test on the
# host (scalar scaler path). Exit status is the test's own.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
poc=$(cd "$here/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -std=gnu99 -O2 -Wall -Wextra -Wno-unused-function -D_FILE_OFFSET_BITS=64 \
    -I"$poc" -I"$poc/../runner" \
    -o "$tmp/test-emulator-ui" "$here/test-emulator-ui.c" \
    "$poc/snapshot_guard.c" "$poc/keep_awake.c" -lm -lpthread
"$tmp/test-emulator-ui"
