#!/bin/sh
# Host test: a simulated USB host enumerates the Classic guest through the
# DWC2 core at 0x38400000 and reads its mass-storage LUN.
set -eu
# 32-bit ARMv7 hosts (the Y1/Y2): build with the product runner's Cortex-A7
# NEON/VFPv4 flags; tests also use 64-bit file offsets like the product build.
arm_flags=""
case $(uname -m) in
    armv7*|armv8l) arm_flags="-mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -marm" ;;
esac
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
runner="$root/firmware/runner"
out=$(mktemp)
trap 'rm -f "$out"' EXIT
body="$root/firmware/.cache/classic/qemu/reprise.body"
if [ ! -f "$body" ]; then
    echo "test-dwc2: note: $body absent, identity cross-check will be skipped" >&2
    body=/nonexistent
fi
cc $arm_flags -D_FILE_OFFSET_BITS=64 -std=gnu99 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I"$runner" "$here/test-dwc2.c" "$runner/s5l8702.c" "$runner/jobs.c" "$runner/cable.c" \
    "$runner/dock.c" "$runner/uartc.c" "$runner/privtrap.c" \
    "$runner/dev_dwc2.c" "$runner/usb_classic.c" "$runner/acc.c" \
    "$runner/faad"/*.o -lm -o "$out"
"$out" "$body"
