#!/bin/sh
# Video pacing through a small pipe: the shared runner drains the helper's
# pipe every slice (video_drain() in periodic()), not only on the 8 ms
# housekeeping tick, so Classic video plays at the helper's 25 fps.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
runner="$root/firmware/runner"

awk '/^static void periodic\(/,/^}/' "$runner/cpu.c" | grep -F 'video_drain();' >/dev/null ||
    { echo "test-video-pace: FAIL: periodic() does not call video_drain()" >&2; exit 1; }
grep -F 'void video_drain(void);' "$runner/video.h" >/dev/null ||
    { echo "test-video-pace: FAIL: video.h does not declare video_drain()" >&2; exit 1; }
grep -F 'video_drain();' "$runner/video.c" >/dev/null ||
    { echo "test-video-pace: FAIL: video_poll() does not call video_drain()" >&2; exit 1; }

tmp=$(mktemp -d "${TMPDIR:-/tmp}/test-video-pace.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
cc -O2 -Wall -Wno-unused-function -Wno-format-truncation -D_FILE_OFFSET_BITS=64 \
    -I"$runner" "$here/test-video-pace.c" -o "$tmp/test-video-pace" -lm
"$tmp/test-video-pace" "$tmp/test-video-pace"
