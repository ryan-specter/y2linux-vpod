#!/bin/sh
# Host test for the simulated piezo clicker. No player, no audio device.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cc -std=gnu99 -O2 -Wall -Wextra -I"$root/firmware/runner" \
    "$here/test-clicker.c" "$root/firmware/runner/dev_i2s.c" -lm \
    -o "$tmp/test-clicker"
"$tmp/test-clicker"
"$tmp/test-clicker" --fifo
