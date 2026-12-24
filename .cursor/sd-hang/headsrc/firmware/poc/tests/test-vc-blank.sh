#!/bin/sh
# The VideoCore model holds the blank frame a VideoCore application would paint over.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -O2 -Wall -I"$here/../../runner" "$here/test-vc-blank.c" -o "$tmp/test-vc-blank"
"$tmp/test-vc-blank"
