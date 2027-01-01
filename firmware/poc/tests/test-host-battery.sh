#!/bin/sh
# Build and run the host battery/charging contract test
# (firmware/runner/host_battery.h).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
runner=$(cd "$here/../../runner" && pwd)
out=$(mktemp)
trap 'rm -f "$out"' EXIT
cc -std=gnu99 -O2 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I"$runner" "$here/test-host-battery.c" -o "$out"
"$out"
# Wiring the header alone cannot see: the runner must parse the file through
# host_battery_parse, and the JSON contract must suppress the per-tick cable
# edge poll so a JSON-driven host does not re-read the file every tick.
grep -qF 'host_battery_parse(json, cable, mark_on, &r)' "$runner/s5l8702.c"
grep -qF '!s5l_host_contract && pmu_live_cable() != (s5l.batt_state != '\''u'\'')' "$runner/s5l8702.c"
echo "host battery wiring: ok"
