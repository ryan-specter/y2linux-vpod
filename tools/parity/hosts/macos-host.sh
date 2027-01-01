#!/bin/sh
# parity-host: macos
# Built-in macOS host check: runs the macOS worktree's test-macos-host.sh.
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
PARITY_ROOT=$(CDPATH= cd -- "$here/../../.." && pwd)
. "$PARITY_ROOT/tools/parity/lib/hostlib.sh"
parity_parse "macos-host" "$@"

evdir="$PARITY_EVIDENCE_DIR"
log="$evdir/test-macos-host.log"
rowsfile="$evdir/rows.json"

port=${VPOD_MACOS_PORT:-"$HOME/Documents/GitHub/vpod-port"}
if [ ! -f "$port/platform/macos/test-macos-host.sh" ]; then
    port="$PARITY_ROOT/.cache/wt-macos"
fi

if [ ! -f "$port/platform/macos/test-macos-host.sh" ]; then
    reason="macOS host worktree not found (expected ~/Documents/GitHub/vpod-port/platform/macos)"
    printf '%s\n' "$reason" >"$log"
    logrel=$(parity_rel "$log")
    python3 - "$rowsfile" "$reason" "$logrel" <<'PY'
import json, sys
rowsfile, reason, ev = sys.argv[1], sys.argv[2], sys.argv[3]
rows = {rid: {"status": "skip", "detail": reason, "evidence": ev} for rid in ("wheel", "buttons")}
json.dump(rows, open(rowsfile, "w"), indent=2)
PY
    parity_emit skip "$reason" "$logrel" "$rowsfile"
    exit 0
fi

if [ "$QUICK" = 1 ]; then
    reason="quick mode skips the full macOS host suite (Swift sub-tests)"
    printf '%s\n' "$reason" >"$log"
    logrel=$(parity_rel "$log")
    python3 - "$rowsfile" "$reason" "$logrel" <<'PY'
import json, sys
rowsfile, reason, ev = sys.argv[1], sys.argv[2], sys.argv[3]
rows = {rid: {"status": "skip", "detail": reason, "evidence": ev} for rid in ("wheel", "buttons")}
json.dump(rows, open(rowsfile, "w"), indent=2)
PY
    parity_emit skip "$reason" "$logrel" "$rowsfile"
    exit 0
fi

mkdir -p "${VPOD_OUT_DIR:-/tmp/VPOD-49-macos}"
set +e
( cd "$port/platform/macos" && VPOD_OUT_DIR="${VPOD_OUT_DIR:-/tmp/VPOD-49-macos}" sh test-macos-host.sh ) >"$log" 2>&1
rc=$?
set -e
logrel=$(parity_rel "$log")

python3 - "$rowsfile" "$rc" "$log" "$logrel" <<'PY'
import json, sys
rowsfile, rc, logpath, logrel = sys.argv[1], int(sys.argv[2]), sys.argv[3], sys.argv[4]
text = open(logpath, errors="replace").read()
step8 = "8. Checking multi-finger button combos" in text
step9 = "9. Checking the Mac microphone path" in text

def row(status, detail):
    return {"status": status, "detail": detail, "evidence": logrel}

if rc == 0:
    rows = {
        "wheel": row("pass", "macOS host suite PASS: trackpad wheel mode + direct touch wheel model (host side)"),
        "buttons": row("pass", "macOS host suite PASS: multi-finger button combos + bridge input (host side)"),
    }
elif step9:
    rows = {
        "wheel": row("pass", "macOS host suite step 8 (trackpad wheel / touch wheel) passed before a later failure"),
        "buttons": row("pass", "macOS host suite step 8 (multi-finger button combos) passed before a later failure"),
    }
elif step8:
    rows = {
        "wheel": row("fail", "macOS host suite failed in step 8 (multi-finger button combos / touch wheel)"),
        "buttons": row("fail", "macOS host suite failed in step 8 (multi-finger button combos)"),
    }
else:
    reason = "macOS host suite failed before step 8 (host input tests); see check log"
    rows = {"wheel": row("skip", reason), "buttons": row("skip", reason)}
json.dump(rows, open(rowsfile, "w"), indent=2)
PY

if [ "$rc" -eq 0 ]; then
    parity_emit pass "test-macos-host.sh PASS (host bridge, drive/sync, trackpad combos, mic path, battery, notices)" "$logrel" "$rowsfile"
    exit 0
fi

fail=$(grep -m1 '^FAIL' "$log" 2>/dev/null || true)
if [ -z "$fail" ]; then
    fail=$(tail -n 3 "$log" | tr '\n' ' ')
fi
parity_emit fail "test-macos-host.sh exit $rc: $fail" "$logrel" "$rowsfile"
exit 1
