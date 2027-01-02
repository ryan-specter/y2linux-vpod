#!/bin/sh
# parity-host: macos
# Built-in shared-runner check: a subset of firmware/poc/tests through
# tools/test-all --device off --build never (no ARM build, no player contact).
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
PARITY_ROOT=$(CDPATH= cd -- "$here/../../.." && pwd)
. "$PARITY_ROOT/tools/parity/lib/hostlib.sh"
parity_parse "shared-runner" "$@"
export PATH="/opt/homebrew/sbin:/opt/homebrew/bin:/usr/local/sbin:/usr/local/bin:$PATH"

evdir="$PARITY_EVIDENCE_DIR"
rowsfile="$evdir/rows.json"
testall="$PARITY_ROOT/tools/test-all"
log="$evdir/test-all.log"
json_out="$evdir/test-all.json"
runlogs="$evdir/test-all-runs"

if [ ! -f "$testall" ]; then
    reason="tools/test-all not found in this checkout"
    printf '%s\n' "$reason" >"$log"
    logrel=$(parity_rel "$log")
    python3 - "$rowsfile" "$reason" "$logrel" <<'PY'
import json, sys
rowsfile, reason, ev = sys.argv[1], sys.argv[2], sys.argv[3]
rows = {rid: {"status": "skip", "detail": reason, "evidence": ev}
        for rid in ("boot", "save-restore", "video", "wheel")}
json.dump(rows, open(rowsfile, "w"), indent=2)
PY
    parity_emit skip "$reason" "$logrel" "$rowsfile"
    exit 0
fi

tests="test-snapshot-guard test-video-yuv test-video-mode test-video-find test-video-pace test-wheel-pad"
skipped_classic=0
if [ "$QUICK" = 0 ] && [ "$NO_BUILD" = 0 ]; then
    tests="test-classic-ui $tests"
else
    skipped_classic=1
fi

set --
for t in $tests; do
    set -- "$@" --only "$t"
done

rm -rf "$runlogs"
mkdir -p "$runlogs"
set +e
python3 "$testall" --device off --build never --timeout "${VPOD_PARITY_TEST_TIMEOUT:-900}" \
    --log-dir "$runlogs" --json "$json_out" "$@" >"$log" 2>&1
rc=$?
set -e
logrel=$(parity_rel "$log")
jsonrel=$(parity_rel "$json_out")

python3 - "$rowsfile" "$json_out" "$jsonrel" "$logrel" "$skipped_classic" "$rc" <<'PY'
import json, os, sys

rowsfile, report_path, report_rel, log_rel, skipped_classic, rc = (
    sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4], int(sys.argv[5]), int(sys.argv[6]))

VIDEO_TESTS = ["test-video-yuv", "test-video-mode", "test-video-find", "test-video-pace"]
MAP_TESTS = {"test-classic-ui": "boot", "test-snapshot-guard": "save-restore",
             "test-wheel-pad": "wheel"}

rows = {}
report = None
if os.path.isfile(report_path):
    try:
        report = json.load(open(report_path))
    except ValueError:
        report = None

def status_of(t):
    s = t.get("status")
    return "pass" if s == "pass" else ("skip" if s == "skip" else "fail")

def evidence_of(t, fallback):
    return t.get("log") or fallback

def failure_reason(t):
    log = t.get("log") or ""
    if not os.path.isfile(log):
        return t.get("detail") or ""
    lines = [ln.strip() for ln in open(log, errors="replace").read().splitlines() if ln.strip()]
    for ln in lines:
        if ln.startswith("FAIL") or "error:" in ln or ln.startswith("SKIP"):
            return ln[:180]
    return lines[-1][:180] if lines else (t.get("detail") or "")

if report is None:
    reason = f"tools/test-all produced no report (exit {rc}); see check log"
    for rid in ("boot", "save-restore", "video", "wheel"):
        rows[rid] = {"status": "skip", "detail": reason, "evidence": report_rel if os.path.isfile(report_path) else log_rel}
else:
    tests = {t.get("name"): t for t in report.get("tests", [])}
    for name, rid in MAP_TESTS.items():
        if name in tests:
            t = tests[name]
            st = status_of(t)
            det = f"{name}: {st}"
            if st == "fail":
                reason = failure_reason(t)
                if reason:
                    det += f" ({reason})"
            elif t.get("detail"):
                det += f" ({t['detail']})"
            rows[rid] = {"status": st, "detail": det, "evidence": evidence_of(t, report_rel)}
        elif rid == "boot" and skipped_classic:
            rows[rid] = {
                "status": "skip",
                "detail": "skipped in --quick/--no-build: test-classic-ui builds the production host machine",
                "evidence": report_rel,
            }
        elif rid == "boot":
            rows[rid] = {"status": "skip", "detail": "test-classic-ui did not run", "evidence": report_rel}

    present = [tests[n] for n in VIDEO_TESTS if n in tests]
    if present:
        statuses = [status_of(t) for t in present]
        if "fail" in statuses:
            st = "fail"
        elif all(s == "pass" for s in statuses):
            st = "pass"
        elif "pass" in statuses:
            st = "pass"
        else:
            st = "skip"
        pieces = []
        for t in present:
            piece = f"{t['name']}={status_of(t)}"
            if status_of(t) == "fail":
                why = failure_reason(t)
                if why:
                    piece += f" ({why})"
            pieces.append(piece)
        detail = "; ".join(pieces)
        if st == "pass" and "skip" in statuses:
            detail += " (some video unit tests skipped)"
        ev = ", ".join(evidence_of(t, report_rel) for t in present)
        rows["video"] = {"status": st, "detail": detail, "evidence": ev}
    else:
        rows["video"] = {"status": "skip", "detail": "video unit tests did not run", "evidence": report_rel}

json.dump(rows, open(rowsfile, "w"), indent=2)
PY

if [ "$rc" -eq 0 ] && [ -f "$json_out" ]; then
    summary=$(python3 - "$json_out" <<'PY'
import json, sys
r = json.load(open(sys.argv[1]))
c = r.get("counts", {})
tests = r.get("tests", [])
passed = sum(1 for t in tests if t.get("status") == "pass")
skipped = sum(1 for t in tests if t.get("status") == "skip")
failed = len(tests) - passed - skipped
print(f"{passed} passed, {skipped} skipped, {failed} failed")
PY
)
    parity_emit pass "tools/test-all subset: $summary" "$jsonrel" "$rowsfile"
    exit 0
fi

failed_names=$(python3 - "$json_out" <<'PY' 2>/dev/null || true
import json, sys
r = json.load(open(sys.argv[1]))
print(", ".join(r.get("failed_names", [])) or "none")
PY
)
[ -n "$failed_names" ] || failed_names="report missing"
parity_emit fail "tools/test-all exit $rc (failed: $failed_names)" "$jsonrel" "$rowsfile"
exit 1
