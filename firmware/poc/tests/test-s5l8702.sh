#!/bin/sh
# Host unit test for s5l8702.c and MSR immediate trap encoding in privtrap.c.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
runner=$(cd "$here/../../runner" && pwd)
out=$(mktemp)
trap 'rm -f "$out"' EXIT
cc -std=gnu99 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -DS5L8702_TEST_AAC -I"$runner" "$here/test-s5l8702.c" "$runner/s5l8702.c" "$runner/privtrap.c" \
    "$runner/dev_dwc2.c" "$runner/usb_classic.c" "$runner/uartc.c" "$runner/dock.c" "$runner/cable.c" \
    "$runner/acc.c" -lm -o "$out"
"$out"
