#!/bin/sh
# Checks that computer-triggered Apple firmware update/restore requests are
# recognised off the guest's visible disk and wired to the on-device flows.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
bridge="$root/runner/usb_bridge.c"
conduit="$root/poc/podium-conduit.c"
grep -q 'APPLE_RESTORE_REQUEST "/run/podium/usb-restore-request"' "$bridge"
grep -q 'APPLE_UPDATE_REQUEST "/run/podium/usb-update-request"' "$bridge"
grep -q 'sub == 0x94' "$bridge"
grep -q 'sub == 0x92' "$bridge"
grep -q 'g_apple_upload && !g_apple_restore' "$bridge"
grep -q 'if (!apple_local)' "$bridge"
grep -q 'op == 0x04' "$bridge"
# A WRITE to LBA 0 is the data volume's boot sector, written by every mount
# and format, so it must never be taken for a restore request again.
! grep -q 'host_lba == 0' "$bridge"
grep -q 'unlink(APPLE_RESTORE_REQUEST)' "$bridge"
grep -q 'usb_rc = usb_request_install' "$conduit"
grep -q 'USB_RESTORE_REQ "/run/podium/usb-restore-request"' "$conduit"
grep -q 'iridium-format-vpod --yes' "$conduit"
grep -q 'usb_request_install' "$conduit"
grep -q 'stopping the guest' "$conduit"
echo "test-usb-apple-request: ok"
