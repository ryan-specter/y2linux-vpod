#!/bin/sh
# Run the native accessory-source unit test: acc.c with the two models that
# present it (dev_i2c.c's PMU accessory channel and dev_i2s.c's RX FIFO), the
# real USB switch the power model reads (usb_bridge.c, dev_arc.c) and the GPIO
# model. No player, no root and no microphone are needed: the test feeds the
# capture path from a file and a FIFO.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

if command -v cc >/dev/null 2>&1 && [ -e /usr/include/linux/usb/ch9.h ]; then
    cc -O2 -Wall -Wextra -I"$root/firmware/runner" \
        "$here/test-accessory.c" "$root/firmware/runner/acc.c" \
        "$root/firmware/runner/dock.c" \
        "$root/firmware/runner/dev_i2s.c" "$root/firmware/runner/dev_i2c.c" \
        "$root/firmware/runner/dev_gpio.c" "$root/firmware/runner/usb_bridge.c" \
        "$root/firmware/runner/cable.c" "$root/firmware/runner/usb_role.c" \
        "$root/firmware/runner/dev_arc.c" -lpthread -lm -o "$tmp/test-accessory"
    "$tmp/test-accessory"
    exit 0
fi

# No host compiler or UAPI headers: run the same test in a disposable
# Debian container.
docker run --rm --network host -v "$root":/src -w /src debian:bookworm \
    sh -c 'apt-get -o Acquire::Retries=10 update -qq >/dev/null &&
            DEBIAN_FRONTEND=noninteractive apt-get -o Acquire::Retries=10 install -y -qq gcc libc6-dev >/dev/null &&
            cc -O2 -Wall -Wextra -I/src/firmware/runner \
                /src/firmware/poc/tests/test-accessory.c /src/firmware/runner/acc.c \
                /src/firmware/runner/dock.c \
                /src/firmware/runner/dev_i2s.c /src/firmware/runner/dev_i2c.c \
                /src/firmware/runner/dev_gpio.c /src/firmware/runner/usb_bridge.c \
                /src/firmware/runner/cable.c /src/firmware/runner/usb_role.c \
                /src/firmware/runner/dev_arc.c -lpthread -lm -o /tmp/test-accessory &&
            /tmp/test-accessory'
