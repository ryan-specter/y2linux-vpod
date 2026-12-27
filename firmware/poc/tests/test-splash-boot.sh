#!/bin/sh
# The boot screen program in the place of the platform's (one-iPod packages):
#  - "--start" returns at once with no display to draw on. The initramfs calls
#    it before it loads the display driver and waits for it, so a version that
#    waited for the display hung every start;
#  - the Apple splash (single-firmware) stays clean (logo alone) for routine
#    phases before and after boot; the Full splash shows wordmark + tagline,
#    then "Starting Iridium + vPod" after switch_root; maintenance phases keep
#    their action line, and a failed start draws the Classic error page.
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
cc -std=gnu99 -O2 -Wall -I"$poc" -I"$tmp/inc" -DIR_BOOT_APPLE=0 \
    -o "$tmp/splash-full" "$poc/iridium-splash.c" -lm
[ ! -e /dev/dri/card0 ] || { echo "test-splash-boot: SKIP (this computer has a display)"; exit 0; }
begin=$(date +%s)
timeout 10 "$tmp/splash" --quiet-if-normal || :
timeout 10 "$tmp/splash" --start || [ $? -ne 124 ] || fail "--start waits for the display: the Y2 would never start"
[ $(($(date +%s) - begin)) -le 3 ] || fail "--start took too long"
pkill -f "$tmp/splash" 2>/dev/null || :
strings "$tmp/splash" | grep -qx "Starting Iridium" && fail "old pre-boot Starting Iridium line is left"
strings "$tmp/splash" | grep -q "Starting System" && fail "an old status line is left"
strings "$tmp/splash" | grep -q "Hold Power for 10 seconds" && fail "old power-button instruction is left"
strings "$tmp/splash" | grep -q "Can't Start Up" || fail "error page heading is missing"
strings "$tmp/splash-full" | grep -q "Powered by Y2Linux" || fail "full pre-boot tagline is missing"
strings "$tmp/splash-full" | grep -q "Starting Iridium + vPod" || fail "full post-boot caption is missing"

# Rendered through the program's own test mode: the Apple splash keeps the
# clean logo through routine phases, before and after boot; a maintenance
# phase and a failed start each change the frame.
mkdir -p "$tmp/run"
echo start > "$tmp/run/phase"
timeout 30 "$tmp/splash" --test "$tmp/run" "$tmp/run/sock" &
pid=$!
sleep 1
cp "$tmp/run/frame.raw" "$tmp/a.raw" 2>/dev/null || fail "no frame was drawn"
echo storage_discovery > "$tmp/run/phase"
sleep 1
cmp -s "$tmp/run/frame.raw" "$tmp/a.raw" || fail "routine pre-boot phase drew a status line"
echo media_setup > "$tmp/run/phase"
sleep 1
cmp -s "$tmp/run/frame.raw" "$tmp/a.raw" || fail "routine post-boot phase drew a caption on the Apple splash"
echo card_setup > "$tmp/run/phase"
sleep 1
cmp -s "$tmp/run/frame.raw" "$tmp/a.raw" && fail "maintenance caption was not drawn"
cp "$tmp/run/frame.raw" "$tmp/b.raw"
echo rescue > "$tmp/run/phase"
sleep 1
cmp -s "$tmp/run/frame.raw" "$tmp/b.raw" && fail "failed start did not draw the error page"
cmp -s "$tmp/run/frame.raw" "$tmp/a.raw" && fail "error page equals the boot logo frame"
kill "$pid" 2>/dev/null || :
wait "$pid" 2>/dev/null || :

# The Full splash changes from wordmark + tagline to the post-boot caption too.
mkdir -p "$tmp/run-full"
echo start > "$tmp/run-full/phase"
timeout 30 "$tmp/splash-full" --test "$tmp/run-full" "$tmp/run-full/sock" &
pid=$!
sleep 1
cp "$tmp/run-full/frame.raw" "$tmp/f.raw" 2>/dev/null || fail "full splash drew no frame"
echo media_setup > "$tmp/run-full/phase"
sleep 1
cmp -s "$tmp/run-full/frame.raw" "$tmp/f.raw" && fail "full post-boot caption was not drawn"
kill "$pid" 2>/dev/null || :
wait "$pid" 2>/dev/null || :
echo "test-splash-boot: ok"
