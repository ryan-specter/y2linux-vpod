#!/bin/sh
# parity-host: y2reborn-sdk
# Built-in y2reborn-sdk host check: the SDK package self-test in a detached
# worktree of platform/y2reborn-sdk. No device is contacted.
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
PARITY_ROOT=$(CDPATH= cd -- "$here/../../.." && pwd)
. "$PARITY_ROOT/tools/parity/lib/hostlib.sh"
parity_parse "y2reborn-sdk-host" "$@"

evdir="$PARITY_EVIDENCE_DIR"
log="$evdir/test-y2reborn-sdk.log"

wt=$(parity_worktree platform/y2reborn-sdk wt-y2reborn-sdk platform/y2reborn-sdk) || {
    printf 'could not create a detached worktree of platform/y2reborn-sdk\n' >"$log"
    logrel=$(parity_rel "$log")
    parity_emit skip "could not create a detached worktree of platform/y2reborn-sdk" "$logrel"
    exit 0
}

set +e
( cd "$wt/platform/y2reborn-sdk" && sh test-y2reborn-sdk.sh ) >"$log" 2>&1
rc=$?
set -e
logrel=$(parity_rel "$log")
if [ "$rc" -eq 0 ]; then
    parity_emit pass "test-y2reborn-sdk.sh PASS (SDK package/contract only; no device attached, feature rows need device checks)" "$logrel"
    exit 0
fi
tail=$(tail -n 3 "$log" | tr '\n' ' ')
parity_emit fail "test-y2reborn-sdk.sh exit $rc: $tail" "$logrel"
exit 1
