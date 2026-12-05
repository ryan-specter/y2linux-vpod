#!/bin/sh
# Exercise podium-thermal against a fake thermal zone and cpufreq policy.
#
# The guard is the only thing keeping a busy guest from running the MT6582 at
# its full 1.3 GHz indefinitely; this checks the ceiling it applies at start,
# the two temperature steps, and the restore after the zone cools.
set -eu

root=$(cd "$(dirname "$0")/../../.." && pwd)
tmp=$(mktemp -d)
pid=
cleanup() {
    [ -n "$pid" ] && kill "$pid" 2>/dev/null || :
    [ -n "$pid" ] && wait "$pid" 2>/dev/null || :
    rm -rf "$tmp"
}
trap cleanup EXIT INT TERM

mkdir -p "$tmp/zone" "$tmp/policy"
echo 70000 > "$tmp/zone/temp"
echo 1300000 > "$tmp/policy/scaling_max_freq"

PODIUM_THERMAL_ZONE="$tmp/zone" \
PODIUM_CPUFREQ_POLICY="$tmp/policy" \
PODIUM_THERMAL_LOG="$tmp/thermal.log" \
PODIUM_THERMAL_PID="$tmp/thermal.pid" \
    /bin/sh "$root/firmware/poc/podium-thermal" &
pid=$!

# The first action, before the loop, is the 1.04 GHz ceiling.
sleep 1
[ "$(cat "$tmp/policy/scaling_max_freq")" = 1040000 ] || {
    echo "test-thermal: the base ceiling was not applied" >&2
    exit 1
}

echo 85000 > "$tmp/zone/temp"
sleep 3
[ "$(cat "$tmp/policy/scaling_max_freq")" = 747500 ] || {
    echo "test-thermal: 85 C did not select 747 MHz" >&2
    exit 1
}

echo 90000 > "$tmp/zone/temp"
sleep 3
[ "$(cat "$tmp/policy/scaling_max_freq")" = 598000 ] || {
    echo "test-thermal: 90 C did not select 598 MHz" >&2
    exit 1
}

# 76 C is inside the hysteresis band: the hot step must stay.
echo 76000 > "$tmp/zone/temp"
sleep 3
[ "$(cat "$tmp/policy/scaling_max_freq")" = 598000 ] || {
    echo "test-thermal: the hysteresis band released too early" >&2
    exit 1
}

echo 70000 > "$tmp/zone/temp"
sleep 3
[ "$(cat "$tmp/policy/scaling_max_freq")" = 1040000 ] || {
    echo "test-thermal: cooling did not restore the base ceiling" >&2
    exit 1
}

grep -q "ceiling 598000" "$tmp/thermal.log" || {
    echo "test-thermal: the hot step was not logged" >&2
    exit 1
}

echo "test-thermal: ok"
