#!/bin/sh
# Host unit test for s5l8702.c and MSR immediate trap encoding in privtrap.c.
set -eu
# 32-bit ARMv7 hosts (the Y1/Y2): build with the product runner's Cortex-A7
# NEON/VFPv4 flags; tests also use 64-bit file offsets like the product build.
arm_flags=""
case $(uname -m) in
    armv7*|armv8l) arm_flags="-mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -marm" ;;
esac
here=$(cd "$(dirname "$0")" && pwd)
runner=$(cd "$here/../../runner" && pwd)
out=$(mktemp)
trap 'rm -f "$out"' EXIT
# The model maps guest RAM at fixed low addresses; on 32-bit ARM those
# overlap AddressSanitizer's shadow region and the run dies inside ASan, so
# keep only the undefined-behaviour checks there.
case $(uname -m) in
    arm*) san=-fsanitize=undefined ;;
    *) san=-fsanitize=address,undefined ;;
esac
# On Linux the guest RTC test intercepts clock_settime() and time() so it can
# act like the root runner without touching the host clock.
clockwrap=""
case $(uname -s) in
    Linux) clockwrap="-DS5L8702_TEST_CLOCK_WRAP -Wl,--wrap=clock_settime -Wl,--wrap=time" ;;
esac
cc $arm_flags -D_FILE_OFFSET_BITS=64 -std=gnu99 -O2 -Wall -Wextra -Werror $san $clockwrap \
    -DS5L8702_TEST_AAC -I"$runner" "$here/test-s5l8702.c" "$runner/s5l8702.c" "$runner/alac.c" "$runner/jobs.c" "$runner/privtrap.c" \
    "$runner/dev_dwc2.c" "$runner/usb_classic.c" "$runner/uartc.c" "$runner/dock.c" "$runner/cable.c" \
    "$runner/acc.c" -lm -o "$out"
"$out"
