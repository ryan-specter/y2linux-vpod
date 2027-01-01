#!/bin/sh
# Host test for the wheel's pad source (iridium-wheel-pad.h). No player, no I2C.
# The same test runs against both ring geometries the header carries: the Y2's
# 15 pads (the default profile) and the Y1's 8 pads (-DIR_DEVICE_Y1_NUGGET=1).
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cc -std=gnu99 -O2 -Wall -Wextra -I"$root/firmware/poc" \
    "$here/test-wheel-pad.c" -lm -o "$tmp/test-wheel-pad"
"$tmp/test-wheel-pad"

cc -std=gnu99 -O2 -Wall -Wextra -I"$root/firmware/poc" -DIR_DEVICE_Y1_NUGGET=1 \
    "$here/test-wheel-pad.c" -lm -o "$tmp/test-wheel-pad-y1"
"$tmp/test-wheel-pad-y1"
