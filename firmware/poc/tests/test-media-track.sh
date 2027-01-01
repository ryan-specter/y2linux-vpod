#!/bin/sh
# Host unit test for the track identity in media.c (no player, no disk).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
runner=$(cd "$here/../../runner" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -std=gnu99 -O2 -Wall -Wextra -Wno-format-truncation -I"$runner" \
    "$here/test-media-track.c" -o "$tmp/test-media-track"
"$tmp/test-media-track"
