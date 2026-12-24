#!/bin/sh
# podium-flags allow wifi: ssh_no is authoritative outside a guest, the
# in-guest switch wins only inside one, and ssh_on overrides both.
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
script="$here/../podium-flags"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/card" "$tmp/flags/manual" "$tmp/flags/disk" "$tmp/run"

check() { # $1 = allow usb|wifi, $2 = expected, $3 = name
    set +e
    PODIUM_CARD="$tmp/card" PODIUM_FLAGS="$tmp/flags" PODIUM_RUN="$tmp/run" \
        "$script" allow "$1"
    got=$?
    set -e
    if [ "$got" != "$2" ]; then
        echo "FAIL $3: got $got, want $2"
        exit 1
    fi
}

: > "$tmp/flags/manual/ssh_no"
check wifi 1 "ssh_no outside a guest"

: > "$tmp/flags/manual/wifi_ssh_guest"
check wifi 1 "ssh_no wins over the guest switch"

rm -f "$tmp/flags/manual/ssh_no"
check wifi 0 "guest switch alone outside a guest"

rm -f "$tmp/flags/manual/wifi_ssh_guest"
: > "$tmp/flags/manual/ssh_on"
: > "$tmp/flags/manual/ssh_no"
check wifi 0 "ssh_on overrides ssh_no for Wi-Fi"
check usb 0 "ssh_on overrides ssh_no for USB"

rm -f "$tmp/flags/manual/ssh_on"
check wifi 1 "ssh_no alone"
check usb 1 "ssh_no alone for USB"

echo "flags allow usb|wifi: 7 cases pass"
