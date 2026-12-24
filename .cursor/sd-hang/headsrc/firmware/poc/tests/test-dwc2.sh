#!/bin/sh
# Host test: a simulated USB host enumerates the Classic guest through the
# DWC2 core at 0x38400000 and reads its mass-storage LUN.
set -eu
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
cc -std=gnu99 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I"$runner" "$here/test-dwc2.c" "$runner/s5l8702.c" "$runner/jobs.c" "$runner/cable.c" \
    "$runner/dock.c" "$runner/uartc.c" "$runner/privtrap.c" \
    "$runner/dev_dwc2.c" "$runner/usb_classic.c" "$runner/acc.c" -lm -o "$out"
"$out" "$body"
