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
awk '/elif disk_ejected/,/elif \[ "\$off"/' "$src" > /tmp/usbd-eject-branch.$$
grep -q 'staying in disk mode until the cable is out' /tmp/usbd-eject-branch.$$ ||
    fail "host eject no longer stays in disk mode"
grep -q 'leave "\$guest"' /tmp/usbd-eject-branch.$$ &&
    fail "host eject still leaves disk mode"
rm -f /tmp/usbd-eject-branch.$$

# Run the daemon's own disk-mode decision, one poll per call.
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
sed -n '/^disk_ejected() {/,/^}/p' "$src" > "$tmp/fn"
{ echo 'poll() {'; sed -n '/^    if vbus; then off=0; else off=/,/^done$/p' "$src" | sed '$d'; echo '}'; } >> "$tmp/fn"
# shellcheck disable=SC1090
. "$tmp/fn"
MSC_STATE=$tmp FFS_FUNC=$tmp/none
vbus() { [ "$power" = 1 ]; }
disk_fn_exists() { return 0; }
log() { :; }
leave() { left=$((left + 1)); }
polls() { i=0; while [ "$i" -lt "$1" ]; do poll; i=$((i + 1)); done; }
begin() { in_disk=1 off=0 left=0 eject_said=0 seen_config=1 gone=0 guest=ipod power=1; }

begin
: > "$tmp/ejected-lun0"
polls 5
[ "$in_disk" = 1 ] && [ "$left" = 0 ] || fail "an eject with the cable in left disk mode"
power=0; polls 2; power=1; polls 1
[ "$in_disk" = 1 ] || fail "a short power dip after an eject left disk mode"
power=0; polls 3
[ "$in_disk" = 0 ] && [ "$left" = 1 ] || fail "pulling the cable after an eject did not leave disk mode"

rm -f "$tmp/ejected-lun0"
begin
polls 3
[ "$in_disk" = 1 ] || fail "disk mode ended with the cable in"
power=0; polls 3
[ "$in_disk" = 0 ] && [ "$left" = 1 ] || fail "pulling the cable without an eject did not leave disk mode"

grep -q 'usb-cable-ask' "$src" || fail "idle cable ask file is missing"
grep -q 'asking Charge or Sync' "$src" || fail "idle cable no longer asks Charge or Sync"
grep -q 'USB cable: Sync; entering disk mode' "$src" || fail "Sync answer does not enter disk mode"

echo "test-usbd-eject-stay: ok"
