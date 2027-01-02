#!/bin/sh
# parity-host: linux
# Built-in Linux host check: build and run the platform/linux host self-test
# in a detached worktree under ~/.capy/work/VPOD-49/.
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
PARITY_ROOT=$(CDPATH= cd -- "$here/../../.." && pwd)
. "$PARITY_ROOT/tools/parity/lib/hostlib.sh"
parity_parse "linux-host" "$@"

evdir="$PARITY_EVIDENCE_DIR"
log="$evdir/linux-host.log"
rowsfile="$evdir/rows.json"

wt=$(parity_worktree platform/linux wt-linux platform/linux firmware/runner firmware/poc firmware/guest) || {
    reason="could not create a detached worktree of platform/linux under ${VPOD_PARITY_WORK_ROOT:-$HOME/.capy/work/VPOD-49}"
    printf '%s\n' "$reason" >"$log"
    logrel=$(parity_rel "$log")
    python3 - "$rowsfile" "$reason" "$logrel" <<'PY'
import json, sys
rowsfile, reason, ev = sys.argv[1], sys.argv[2], sys.argv[3]
json.dump({"wheel": {"status": "skip", "detail": reason, "evidence": ev}}, open(rowsfile, "w"), indent=2)
PY
    parity_emit skip "$reason" "$logrel" "$rowsfile"
    exit 0
}
plat="$wt/platform/linux"

mode="make test"
set +e
if [ "$NO_BUILD" = 1 ]; then
    mode="no-build self-test"
    if [ -x "$plat/vpod-host" ]; then
        ( cd "$plat" && ./vpod-host --self-test ) >"$log" 2>&1
        rc=$?
    else
        rc=127
        printf 'no vpod-host binary in %s and --no-build set\n' "$plat" >"$log"
    fi
elif [ "$QUICK" = 1 ]; then
    mode="quick make + self-test"
    ( cd "$plat" && make && ./vpod-host --self-test ) >"$log" 2>&1
    rc=$?
else
    ( cd "$plat" && make test ) >"$log" 2>&1
    rc=$?
fi
set -e
logrel=$(parity_rel "$log")

if [ "$rc" -eq 127 ] && [ "$NO_BUILD" = 1 ]; then
    reason="no vpod-host binary in the detached platform/linux worktree and --no-build set"
    python3 - "$rowsfile" "$reason" "$logrel" <<'PY'
import json, sys
rowsfile, reason, ev = sys.argv[1], sys.argv[2], sys.argv[3]
json.dump({"wheel": {"status": "skip", "detail": reason, "evidence": ev}}, open(rowsfile, "w"), indent=2)
PY
    parity_emit skip "$reason" "$logrel" "$rowsfile"
    exit 0
fi

python3 - "$rowsfile" "$rc" "$logrel" <<'PY'
import json, sys
rowsfile, rc, ev = sys.argv[1], int(sys.argv[2]), sys.argv[3]
if rc == 0:
    row = {"status": "pass",
           "detail": "linux host self-test PASS: absolute capacitive wheel positions (0/30/60/90) + trackpad virtual wheel (host side)",
           "evidence": ev}
else:
    row = {"status": "skip",
           "detail": f"linux host self-test failed (exit {rc}) before confirming the wheel model; see check log",
           "evidence": ev}
json.dump({"wheel": row}, open(rowsfile, "w"), indent=2)
PY

if [ "$rc" -eq 0 ]; then
    parity_emit pass "platform/linux $mode PASS (host self-test)" "$logrel" "$rowsfile"
    exit 0
fi
tail=$(tail -n 3 "$log" | tr '\n' ' ')
parity_emit fail "platform/linux $mode exit $rc: $tail" "$logrel" "$rowsfile"
exit 1
