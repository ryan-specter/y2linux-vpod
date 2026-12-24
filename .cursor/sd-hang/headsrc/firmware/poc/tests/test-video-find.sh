#!/bin/sh
# The retail mplayer selects a passthru stream (no file); the host resolves
# the movie from the guest's own file read on the virtual disk, waits for that
# read on a select, and replays the record on mp_play, with a tagged fallback
# to the first movie when no read follows the select. Builds that into a test.
#
# -Wno-format-truncation: every path here is built from the test's own short
# base and checked by its snprintf/sizeof use; the compiler cannot know that
# an environment volume (PODIUM_MEDIA) is short, and its worst-case warning
# does not describe a real path.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/test-video-find.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
cc -O2 -Wall -Wno-format-truncation -I"$here/../../runner" "$here/test-video-find.c" -o "$tmp/test-video-find" -lm
"$tmp/test-video-find"
