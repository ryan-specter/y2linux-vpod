#!/bin/sh
# Host test for the Iridium Video setting (alternative Linux playback).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
runner=$(cd "$here/../../runner" && pwd)
out=$(mktemp)
trap 'rm -f "$out"' EXIT
cc -std=gnu99 -O2 -Wall -Wextra -Werror -I"$runner" "$here/test-video-mode.c" -o "$out"
"$out"
