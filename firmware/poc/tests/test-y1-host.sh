#!/bin/sh
# Host test for the Innioasis Y1 host profile: the device capabilities, the
# 8-pad wheel geometry and the no-Power-button Quick Menu chords. No player,
# no I2C and no framebuffer are needed.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cc -std=gnu99 -O2 -Wall -Wextra -Wno-unused-function -DIR_DEVICE_Y1_NUGGET=1 -I"$root/firmware/poc" \
    "$here/test-y1-host.c" -lm -o "$tmp/test-y1-host"
"$tmp/test-y1-host"
