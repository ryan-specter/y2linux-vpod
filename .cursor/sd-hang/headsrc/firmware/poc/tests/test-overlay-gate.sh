#!/bin/sh
# Host test for the hold gate around Iridium's in-guest overlays.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cc -std=gnu99 -O2 -Wall -Wextra -I"$here/.." \
    "$here/test-overlay-gate.c" -o "$tmp/test-overlay-gate"
"$tmp/test-overlay-gate"
