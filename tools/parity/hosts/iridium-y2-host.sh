#!/bin/sh
# parity-host: iridium-y2
# Built-in iridium-y2 host check: the host capability contract self-test in a
# detached worktree of platform/iridium-y2. No Y2 device is contacted.
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
PARITY_ROOT=$(CDPATH= cd -- "$here/../../.." && pwd)
. "$PARITY_ROOT/tools/parity/lib/hostlib.sh"
parity_parse "iridium-y2-host" "$@"

evdir="$PARITY_EVIDENCE_DIR"
log="$evdir/test-iridium-contract.log"

wt=$(parity_worktree platform/iridium-y2 wt-iridium-y2 platform/iridium-y2) || {
    printf 'could not create a detached worktree of platform/iridium-y2\n' >"$log"
    logrel=$(parity_rel "$log")
    parity_emit skip "could not create a detached worktree of platform/iridium-y2" "$logrel"
    exit 0
}

set +e
( cd "$wt/platform/iridium-y2" && sh test-iridium-contract.sh ) >"$log" 2>&1
rc=$?
set -e
logrel=$(parity_rel "$log")
if [ "$rc" -eq 0 ]; then
    parity_emit pass "test-iridium-contract.sh PASS (host contract only; no Y2 device attached, feature rows need device checks)" "$logrel"
    exit 0
fi
tail=$(tail -n 3 "$log" | tr '\n' ' ')
parity_emit fail "test-iridium-contract.sh exit $rc: $tail" "$logrel"
exit 1
