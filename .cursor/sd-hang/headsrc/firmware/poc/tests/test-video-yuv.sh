#!/bin/sh
# Host test for the Classic decoder sink's RGB565 -> guest YUV conversion.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
runner=$(cd "$here/../../runner" && pwd)
out=$(mktemp)
trap 'rm -f "$out"' EXIT
cc -std=gnu99 -O2 -Wall -Wextra -Werror -I"$runner" \
    "$here/test-video-yuv.c" -o "$out"
"$out"
