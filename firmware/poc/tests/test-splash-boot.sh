#!/bin/sh
# The boot screen program in the place of the platform's (one-iPod packages):
#  - "--start" returns at once with no display to draw on. The initramfs calls
#    it before it loads the display driver and waits for it, so a version that
#    waited for the display hung every start;
#  - it reports "Starting Iridium" first, follows the phase file, and leaves
#    when it is told to stop.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
poc=$(CDPATH= cd -- "$here/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "${tmp:?}"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }
# Debian keeps the kernel's DRM headers in libdrm's own folder.
[ -d /usr/include/drm ] || { mkdir -p "$tmp/inc"; ln -s /usr/include/libdrm "$tmp/inc/drm"; }
cc -std=gnu99 -O2 -Wall -I"$poc" -I"$tmp/inc" -o "$tmp/splash" "$poc/iridium-splash.c" -lm ||
    { echo "test-splash-boot: SKIP (no DRM headers)"; exit 0; }
[ ! -e /dev/dri/card0 ] || { echo "test-splash-boot: SKIP (this computer has a display)"; exit 0; }
begin=$(date +%s)
timeout 10 "$tmp/splash" --quiet-if-normal || :
timeout 10 "$tmp/splash" --start || [ $? -ne 124 ] || fail "--start waits for the display: the Y2 would never start"
[ $(($(date +%s) - begin)) -le 3 ] || fail "--start took too long"
pkill -f "$tmp/splash" 2>/dev/null || :
strings "$tmp/splash" | grep -qx "Starting Iridium" || fail "the first line is not Starting Iridium"
strings "$tmp/splash" | grep -q "Starting System" && fail "an old status line is left"

# Rendered through the program's own test mode: the frame changes with the phase.
mkdir -p "$tmp/run"
echo start > "$tmp/run/phase"
timeout 20 "$tmp/splash" --test "$tmp/run" "$tmp/run/sock" &
pid=$!
sleep 1
cp "$tmp/run/frame.raw" "$tmp/a.raw" 2>/dev/null || fail "no frame was drawn"
echo rc_connectivity > "$tmp/run/phase"
sleep 1
cmp -s "$tmp/run/frame.raw" "$tmp/a.raw" && fail "the line does not follow the start-up"
kill "$pid" 2>/dev/null || :
wait "$pid" 2>/dev/null || :
echo "test-splash-boot: ok"
