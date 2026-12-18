#!/bin/sh
# Run the native USB bridge remap + ARC VBUS/reset unit test.
# Uses a Linux container if Linux UAPI headers are unavailable on host.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)

if [ -z "${IRIDIUM_TEST_IN_CONTAINER:-}" ] && [ ! -e /usr/include/linux/types.h ]; then
    # The Colima container network intermittently refuses the Debian CDN; retries keep tests deterministic.
    exec docker run --rm --network host -v "$root":/src -w /src -e IRIDIUM_TEST_IN_CONTAINER=1 debian:bookworm sh -c \
        'for i in 1 2 3; do apt-get -o Acquire::Retries=10 update -qq >/dev/null && DEBIAN_FRONTEND=noninteractive apt-get -o Acquire::Retries=10 install -y -qq gcc >/dev/null && break; sleep 5; done; sh /src/firmware/poc/tests/test-usb-remap.sh'
fi

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cc -O2 -Wall -Wextra -I"$root/firmware/runner" \
    "$here/test-usb-remap.c" "$root/firmware/runner/usb_bridge.c" "$root/firmware/runner/dev_arc.c" \
    "$root/firmware/runner/cable.c" "$root/firmware/runner/usb_role.c" \
    -Wl,--wrap=usb_bridge_ep_write \
    -o "$tmp/test-usb-remap"
"$tmp/test-usb-remap"

# The controller model must preserve the guest's TD boundaries: a data TD and
# its CSW TD are separate host transfers, even when their total is below the
# 512-byte bulk packet size.
cc -O2 -Wall -Wextra -I"$root/firmware/runner" \
    "$here/test-usb-in-chunks.c" "$root/firmware/runner/dev_arc.c" \
    -o "$tmp/test-usb-in-chunks"
"$tmp/test-usb-in-chunks"
