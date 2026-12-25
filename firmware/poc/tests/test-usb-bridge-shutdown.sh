#!/bin/sh
# Regression test for usb_bridge.c shutdown and bus-reset races.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
if [ -z "${IRIDIUM_TEST_IN_CONTAINER:-}" ] && [ ! -e /usr/include/linux/types.h ]; then
    exec docker run --rm -v "$root":/src -w /src -e IRIDIUM_TEST_IN_CONTAINER=1 gcc:13 \
        sh /src/firmware/poc/tests/test-usb-bridge-shutdown.sh
fi
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cc -std=gnu99 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I"$root/firmware/runner" \
    "$here/test-usb-bridge-shutdown.c" "$root/firmware/runner/usb_role.c" \
    -lpthread -o "$tmp/test-usb-bridge-shutdown"
"$tmp/test-usb-bridge-shutdown"
