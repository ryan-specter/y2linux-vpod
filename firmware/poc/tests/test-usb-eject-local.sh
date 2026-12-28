#!/bin/sh
# Checks the host-eject handling in the runner's USB bridge (usb_bridge.c).
#
# A Mac sends START STOP UNIT with LoEj=0 (CDB[4]=0x00) for an eject; Linux
# sends LoEj=1 (0x02).  Only looking for 0x02 missed the Mac command, the
# guest never answered SCSI, and the computer looped in bus resets against a
# mounted-disk session that ignores resets.  Start=1 (0x01/0x03) is a load and
# must not end the session.  An unanswered eject gets a good CSW after a short
# wait so the computer's eject does not fail with a transport error.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
bridge="$root/runner/usb_bridge.c"

grep -q 'if (op == 0x1b && !(e->data\[19\] & 1u)) {' "$bridge" ||
    { echo "FAIL: START STOP UNIT eject does not accept LoEj=0/Start=0" >&2; exit 1; }
grep -q 'apple_send_csw(g_eject_tag)' "$bridge" ||
    { echo "FAIL: an unanswered eject has no local good status" >&2; exit 1; }
grep -q 'EJECT_ANSWER_MS' "$bridge" ||
    { echo "FAIL: the unanswered-eject wait is missing" >&2; exit 1; }

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cat > "$tmp/eject.c" <<'EOF'
#include <assert.h>
/* Start=0 is eject; Start=1 is load/start. */
static int is_eject(unsigned cdb4) { return (cdb4 & 1u) == 0; }
int main(void) {
    assert(is_eject(0x00));   /* macOS: Stop Unit, LoEj=0 */
    assert(is_eject(0x02));   /* Linux: LoEj=1, Start=0 */
    assert(!is_eject(0x01));  /* Start */
    assert(!is_eject(0x03));  /* LoEj=1, Start=1 (load) */
    return 0;
}
EOF
cc -std=gnu99 -O2 -Wall -Wextra -Werror "$tmp/eject.c" -o "$tmp/eject"
"$tmp/eject"
echo "test-usb-eject-local: ok"
