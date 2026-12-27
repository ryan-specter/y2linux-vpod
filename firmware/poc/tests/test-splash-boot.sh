#!/bin/sh
# The boot screen program in the place of the platform's boot splash:
#  - "--start" returns at once with no display to draw on. The initramfs calls
#    it before it loads the display driver and waits for it, so a version that
#    waited for the display hung every start;
#  - normal startup and maintenance phases draw only the logo (Apple for
#    single-firmware packages, the Iridium wordmark for Full) with a turning
#    loading throbber and no caption; routine phases never paint text;
#  - a failed start still draws the Classic error page with its words, and the
#    error page does not animate.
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
strings "$tmp/splash" | grep -q "Starting" && fail "a startup caption is still in the apple splash"
strings "$tmp/splash-full" | grep -q "Starting" && fail "a startup caption is still in the full splash"
strings "$tmp/splash" | grep -q "Powered by Y2Linux" && fail "old tagline is still in the apple splash"
strings "$tmp/splash" | grep -q "Hold Power for 10 seconds" && fail "old power-button instruction is left"
strings "$tmp/splash" | grep -q "Setting Up Your Card" && fail "maintenance caption is still in the splash"
strings "$tmp/splash" | grep -q "Checking Storage" && fail "maintenance caption is still in the splash"
strings "$tmp/splash" | grep -q "Can't Start Up" || fail "error page heading is missing"
strings "$tmp/splash-full" | grep -q "Can't Start Up" || fail "error page heading is missing from the full splash"

# Rendered through the program's own test mode: the Apple splash keeps the
# clean logo and turns its throbber through routine and maintenance phases;
# a failed start replaces it with the static Classic error page in words.
mkdir -p "$tmp/run"
echo start > "$tmp/run/phase"
timeout 30 "$tmp/splash" --test "$tmp/run" "$tmp/run/sock" &
pid=$!
sleep 0.5
cp "$tmp/run/frame.raw" "$tmp/a.raw" 2>/dev/null || fail "no frame was drawn"
sleep 0.4
cp "$tmp/run/frame.raw" "$tmp/a2.raw"
cmp -s "$tmp/a.raw" "$tmp/a2.raw" && fail "loading throbber did not animate"
echo storage_discovery > "$tmp/run/phase"
sleep 0.4
cp "$tmp/run/frame.raw" "$tmp/s1.raw"
sleep 0.4
cmp -s "$tmp/s1.raw" "$tmp/run/frame.raw" && fail "loading throbber stopped after a routine phase"
echo card_setup > "$tmp/run/phase"
sleep 0.4
cp "$tmp/run/frame.raw" "$tmp/s2.raw"
sleep 0.4
cmp -s "$tmp/s2.raw" "$tmp/run/frame.raw" && fail "loading throbber stopped during card setup"
echo rescue > "$tmp/run/phase"
sleep 0.5
cp "$tmp/run/frame.raw" "$tmp/b.raw"
cmp -s "$tmp/b.raw" "$tmp/a.raw" && fail "error page equals the boot logo frame"
sleep 0.4
cmp -s "$tmp/b.raw" "$tmp/run/frame.raw" || fail "error page changed frame"
kill "$pid" 2>/dev/null || :
wait "$pid" 2>/dev/null || :

# The Full splash turns the same throbber under the Iridium wordmark, with no
# post-boot caption change.
mkdir -p "$tmp/run-full"
echo start > "$tmp/run-full/phase"
timeout 30 "$tmp/splash-full" --test "$tmp/run-full" "$tmp/run-full/sock" &
pid=$!
sleep 0.5
cp "$tmp/run-full/frame.raw" "$tmp/f.raw" 2>/dev/null || fail "full splash drew no frame"
sleep 0.4
cmp -s "$tmp/f.raw" "$tmp/run-full/frame.raw" && fail "full splash throbber did not animate"
echo media_setup > "$tmp/run-full/phase"
sleep 0.4
cp "$tmp/run-full/frame.raw" "$tmp/f2.raw"
sleep 0.4
cmp -s "$tmp/f2.raw" "$tmp/run-full/frame.raw" && fail "full splash stopped animating after boot"
kill "$pid" 2>/dev/null || :
wait "$pid" 2>/dev/null || :
echo "test-splash-boot: ok"
