#!/bin/sh
# parity-host: ios
# Built-in iOS host check: simulator build (full mode) and the host unit tests
# present on the platform/ios branch checkout, in a detached worktree of
# platform/ios. Skips with a reason when Xcode / the iOS simulator SDK is not
# installed or the branch checkout lacks the test scripts.
set -eu

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
PARITY_ROOT=$(CDPATH= cd -- "$here/../../.." && pwd)
. "$PARITY_ROOT/tools/parity/lib/hostlib.sh"
parity_parse "ios-host" "$@"

evdir="$PARITY_EVIDENCE_DIR"
summary="$evdir/summary.log"
rowsfile="$evdir/rows.json"
: >"$summary"

sdk_ok=0
if command -v xcrun >/dev/null 2>&1 && xcrun -sdk iphonesimulator --show-sdk-path >/dev/null 2>&1; then
    sdk_ok=1
fi
if [ "$sdk_ok" = 0 ]; then
    reason="Xcode / iOS simulator SDK not available (xcrun -sdk iphonesimulator --show-sdk-path failed)"
    printf '%s\n' "$reason" >>"$summary"
    srel=$(parity_rel "$summary")
    parity_skip_all_rows "$rowsfile" "$reason" "$srel"
    parity_emit skip "$reason" "$srel" "$rowsfile"
    exit 0
fi

wt=$(parity_worktree platform/ios wt-ios platform/ios firmware/runner firmware/poc firmware/guest) || {
    reason="could not create a detached worktree of platform/ios"
    printf '%s\n' "$reason" >>"$summary"
    srel=$(parity_rel "$summary")
    parity_skip_all_rows "$rowsfile" "$reason" "$srel"
    parity_emit skip "$reason" "$srel" "$rowsfile"
    exit 0
}
plat="$wt/platform/ios"

missing=""
run_step() {
    name=$1
    tlog="$evdir/$name.log"
    var=$(printf '%s' "$name" | tr '-' '_')
    if [ ! -f "$plat/$name.sh" ]; then
        echo "$name: not present on platform/ios branch checkout" >>"$summary"
        missing="$missing $name.sh"
        eval "state_$var=missing"
        eval "rc_$var=0"
        return 0
    fi
    set +e
    ( cd "$plat" && sh "$name.sh" ) >"$tlog" 2>&1
    rc=$?
    set -e
    echo "$name: exit $rc ($(parity_rel "$tlog"))" >>"$summary"
    eval "state_$var=ran"
    eval "rc_$var=$rc"
}

run_step test-battery
run_step test-notices
run_step test-storage

if [ "$QUICK" = 0 ] && [ "$NO_BUILD" = 0 ]; then
    run_step build
    run_step test-ios-model
    run_step test-ios-boot
    mode=full
else
    echo "build: skipped (--quick/--no-build)" >>"$summary"
    echo "test-ios-model: skipped (--quick/--no-build)" >>"$summary"
    echo "test-ios-boot: skipped (--quick/--no-build)" >>"$summary"
    state_build=skipped
    state_test_ios_model=skipped
    state_test_ios_boot=skipped
    rc_build=0
    rc_test_ios_model=0
    rc_test_ios_boot=0
    mode=quick
fi
srel=$(parity_rel "$summary")

python3 - "$rowsfile" "$mode" "$state_test_ios_model" "$rc_test_ios_model" "$state_test_ios_boot" "$rc_test_ios_boot" "$srel" "$evdir" "$PARITY_ROOT" <<'PY'
import json, os, sys
(rowsfile, mode, model_state, model_rc, boot_state, boot_rc,
 srel, evdir, root) = sys.argv[1:10]
model_rc, boot_rc = int(model_rc), int(boot_rc)

def rel(p):
    try:
        return str(os.path.relpath(p, root))
    except ValueError:
        return p

rows = {}
if mode == "quick":
    rows["wheel"] = {
        "status": "skip",
        "detail": "skipped in --quick/--no-build (test-ios-model compiles the iOS host sources)",
        "evidence": srel,
    }
    rows["boot"] = {
        "status": "skip",
        "detail": "skipped in --quick/--no-build (test-ios-boot builds and boots the in-process host runner)",
        "evidence": srel,
    }
else:
    if model_state == "missing":
        rows["wheel"] = {
            "status": "skip",
            "detail": "test-ios-model.sh not on platform/ios branch checkout (uncommitted in lane worktree .cache/wt-ios)",
            "evidence": srel,
        }
    elif model_rc == 0:
        rows["wheel"] = {
            "status": "pass",
            "detail": "test-ios-model PASS: capacitive wheel model, @xx bytes, lift/reposition, floating overlay (host side)",
            "evidence": rel(os.path.join(evdir, "test-ios-model.log")),
        }
    else:
        rows["wheel"] = {
            "status": "fail",
            "detail": f"test-ios-model failed (exit {model_rc})",
            "evidence": rel(os.path.join(evdir, "test-ios-model.log")),
        }
    if boot_state == "missing":
        rows["boot"] = {
            "status": "skip",
            "detail": "test-ios-boot.sh not on platform/ios branch checkout (uncommitted in lane worktree .cache/wt-ios)",
            "evidence": srel,
        }
    elif boot_rc == 0:
        import re
        boot_log = os.path.join(evdir, "test-ios-boot.log")
        panic = ""
        try:
            for line in open(boot_log, errors="replace").read().splitlines():
                if re.search(r"panic|data abort|prefetch abort|undefined instruction|abort mode", line, re.I):
                    panic = line.strip()[:200]
                    break
        except OSError:
            pass
        if panic:
            rows["boot"] = {
                "status": "fail",
                "detail": f"test-ios-boot log shows a guest panic: {panic}",
                "evidence": rel(boot_log),
            }
        else:
            rows["boot"] = {
                "status": "pass",
                "detail": "test-ios-boot PASS: in-process host runner booted the real guest to frames (interpreter); no panic in log",
                "evidence": rel(boot_log),
            }
    else:
        rows["boot"] = {
            "status": "fail",
            "detail": f"test-ios-boot failed (exit {boot_rc})",
            "evidence": rel(os.path.join(evdir, "test-ios-boot.log")),
        }
json.dump(rows, open(rowsfile, "w"), indent=2)
PY

ran=0
failed=0
for step in test-battery test-notices test-storage; do
    var=$(printf '%s' "$step" | tr '-' '_')
    eval "st=\${state_$var:-missing}"
    eval "v=\${rc_$var:-0}"
    if [ "$st" = ran ]; then
        ran=$((ran + 1))
        [ "$v" -eq 0 ] || failed=$((failed + 1))
    fi
done
if [ "$mode" = full ]; then
    for step in build test-ios-model test-ios-boot; do
        var=$(printf '%s' "$step" | tr '-' '_')
        eval "st=\${state_$var:-missing}"
        eval "v=\${rc_$var:-0}"
        if [ "$st" = ran ]; then
            ran=$((ran + 1))
            [ "$v" -eq 0 ] || failed=$((failed + 1))
        fi
    done
fi

if [ "$failed" -gt 0 ]; then
    parity_emit fail "iOS host check failed ($failed failed, $ran ran); see summary log" "$srel" "$rowsfile"
    exit 1
fi
if [ "$mode" = full ] && [ "${state_build:-missing}" = missing ]; then
    reason="platform/ios branch checkout lacks build.sh and other scripts:$missing (uncommitted in another lane's worktree .cache/wt-ios); $ran test step(s) ran"
    parity_emit skip "$reason" "$srel" "$rowsfile"
    exit 0
fi
if [ "$ran" -eq 0 ]; then
    reason="platform/ios branch checkout has none of the iOS test scripts$missing (uncommitted in another lane's worktree .cache/wt-ios)"
    parity_emit skip "$reason" "$srel" "$rowsfile"
    exit 0
fi
if [ "$mode" = quick ]; then
    parity_emit pass "iOS lightweight host tests PASS ($ran ran); build/model/boot skipped by --quick/--no-build" "$srel" "$rowsfile"
    exit 0
fi
parity_emit pass "iOS host check PASS: $ran step(s) (simulator build + host tests + in-process boot); missing on branch:$missing" "$srel" "$rowsfile"
exit 0
