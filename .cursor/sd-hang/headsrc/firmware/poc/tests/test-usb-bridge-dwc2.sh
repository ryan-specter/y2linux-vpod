#!/bin/sh
# Host test: the iPod Classic's DWC2 core behind the runner's USB bridge
# (usb_bridge_dwc2.c), with the test playing the guest's driver and the bridge.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
runner="$root/firmware/runner"
out=$(mktemp)
trap 'rm -f "$out"' EXIT
cc -std=gnu99 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I"$runner" "$here/test-usb-bridge-dwc2.c" "$runner/dev_dwc2.c" \
    "$runner/usb_bridge_dwc2.c" -o "$out"
"$out"
