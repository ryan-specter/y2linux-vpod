#!/bin/sh
# podium-flags switches/set: the Wi-Fi and USB SSH menu switches change one
# interface each, leave the other alone, win over flag files set earlier, and
# agree with what "allow" reports (which is what the listeners follow).
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
script="$here/../podium-flags"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/card" "$tmp/flags/manual" "$tmp/flags/disk" "$tmp/run" "$tmp/logs"

pf() {
    PODIUM_CARD="$tmp/card" PODIUM_FLAGS="$tmp/flags" PODIUM_RUN="$tmp/run" \
        PODIUM_FLAGS_LOG="$tmp/logs/flags.log" "$script" "$@"
}

want_switches() { # $1 = expected "wifi usb wifi_guest", $2 = name
    got=$(pf switches | sed 's/^[a-z_]*=//' | tr '\n' ' ' | sed 's/ $//')
    if [ "$got" != "$1" ]; then
        echo "FAIL $2: switches '$got', want '$1'"
        exit 1
    fi
}

want_allow() { # $1 = usb|wifi, $2 = expected exit status, $3 = name
    set +e
    pf allow "$1"
    got=$?
    set -e
    if [ "$got" != "$2" ]; then
        echo "FAIL $3: allow $1 gave $got, want $2"
        exit 1
    fi
}

# A release image ships ssh_no: both interfaces off.
: > "$tmp/flags/manual/ssh_no"
want_switches "off off off" "release default"
want_allow wifi 1 "release default"
want_allow usb 1 "release default"

pf set wifi on
want_switches "on off off" "Wi-Fi turned on alone"
want_allow wifi 0 "Wi-Fi on"
want_allow usb 1 "USB stays off when Wi-Fi turns on"
[ -e "$tmp/flags/manual/ssh_usb_no" ] || { echo "FAIL ssh_usb_no not written"; exit 1; }

pf set usb on
want_switches "on on off" "both on"
want_allow usb 0 "USB on"
[ -z "$(ls "$tmp/flags/manual")" ] || { echo "FAIL both on should leave no flag"; exit 1; }

pf set wifi off
want_switches "off on off" "USB only"
want_allow wifi 1 "Wi-Fi off with USB on"
want_allow usb 0 "USB still on"
[ -e "$tmp/flags/manual/ssh_wifi_no" ] || { echo "FAIL ssh_wifi_no not written"; exit 1; }

pf set usb off
want_switches "off off off" "both off again"
[ -e "$tmp/flags/manual/ssh_no" ] || { echo "FAIL ssh_no not written"; exit 1; }

# A flag on the card and the recovery file: the menu's choice wins.
rm -f "$tmp/flags/manual/ssh_no"
: > "$tmp/card/ssh_no"
want_switches "off off off" "card ssh_no"
pf set wifi on
want_switches "on off off" "menu wins over the card's ssh_no"
[ ! -e "$tmp/card/ssh_no" ] || { echo "FAIL card ssh_no left behind"; exit 1; }

: > "$tmp/card/ssh_on"
want_switches "on on off" "ssh_on forces both on"
pf set usb off
want_switches "on off off" "menu wins over ssh_on"
[ ! -e "$tmp/card/ssh_on" ] || { echo "FAIL card ssh_on left behind"; exit 1; }

# The keep-Wi-Fi-SSH-while-a-firmware-runs switch is separate.
pf set wifi-guest on
want_switches "on off on" "wifi-guest on"
pf set wifi-guest off
want_switches "on off off" "wifi-guest off"

set +e
pf set wifi maybe 2>/dev/null
rc=$?
set -e
[ "$rc" = 2 ] || { echo "FAIL bad value gave $rc, want 2"; exit 1; }

echo "test-ssh-switches: PASS"
