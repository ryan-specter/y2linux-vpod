#!/bin/sh
# The retail mplayer selects passthru:0 0 (no file); the host must find the
# movie on the media tree. Builds the service's discovery into a host test.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/test-video-find.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
cc -O2 -Wall -I"$here/../../runner" "$here/test-video-find.c" -o "$tmp/test-video-find" -lm
"$tmp/test-video-find"
