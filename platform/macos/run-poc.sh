#!/bin/sh
# Run the macOS vPod PoC: native iPod Classic shell + the real Classic firmware.
# Set VPOD_CAPTURE_PATH=/tmp/vpod.png to save a PNG of the app window after the
# first guest frame; VPOD_CAPTURE_DELAY sets the wait in seconds.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
out="$here/.build"

[ -x "$out/vpod-mac" ] && [ -x "$out/runner-host" ] && [ -f "$out/disk.img" ] || "$here/build.sh"

export VPOD_ROOT="$root"
cd "$root"
exec "$out/vpod-mac"
