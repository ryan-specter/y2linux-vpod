#!/bin/sh
# The VideoCore model gives retailOS new frame surfaces after every sleep.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -O2 -Wall -I"$here/../../runner" "$here/test-vc-sleep.c" -o "$tmp/test-vc-sleep"
"$tmp/test-vc-sleep"
