#!/bin/sh
# Run the native USB bridge remap + ARC VBUS/reset unit test.
# Uses a Linux container if Linux UAPI headers are unavailable on host.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)

if [ -z "${IRIDIUM_TEST_IN_CONTAINER:-}" ] && [ ! -e /usr/include/linux/types.h ]; then
    exec docker run --rm -v "$root":/src -w /src -e IRIDIUM_TEST_IN_CONTAINER=1 debian:bookworm sh -c \
        'apt-get update -qq >/dev/null && DEBIAN_FRONTEND=noninteractive apt-get install -y -qq gcc >/dev/null && sh /src/firmware/poc/tests/test-usb-remap.sh'
fi

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cc -O2 -Wall -Wextra -I"$root/firmware/runner" \
    "$here/test-usb-remap.c" "$root/firmware/runner/usb_bridge.c" "$root/firmware/runner/dev_arc.c" \
    -o "$tmp/test-usb-remap"
"$tmp/test-usb-remap"
