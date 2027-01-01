#!/bin/sh
# parity-host: android
# Built-in Android host check: javac host tests present on the platform/android
# branch and (unless --quick or --no-build) the full APK build, in a detached
# worktree of platform/android.
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
PARITY_ROOT=$(CDPATH= cd -- "$here/../../.." && pwd)
. "$PARITY_ROOT/tools/parity/lib/hostlib.sh"
parity_parse "android-host" "$@"

evdir="$PARITY_EVIDENCE_DIR"
summary="$evdir/summary.log"
rowsfile="$evdir/rows.json"
: >"$summary"

jdk=${JAVA_HOME:-/opt/homebrew/opt/openjdk@17/libexec/openjdk.jdk/Contents/Home}
if [ ! -x "$jdk/bin/javac" ]; then
    jdk=$(/usr/libexec/java_home 2>/dev/null || true)
fi
if [ -z "$jdk" ] || [ ! -x "$jdk/bin/javac" ]; then
    reason="JDK not found (looked at JAVA_HOME and /opt/homebrew/opt/openjdk@17)"
    printf '%s\n' "$reason" >>"$summary"
    srel=$(parity_rel "$summary")
    python3 - "$rowsfile" "$reason" "$srel" <<'PY'
import json, sys
rowsfile, reason, ev = sys.argv[1], sys.argv[2], sys.argv[3]
json.dump({"wheel": {"status": "skip", "detail": reason, "evidence": ev}}, open(rowsfile, "w"), indent=2)
PY
    parity_emit skip "$reason" "$srel" "$rowsfile"
    exit 0
fi
export JAVA_HOME="$jdk"

wt=$(parity_worktree platform/android wt-android platform/android firmware/runner firmware/poc firmware/guest) || {
    reason="could not create a detached worktree of platform/android"
    printf '%s\n' "$reason" >>"$summary"
    srel=$(parity_rel "$summary")
    python3 - "$rowsfile" "$reason" "$srel" <<'PY'
import json, sys
rowsfile, reason, ev = sys.argv[1], sys.argv[2], sys.argv[3]
json.dump({"wheel": {"status": "skip", "detail": reason, "evidence": ev}}, open(rowsfile, "w"), indent=2)
PY
    parity_emit skip "$reason" "$srel" "$rowsfile"
    exit 0
}
plat="$wt/platform/android"
if [ -z "${ANDROID_HOME:-}" ] && [ -d /opt/homebrew/share/android-commandlinetools ]; then
    export ANDROID_HOME=/opt/homebrew/share/android-commandlinetools
fi

ran=0
failed=0
wheel_state=missing
wheel_log=""
missing_tests=""
for t in test-wheel-input test-systems test-battery test-drive-setup test-notices; do
    if [ ! -f "$plat/$t.sh" ]; then
        echo "$t: not present on platform/android branch checkout" >>"$summary"
        missing_tests="$missing_tests $t.sh"
        continue
    fi
    ran=$((ran + 1))
    tlog="$evdir/$t.log"
    set +e
    ( cd "$plat" && sh "$t.sh" ) >"$tlog" 2>&1
    rc=$?
    set -e
    echo "$t: exit $rc ($(parity_rel "$tlog"))" >>"$summary"
    if [ "$rc" -ne 0 ]; then
        failed=$((failed + 1))
    fi
    if [ "$t" = "test-wheel-input" ]; then
        wheel_log=$(parity_rel "$tlog")
        if [ "$rc" -eq 0 ]; then wheel_state=pass; else wheel_state=fail; fi
    fi
done

build_state=skipped
build_log="$evdir/build.log"
if [ "$QUICK" = 0 ] && [ "$NO_BUILD" = 0 ]; then
    if [ -f "$plat/build.sh" ]; then
        ran=$((ran + 1))
        set +e
        ( cd "$plat" && sh build.sh ) >"$build_log" 2>&1
        build_rc=$?
        set -e
        if [ "$build_rc" -eq 0 ]; then
            build_state=pass
        else
            build_state=fail
            failed=$((failed + 1))
        fi
        echo "build.sh: exit $build_rc ($(parity_rel "$build_log"))" >>"$summary"
    else
        build_state=missing
        echo "build.sh: not present on platform/android branch checkout" >>"$summary"
    fi
else
    echo "build.sh: skipped (--quick/--no-build)" >>"$summary"
fi
srel=$(parity_rel "$summary")

python3 - "$rowsfile" "$wheel_state" "$wheel_log" "$srel" <<'PY'
import json, sys
rowsfile, state, wheel_log, srel = sys.argv[1:5]
if state == "pass":
    row = {"status": "pass",
           "detail": "VpodWheelInputTest PASS: display-only capacitive wheel model (host side)",
           "evidence": wheel_log}
elif state == "fail":
    row = {"status": "fail", "detail": "VpodWheelInputTest failed", "evidence": wheel_log}
else:
    row = {"status": "skip",
           "detail": "test-wheel-input.sh not on platform/android branch checkout (uncommitted in lane worktree .cache/wt-android)",
           "evidence": srel}
json.dump({"wheel": row}, open(rowsfile, "w"), indent=2)
PY

if [ "$failed" -gt 0 ]; then
    parity_emit fail "Android host check failed ($failed failed, $ran ran, build: $build_state); see summary log" "$srel" "$rowsfile"
    exit 1
fi
if [ "$ran" -eq 0 ]; then
    reason="platform/android branch checkout has no javac test scripts$missing_tests and the APK build was skipped (--quick/--no-build)"
    parity_emit skip "$reason" "$srel" "$rowsfile"
    exit 0
fi
if [ "$build_state" = "missing" ] && [ "$QUICK" = 0 ] && [ "$NO_BUILD" = 0 ]; then
    parity_emit skip "javac host tests passed ($ran) but build.sh is not present on the platform/android branch checkout" "$srel" "$rowsfile"
    exit 0
fi
parity_emit pass "Android host check PASS: $ran javac/build step(s); APK build: $build_state; missing on branch:$missing_tests" "$srel" "$rowsfile"
exit 0
