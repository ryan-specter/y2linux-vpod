#!/bin/sh
# Build and run the PMU cable-contract test (firmware/runner/pmu_cable.h).
set -e
root=$(cd "$(dirname "$0")/../../.." && pwd)
cc -O2 -Wall -Wextra -std=gnu99 -I"$root/firmware/runner" \
   -o /tmp/test-pmu-cable "$root/firmware/poc/tests/test-pmu-cable.c"
/tmp/test-pmu-cable
# Wiring the arithmetic cannot see: the reader must refresh only on the cable
# registers, and each edge sample must print 0x4b before 0x12. Removing either
# line fails here.
rgrep() { grep -qF "$1" "$root/firmware/runner/s5l8702.c"; }
rgrep 'reg == 0x03u || reg == 0x12u || reg == 0x4bu) pmu_cable_edge'
rgrep 'pmu edge %s: 4b=%02x 12=%02x 03=%02x'
rgrep 'pmu reset: 4b=%02x 12=%02x 03=%02x'
rgrep 'pmu trace %s (PMU_TRACE)'
rgrep 'pmu_read_value(reg, pmu_vbus(), s5l.pmu)'
sed -n '/void s5l8702_pmu_tick(void)/,/^}/p' "$root/firmware/runner/s5l8702.c" | grep -qF 'pmu_cable_edge();'
rgrep 'pmu_latch_next(s5l.pmu[0x03], pmu_cable_state, live)'
rgrep 'build %s'
grep -q 's5l8702_pmu_tick();' "$root/firmware/runner/cpu.c"
! grep -q 'reg == 0x12u) rv = pmu_read_value' "$root/firmware/runner/s5l8702.c"
echo "pmu cable wiring: ok"
