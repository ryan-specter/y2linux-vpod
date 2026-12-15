#!/bin/sh
# test-usbd-vbus: a zero on one power supply must not hide the USB cable.
#
# Why: on the Y2, y2-usb-input/online reads 0 while y2-usb-presence/online
# reads 1. podium-usbd used to return "no cable" as soon as any other supply
# read 0, so a connected computer never got the guest's USB port and the iPod
# never appeared in Finder or iTunes. The presence file is the USB witness;
# only a discharging battery may override it after an unplug.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
src=$here/../podium-usbd
fail() { echo "FAIL: $*" >&2; exit 1; }

sh -n "$src" || fail "podium-usbd has a syntax error"

awk '/^vbus\(\) \{/ { p = 1 } p { print } p && /^\}$/ { exit }' "$src" > "$tmp/vbus.sh"
[ -s "$tmp/vbus.sh" ] || fail "vbus is not in podium-usbd"
grep -q 'PODIUM_POWER_SUPPLY_DIR' "$src" || fail "the power-supply directory is not overridable"
grep -q 'PODIUM_VBUS_FILE' "$src" || fail "the presence file is not overridable"

mkdir -p "$tmp/ps/y2-usb-input" "$tmp/ps/y2-usb-presence" "$tmp/ps/BAT0"
POWER_SUPPLY=$tmp/ps
VBUS=$tmp/ps/y2-usb-presence/online
# shellcheck disable=SC1090
. "$tmp/vbus.sh"

set_state() { # set_state INPUT PRESENCE BATTERY
    printf '%s\n' "$1" > "$tmp/ps/y2-usb-input/online"
    printf '%s\n' "$2" > "$tmp/ps/y2-usb-presence/online"
    printf '%s\n' "$3" > "$tmp/ps/BAT0/status"
}

# The live Y2 case: input 0, presence 1, charging. The cable is in.
set_state 0 1 Charging
vbus || fail "a present USB cable was hidden by y2-usb-input=0"

# A real unplug: presence 0 and no other supply online.
set_state 0 0 Charging
if vbus; then fail "an absent USB cable was reported as present"; fi

# A stale presence bit after an unplug: the battery is discharging.
set_state 0 1 Discharging
if vbus; then fail "a stale presence bit overrode a discharging battery"; fi

# Another supply that does report the cable still wins.
set_state 1 0 Charging
vbus || fail "an online USB supply was ignored"

echo "test-usbd-vbus: ok"
