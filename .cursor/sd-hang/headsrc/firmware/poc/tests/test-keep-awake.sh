#!/bin/sh
# Build and run the Keep screen on (USB) decision test (firmware/poc/keep_awake.c).
set -e
root=$(cd "$(dirname "$0")/../../.." && pwd)
cc -O2 -Wall -Wextra -std=gnu99 -I"$root/firmware/poc" \
   -o /tmp/test-keep-awake "$root/firmware/poc/tests/test-keep-awake.c" \
   "$root/firmware/poc/keep_awake.c"
/tmp/test-keep-awake
# Wiring the arithmetic cannot see: the front end must pass its real setting
# file and its real key sink, and the conduit's row must write the same file
# the unit reads. Removing any of these fails here.
rgrep() { grep -qF "$1" "$2"; }
rgrep '#include "keep_awake.h"' "$root/firmware/poc/podium-emulator.c"
rgrep 'KEEP_AWAKE_FLAG, F_OK' "$root/firmware/poc/podium-emulator.c"
rgrep 'keep_awake_tick(&io' "$root/firmware/poc/podium-emulator.c"
grep -q 'runner_key(g_keep_awake_rt, ch)' "$root/firmware/poc/podium-emulator.c"
grep -q 'keep_awake_poll(&runtime, last_state, &keep_awake_next)' \
    "$root/firmware/poc/podium-emulator.c"
grep -q 'keep_awake.c' "$root/tools/build-poc.sh"
grep -q '/data/podium/flags/manual/keep_awake_usb' "$root/firmware/poc/podium-conduit.c"
echo "keep-awake wiring: ok"
