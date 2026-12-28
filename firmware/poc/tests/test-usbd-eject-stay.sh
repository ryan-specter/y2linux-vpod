#!/bin/sh
# test-usbd-eject-stay: a host eject leaves disk mode up until the cable is out.
#
# Why: on 2026-12-25 20:33Z macOS Music unmounted the Alternative iPod volume
# and sent START STOP UNIT. podium-usbd treated that as the end of disk mode,
# stopped the USB screen and cold-booted the guest while the cable was still
# in. The owner saw Iridium restart. A real iPod stays on OK to Disconnect
# until the cable comes out.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
src=$here/../podium-usbd
fail() { echo "FAIL: $*" >&2; exit 1; }

sh -n "$src" || fail "podium-usbd has a syntax error"

# The eject branch must stay in disk mode. Leaving here is the crash.
awk '/elif disk_ejected; then/,/elif \[ "\$off"/' "$src" > /tmp/usbd-eject-branch.$$
grep -q 'staying in disk mode until the cable is out' /tmp/usbd-eject-branch.$$ ||
    fail "host eject no longer stays in disk mode"
grep -q 'leave "\$guest"' /tmp/usbd-eject-branch.$$ &&
    fail "host eject still leaves disk mode"
rm -f /tmp/usbd-eject-branch.$$

grep -q 'usb-cable-ask' "$src" || fail "idle cable ask file is missing"
grep -q 'asking Charge or Sync' "$src" || fail "idle cable no longer asks Charge or Sync"
grep -q 'USB cable: Sync; entering disk mode' "$src" || fail "Sync answer does not enter disk mode"

echo "test-usbd-eject-stay: ok"
