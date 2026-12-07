#!/bin/sh
# The retail mplayer selects passthru:0 0 (no file); the host resolves the
# movie from the guest's own file read on the virtual disk, with a tagged
# fallback to the first movie when no read is seen. Builds that into a test.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/test-video-find.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
cc -O2 -Wall -I"$here/../../runner" "$here/test-video-find.c" -o "$tmp/test-video-find" -lm
"$tmp/test-video-find"
