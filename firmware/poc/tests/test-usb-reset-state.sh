#!/bin/sh
# Checks the bus-reset rule in the runner's USB bridge (usb_bridge.c): a reset
# is kept from the guest only while this runner's own session has the guest's
# disk ready, never because /run/podium/guest-usb-disk exists. A runner that
# was killed leaves that file behind; when the next runner trusted it, the
# computer's first bus reset never reached the guest, its control endpoint was
# never armed, and the computer's GET_DESCRIPTOR timed out until the cable was
# pulled (USB rig, 2026-12-21, Rockbox 6G; the rig A/B is in
# docs/evidence/2026-12-22-usb-stale-disk-state/). The raw-gadget path itself
# runs only on the rig or the player, so this test pins the source contract.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
bridge="$root/runner/usb_bridge.c"

# The reset decision reads this run's state.
grep -q 'if (g_disk_on == 1) {' "$bridge"
# Nothing in the bridge decides from the file; it only writes it.
if grep -q 'access(BRIDGE_DISK_STATE' "$bridge"; then
    echo "FAIL: the bridge reads BRIDGE_DISK_STATE to decide" >&2
    exit 1
fi
# The first poll clears a file an earlier runner left, cable or not.
grep -q 'if (g_disk_on < 0) bridge_disk_state(0);' "$bridge"
# The state starts unknown, so that first clear always writes.
grep -q 'static int g_disk_on = -1;' "$bridge"
# INQUIRY is answered without a disk, so it does not make the disk ready.
if sed -n '/if (is_csw && !data\[12\] &&/,/bridge_disk_state(1)/p' "$bridge" | grep -q '== 0x12'; then
    echo "FAIL: an answered INQUIRY counts as a mounted disk" >&2
    exit 1
fi
# A bulk-only reset drops the guest's leftover answers before the computer is
# told that it is done; otherwise every later answer is one command late.
grep -B1 'bridge: bulk-only reset acknowledged' "$bridge" | grep -q 'ep_unblock(1);'
echo "test-usb-reset-state: ok"
