#!/bin/sh
# Build and run the PMU cable-contract test (firmware/runner/pmu_cable.h).
set -e
root=$(cd "$(dirname "$0")/../../.." && pwd)
cc -O2 -Wall -Wextra -std=gnu99 -I"$root/firmware/runner" \
   -o /tmp/test-pmu-cable "$root/firmware/poc/tests/test-pmu-cable.c"
/tmp/test-pmu-cable
