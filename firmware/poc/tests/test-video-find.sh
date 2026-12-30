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
# 32-bit ARMv7 hosts (the Y1/Y2): build with the product runner's Cortex-A7
# NEON/VFPv4 flags; tests also use 64-bit file offsets like the product build.
arm_flags=""
case $(uname -m) in
    armv7*|armv8l) arm_flags="-mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -marm" ;;
esac
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/test-video-find.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
cc $arm_flags -D_FILE_OFFSET_BITS=64 -O2 -Wall -Wno-format-truncation -I"$here/../../runner" "$here/test-video-find.c" -o "$tmp/test-video-find" -lm
"$tmp/test-video-find"
