#!/bin/sh
# Host test for the wheel's pad source (iridium-wheel-pad.h). No player, no I2C.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cc -std=gnu99 -O2 -Wall -Wextra -I"$root/firmware/poc" \
    "$here/test-wheel-pad.c" -lm -o "$tmp/test-wheel-pad"
"$tmp/test-wheel-pad"
