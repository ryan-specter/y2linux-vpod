#!/bin/sh
# Run the host test for podium-emulator.c's real hold, backlight and input
# paths. No player and no root are needed.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

CFLAGS="-O2 -Wall -Wextra -std=gnu99 -U_FORTIFY_SOURCE -ffunction-sections -fdata-sections"
LDFLAGS="-Wl,--gc-sections -Wl,--wrap=open -Wl,--wrap=fopen -Wl,--wrap=rename -Wl,--wrap=clock_gettime -lm -lpthread"

if command -v cc >/dev/null 2>&1 && [ -e /usr/include/linux/fb.h ] && [ -e /usr/include/linux/input.h ]; then
    cc $CFLAGS "$here/test-emulator-hal.c" $LDFLAGS -o "$tmp/test-emulator-hal"
    "$tmp/test-emulator-hal"
    exit 0
fi

# No host compiler or Linux UAPI headers: run the same test in a disposable
# Debian container.
docker run --rm --network host -v "$root":/src -w /src debian:bookworm \
    sh -c 'apt-get -o Acquire::Retries=10 update -qq >/dev/null &&
            DEBIAN_FRONTEND=noninteractive apt-get -o Acquire::Retries=10 install -y -qq gcc libc6-dev >/dev/null &&
            cc -O2 -Wall -Wextra -std=gnu99 -U_FORTIFY_SOURCE -ffunction-sections -fdata-sections \
                /src/firmware/poc/tests/test-emulator-hal.c \
                -Wl,--gc-sections -Wl,--wrap=open -Wl,--wrap=fopen -Wl,--wrap=rename -Wl,--wrap=clock_gettime \
                -lm -lpthread -o /tmp/test-emulator-hal &&
            /tmp/test-emulator-hal'
