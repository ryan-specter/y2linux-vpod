#!/bin/sh
# hw-wheel-buttons: hardware wheel and button passthrough into vPod guests.
#
# Rows: wheel, buttons. Hosts: iridium-y2, y2reborn-sdk, y1; every other host
# is skipped (emulated wheel input is the wheel-buttons check's row).
#
# What runs, per host:
#   iridium-y2     host-side mapping test of the real Iridium front end
#                  (firmware/poc/podium-emulator.c in a platform/iridium-y2
#                  checkout: synthetic evdev events and a fake I2C wheel
#                  controller drive handle_event(), wheel_pad_poll() and
#                  test_keys_poll(), asserting the exact guest key bytes for
#                  the wheel, every button and alias, the chords, the emulated
#                  input FIFO and the pad @xx zones), plus the wheel-pad and
#                  overlay-gate host tests. A read-only SSH probe records
#                  whether a Y2 is reachable; the hardware rows stay `skip`
#                  until a device run observes the physical wheel/buttons.
#   y2reborn-sdk   the SDK package self-test and the wheel input mapping
#                  self-test (vpod-y2reborn-input maps SDK events to the
#                  docs/PLATFORMS.md bytes, checked against the table and the
#                  CLASSIC-WHEEL ring zones). No live SDK runtime on this Mac,
#                  so the rows stay `skip`.
#   y1             read-only review of origin/y1: extracts the Y1 device
#                  profile and iridium-wheel-pad.h, compiles the 8-pad
#                  geometry test with -DIR_DEVICE_Y1_NUGGET=1, checks the
#                  branch's own test-wheel-pad under both profiles, and
#                  compares the input mapping code with platform/iridium-y2.
#                  No Y1 hardware, so the rows stay `skip`.
#
# Worktrees: VPOD_D0_IRIDIUM_WT / VPOD_D0_Y2REBORN_WT override; otherwise
# ~/.capy/work/VPOD-54/wt-iridium and ~/.capy/work/VPOD-54/wt-y2reborn (the
# lane's own worktrees), then .cache/wt-*, then a detached worktree of the
# platform branch under VPOD_PARITY_WORK_ROOT (default ~/.capy/work/VPOD-49).
# Nothing in a shared tree or another lane's checkout is modified.
set -eu

host=""
out=""
while [ $# -gt 0 ]; do
    case "$1" in
        --host) host=${2:-}; shift 2 ;;
        --host=*) host=${1#*=}; shift ;;
        --out) out=${2:-}; shift 2 ;;
        --out=*) out=${1#*=}; shift ;;
        *) echo "hw-wheel-buttons: unknown argument: $1" >&2; exit 2 ;;
    esac
done
[ -n "$host" ] && [ -n "$out" ] || { echo "hw-wheel-buttons: --host and --out are required" >&2; exit 2; }

root=${VPOD_PARITY_ROOT:-$(CDPATH= cd -- "$(dirname -- "$0")/../../.." && pwd)}
emit="$root/tools/parity/lib/emit.py"
evdir="$out/evidence/hw-wheel-buttons-$host"
mkdir -p "$out" "$evdir"
log="$evdir/check.log"
: >"$log"
scratch=$(mktemp -d "${TMPDIR:-/tmp}/hw-wheel-buttons.XXXXXX")
trap 'rm -rf "$scratch"' EXIT INT TERM

rel() {
    case "$1" in
        "$root"/*) printf '%s\n' "${1#"$root"/}" ;;
        *) printf '%s\n' "$1" ;;
    esac
}

finish() {
    _status=$1
    _detail=$2
    _rows=${3:-}
    _ev=$(rel "$log")
    set -- --out "$out" --check hw-wheel-buttons --host "$host" \
        --status "$_status" --detail "$_detail" --evidence "$_ev"
    if [ -n "$_rows" ] && [ -f "$_rows" ]; then
        set -- "$@" --rows "$_rows"
    fi
    python3 "$emit" "$@"
    if [ "$_status" = fail ]; then exit 1; fi
    exit 0
}

rows_file() {
    # rows_file WHEEL_STATUS BUTTONS_STATUS DETAIL
    python3 - "$evdir/rows.json" "$1" "$2" "$3" <<'PY'
import json, sys
path, ws, bs, detail = sys.argv[1:5]
rows = {rid: {"status": st, "detail": detail} for rid, st in (("wheel", ws), ("buttons", bs))}
with open(path, "w") as f:
    json.dump(rows, f, indent=2)
PY
    printf '%s\n' "$evdir/rows.json"
}

skip_host() {
    printf 'host %s has no Y2/Y1 hardware wheel path; emulated wheel input is the wheel-buttons check\n' "$host" >"$log"
    finish skip "$host has no hardware wheel path (emulated wheel input is the wheel-buttons check)"
}

# Find a checkout that carries the files this check runs: an override, the
# lane worktree when present, else the detached branch worktree the parity
# harness uses (~/.capy/work/VPOD-49/wt-<target>), created if missing.
find_wt() {
    # find_wt CHECK_RELPATH ENV_VAR OWN_WORKTREE BRANCH PARITY_WT_NAME
    _check=$1; _env=$2; _own=$3; _branch=$4; _wtname=$5
    _envval=""
    if [ -n "$_env" ]; then eval "_envval=\${$_env:-}"; fi
    for _cand in "$_envval" "$_own"; do
        [ -n "$_cand" ] || continue
        if [ -e "$_cand/$_check" ]; then
            printf '%s\n' "$_cand"
            return 0
        fi
    done
    _pwroot=${VPOD_PARITY_WORK_ROOT:-"$HOME/.capy/work/VPOD-49"}
    _pwdir="$_pwroot/$_wtname"
    if [ ! -e "$_pwdir/.git" ]; then
        mkdir -p "$_pwroot"
        git -C "$root" worktree add --detach "$_pwdir" "$_branch" >/dev/null 2>&1 || return 1
    fi
    printf '%s\n' "$_pwdir"
}

# Run the host input-contract test (test-emulator-hal.c) in a Linux build
# environment: native when the Linux headers exist, else Docker with a
# prebuilt gcc image (vpod-build) or the project's own test script.
run_hal_test() {
    _wt=$1
    _extra=$2
    _halog=$evdir/hal-test.log
    if [ -f /usr/include/linux/fb.h ] && [ -f /usr/include/linux/input.h ] && command -v cc >/dev/null 2>&1; then
        ( cd "$_wt" && cc -O2 -Wall -Wextra -std=gnu99 -U_FORTIFY_SOURCE -ffunction-sections -fdata-sections \
            firmware/poc/tests/test-emulator-hal.c \
            -Wl,--gc-sections -Wl,--wrap=open -Wl,--wrap=fopen $_extra -Wl,--wrap=clock_gettime \
            -lm -lpthread -o "$evdir/test-emulator-hal" && "$evdir/test-emulator-hal" ) >"$_halog" 2>&1
        return $?
    fi
    command -v docker >/dev/null 2>&1 || { echo "no Linux headers/cc and no docker: cannot build test-emulator-hal" >"$_halog"; return 2; }
    if docker image inspect vpod-build:latest >/dev/null 2>&1; then
        docker run --rm -v "$_wt":/src -w /src vpod-build:latest sh -c \
            "cc -O2 -Wall -Wextra -std=gnu99 -U_FORTIFY_SOURCE -ffunction-sections -fdata-sections /src/firmware/poc/tests/test-emulator-hal.c -Wl,--gc-sections -Wl,--wrap=open -Wl,--wrap=fopen $_extra -Wl,--wrap=clock_gettime -lm -lpthread -o /tmp/test-emulator-hal 2>/tmp/cc.log; rc=\$?; if [ \$rc -ne 0 ]; then echo COMPILE-FAIL; grep -E 'error:' /tmp/cc.log | head -20; exit \$rc; fi; /tmp/test-emulator-hal" >"$_halog" 2>&1
        return $?
    fi
    ( cd "$_wt" && sh firmware/poc/tests/test-emulator-hal.sh ) >"$_halog" 2>&1
    return $?
}

check_iridium() {
    wt=$(find_wt firmware/poc/podium-emulator.c VPOD_D0_IRIDIUM_WT "$HOME/.capy/work/VPOD-54/wt-iridium" platform/iridium-y2 wt-iridium-y2) || {
        echo "could not find a platform/iridium-y2 checkout" >"$log"
        finish skip "no platform/iridium-y2 checkout available"
    }
    echo "worktree: $wt" >>"$log"
    has_contract=0
    grep -q "physical button and wheel contract bytes" "$wt/firmware/poc/tests/test-emulator-hal.c" 2>/dev/null && has_contract=1
    echo "input-contract additions present in test-emulator-hal.c: $has_contract" >>"$log"

    rc=0
    for t in firmware/poc/tests/test-wheel-pad.sh firmware/poc/tests/test-overlay-gate.sh platform/iridium-y2/test-iridium-contract.sh; do
        if [ -f "$wt/$t" ]; then
            echo "== $t" >>"$log"
            if ( cd "$wt" && sh "$t" ) >>"$log" 2>&1; then
                echo "PASS $t" >>"$log"
            else
                echo "FAIL $t" >>"$log"; rc=1
            fi
        fi
    done
    echo "== test-emulator-hal (host-side real podium-emulator.c input path)" >>"$log"
    hal_state=pass
    hal_extra=""
    if [ "$has_contract" -eq 1 ]; then hal_extra="-Wl,--wrap=rename"; fi
    if run_hal_test "$wt" "$hal_extra"; then
        echo "PASS test-emulator-hal" >>"$log"
        tail -n 30 "$evdir/hal-test.log" >>"$log"
    else
        hrc=$?
        if [ "$hrc" -eq 2 ]; then
            hal_state=unavailable
            echo "SKIP test-emulator-hal: no Linux headers/cc and no docker" >>"$log"
        else
            hal_state=fail
            echo "FAIL test-emulator-hal exit $hrc" >>"$log"
            tail -n 20 "$evdir/hal-test.log" >>"$log" 2>/dev/null || true
            rc=1
        fi
    fi

    # Read-only device probe: is a Y2 reachable right now?
    dev="unreachable"
    for h in y2pod y2pod-usb; do
        if ssh -o BatchMode=yes -o ConnectTimeout=4 "$h" 'uname -sr; grep -c apt32f /proc/bus/input/devices 2>/dev/null || true' >"$evdir/device-probe-$h.log" 2>&1; then
            dev="reachable via $h"
            break
        fi
    done
    echo "device probe: $dev" >>"$log"
    if [ "$rc" -ne 0 ]; then
        rows=$(rows_file fail fail "host-side adapter mapping test failed; see log")
        finish fail "host-side adapter mapping FAIL (see $evdir/hal-test.log); device: $dev" "$rows"
    fi
    if [ "$hal_state" = unavailable ]; then
        rows=$(rows_file skip skip "iridium-y2 host scripts PASS; test-emulator-hal could not be built here (no Linux headers/cc/docker); device: $dev")
        finish skip "iridium-y2 host scripts PASS but the input-contract test could not be built (no Linux headers/cc/docker); device: $dev" "$rows"
    fi
    if [ "$has_contract" -eq 0 ]; then
        rows=$(rows_file skip skip "base host tests PASS; the input-contract additions (physical bytes/chords/FIFO/pad zones) are not in this checkout; device: $dev")
        finish pass "base iridium-y2 host tests PASS; input-contract test additions not present in this checkout; device: $dev" "$rows"
    fi
    rows=$(rows_file skip skip "host-side adapter mapping PASS (real podium-emulator.c: evdev wheel/buttons/aliases -> contract bytes, chords, emulated keys FIFO, pad @xx zones, idle test-mode re-assert); Y2 hardware passthrough not verified: device $dev")
    finish pass "host-side adapter mapping PASS (real podium-emulator.c input path, synthetic evdev/I2C/FIFO); Y2 device $dev — hardware passthrough not verified" "$rows"
}

check_y2reborn() {
    wt=$(find_wt platform/y2reborn-sdk/vpod-y2reborn-launch VPOD_D0_Y2REBORN_WT "$HOME/.capy/work/VPOD-54/wt-y2reborn" platform/y2reborn-sdk wt-y2reborn-sdk) || {
        echo "could not find a platform/y2reborn-sdk checkout" >"$log"
        finish skip "no platform/y2reborn-sdk checkout available"
    }
    echo "worktree: $wt" >>"$log"
    rc=0
    for t in test-y2reborn-sdk.sh test-y2reborn-wheel.sh; do
        if [ -f "$wt/platform/y2reborn-sdk/$t" ]; then
            echo "== $t" >>"$log"
            if ( cd "$wt/platform/y2reborn-sdk" && sh "$t" ) >>"$log" 2>&1; then
                echo "PASS $t" >>"$log"
            else
                echo "FAIL $t" >>"$log"; rc=1
            fi
        else
            echo "absent: $t" >>"$log"
        fi
    done
    if [ "$rc" -ne 0 ]; then
        rows=$(rows_file fail fail "Y2Reborn SDK host self-test failed; see log")
        finish fail "Y2Reborn SDK host self-test FAIL" "$rows"
    fi
    if [ -f "$wt/platform/y2reborn-sdk/test-y2reborn-wheel.sh" ]; then
        rows=$(rows_file skip skip "host-side SDK wheel mapping PASS (vpod-y2reborn-input: docs/PLATFORMS.md table rows, CLASSIC-WHEEL ring zones, chords, keyboard, --stdin); no live Y2Reborn SDK runtime on this Mac — not verified on device")
        finish pass "host-side SDK wheel mapping PASS (vpod-y2reborn-input + test-y2reborn-wheel.sh); no live Y2Reborn SDK runtime — device not verified" "$rows"
    fi
    rows=$(rows_file skip skip "SDK package self-test PASS; the wheel mapping helper (vpod-y2reborn-input / test-y2reborn-wheel.sh) is not in this checkout — wheel contract not yet mapped")
    finish pass "Y2Reborn SDK package self-test PASS; wheel mapping helper not present in this checkout" "$rows"
}

check_y1() {
    if ! git -C "$root" rev-parse --verify origin/y1 >/dev/null 2>&1; then
        echo "origin/y1 ref not present" >"$log"
        finish skip "origin/y1 ref is not available in this repository"
    fi
    tmp="$scratch/y1-src"
    rm -rf "$tmp"
    mkdir -p "$tmp/firmware/devices/y1_nugget" "$tmp/firmware/devices/y2" "$tmp/firmware/poc/tests"
    for f in firmware/devices/device.h firmware/devices/y1_nugget/device.h firmware/devices/y2/device.h \
             firmware/poc/iridium-wheel-pad.h firmware/poc/tests/test-wheel-pad.c; do
        git -C "$root" show "origin/y1:$f" >"$tmp/$f" || { echo "cannot extract $f from origin/y1" >>"$log"; finish skip "origin/y1 extraction failed"; }
    done
    git -C "$root" show "origin/y1:firmware/poc/podium-emulator.c" >"$tmp/podium-emulator.y1.c"
    echo "origin/y1: $(git -C "$root" rev-parse --short origin/y1)" >>"$log"

    cc_ok=0
    command -v cc >/dev/null 2>&1 && cc_ok=1
    [ "$cc_ok" -eq 1 ] || { echo "no host cc to compile the Y1 geometry test" >>"$log"; finish skip "no host cc for the Y1 geometry check"; }

    # The branch's own test-wheel-pad.c asserts Y2 geometry.
    echo "== origin/y1 test-wheel-pad.c (Y2 profile, no define)" >>"$log"
    if cc -std=gnu99 -O2 -Wall -Wextra -I"$tmp/firmware/poc" "$tmp/firmware/poc/tests/test-wheel-pad.c" -lm -o "$scratch/tp-y2" >>"$log" 2>&1 && sh -c '"$1" >>"$2" 2>&1' sh "$scratch/tp-y2" "$log" 2>/dev/null; then
        echo "PASS y1 test-wheel-pad under Y2 profile" >>"$log"
    else
        echo "FAIL y1 test-wheel-pad under Y2 profile" >>"$log"
        rows=$(rows_file fail fail "origin/y1 test-wheel-pad fails under the Y2 profile")
        finish fail "origin/y1 test-wheel-pad fails under the Y2 profile" "$rows"
    fi
    echo "== origin/y1 test-wheel-pad.c (Y1 profile, -DIR_DEVICE_Y1_NUGGET=1)" >>"$log"
    y1_branch_test=pass
    if cc -std=gnu99 -O2 -Wall -Wextra -DIR_DEVICE_Y1_NUGGET=1 -I"$tmp/firmware/poc" "$tmp/firmware/poc/tests/test-wheel-pad.c" -lm -o "$scratch/tp-y1" >>"$log" 2>&1; then
        if sh -c '"$1" >>"$2" 2>&1' sh "$scratch/tp-y1" "$log" 2>/dev/null; then
            echo "PASS y1 test-wheel-pad under Y1 profile" >>"$log"
        else
            y1_branch_test=fail
            echo "FINDING: origin/y1 test-wheel-pad.c FAILS with -DIR_DEVICE_Y1_NUGGET=1 (asserts Y2 15-pad geometry)" >>"$log"
        fi
    else
        y1_branch_test=fail
        echo "FINDING: origin/y1 test-wheel-pad.c does not compile with -DIR_DEVICE_Y1_NUGGET=1" >>"$log"
    fi

    # Independent Y1 8-pad geometry test (read-only, compiled against y1's header).
    cat >"$tmp/y1_geometry_test.c" <<'EOF'
#include "iridium-wheel-pad.h"
#include <assert.h>
#include <stdio.h>
#define PAD(p) (1 << (p))
int main(void)
{
    struct iwp_events ev;
    struct iwp_follow f;
    assert(IWP_PADS == 8);
    assert(IWP_POSITIONS == 16);
    assert(IWP_ROW_POS == 8);
    assert(IWP_JUMP == 3);
    assert(iwp_position(PAD(2)) == 0);
    assert(iwp_position(PAD(4)) == 4);
    assert(iwp_position(PAD(6)) == 8);
    assert(iwp_position(PAD(0)) == 12);
    assert(iwp_position(PAD(1)) == 14);
    assert(iwp_position(PAD(3)) == 2);
    assert(iwp_position(0) == IWP_NONE);
    assert(iwp_position((1 << IWP_PADS) - 1) == IWP_NONE);
    assert(iwp_guest_position(0.0) == 0);
    assert(iwp_guest_position(0.25) == 30);
    assert(iwp_guest_position(0.5) == 60);
    assert(iwp_guest_position(0.75) == 90);
    assert(iwp_compass(PAD(2)) == IWP_COMPASS_N);
    assert(iwp_compass(PAD(4)) == IWP_COMPASS_E);
    assert(iwp_compass(PAD(6)) == IWP_COMPASS_S);
    assert(iwp_compass(PAD(0)) == IWP_COMPASS_W);
    iwp_prepare(&f);
    assert(iwp_read(&f, iwp_position(PAD(2)), 1000, &ev) == 1);
    assert(ev.down && ev.pos == 0 && ev.rows == 0 && !ev.lift);
    int rows = 0, last = 0;
    for (int pad = 3; pad <= 6; pad++) {
        assert(iwp_read(&f, iwp_position(PAD(pad)), 1000 + (pad - 2) * 10, &ev) >= 0);
        rows += ev.rows;
        if (ev.pos != IWP_NONE) last = ev.pos;
    }
    assert(rows == 3);
    assert(last == 60);
    assert(iwp_read(&f, iwp_position(PAD(2)), 1100, &ev) == 1);
    assert(ev.down && ev.rows == 0 && ev.pos == 0);
    assert(iwp_read(&f, IWP_NONE, 1140, &ev) == 0 && !ev.lift);
    assert(iwp_read(&f, IWP_NONE, 1220, &ev) == 1 && ev.lift);
    puts("y1-geometry-test: ok");
    return 0;
}
EOF
    echo "== independent Y1 8-pad geometry test (-DIR_DEVICE_Y1_NUGGET=1)" >>"$log"
    if cc -std=gnu99 -O2 -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -DIR_DEVICE_Y1_NUGGET=1 \
          -I"$tmp/firmware/poc" "$tmp/y1_geometry_test.c" -lm -o "$scratch/y1-geom" >>"$log" 2>&1 && "$scratch/y1-geom" >>"$log" 2>&1; then
        echo "PASS y1 8-pad geometry" >>"$log"
    else
        echo "FAIL y1 8-pad geometry" >>"$log"
        rows=$(rows_file fail fail "origin/y1 8-pad wheel geometry test failed")
        finish fail "origin/y1 8-pad wheel geometry FAIL" "$rows"
    fi

    # Input mapping code: does origin/y1 carry the same contract bytes as
    # platform/iridium-y2?
    python3 - "$tmp/podium-emulator.y1.c" "$root" >>"$log" 2>&1 <<'PY'
import subprocess, sys
y1 = open(sys.argv[1]).read()
root = sys.argv[2]
checks = [
    ("Menu M/m", "case KEY_BACK:\n    case KEY_MENU:\n    case KEY_ESC: press = 'M'; break;"),
    ("Left B/b", "case KEY_LEFT:\n    case KEY_PREVIOUSSONG: press = 'B'; break;"),
    ("Right F/f", "case KEY_RIGHT:\n    case KEY_NEXTSONG: press = 'F'; break;"),
    ("Play P/p", "case KEY_PLAYPAUSE: press = 'P'; break;"),
    ("Select newline/NUL", "if (event->value == 1)\n            runner_key(runtime, '\\n');\n        else if (event->value == 0)\n            runner_key(runtime, 0);"),
    ("Wheel e/q", "runner_key(runtime, up ? 'q' : 'e');"),
    ("Volume V/v N/n", "runner_key(runtime, up ? 'V' : 'N');"),
]
bad = [name for name, lit in checks if lit not in y1]
print("mapping literals present:", "ALL" if not bad else "MISSING " + ", ".join(bad))
try:
    y2 = subprocess.check_output(["git", "-C", root, "show", "platform/iridium-y2:firmware/poc/podium-emulator.c"], text=True)
    def region(s):
        return s[s.index("static int is_menu_key"):s.index("static void inputs_read_fd")]
    same = region(y1) == region(y2)
    print("input region identical to platform/iridium-y2:", same)
    if not same:
        bad.append("input region differs from platform/iridium-y2")
except Exception as e:
    print("platform/iridium-y2 comparison skipped:", e)
sys.exit(1 if bad else 0)
PY
    if [ $? -ne 0 ]; then
        rows=$(rows_file fail fail "origin/y1 input mapping check failed; see log")
        finish fail "origin/y1 input mapping check FAIL" "$rows"
    fi
    echo "FINDING: y1 branch test-wheel-pad under Y1 profile: $y1_branch_test" >>"$log"
    echo "FINDING: /proc/y1_wheel_pads format (0x%x) unverified without Y1 hardware" >>"$log"
    echo "FINDING: y1 podium-emulator.c shares platform/iridium-y2's wheel_pad_poll; the fast-poll and idle test-mode fixes apply there too" >>"$log"
    rows=$(rows_file skip skip "read-only review of origin/y1 PASS (8-pad geometry, contract bytes identical to platform/iridium-y2); no Y1 hardware on this Mac — hardware not verified; findings: branch test-wheel-pad fails under -DIR_DEVICE_Y1_NUGGET=1 ($y1_branch_test), /proc format unverified, same wheel_pad_poll fixes needed")
    finish pass "read-only Y1 review PASS (8-pad geometry + contract bytes); no Y1 hardware — not verified on device; findings in log" "$rows"
}

case "$host" in
    iridium-y2) check_iridium ;;
    y2reborn-sdk) check_y2reborn ;;
    y1) check_y1 ;;
    *) skip_host ;;
esac
