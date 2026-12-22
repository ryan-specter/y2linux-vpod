#!/bin/sh
# Run the native guest power-sense unit test: dev_i2c.c + dev_gpio.c with
# the bridge's real live USB switch (usb_bridge.c) and the USB controller
# model it needs (dev_arc.c). No player and no root are needed.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

if command -v cc >/dev/null 2>&1 && [ -e /usr/include/linux/usb/ch9.h ]; then
    cc -O2 -Wall -Wextra -I"$root/firmware/runner" \
        "$here/test-power.c" "$root/firmware/runner/usb_bridge.c" \
        "$root/firmware/runner/dev_arc.c" "$root/firmware/runner/dev_i2c.c" \
        "$root/firmware/runner/dev_gpio.c" "$root/firmware/runner/acc.c" \
        "$root/firmware/runner/dock.c" "$root/firmware/runner/cable.c" \
        "$root/firmware/runner/usb_role.c" \
        -lpthread -o "$tmp/test-power"
    "$tmp/test-power"
    exit 0
fi

# No host compiler or UAPI headers: run the same test in a disposable
# Debian container.
docker run --rm --network host -v "$root":/src -w /src debian:bookworm \
    sh -c 'apt-get -o Acquire::Retries=10 update -qq >/dev/null &&
            DEBIAN_FRONTEND=noninteractive apt-get -o Acquire::Retries=10 install -y -qq gcc libc6-dev >/dev/null &&
            cc -O2 -Wall -Wextra -I/src/firmware/runner \
                /src/firmware/poc/tests/test-power.c /src/firmware/runner/usb_bridge.c \
                /src/firmware/runner/dev_arc.c /src/firmware/runner/dev_i2c.c \
                /src/firmware/runner/dev_gpio.c /src/firmware/runner/acc.c \
                /src/firmware/runner/dock.c /src/firmware/runner/cable.c \
                /src/firmware/runner/usb_role.c \
                -lpthread -o /tmp/test-power &&
            /tmp/test-power'
