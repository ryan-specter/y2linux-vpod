#!/bin/sh
# Run the native FM radio remote test: dock.c and acc.c with a hand-played
# guest (the container build links the rest of the runner as well).
# No player, no compiler toolchain for ARM and no accessory are needed: the
# test feeds the accessory the bytes a firmware would send and reads its
# answers, with the FM state and RDS files in a temporary directory.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

if command -v cc >/dev/null 2>&1; then
    # acc.c is here too: its capture path follows the menu's FM row, which
    # is the sound the accessory's tuner feeds.
    # The accessory itself: dock.c and the capture path it feeds. The rest of
    # the runner (USB, GPIO, machine) is not part of this test, and linking it
    # would need stubs for the machine the accessory never touches.
    cc -O2 -Wall -Wextra -I"$root/firmware/runner" \
        "$here/test-dock.c" "$root/firmware/runner/dock.c" \
        "$root/firmware/runner/acc.c" "$root/firmware/runner/cable.c" \
        "$root/firmware/runner/usb_role.c" -o "$tmp/test-dock"
    "$tmp/test-dock"
    exit 0
fi

# No host compiler: run the same test in a disposable Debian container.
docker run --rm --network host -v "$root":/src -w /src debian:bookworm \
    sh -c 'apt-get -o Acquire::Retries=10 update -qq >/dev/null &&
            DEBIAN_FRONTEND=noninteractive apt-get -o Acquire::Retries=10 install -y -qq gcc libc6-dev >/dev/null &&
            cc -O2 -Wall -Wextra -I/src/firmware/runner \
                /src/firmware/poc/tests/test-dock.c /src/firmware/runner/dock.c \
                /src/firmware/runner/acc.c /src/firmware/runner/cable.c \
                /src/firmware/runner/usb_role.c -o /tmp/test-dock &&
            /tmp/test-dock'
