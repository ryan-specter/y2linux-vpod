#!/bin/sh
# test-emulator-ui: builds and runs the emulator UI presentation test on the
# host (scalar scaler path). Exit status is the test's own.
set -eu
# 32-bit ARMv7 hosts (the Y1/Y2): build with the product runner's Cortex-A7
# NEON/VFPv4 flags; tests also use 64-bit file offsets like the product build.
arm_flags=""
case $(uname -m) in
    armv7*|armv8l) arm_flags="-mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -marm" ;;
esac
here=$(cd "$(dirname "$0")" && pwd)
poc=$(cd "$here/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc $arm_flags -std=gnu99 -O2 -Wall -Wextra -Wno-unused-function -D_FILE_OFFSET_BITS=64 \
    -I"$poc" -I"$poc/../runner" \
    -o "$tmp/test-emulator-ui" "$here/test-emulator-ui.c" \
    "$poc/snapshot_guard.c" "$poc/keep_awake.c" -lm -lpthread
"$tmp/test-emulator-ui"
